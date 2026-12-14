#include "api/history_routes.hpp"
#include "api/http_support.hpp"
#include "api/serialization.hpp"
#include "collector/collector.hpp"
#include "storage/storage.hpp"

#include <edgesense_replay/signal.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <regex>
#include <sstream>

namespace edgesense {
namespace {
using Json = nlohmann::json;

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

const char *assessment_name(edgesense::replay::Assessment assessment) {
  using A = edgesense::replay::Assessment;
  switch (assessment) {
  case A::unassessed: return "unassessed";
  case A::normal: return "normal";
  case A::warning: return "warning";
  case A::abnormal: return "abnormal";
  case A::insufficient: return "insufficient";
  }
  return "unassessed";
}

// text 为评估等级名，仅支持 "unassessed"、"normal"、"warning"、"abnormal"、"insufficient"。
std::optional<edgesense::replay::Assessment> parse_assessment_name(const std::string &text) {
  using A = edgesense::replay::Assessment;
  if (text == "unassessed") return A::unassessed;
  if (text == "normal") return A::normal;
  if (text == "warning") return A::warning;
  if (text == "abnormal") return A::abnormal;
  if (text == "insufficient") return A::insufficient;
  return std::nullopt;
}

const char *severity_name(edgesense::replay::Severity severity) {
  using S = edgesense::replay::Severity;
  switch (severity) {
  case S::info: return "info";
  case S::warning: return "warning";
  case S::critical: return "critical";
  }
  return "info";
}

// text 为严重度名，仅支持 "info"、"warning"、"critical"。
std::optional<edgesense::replay::Severity> parse_severity_name(const std::string &text) {
  using S = edgesense::replay::Severity;
  if (text == "info") return S::info;
  if (text == "warning") return S::warning;
  if (text == "critical") return S::critical;
  return std::nullopt;
}

const char *event_action_name(edgesense::replay::EventAction action) {
  using EA = edgesense::replay::EventAction;
  switch (action) {
  case EA::created: return "created";
  case EA::revised: return "revised";
  case EA::revoked: return "revoked";
  case EA::confirmation: return "confirmation";
  case EA::note: return "note";
  }
  return "created";
}

// URL 安全无填充 Base64 编解码，用于封装分页游标。
std::string base64url_encode(std::string_view input) {
  static constexpr char alphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  std::string out;
  out.reserve((input.size() * 4 + 2) / 3);
  std::uint32_t val = 0;
  int bits = -6;
  for (unsigned char c : input) {
    val = (val << 8) + c;
    bits += 8;
    while (bits >= 0) {
      out.push_back(alphabet[(val >> bits) & 0x3fu]);
      bits -= 6;
    }
  }
  if (bits > -6) out.push_back(alphabet[((val << 8) >> (bits + 8)) & 0x3fu]);
  return out;
}

std::optional<std::string> base64url_decode(std::string_view input) {
  if (input.empty() || input.size() > 4096) return std::nullopt;
  static const auto table = [] {
    std::array<int, 256> t{};
    t.fill(-1);
    const std::string_view chars =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    for (std::size_t i = 0; i < chars.size(); ++i)
      t[static_cast<unsigned char>(chars[i])] = static_cast<int>(i);
    return t;
  }();

  std::string out;
  out.reserve(input.size() * 3 / 4);
  std::uint32_t val = 0;
  int bits = -8;
  for (unsigned char c : input) {
    if (c == '=') break;
    const int d = table[c];
    if (d < 0) return std::nullopt;
    val = (val << 6) + static_cast<std::uint32_t>(d);
    bits += 6;
    if (bits >= 0) {
      out.push_back(static_cast<char>((val >> bits) & 0xffu));
      bits -= 8;
    }
  }
  return out;
}

Json encode_snapshot_json(const edgesense::replay::Snapshot &snap) {
  return {{"r", snap.records}, {"e", snap.events}, {"g", snap.generation}, {"db", snap.database_id}};
}

bool decode_snapshot_json(const Json &j, edgesense::replay::Snapshot &out) {
  if (!j.is_object() || !j.contains("r") || !j.at("r").is_number_integer() ||
      !j.contains("e") || !j.at("e").is_number_integer() ||
      !j.contains("g") || !j.at("g").is_number_integer() ||
      !j.contains("db") || !j.at("db").is_string())
    return false;
  out.records = j.at("r").get<std::int64_t>();
  out.events = j.at("e").get<std::int64_t>();
  out.generation = j.at("g").get<std::int64_t>();
  out.database_id = j.at("db").get<std::string>();
  return true;
}

std::string encode_record_cursor(const edgesense::replay::Cursor &cursor) {
  const Json j{
      {"s", encode_snapshot_json(cursor.snapshot)},
      {"t", cursor.timestamp},
      {"q", cursor.sequence},
      {"d", cursor.edge},
      {"k", cursor.query_key},
  };
  return base64url_encode(j.dump());
}

std::optional<edgesense::replay::Cursor> decode_record_cursor(std::string_view token) {
  const auto raw = base64url_decode(token);
  if (!raw) return std::nullopt;
  const auto j = Json::parse(*raw, nullptr, false);
  if (!j.is_object() || !j.contains("s") || !j.contains("t") || !j.at("t").is_number_integer() ||
      !j.contains("q") || !j.at("q").is_number_integer() ||
      !j.contains("d") || !j.at("d").is_number_integer() ||
      !j.contains("k") || !j.at("k").is_string())
    return std::nullopt;
  edgesense::replay::Cursor out;
  if (!decode_snapshot_json(j.at("s"), out.snapshot)) return std::nullopt;
  out.timestamp = j.at("t").get<std::int64_t>();
  out.sequence = j.at("q").get<std::int64_t>();
  out.edge = j.at("d").get<int>();
  out.query_key = j.at("k").get<std::string>();
  return out;
}

std::string encode_series_cursor(const edgesense::replay::SeriesCursor &cursor) {
  const Json j{
      {"s", encode_snapshot_json(cursor.snapshot)},
      {"id", cursor.after.sensor_id},
      {"dt", cursor.after.data_type},
      {"u", cursor.after.unit},
      {"iv", cursor.after.expected_interval_us},
  };
  return base64url_encode(j.dump());
}

std::optional<edgesense::replay::SeriesCursor> decode_series_cursor(std::string_view token) {
  const auto raw = base64url_decode(token);
  if (!raw) return std::nullopt;
  const auto j = Json::parse(*raw, nullptr, false);
  if (!j.is_object() || !j.contains("s") ||
      !j.contains("id") || !j.at("id").is_string() ||
      !j.contains("dt") || !j.at("dt").is_string() ||
      !j.contains("u") || !j.at("u").is_string() ||
      !j.contains("iv") || !j.at("iv").is_number_integer())
    return std::nullopt;
  edgesense::replay::SeriesCursor out;
  if (!decode_snapshot_json(j.at("s"), out.snapshot)) return std::nullopt;
  out.after.sensor_id = j.at("id").get<std::string>();
  out.after.data_type = j.at("dt").get<std::string>();
  out.after.unit = j.at("u").get<std::string>();
  out.after.expected_interval_us = j.at("iv").get<std::int64_t>();
  return out;
}

Json snapshot_token_json(const edgesense::replay::Snapshot &snap) {
  return {{"records", snap.records}, {"events", snap.events},
          {"generation", snap.generation}, {"databaseId", snap.database_id},
          {"token", edgesense::replay::event_search_snapshot_token(snap)}};
}

Json record_json(const edgesense::replay::AssessedRecord &item,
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
      {"kind", rec.kind() == edgesense::replay::RecordKind::scalar ? "scalar" :
               (rec.kind() == edgesense::replay::RecordKind::block ? "block" : "missing")},
      {"sampleRateHz", rec.sample_rate_hz ? Json(*rec.sample_rate_hz) : Json(nullptr)},
      {"encoding", rec.encoding.empty() ? Json(nullptr) : Json(rec.encoding)},
      {"source", rec.source},
      {"batchId", rec.batch_id},
      {"metadata", rec.metadata},
      {"blockBytes", rec.block_size()},
      {"assessment", {
          {"state", assessment_name(item.assessment.assessment)},
          {"severity", item.assessment.severity ? Json(severity_name(*item.assessment.severity)) : Json(nullptr)},
          {"dataSufficient", item.assessment.data_sufficient},
      }},
  };
  if (const auto *scalar = std::get_if<double>(&rec.value)) {
    out["value"] = *scalar;
  } else if (include_samples && std::holds_alternative<edgesense::replay::Bytes>(rec.value)) {
    try {
      edgesense::replay::SignalView view(rec);
      out["sampleCount"] = view.sample_count();
      out["channelCount"] = view.channel_count();
      out["channels"] = Json::array();
      for (std::size_t ch = 0; ch < view.channel_count(); ++ch) {
        const auto cal = view.calibration(ch);
        out["channels"].push_back({{"name", view.channel_name(ch)}, {"scale", cal.scale},
            {"offset", cal.offset}, {"unit", cal.unit.empty() ? rec.unit : cal.unit}});
      }
      const std::size_t elements = view.sample_count() * std::max<std::size_t>(1, view.channel_count());
      if (view.sample_count() <= 32768 && elements <= remaining_sample_budget) {
        remaining_sample_budget -= elements;
        if (view.channel_count() == 1) {
          Json arr = Json::array();
          for (std::size_t i = 0; i < view.sample_count(); ++i) {
            const auto v = view.raw_integer(i, 0);
            arr.push_back(v ? Json(*v) : Json(nullptr));
          }
          out["samples"] = std::move(arr);
        } else {
          Json arr = Json::array();
          for (std::size_t i = 0; i < view.sample_count(); ++i) {
            Json frame = Json::array();
            for (std::size_t ch = 0; ch < view.channel_count(); ++ch) {
              const auto v = view.raw_integer(i, ch);
              frame.push_back(v ? Json(*v) : Json(nullptr));
            }
            arr.push_back(std::move(frame));
          }
          out["samples"] = std::move(arr);
        }
      } else {
        out["samples"] = nullptr;
        out["samplesOmitted"] = true;
      }
    } catch (...) {
      out["samples"] = nullptr;
    }
  } else {
    out["value"] = nullptr;
  }
  return out;
}

Json event_revision_json(const edgesense::replay::EventRevision &rev) {
  const auto &ev = rev.event;
  return {
      {"id", ev.id},
      {"sensorId", ev.sensor_id},
      {"dataType", ev.data_type},
      {"startUs", ev.start},
      {"endUs", ev.end},
      {"assessment", assessment_name(ev.assessment)},
      {"severity", severity_name(ev.severity)},
      {"eventType", ev.event_type},
      {"description", ev.description},
      {"source", ev.source},
      {"modelVersion", ev.model_version},
      {"confidence", ev.confidence ? Json(*ev.confidence) : Json(nullptr)},
      {"revision", ev.revision},
      {"previousRevision", rev.previous_revision},
      {"action", event_action_name(rev.action)},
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

bool parse_event_payload(const Json &doc, const Collector &collector,
                         const std::string &id, edgesense::replay::Event &ev,
                         edgesense::replay::EventOperation &op, httplib::Response &response) {
  for (const char *f : {"sensorId", "assessment", "severity", "eventType", "source", "requestId", "actor", "reason"}) {
    if (!doc.contains(f) || !doc.at(f).is_string() || doc.at(f).get<std::string>().empty()) {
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
  const auto &sensors = collector.config().sensors;
  const bool known_sensor = std::any_of(sensors.begin(), sensors.end(),
                                        [&](const SensorConfig &s) { return s.id == sensor_id; });
  if (!known_sensor) {
    error_response(response, 404, "sensor_not_found", "传感器不存在");
    return false;
  }

  const auto assessment = parse_assessment_name(doc.at("assessment").get<std::string>());
  const auto severity = parse_severity_name(doc.at("severity").get<std::string>());
  if (!assessment || !severity) {
    error_response(response, 400, "invalid_request", "无效的 assessment 或 severity 枚举值");
    return false;
  }

  std::string data_type, description, model_version;
  std::optional<double> confidence;
  if (!optional_string_field(doc, "dataType", data_type) ||
      !optional_string_field(doc, "description", description) ||
      !optional_string_field(doc, "modelVersion", model_version) ||
      !optional_confidence_field(doc, confidence)) {
    error_response(response, 400, "invalid_request", "可选字段类型无效");
    return false;
  }

  ev.id = id;
  ev.sensor_id = sensor_id;
  ev.data_type = std::move(data_type);
  ev.start = doc.at("startUs").get<std::int64_t>();
  ev.end = doc.at("endUs").get<std::int64_t>();
  ev.assessment = *assessment;
  ev.severity = *severity;
  ev.event_type = doc.at("eventType").get<std::string>();
  ev.description = std::move(description);
  ev.source = doc.at("source").get<std::string>();
  ev.model_version = std::move(model_version);
  ev.confidence = confidence;

  op.request_id = doc.at("requestId").get<std::string>();
  op.timestamp = utc_now_us();
  op.actor = doc.at("actor").get<std::string>();
  op.reason = doc.at("reason").get<std::string>();
  return true;
}

bool require_storage(StorageService *storage, httplib::Response &response) {
  if (storage) return true;
  error_response(response, 501, "history_storage_disabled", "服务未启用 Replay 历史存储");
  return false;
}

} // namespace

bool is_history_post_path(const std::string &path) {
  static const std::regex pattern(
      R"(/api/v1/history/(?:events(?:/[A-Za-z0-9_.:-]+/(?:revise|revoke|confirm|note))?|maintain|slices|backups))");
  return std::regex_match(path, pattern);
}

void register_history_routes(httplib::Server &server, Collector &collector, StorageService *storage,
                             const HistoryActor &actor, bool verify_actor) {
  server.Get("/api/v1/history/status", [storage](const httplib::Request &, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto st = storage->status();
    if (!st) { error_response(response, status_for_storage_error(*st.error), st.error->code, st.error->message); return; }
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
    std::size_t limit = 200;
    if (req.has_param("limit")) {
      const auto parsed = query_int(req, "limit");
      if (!parsed || *parsed < 1 || *parsed > 1000) {
        error_response(response, 400, "invalid_request", "limit 须在 1 至 1000 之间");
        return;
      }
      limit = static_cast<std::size_t>(*parsed);
    }
    std::optional<edgesense::replay::SeriesCursor> cursor;
    if (req.has_param("cursor")) {
      cursor = decode_series_cursor(req.get_param_value("cursor"));
      if (!cursor) {
        error_response(response, 400, "invalid_request", "无效的系列分页游标 cursor");
        return;
      }
    }
    const auto page = storage->list_series_summaries(limit, std::move(cursor));
    if (!page) { error_response(response, status_for_storage_error(*page.error), page.error->code, page.error->message); return; }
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
        {"nextCursor", page.data->next ? Json(encode_series_cursor(*page.data->next)) : Json(nullptr)},
        {"items", std::move(items)},
    });
  });

  server.Get("/api/v1/history/records", [storage](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto start_us = query_int(req, "startUs");
    const auto end_us = query_int(req, "endUs");
    if (!start_us || !end_us || *start_us < 0 || *end_us <= *start_us) {
      error_response(response, 400, "invalid_request", "需要合法的半开区间参数 startUs < endUs");
      return;
    }
    edgesense::replay::Query q{*start_us, *end_us};
    if (req.has_param("sensorId")) q.sensors.push_back(req.get_param_value("sensorId"));
    if (req.has_param("dataType")) q.types.push_back(req.get_param_value("dataType"));
    if (req.has_param("unit")) q.units.push_back(req.get_param_value("unit"));
    if (req.has_param("batchId")) q.batch_ids.push_back(req.get_param_value("batchId"));
    if (req.has_param("order")) {
      const auto ord = req.get_param_value("order");
      if (ord == "desc") q.order = edgesense::replay::QueryOrder::descending;
      else if (ord != "asc") {
        error_response(response, 400, "invalid_request", "order 仅支持 asc 或 desc");
        return;
      }
    }
    const bool include_payload = !req.has_param("includePayload") || req.get_param_value("includePayload") != "false";
    q.include_payload_bytes = include_payload;

    std::size_t limit = 200;
    if (req.has_param("limit")) {
      const auto parsed = query_int(req, "limit");
      if (!parsed || *parsed < 1 || *parsed > 5000) {
        error_response(response, 400, "invalid_request", "limit 须在 1 至 5000 之间");
        return;
      }
      limit = static_cast<std::size_t>(*parsed);
    }

    std::optional<edgesense::replay::Cursor> cursor;
    if (req.has_param("cursor")) {
      cursor = decode_record_cursor(req.get_param_value("cursor"));
      if (!cursor) {
        error_response(response, 400, "invalid_request", "无效的记录分页游标 cursor");
        return;
      }
    }

    const auto page = storage->query_assessed(q, limit, std::move(cursor));
    if (!page) { error_response(response, status_for_storage_error(*page.error), page.error->code, page.error->message); return; }
    std::size_t sample_budget = max_page_expanded_samples;
    Json items = Json::array();
    for (const auto &item : page.data->items)
      items.push_back(record_json(item, include_payload, sample_budget));
    json_response(response, {
        {"snapshot", snapshot_token_json(page.data->snapshot)},
        {"hasMore", page.data->next.has_value()},
        {"nextCursor", page.data->next ? Json(encode_record_cursor(*page.data->next)) : Json(nullptr)},
        {"items", std::move(items)},
    });
  });

  server.Get("/api/v1/history/plot", [storage](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto start_us = query_int(req, "startUs");
    const auto end_us = query_int(req, "endUs");
    if (!start_us || !end_us || *start_us < 0 || *end_us <= *start_us ||
        !req.has_param("sensorId") || !req.has_param("dataType") || !req.has_param("unit")) {
      error_response(response, 400, "invalid_request", "需要 sensorId、dataType、unit 以及合法的 startUs < endUs");
      return;
    }
    const auto sensor_id = req.get_param_value("sensorId");
    const auto data_type = req.get_param_value("dataType");
    const auto unit = req.get_param_value("unit");

    std::size_t buckets = 400;
    if (req.has_param("buckets")) {
      const auto parsed = query_int(req, "buckets");
      if (!parsed || *parsed < 1 || *parsed > 4096) {
        error_response(response, 400, "invalid_request", "buckets 须在 1 至 4096 之间");
        return;
      }
      buckets = static_cast<std::size_t>(*parsed);
    }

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

    edgesense::replay::MultiPlotOptions opts;
    opts.apply_calibration = !req.has_param("calibrated") || req.get_param_value("calibrated") != "false";
    if (const auto exp_us = query_int(req, "expectedIntervalUs"); exp_us && *exp_us > 0)
      opts.expected_interval_us = *exp_us;

    edgesense::replay::SeriesQuery sq{
        {*start_us, *end_us},
        {sensor_id, data_type, unit, opts.expected_interval_us},
        true};
    const auto plot = storage->plot_series(sq, channels, buckets, opts);
    if (!plot) { error_response(response, status_for_storage_error(*plot.error), plot.error->code, plot.error->message); return; }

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
    const auto start_us = query_int(req, "startUs");
    const auto end_us = query_int(req, "endUs");
    if (!start_us || !end_us || *start_us < 0 || *end_us <= *start_us) {
      error_response(response, 400, "invalid_request", "需要合法的 startUs < endUs");
      return;
    }
    edgesense::replay::StatsRequest stats;
    stats.range = {*start_us, *end_us};
    if (const auto bucket_us = query_int(req, "bucketUs"); bucket_us && *bucket_us > 0)
      stats.bucket_us = *bucket_us;
    else
      stats.bucket_us = std::max<edgesense::replay::Timestamp>(1, (*end_us - *start_us) / 60);

    std::optional<edgesense::replay::Snapshot> pinned_snapshot;
    const std::int64_t expected_us = query_int(req, "expectedIntervalUs").value_or(0);
    if (req.has_param("sensorId") && req.has_param("dataType") && req.has_param("unit")) {
      stats.series.push_back({req.get_param_value("sensorId"), req.get_param_value("dataType"),
                              req.get_param_value("unit"), std::max<std::int64_t>(0, expected_us)});
    } else {
      const auto catalog = storage->list_series_summaries(500);
      if (!catalog) {
        error_response(response, status_for_storage_error(*catalog.error), catalog.error->code, catalog.error->message);
        return;
      }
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
          {"startUs", *start_us}, {"endUs", *end_us}, {"coverage", nullptr},
          {"anomalyCount", 0}, {"anomalyDurationUs", 0}, {"series", Json::array()}});
      return;
    }

    const auto global = storage->global_overview(stats, std::move(pinned_snapshot));
    if (!global) { error_response(response, status_for_storage_error(*global.error), global.error->code, global.error->message); return; }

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
    const auto start_us = query_int(req, "startUs");
    const auto end_us = query_int(req, "endUs");
    if (!start_us || !end_us || *start_us < 0 || *end_us <= *start_us) {
      error_response(response, 400, "invalid_request", "需要合法的 startUs < endUs");
      return;
    }
    edgesense::replay::EventSearchQuery eq;
    eq.range = {*start_us, *end_us};
    if (req.has_param("sensorId")) eq.sensors = std::vector<std::string>{req.get_param_value("sensorId")};
    if (req.has_param("dataType")) eq.types = std::vector<std::string>{req.get_param_value("dataType")};
    if (req.has_param("lifecycle")) {
      const auto lc = req.get_param_value("lifecycle");
      if (lc == "revoked") eq.lifecycle = edgesense::replay::EventLifecycleFilter::revoked;
      else if (lc == "all") eq.lifecycle = edgesense::replay::EventLifecycleFilter::all;
      else if (lc != "active") {
        error_response(response, 400, "invalid_request", "lifecycle 仅支持 active、revoked 或 all");
        return;
      }
    }
    if (req.has_param("order")) {
      const auto ord = req.get_param_value("order");
      if (ord == "desc") eq.order = edgesense::replay::EventSearchOrder::descending;
      else if (ord != "asc") {
        error_response(response, 400, "invalid_request", "order 仅支持 asc 或 desc");
        return;
      }
    }

    std::size_t limit = 200;
    if (req.has_param("limit")) {
      const auto parsed = query_int(req, "limit");
      if (!parsed || *parsed < 1 || *parsed > 1000) {
        error_response(response, 400, "invalid_request", "limit 须在 1 至 1000 之间");
        return;
      }
      limit = static_cast<std::size_t>(*parsed);
    }

    std::optional<std::string> cursor;
    if (req.has_param("cursor")) cursor = req.get_param_value("cursor");

    const auto page = storage->search_events(eq, limit, cursor);
    if (!page) { error_response(response, status_for_storage_error(*page.error), page.error->code, page.error->message); return; }
    const auto summary = storage->summarize_events(eq, page.data->snapshot);
    if (!summary) { error_response(response, status_for_storage_error(*summary.error), summary.error->code, summary.error->message); return; }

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

  server.Post("/api/v1/history/events", [&collector, storage, actor, verify_actor](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto doc = Json::parse(req.body, nullptr, false);
    if (!doc.is_object() || !doc.contains("id") || !doc.at("id").is_string() ||
        doc.at("id").get<std::string>().empty()) {
      error_response(response, 400, "invalid_request", "请求体须为包含非空 id 字符串的 JSON 对象");
      return;
    }
    edgesense::replay::Event ev;
    edgesense::replay::EventOperation op;
    if (!parse_event_payload(doc, collector, doc.at("id").get<std::string>(), ev, op, response))
      return;
    if (verify_actor) op.actor = actor(req);

    const auto res = storage->create_event(ev, op);
    if (!res) { error_response(response, status_for_storage_error(*res.error), res.error->code, res.error->message); return; }
    json_response(response, {
        {"duplicate", res.data->duplicate},
        {"event", event_revision_json(res.data->revision)},
    }, res.data->duplicate ? 200 : 201);
  });

  server.Post(R"(/api/v1/history/events/([A-Za-z0-9_.:-]+)/revise)",
      [&collector, storage, actor, verify_actor](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto id = req.matches[1].str();
    const auto doc = Json::parse(req.body, nullptr, false);
    if (!doc.is_object() || !doc.contains("expectedRevision") || !doc.at("expectedRevision").is_number_integer()) {
      error_response(response, 400, "invalid_request", "需要整数 expectedRevision");
      return;
    }
    edgesense::replay::Event ev;
    edgesense::replay::EventOperation op;
    if (!parse_event_payload(doc, collector, id, ev, op, response)) return;
    if (verify_actor) op.actor = actor(req);
    const auto expected_rev = doc.at("expectedRevision").get<std::int64_t>();
    const auto res = storage->revise_event(ev, expected_rev, op);
    if (!res) { error_response(response, status_for_storage_error(*res.error), res.error->code, res.error->message); return; }
    json_response(response, {
        {"duplicate", res.data->duplicate},
        {"event", event_revision_json(res.data->revision)},
    });
  });

  server.Post(R"(/api/v1/history/events/([A-Za-z0-9_.:-]+)/(confirm|revoke|note))",
      [storage, actor, verify_actor](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto id = req.matches[1].str();
    const auto action = req.matches[2].str();
    const auto doc = Json::parse(req.body, nullptr, false);
    if (!doc.is_object() || !doc.contains("expectedRevision") || !doc.at("expectedRevision").is_number_integer() ||
        !doc.contains("requestId") || !doc.at("requestId").is_string() || doc.at("requestId").get<std::string>().empty() ||
        !doc.contains("actor") || !doc.at("actor").is_string() || doc.at("actor").get<std::string>().empty() ||
        !doc.contains("reason") || !doc.at("reason").is_string() || doc.at("reason").get<std::string>().empty()) {
      error_response(response, 400, "invalid_request", "需要非空的 expectedRevision、requestId、actor 和 reason");
      return;
    }
    const auto expected_rev = doc.at("expectedRevision").get<std::int64_t>();
    edgesense::replay::EventOperation op{
        doc.at("requestId").get<std::string>(), utc_now_us(),
        doc.at("actor").get<std::string>(), doc.at("reason").get<std::string>()};
    if (verify_actor) op.actor = actor(req);

    Result<edgesense::replay::EventMutationResult> res;
    if (action == "confirm") {
      bool confirmed = true;
      std::string note;
      if (!optional_bool_field(doc, "confirmed", true, confirmed) ||
          !optional_string_field(doc, "note", note)) {
        error_response(response, 400, "invalid_request", "confirmed 须为布尔值，note 须为字符串");
        return;
      }
      res = storage->set_event_confirmation(id, expected_rev, confirmed, note, op);
    } else if (action == "revoke") {
      res = storage->revoke_event(id, expected_rev, op);
    } else {
      if (!doc.contains("note") || !doc.at("note").is_string() || doc.at("note").get<std::string>().empty()) {
        error_response(response, 400, "invalid_request", "备注操作需要非空 note 字符串");
        return;
      }
      res = storage->note_event(id, expected_rev, doc.at("note").get<std::string>(), op);
    }
    if (!res) { error_response(response, status_for_storage_error(*res.error), res.error->code, res.error->message); return; }
    json_response(response, {
        {"duplicate", res.data->duplicate},
        {"event", event_revision_json(res.data->revision)},
    });
  });

  server.Get(R"(/api/v1/history/events/([A-Za-z0-9_.:-]+)/evidence)",
      [storage](const httplib::Request &req, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto id = req.matches[1].str();
    std::size_t limit = 200;
    if (req.has_param("limit")) {
      const auto parsed = query_int(req, "limit");
      if (!parsed || *parsed < 1 || *parsed > 2000) {
        error_response(response, 400, "invalid_request", "limit 须在 1 至 2000 之间");
        return;
      }
      limit = static_cast<std::size_t>(*parsed);
    }
    std::optional<edgesense::replay::Cursor> cursor;
    if (req.has_param("cursor")) {
      cursor = decode_record_cursor(req.get_param_value("cursor"));
      if (!cursor) {
        error_response(response, 400, "invalid_request", "无效的证据分页游标 cursor");
        return;
      }
    }
    const auto page = storage->event_data_assessed(id, limit, std::move(cursor));
    if (!page) { error_response(response, status_for_storage_error(*page.error), page.error->code, page.error->message); return; }
    std::size_t sample_budget = 0;
    Json items = Json::array();
    for (const auto &item : page.data->items) items.push_back(record_json(item, false, sample_budget));
    json_response(response, {
        {"snapshot", snapshot_token_json(page.data->snapshot)},
        {"hasMore", page.data->next.has_value()},
        {"nextCursor", page.data->next ? Json(encode_record_cursor(*page.data->next)) : Json(nullptr)},
        {"items", std::move(items)},
    });
  });

  server.Post("/api/v1/history/maintain", [storage](const httplib::Request &, httplib::Response &response) {
    if (!require_storage(storage, response)) return;
    const auto res = storage->maintain_now();
    if (!res) { error_response(response, status_for_storage_error(*res.error), res.error->code, res.error->message); return; }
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
    edgesense::replay::SliceRequest slice_req;
    slice_req.query = {doc.at("startUs").get<std::int64_t>(), doc.at("endUs").get<std::int64_t>()};
    if (!sensor_filter.empty()) slice_req.query.sensors.push_back(std::move(sensor_filter));
    slice_req.output_file = export_root / file_name;
    slice_req.include_events = include_events;
    slice_req.build_aggregates = build_aggregates;

    const auto res = storage->export_slice(slice_req);
    if (!res) { error_response(response, status_for_storage_error(*res.error), res.error->code, res.error->message); return; }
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
    if (!res) { error_response(response, status_for_storage_error(*res.error), res.error->code, res.error->message); return; }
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
