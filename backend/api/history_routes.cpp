#include "api/history_routes.hpp"
#include "api/history_cursor.hpp"
#include "api/http_support.hpp"
#include "api/serialization.hpp"
#include "collector/collector.hpp"
#include "storage/storage.hpp"

#include <edgesense_replay/signal.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <regex>
#include <sstream>
#include <string_view>
#include <utility>

namespace edgesense {
namespace {
using Json = nlohmann::json;

// 操作员校验和路由注册必须匹配同一组事件写入路径。
constexpr char event_write_path[] = R"(/api/v1/history/events(?:/([A-Za-z0-9_.:-]+)/(revise|confirm|revoke|note))?)";

// 单次 HTTP 记录页最大展开样本元素数上限，防止 limit=5000 大波形全量展开耗尽板端内存。
constexpr std::size_t max_page_expanded_samples = 131072;

int status_for_storage_error(const Error &error) {
  if (error.code == "invalid_request") return 400;
  if (error.code == "not_found") return 404;
  if (error.code == "storage_conflict" || error.code == "stale_snapshot" ||
      error.code == "expired_batch") return 409;
  if (error.code == "storage_capacity_exceeded") return 429;
  if (error.code == "storage_busy" || error.code == "storage_timeout") return 503;
  return 500;
}

void storage_error(httplib::Response &response, const Error &error) {
  error_response(response, status_for_storage_error(error), error.code, error.message);
}

// 输出和请求解析共用同一张表。未知枚举按首项输出，未知输入仍拒绝。
using replay::Assessment;
using replay::EventAction;
using replay::Severity;

constexpr std::pair<Assessment, const char *> assessments[] = {
    {Assessment::unassessed, "unassessed"}, {Assessment::normal, "normal"},
    {Assessment::warning, "warning"}, {Assessment::abnormal, "abnormal"},
    {Assessment::insufficient, "insufficient"}};
constexpr std::pair<Severity, const char *> severities[] = {
    {Severity::info, "info"}, {Severity::warning, "warning"}, {Severity::critical, "critical"}};
constexpr std::pair<EventAction, const char *> event_actions[] = {
    {EventAction::created, "created"}, {EventAction::revised, "revised"},
    {EventAction::revoked, "revoked"}, {EventAction::confirmation, "confirmation"},
    {EventAction::note, "note"}};

template <typename Enum, std::size_t N>
const char *enum_name(const std::pair<Enum, const char *> (&names)[N], Enum value) {
  for (const auto &[item, name] : names)
    if (item == value) return name;
  return names[0].second;
}

template <typename Enum, std::size_t N>
std::optional<Enum> parse_enum(const std::pair<Enum, const char *> (&names)[N], std::string_view text) {
  for (const auto &[item, name] : names)
    if (name == text) return item;
  return std::nullopt;
}

Json snapshot_token_json(const replay::Snapshot &snap) {
  return {{"records", snap.records}, {"events", snap.events},
          {"generation", snap.generation}, {"databaseId", snap.database_id},
          {"token", replay::event_search_snapshot_token(snap)}};
}

Json record_json(const replay::AssessedRecord &item,
                 bool include_samples,
                 std::size_t &remaining_sample_budget) {
  const auto &rec = item.record;
  Json out{
      {"id", rec.id},
      {"sensorId", rec.sensor_id},
      {"dataType", rec.data_type},
      {"unit", rec.unit},
      {"timestampUs", rec.timestamp},
      {"durationUs", rec.duration_us},
      {"quality", rec.quality},
      {"kind", rec.kind() == replay::RecordKind::scalar ? "scalar" :
               (rec.kind() == replay::RecordKind::block ? "block" : "missing")},
      {"sampleRateHz", rec.sample_rate_hz ? Json(*rec.sample_rate_hz) : Json(nullptr)},
      {"encoding", rec.encoding.empty() ? Json(nullptr) : Json(rec.encoding)},
      {"source", rec.source},
      {"batchId", rec.batch_id},
      {"metadata", rec.metadata},
      {"blockBytes", rec.block_size()},
      {"assessment", {
          {"state", enum_name(assessments, item.assessment.assessment)},
          {"severity", item.assessment.severity ? Json(enum_name(severities, *item.assessment.severity)) : Json(nullptr)},
          {"dataSufficient", item.assessment.data_sufficient},
      }},
  };
  if (const auto *scalar = std::get_if<double>(&rec.value)) {
    out["value"] = *scalar;
  } else if (include_samples && std::holds_alternative<replay::Bytes>(rec.value)) {
    try {
      replay::SignalView view(rec);
      out["sampleCount"] = view.sample_count();
      out["channelCount"] = view.channel_count();
      out["channels"] = Json::array();
      for (std::size_t ch = 0; ch < view.channel_count(); ++ch) {
        const auto cal = view.calibration(ch);
        out["channels"].push_back({{"name", view.channel_name(ch)}, {"scale", cal.scale},
            {"offset", cal.offset}, {"unit", cal.unit.empty() ? rec.unit : cal.unit}});
      }
      const auto channels = view.channel_count();
      const auto count = view.sample_count();
      const auto width = std::max<std::size_t>(1, channels);
      if (count > 32768 || count > remaining_sample_budget / width) {
        out["samples"] = nullptr;
        out["samplesOmitted"] = true;
        return out;
      }
      remaining_sample_budget -= count * width;
      const auto sample = [&](std::size_t i, std::size_t ch) {
        const auto value = view.raw_integer(i, ch);
        return value ? Json(*value) : Json(nullptr);
      };
      Json samples = Json::array();
      for (std::size_t i = 0; i < count; ++i) {
        if (channels == 1) {
          samples.push_back(sample(i, 0));
          continue;
        }
        Json frame = Json::array();
        for (std::size_t ch = 0; ch < channels; ++ch) frame.push_back(sample(i, ch));
        samples.push_back(std::move(frame));
      }
      out["samples"] = std::move(samples);
    } catch (...) {
      out["samples"] = nullptr;
    }
  } else {
    out["value"] = nullptr;
  }
  return out;
}

void record_page_response(httplib::Response &response,
    const Result<replay::Page<replay::AssessedRecord>> &page, bool include_payload) {
  if (!page) return storage_error(response, *page.error);
  std::size_t sample_budget = include_payload ? max_page_expanded_samples : 0;
  Json items = Json::array();
  for (const auto &item : page.data->items)
    items.push_back(record_json(item, include_payload, sample_budget));
  json_response(response, {
      {"snapshot", snapshot_token_json(page.data->snapshot)},
      {"hasMore", page.data->next.has_value()},
      {"nextCursor", page.data->next ? Json(encode_cursor(*page.data->next)) : Json(nullptr)},
      {"items", std::move(items)},
  });
}

Json event_revision_json(const replay::EventRevision &rev) {
  const auto &ev = rev.event;
  return {
      {"id", ev.id},
      {"sensorId", ev.sensor_id},
      {"dataType", ev.data_type},
      {"startUs", ev.start},
      {"endUs", ev.end},
      {"assessment", enum_name(assessments, ev.assessment)},
      {"severity", enum_name(severities, ev.severity)},
      {"eventType", ev.event_type},
      {"description", ev.description},
      {"source", ev.source},
      {"modelVersion", ev.model_version},
      {"confidence", ev.confidence ? Json(*ev.confidence) : Json(nullptr)},
      {"revision", ev.revision},
      {"previousRevision", rev.previous_revision},
      {"action", enum_name(event_actions, rev.action)},
      {"revoked", rev.revoked},
      {"confirmed", rev.confirmed},
      {"confirmedAtUs", rev.confirmed_at ? Json(*rev.confirmed_at) : Json(nullptr)},
      {"confirmedBy", rev.confirmed_by},
      {"note", rev.note},
      {"operation", {
          {"requestId", rev.operation.request_id},
          {"timestampUs", rev.operation.timestamp},
          {"actor", rev.operation.actor},
          {"reason", rev.operation.reason},
      }},
  };
}

void event_response(httplib::Response &response, const Result<replay::EventMutationResult> &result,
    int success_status = 200) {
  if (!result) return storage_error(response, *result.error);
  json_response(response, {
      {"duplicate", result.data->duplicate},
      {"event", event_revision_json(result.data->revision)},
  }, result.data->duplicate ? 200 : success_status);
}

// name 为导出文件名或备份目录名（仅允许纯名称，不含路径分隔符或 ".."），例 "slice-20261116.db"。
bool valid_export_name(const std::string &name) {
  if (name.empty() || name.size() > 128 || name == "." || name == "..") return false;
  return std::all_of(name.begin(), name.end(), [](unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
  });
}

std::optional<std::int64_t> query_int(const httplib::Request &req, const char *name) {
  if (!req.has_param(name)) return std::nullopt;
  const auto parsed = parse_integer(req.get_param_value(name));
  return parsed ? parsed.data : std::nullopt;
}

std::optional<replay::Interval> query_interval(const httplib::Request &req, httplib::Response &response) {
  const auto start = query_int(req, "startUs");
  const auto end = query_int(req, "endUs");
  if (start && end && *start >= 0 && *end > *start) return replay::Interval{*start, *end};
  error_response(response, 400, "invalid_request", "需要合法的半开区间参数 startUs < endUs");
  return std::nullopt;
}

template <typename Order>
bool query_order(const httplib::Request &req, httplib::Response &response, Order &order) {
  if (!req.has_param("order")) return true;
  const auto text = req.get_param_value("order");
  if (text == "asc") order = Order::ascending;
  else if (text == "desc") order = Order::descending;
  else {
    error_response(response, 400, "invalid_request", "order 仅支持 asc 或 desc");
    return false;
  }
  return true;
}

template <typename Cursor>
bool query_cursor(const httplib::Request &req, httplib::Response &response,
                  std::optional<Cursor> &cursor, const char *kind) {
  if (!req.has_param("cursor")) return true;
  if (decode_cursor(req.get_param_value("cursor"), cursor.emplace())) return true;
  error_response(response, 400, "invalid_request", std::string("无效的") + kind + "分页游标 cursor");
  return false;
}

std::optional<std::size_t> query_size(const httplib::Request &req, httplib::Response &response,
    const char *name, std::size_t fallback, std::int64_t maximum) {
  if (!req.has_param(name)) return fallback;
  const auto value = query_int(req, name);
  if (value && *value >= 1 && *value <= maximum) return static_cast<std::size_t>(*value);
  error_response(response, 400, "invalid_request",
                 std::string(name) + " 须在 1 至 " + std::to_string(maximum) + " 之间");
  return std::nullopt;
}

bool optional_string_field(const Json &doc, const char *name, std::string &out) {
  if (!doc.contains(name) || doc.at(name).is_null()) {
    out.clear();
    return true;
  }
  if (!doc.at(name).is_string()) return false;
  out = doc.at(name).get<std::string>();
  return true;
}

bool optional_bool_field(const Json &doc, const char *name, bool default_value, bool &out) {
  if (!doc.contains(name) || doc.at(name).is_null()) {
    out = default_value;
    return true;
  }
  if (!doc.at(name).is_boolean()) return false;
  out = doc.at(name).get<bool>();
  return true;
}

bool optional_confidence_field(const Json &doc, std::optional<double> &out) {
  out.reset();
  if (!doc.contains("confidence") || doc.at("confidence").is_null()) return true;
  if (!doc.at("confidence").is_number()) return false;
  const double v = doc.at("confidence").get<double>();
  if (!std::isfinite(v)) return false;
  out = v;
  return true;
}

bool nonempty_string(const Json &doc, const char *key) {
  const auto it = doc.find(key);
  return it != doc.end() && it->is_string() && !it->get_ref<const std::string &>().empty();
}

bool parse_event_payload(const Json &doc, const Collector &collector,
                         const std::string &id, replay::Event &ev, httplib::Response &response) {
  for (const char *f : {"sensorId", "assessment", "severity", "eventType", "source"}) {
    if (!nonempty_string(doc, f)) {
      error_response(response, 400, "invalid_request", std::string("缺少非空字符串字段：") + f);
      return false;
    }
  }
  if (!doc.contains("startUs") || !doc.at("startUs").is_number_integer() ||
      !doc.contains("endUs") || !doc.at("endUs").is_number_integer()) {
    error_response(response, 400, "invalid_request", "需要整数时间戳 startUs 与 endUs");
    return false;
  }
  const auto sensor_id = doc.at("sensorId").get<std::string>();
  if (!collector.config().sensor_index(sensor_id)) {
    error_response(response, 404, "sensor_not_found", "传感器不存在");
    return false;
  }

  const auto assessment = parse_enum(assessments, doc.at("assessment").get<std::string>());
  const auto severity = parse_enum(severities, doc.at("severity").get<std::string>());
  if (!assessment || !severity) {
    error_response(response, 400, "invalid_request", "无效的 assessment 或 severity 枚举值");
    return false;
  }

  if (!optional_string_field(doc, "dataType", ev.data_type) ||
      !optional_string_field(doc, "description", ev.description) ||
      !optional_string_field(doc, "modelVersion", ev.model_version) ||
      !optional_confidence_field(doc, ev.confidence)) {
    error_response(response, 400, "invalid_request", "可选字段类型无效");
    return false;
  }

  ev.id = id;
  ev.sensor_id = sensor_id;
  ev.start = doc.at("startUs").get<std::int64_t>();
  ev.end = doc.at("endUs").get<std::int64_t>();
  ev.assessment = *assessment;
  ev.severity = *severity;
  ev.event_type = doc.at("eventType").get<std::string>();
  ev.source = doc.at("source").get<std::string>();
  return true;
}

bool require_storage(StorageService *storage, httplib::Response &response) {
  if (storage) return true;
  error_response(response, 501, "history_storage_disabled", "服务未启用 Replay 历史存储");
  return false;
}

} // namespace

bool is_history_post_path(const std::string &path) {
  static const std::regex events(event_write_path);
  return path == "/api/v1/history/maintain" || path == "/api/v1/history/slices" ||
         path == "/api/v1/history/backups" || std::regex_match(path, events);
}

void register_history_routes(httplib::Server &server, Collector &collector, StorageService *storage,
                             const HistoryActor &actor, bool verify_actor) {
  server.Get("/api/v1/history/status", [storage](const httplib::Request &, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto st = storage->status();
    if (!st) return storage_error(response, *st.error);
    const auto &d = *st.data;
    json_response(response, {
        {"enabled", true},
        {"directory", d.config.directory.string()},
        {"exportDirectory", d.config.export_directory.empty() ? Json(nullptr) : Json(d.config.export_directory.string())},
        {"retentionSeconds", d.config.retention_seconds ? Json(*d.config.retention_seconds) : Json(nullptr)},
        {"backupSupported", static_cast<bool>(REPLAY_HAS_BACKUP)},
        {"space", {
            {"databaseBytes", d.space.database_bytes},
            {"walBytes", d.space.wal_bytes},
            {"reusableBytes", d.space.reusable_bytes},
            {"freeBytes", d.space.free_bytes},
        }},
        {"batchState", {
            {"initialized", d.batch_state.initialized},
            {"acceptsCreatedAtFromUs", d.batch_state.accepts_created_at_from},
            {"recordTimeFromUs", d.batch_state.record_time_from},
            {"storedReceipts", d.batch_state.stored_receipts},
        }},
        {"ledger", {
            {"enqueuedBatches", d.ledger.enqueued_batches},
            {"committedBatches", d.ledger.committed_batches},
            {"replayedBatches", d.ledger.replayed_batches},
            {"insertedRecords", d.ledger.inserted_records},
            {"duplicateRecords", d.ledger.duplicate_records},
            {"busyRetries", d.ledger.busy_retries},
            {"droppedBatches", d.ledger.dropped_batches},
            {"failedBatches", d.ledger.failed_batches},
            {"queuedBatches", d.ledger.queued_batches},
            {"queuedBytes", d.ledger.queued_bytes},
            {"maintenanceRuns", d.ledger.maintenance_runs},
            {"recordsDeleted", d.ledger.records_deleted},
            {"eventsDeleted", d.ledger.events_deleted},
            {"receiptsDeleted", d.ledger.receipts_deleted},
            {"lastError", d.ledger.last_error ? error_json(*d.ledger.last_error) : Json(nullptr)},
        }},
    });
  });

  server.Get("/api/v1/history/series", [storage](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto limit = query_size(req, response, "limit", 200, 1000);
    if (!limit) return;
    std::optional<replay::SeriesCursor> cursor;
    if (!query_cursor(req, response, cursor, "系列")) return;
    const auto page = storage->list_series_summaries(*limit, std::move(cursor));
    if (!page) return storage_error(response, *page.error);
    Json items = Json::array();
    for (const auto &entry : page.data->items) {
      items.push_back({
          {"sensorId", entry.series.sensor_id},
          {"dataType", entry.series.data_type},
          {"unit", entry.series.unit},
          {"startUs", entry.range.start},
          {"endUs", entry.range.end},
          {"records", entry.records},
          {"blocks", entry.blocks},
          {"encoding", entry.encoding},
          {"encodings", entry.encodings},
      });
    }
    json_response(response, {
        {"snapshot", snapshot_token_json(page.data->snapshot)},
        {"hasMore", page.data->next.has_value()},
        {"nextCursor", page.data->next ? Json(encode_cursor(*page.data->next)) : Json(nullptr)},
        {"items", std::move(items)},
    });
  });

  server.Get("/api/v1/history/records", [storage](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto range = query_interval(req, response);
    if (!range) return;
    replay::Query q{range->start, range->end};
    if (req.has_param("sensorId")) q.sensors.push_back(req.get_param_value("sensorId"));
    if (req.has_param("dataType")) q.types.push_back(req.get_param_value("dataType"));
    if (req.has_param("unit")) q.units.push_back(req.get_param_value("unit"));
    if (req.has_param("batchId")) q.batch_ids.push_back(req.get_param_value("batchId"));
    if (!query_order(req, response, q.order)) return;
    const bool include_payload = !req.has_param("includePayload") || req.get_param_value("includePayload") != "false";
    q.include_payload_bytes = include_payload;

    const auto limit = query_size(req, response, "limit", 200, 5000);
    if (!limit) return;

    std::optional<replay::Cursor> cursor;
    if (!query_cursor(req, response, cursor, "记录")) return;

    record_page_response(response, storage->query_assessed(q, *limit, std::move(cursor)),
                         include_payload);
  });

  server.Get("/api/v1/history/plot", [storage](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto range = query_interval(req, response);
    if (!range) return;
    if (!req.has_param("sensorId") || !req.has_param("dataType") || !req.has_param("unit")) {
      error_response(response, 400, "invalid_request", "需要 sensorId、dataType、unit 以及合法的 startUs < endUs");
      return;
    }
    const auto sensor_id = req.get_param_value("sensorId");
    const auto data_type = req.get_param_value("dataType");
    const auto unit = req.get_param_value("unit");

    const auto buckets = query_size(req, response, "buckets", 400, 4096);
    if (!buckets) return;

    std::vector<std::string> channels;
    if (req.has_param("channels")) {
      std::istringstream ss(req.get_param_value("channels"));
      for (std::string part; std::getline(ss, part, ',');)
        if (!part.empty()) channels.push_back(part);
    }
    if (channels.empty()) {
      if (data_type == "vibration_waveform" || data_type == "vibration_iio_block") channels = {"x", "y", "z"};
      else if (data_type == "sound_waveform" || data_type == "raw_sound_iio") channels = {"sound"};
      else if (data_type == "feature_iio_scan") channels = {"temperature"};
      else channels = {"value"};
    }

    replay::MultiPlotOptions opts;
    opts.apply_calibration = !req.has_param("calibrated") || req.get_param_value("calibrated") != "false";
    if (const auto exp_us = query_int(req, "expectedIntervalUs"); exp_us && *exp_us > 0)
      opts.expected_interval_us = *exp_us;

    replay::SeriesQuery sq{
        *range,
        {sensor_id, data_type, unit, opts.expected_interval_us},
        true};
    const auto plot = storage->plot_series(sq, channels, *buckets, opts);
    if (!plot) return storage_error(response, *plot.error);

    Json ch_arr = Json::array();
    for (const auto &ch : plot.data->channels) {
      Json b_arr = Json::array();
      for (const auto &b : ch.buckets) {
        b_arr.push_back({
            {"startUs", b.range.start},
            {"endUs", b.range.end},
            {"minimum", b.minimum ? Json({{"timestampUs", b.minimum->timestamp}, {"value", b.minimum->value}}) : Json(nullptr)},
            {"maximum", b.maximum ? Json({{"timestampUs", b.maximum->timestamp}, {"value", b.maximum->value}}) : Json(nullptr)},
            {"hasInvalidSamples", b.has_invalid_samples},
        });
      }
      ch_arr.push_back({{"channel", ch.channel}, {"unit", ch.unit}, {"buckets", std::move(b_arr)}});
    }
    Json gaps_arr = Json::array();
    for (const auto &g : plot.data->gaps)
      gaps_arr.push_back({{"startUs", g.start}, {"endUs", g.end}});

    json_response(response, {
        {"snapshot", snapshot_token_json(plot.data->snapshot)},
        {"recordsScanned", plot.data->records_scanned},
        {"samplesVisited", plot.data->samples_visited},
        {"estimatedSampleTimes", plot.data->estimated_sample_times},
        {"channels", std::move(ch_arr)},
        {"gaps", std::move(gaps_arr)},
    });
  });

  server.Get("/api/v1/history/overview", [storage](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto range = query_interval(req, response);
    if (!range) return;
    replay::StatsRequest stats;
    stats.range = *range;
    if (const auto bucket_us = query_int(req, "bucketUs"); bucket_us && *bucket_us > 0)
      stats.bucket_us = *bucket_us;
    else
      stats.bucket_us = std::max<replay::Timestamp>(1, (range->end - range->start) / 60);

    std::optional<replay::Snapshot> pinned_snapshot;
    const std::int64_t expected_us = query_int(req, "expectedIntervalUs").value_or(0);
    if (req.has_param("sensorId") && req.has_param("dataType") && req.has_param("unit")) {
      stats.series.push_back({req.get_param_value("sensorId"), req.get_param_value("dataType"),
                              req.get_param_value("unit"), std::max<std::int64_t>(0, expected_us)});
    } else {
      const auto catalog = storage->list_series_summaries(500);
      if (!catalog) return storage_error(response, *catalog.error);
      pinned_snapshot = catalog.data->snapshot;
      const auto filter_sensor = req.has_param("sensorId") ?
          std::optional<std::string>(req.get_param_value("sensorId")) : std::nullopt;
      for (const auto &s : catalog.data->items) {
        if (filter_sensor && s.series.sensor_id != *filter_sensor) continue;
        stats.series.push_back({s.series.sensor_id, s.series.data_type, s.series.unit,
                                std::max<std::int64_t>(0, expected_us)});
      }
    }
    if (stats.series.empty()) {
      json_response(response, {
          {"startUs", range->start}, {"endUs", range->end}, {"coverage", nullptr},
          {"anomalyCount", 0}, {"anomalyDurationUs", 0}, {"series", Json::array()}});
      return;
    }

    const auto global = storage->global_overview(stats, std::move(pinned_snapshot));
    if (!global) return storage_error(response, *global.error);

    Json series_arr = Json::array();
    for (const auto &ov : global.data->series) {
      Json trend = Json::array();
      for (const auto &b : ov.trend) {
        trend.push_back({
            {"startUs", b.range.start}, {"endUs", b.range.end},
            {"valid", b.valid}, {"excluded", b.excluded}, {"blocks", b.blocks},
            {"minimum", b.minimum ? Json(*b.minimum) : Json(nullptr)},
            {"maximum", b.maximum ? Json(*b.maximum) : Json(nullptr)},
            {"mean", b.mean ? Json(*b.mean) : Json(nullptr)},
        });
      }
      series_arr.push_back({
          {"sensorId", ov.series.sensor_id},
          {"dataType", ov.series.data_type},
          {"unit", ov.series.unit},
          {"coverage", ov.coverage ? Json(*ov.coverage) : Json(nullptr)},
          {"anomalyCount", ov.anomaly_count},
          {"anomalyDurationUs", ov.anomaly_duration_us},
          {"trend", std::move(trend)},
      });
    }
    json_response(response, {
        {"snapshot", snapshot_token_json(global.data->snapshot)},
        {"startUs", global.data->range.start},
        {"endUs", global.data->range.end},
        {"coverage", global.data->coverage ? Json(*global.data->coverage) : Json(nullptr)},
        {"anomalyCount", global.data->anomaly_count},
        {"anomalyDurationUs", global.data->anomaly_duration_us},
        {"series", std::move(series_arr)},
    });
  });

  server.Get("/api/v1/history/events", [storage](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto range = query_interval(req, response);
    if (!range) return;
    replay::EventSearchQuery eq;
    eq.range = *range;
    if (req.has_param("sensorId")) eq.sensors = std::vector<std::string>{req.get_param_value("sensorId")};
    if (req.has_param("dataType")) eq.types = std::vector<std::string>{req.get_param_value("dataType")};
    if (req.has_param("lifecycle")) {
      const auto lc = req.get_param_value("lifecycle");
      if (lc == "revoked") eq.lifecycle = replay::EventLifecycleFilter::revoked;
      else if (lc == "all") eq.lifecycle = replay::EventLifecycleFilter::all;
      else if (lc != "active") {
        error_response(response, 400, "invalid_request", "lifecycle 仅支持 active、revoked 或 all");
        return;
      }
    }
    if (!query_order(req, response, eq.order)) return;

    const auto limit = query_size(req, response, "limit", 200, 1000);
    if (!limit) return;

    std::optional<std::string> cursor;
    if (req.has_param("cursor")) cursor = req.get_param_value("cursor");

    const auto page = storage->search_events(eq, *limit, cursor);
    if (!page) return storage_error(response, *page.error);
    const auto summary = storage->summarize_events(eq, page.data->snapshot);
    if (!summary) return storage_error(response, *summary.error);

    Json items = Json::array();
    for (const auto &rev : page.data->items) items.push_back(event_revision_json(rev));
    json_response(response, {
        {"snapshot", snapshot_token_json(page.data->snapshot)},
        {"hasMore", page.data->next.has_value()},
        {"nextCursor", page.data->next ? Json(*page.data->next) : Json(nullptr)},
        {"summary", {
            {"total", summary.data->total},
            {"active", summary.data->active},
            {"revoked", summary.data->revoked},
            {"confirmed", summary.data->confirmed},
            {"unconfirmed", summary.data->unconfirmed},
            {"activeRiskCount", summary.data->active_risk_count},
            {"activeRiskDurationUs", summary.data->active_risk_duration_us},
        }},
        {"items", std::move(items)},
    });
  });

  server.Post(event_write_path,
      [&collector, storage, actor, verify_actor](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto doc = Json::parse(req.body, nullptr, false);
    const auto action = req.matches[2].str();
    const bool create = action.empty();
    if (create && !nonempty_string(doc, "id"))
      return error_response(response, 400, "invalid_request", "请求体须为包含非空 id 字符串的 JSON 对象");
    if (!create && (!doc.contains("expectedRevision") || !doc.at("expectedRevision").is_number_integer()))
      return error_response(response, 400, "invalid_request", "需要整数 expectedRevision");

    for (const char *key : {"requestId", "actor", "reason"}) {
      if (!nonempty_string(doc, key))
        return error_response(response, 400, "invalid_request", std::string("缺少非空字符串字段：") + key);
    }
    const auto id = create ? doc.at("id").get<std::string>() : req.matches[1].str();
    const auto expected = create ? 0 : doc.at("expectedRevision").get<std::int64_t>();
    replay::EventOperation op{doc.at("requestId").get<std::string>(), utc_now_us(),
        verify_actor ? actor(req) : doc.at("actor").get<std::string>(), doc.at("reason").get<std::string>()};

    if (create || action == "revise") {
      replay::Event event;
      if (!parse_event_payload(doc, collector, id, event, response)) return;
      if (create) return event_response(response, storage->create_event(event, op), 201);
      return event_response(response, storage->revise_event(event, expected, op));
    }
    if (action == "revoke")
      return event_response(response, storage->revoke_event(id, expected, op));
    if (action == "note") {
      if (!nonempty_string(doc, "note"))
        return error_response(response, 400, "invalid_request", "备注操作需要非空 note 字符串");
      return event_response(response, storage->note_event(id, expected, doc.at("note").get<std::string>(), op));
    }
    bool confirmed = true;
    std::string note;
    if (!optional_bool_field(doc, "confirmed", true, confirmed) || !optional_string_field(doc, "note", note))
      return error_response(response, 400, "invalid_request", "confirmed 须为布尔值，note 须为字符串");
    event_response(response, storage->set_event_confirmation(id, expected, confirmed, note, op));
  });

  server.Get(R"(/api/v1/history/events/([A-Za-z0-9_.:-]+)/evidence)",
      [storage](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto id = req.matches[1].str();
    const auto limit = query_size(req, response, "limit", 200, 2000);
    if (!limit) return;
    std::optional<replay::Cursor> cursor;
    if (!query_cursor(req, response, cursor, "证据")) return;
    record_page_response(response, storage->event_data_assessed(id, *limit, std::move(cursor)),
                         false);
  });

  server.Post("/api/v1/history/maintain", [storage](const httplib::Request &, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto res = storage->maintain_now();
    if (!res) return storage_error(response, *res.error);
    json_response(response, {
        {"recordsDeleted", res.data->records_deleted},
        {"eventsDeleted", res.data->events_deleted},
        {"receiptsDeleted", res.data->receipts_deleted},
        {"checkpointBusy", res.data->checkpoint_busy},
        {"cleanupComplete", res.data->cleanup_complete},
        {"cleanupMessage", res.data->cleanup_message},
    });
  });

  server.Post("/api/v1/history/slices", [storage](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto &export_root = storage->config().export_directory;
    if (export_root.empty()) {
      error_response(response, 501, "export_directory_disabled", "未配置 storage.exportDirectory，禁止导出切片");
      return;
    }
    const auto doc = Json::parse(req.body, nullptr, false);
    if (!doc.is_object() || !doc.contains("fileName") || !doc.at("fileName").is_string() ||
        !doc.contains("startUs") || !doc.at("startUs").is_number_integer() ||
        !doc.contains("endUs") || !doc.at("endUs").is_number_integer()) {
      error_response(response, 400, "invalid_request", "需要 fileName、startUs 和 endUs");
      return;
    }
    const auto file_name = doc.at("fileName").get<std::string>();
    if (!valid_export_name(file_name)) {
      error_response(response, 400, "invalid_request", "fileName 仅允许安全文件名字符，禁止路径分隔符");
      return;
    }
    std::string sensor_filter;
    bool include_events = true;
    bool build_aggregates = true;
    if (!optional_string_field(doc, "sensorId", sensor_filter) ||
        !optional_bool_field(doc, "includeEvents", true, include_events) ||
        !optional_bool_field(doc, "buildAggregates", true, build_aggregates)) {
      error_response(response, 400, "invalid_request", "sensorId、includeEvents 或 buildAggregates 字段类型无效");
      return;
    }

    std::error_code dir_ec;
    std::filesystem::create_directories(export_root, dir_ec);
    if (dir_ec) {
      error_response(response, 500, "storage_io_error", "无法创建切片导出目录：" + dir_ec.message());
      return;
    }
    replay::SliceRequest slice_req;
    slice_req.query = {doc.at("startUs").get<std::int64_t>(), doc.at("endUs").get<std::int64_t>()};
    if (!sensor_filter.empty()) slice_req.query.sensors.push_back(std::move(sensor_filter));
    slice_req.output_file = export_root / file_name;
    slice_req.include_events = include_events;
    slice_req.build_aggregates = build_aggregates;

    const auto res = storage->export_slice(slice_req);
    if (!res) return storage_error(response, *res.error);
    json_response(response, {
        {"outputFile", res.data->output_file.string()},
        {"sliceDatabaseId", res.data->slice_database_id},
        {"recordsExported", res.data->records_exported},
        {"eventsExported", res.data->events_exported},
        {"fileBytes", res.data->file_bytes},
        {"sourceSnapshot", snapshot_token_json(res.data->source_snapshot)},
    }, 201);
  });

#if REPLAY_HAS_BACKUP
  server.Post("/api/v1/history/backups", [storage](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto &export_root = storage->config().export_directory;
    if (export_root.empty()) {
      error_response(response, 501, "export_directory_disabled", "未配置 storage.exportDirectory，禁止创建在线备份");
      return;
    }
    const auto doc = Json::parse(req.body, nullptr, false);
    if (!doc.is_object() || !doc.contains("name") || !doc.at("name").is_string()) {
      error_response(response, 400, "invalid_request", "需要备份目录名 name");
      return;
    }
    const auto name = doc.at("name").get<std::string>();
    if (!valid_export_name(name)) {
      error_response(response, 400, "invalid_request", "name 仅允许安全目录名字符，禁止路径分隔符");
      return;
    }
    std::error_code dir_ec;
    std::filesystem::create_directories(export_root, dir_ec);
    if (dir_ec) {
      error_response(response, 500, "storage_io_error", "无法创建在线备份根目录：" + dir_ec.message());
      return;
    }
    const auto target = export_root / name;
    const auto res = storage->create_backup(target);
    if (!res) return storage_error(response, *res.error);
    json_response(response, {
        {"directory", res.data->directory.string()},
        {"backupId", res.data->info.backup_id},
        {"sha256", res.data->info.sha256},
        {"bytes", res.data->info.bytes},
        {"records", res.data->info.database.records},
        {"effectiveEvents", res.data->info.database.effective_events},
        {"verified", res.data->verified},
        {"elapsedMs", res.data->elapsed_ms},
    }, 201);
  });
#endif
}

} // namespace edgesense
