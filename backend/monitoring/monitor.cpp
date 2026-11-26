#include "monitoring/monitor.hpp"
#include "collector/collector.hpp"
#include "storage/storage.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <stdexcept>
#include <sys/file.h>
#include <unistd.h>

namespace edgesense {
using Json = nlohmann::json;
namespace {
using Clock = std::chrono::steady_clock;
namespace replay = edgesense::replay;

std::string field(const Json &value, const char *key, std::size_t maximum = 256, bool required = true) {
  if (!value.contains(key) && !required) return {};
  if (!value.contains(key) || !value.at(key).is_string()) throw std::invalid_argument(std::string("无效字段 ") + key);
  auto result = value.at(key).get<std::string>();
  if ((required && result.find_first_not_of(" \t") == std::string::npos) || result.size() > maximum ||
      std::any_of(result.begin(), result.end(), [](unsigned char ch) { return ch < 32 || ch == 127; }))
    throw std::invalid_argument(std::string("无效字段 ") + key);
  return result;
}

double number(const Json &value, const char *key, double lo, double hi) {
  if (!value.contains(key) || !value.at(key).is_number()) throw std::invalid_argument(std::string("缺少数值 ") + key);
  const auto n = value.at(key).get<double>();
  if (!std::isfinite(n) || n < lo || n > hi) throw std::invalid_argument(std::string("超出范围 ") + key);
  return n;
}

bool identifier(const std::string &id) {
  return !id.empty() && id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == std::string::npos;
}

bool known_sensor(const CollectionConfig &config, const std::string &id) {
  return std::any_of(config.sensors.begin(), config.sensors.end(), [&](const auto &s) { return s.id == id; });
}

void trim(Json &values, std::size_t limit) {
  if (values.size() > limit) values.erase(values.begin(), values.begin() + (values.size() - limit));
}

Json list(const Json &items) {
  auto array = Json::array();
  for (const auto &item : items) array.push_back(item);
  return array;
}

void write_state(const std::filesystem::path &path, const Json &state) {
  const auto contents = state.dump();
  const auto pattern = path.string() + ".tmp.XXXXXX";
  std::vector<char> temp(pattern.begin(), pattern.end());
  temp.push_back('\0');
  const int fd = mkstemp(temp.data());
  if (fd < 0) throw std::runtime_error("无法创建监测状态临时文件");
  std::size_t offset = 0;
  while (offset < contents.size()) {
    const auto count = ::write(fd, contents.data() + offset, contents.size() - offset);
    if (count < 0 && errno == EINTR) continue;
    if (count <= 0) break;
    offset += static_cast<std::size_t>(count);
  }
  const bool synced = offset == contents.size() && fsync(fd) == 0;
  const int close_result = close(fd);
  if (!synced || close_result != 0 || ::rename(temp.data(), path.c_str()) != 0) {
    ::unlink(temp.data());
    throw std::runtime_error("监测状态保存失败");
  }
  const int parent = open(path.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (parent < 0 || fsync(parent) != 0) log_warn("monitor", "监测状态目录同步未确认");
  if (parent >= 0) close(parent);
}

std::optional<double> reading(const DeviceObservation &observation, const std::string &channel, Unit unit, int stale_ms) {
  if (!observation.online || !observation.has_fresh_features(stale_ms)) return {};
  const auto it = observation.feature.measurements.find(channel);
  if (it == observation.feature.measurements.end() || !it->second.quantity || it->second.error ||
      it->second.quantity->output_unit != unit) return {};
  return it->second.quantity->output_value;
}

} // namespace

class Monitor::StateLock {
public:
  explicit StateLock(const std::filesystem::path &path) {
    const auto name = path.string() + ".lock";
    fd_ = open(name.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd_ < 0) throw std::runtime_error("无法打开监测状态锁文件");
    if (flock(fd_, LOCK_EX | LOCK_NB) != 0) {
      close(fd_);
      throw std::runtime_error("监测状态文件已被其他服务占用");
    }
  }
  ~StateLock() { close(fd_); }
private:
  int fd_;
};

MonitoringConfig load_monitoring_config(const Json &value, const CollectionConfig &collection) {
  if (!value.is_object()) throw std::invalid_argument("monitoring 必须为对象");
  MonitoringConfig config;
  config.state_file = field(value, "stateFile", 1024);
  if (!config.state_file.is_absolute()) throw std::invalid_argument("monitoring.stateFile 必须为绝对路径");
  if (value.contains("holdSeconds")) config.hold_seconds = static_cast<int>(number(value, "holdSeconds", 1, 3600));
  if (value.contains("workValidSeconds")) config.work_valid_seconds = static_cast<int>(number(value, "workValidSeconds", 60, 86400));
  const auto operators = value.value("operators", Json::object());
  if (!operators.is_object() || operators.empty() || operators.size() > 16)
    throw std::invalid_argument("monitoring.operators 需要一至十六位具名操作员");
  for (const auto &[actor, entry] : operators.items()) {
    if (!identifier(actor) || actor.size() > 48 || !entry.is_string()) throw std::invalid_argument("操作员或令牌环境变量名无效");
    const auto env = entry.get<std::string>();
    if (!identifier(env)) throw std::invalid_argument("令牌环境变量名无效");
    const char *token = std::getenv(env.c_str());
    if (!token || std::string_view(token).size() < 32 || std::string_view(token).size() > 256 ||
        std::string_view(token).find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.~+/=") != std::string_view::npos)
      throw std::invalid_argument("操作员令牌须在环境变量中提供 32～256 个有效字符");
    if (std::any_of(config.operators.begin(), config.operators.end(), [&](const auto &item) { return item.second == token; }))
      throw std::invalid_argument("操作员令牌不能重复");
    config.operators.emplace(actor, token);
  }
  const auto rules = value.value("sensors", Json::object());
  if (!rules.is_object()) throw std::invalid_argument("monitoring.sensors 必须为对象");
  for (const auto &[id, entry] : rules.items()) {
    if (!known_sensor(collection, id) || !entry.is_object()) throw std::invalid_argument("未知监测传感器 " + id);
    auto &rule = config.sensors[id];
    if (entry.contains("temperatureC")) rule.temperature_c = number(entry, "temperatureC", -100, 250);
    const auto profiles = entry.value("vibrationProfiles", Json::array());
    if (!profiles.is_array() || profiles.size() > 8) throw std::invalid_argument("振动配置最多八项");
    for (const auto &p : profiles) {
      VibrationProfile profile;
      profile.standard = field(p, "standard");
      profile.basis = field(p, "basis");
      profile.group = field(p, "group");
      profile.support = field(p, "support");
      profile.channel = field(p, "channel");
      profile.low_hz = number(p, "lowHz", 0.01, 10000);
      profile.high_hz = number(p, "highHz", 0.01, 100000);
      profile.min_rpm = number(p, "minRpm", 1, 100000);
      profile.max_rpm = number(p, "maxRpm", 1, 100000);
      if (!p.contains("boundariesMmS") || !p.at("boundariesMmS").is_array() || p.at("boundariesMmS").size() != 3)
        throw std::invalid_argument("boundariesMmS 需要依次给出 A/B、B/C、C/D");
      profile.boundaries_mm_s = p.at("boundariesMmS").get<std::array<double, 3>>();
      if (!valid_vibration_profile(profile)) throw std::invalid_argument("振动标准、分区或测量条件无效");
      if (std::any_of(rule.vibration.begin(), rule.vibration.end(), [&](const auto &previous) {
        return previous.standard == profile.standard && previous.channel == profile.channel;
      })) throw std::invalid_argument("相同标准与通道配置重复");
      rule.vibration.push_back(std::move(profile));
    }
  }
  return config;
}

Monitor::Monitor(const MonitoringConfig &config, Collector &collector, StorageService &storage)
    : config_(config), state_lock_(std::make_unique<StateLock>(config.state_file)),
      collector_(collector), storage_(storage), state_({{"version", 1},
        {"machines", Json::object()}, {"bindings", Json::object()}, {"work", Json::array()},
        {"conditions", Json::object()}, {"alarms", Json::array()}, {"operations", Json::array()}}) {
  if (std::filesystem::exists(config_.state_file)) {
    std::ifstream input(config_.state_file);
    Json previous = Json::parse(input);
    if (!previous.is_object() || previous.value("version", 0) != 1) throw std::runtime_error("未知监测状态文件版本");
    for (const auto &[key, item] : state_.items()) {
      if (key == "version") continue;
      if (!previous.contains(key) || previous.at(key).type() != item.type()) throw std::runtime_error("监测状态文件格式无效");
    }
    state_ = std::move(previous);
  } else {
    write_state(config_.state_file, state_);
  }
}

Monitor::~Monitor() = default;

void Monitor::commit(Json next) {
  write_state(config_.state_file, next);
  state_ = std::move(next);
}

Json Monitor::state() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return {{"machines", list(state_.at("machines"))}, {"bindings", state_.at("bindings")}, {"work", state_.at("work")},
      {"evaluations", evaluations_}, {"writeProtected", !config_.operators.empty()}};
}

void Monitor::decorate_snapshot(Json &snapshot) const {
  const std::lock_guard<std::mutex> lock(mutex_);
  snapshot["machines"] = list(state_.at("machines"));
  snapshot["operations"] = list(state_.at("operations"));
  std::reverse(snapshot["operations"].begin(), snapshot["operations"].end());
  auto &alarms = snapshot["alarms"] = list(state_.at("alarms"));
  std::reverse(alarms.begin(), alarms.end());
  for (auto &alarm : alarms) {
    alarm.erase("archivePending");
    const auto rule = rule_states_.find(alarm.at("ruleKey").get<std::string>());
    if (alarm.at("condition") == "active" && (rule == rule_states_.end() || !rule->second.candidate)) alarm["condition"] = "unknown";
  }
  snapshot["serviceCapabilities"]["assetManagement"] = true;
  snapshot["serviceCapabilities"]["alarmAcknowledgement"] = true;
  for (auto &sensor : snapshot["sensors"]) {
    const auto id = sensor.at("id").get<std::string>();
    sensor["vibrationEvaluations"] = evaluations_.value(id, Json::array());
    if (!state_.at("bindings").contains(id)) continue;
    const auto &binding = state_.at("bindings").at(id);
    sensor["machineId"] = binding.at("machineId");
    sensor["point"] = binding.at("point");
  }
}

void Monitor::add_audit(Json &state, const std::string &actor, const std::string &message) {
  auto &operations = state["operations"];
  operations.push_back({{"id", "audit-" + std::to_string(utc_now_us())}, {"at", utc_now()},
      {"message", actor + " · " + message}, {"actor", actor}});
  trim(operations, 500);
}

void Monitor::save_machine(const Json &value, const std::string &actor) {
  auto id = field(value, "id", 64, false);
  if (id.empty()) id = "machine-" + std::to_string(utc_now_us());
  if (!identifier(id)) throw std::invalid_argument("无效机器 ID");
  Json machine{{"id", id}, {"name", field(value, "name", 128)}, {"kind", field(value, "kind", 64)},
      {"location", field(value, "location", 128, false)}};
  const std::lock_guard<std::mutex> lock(mutex_);
  auto next = state_;
  auto &machines = next["machines"];
  if (!machines.contains(id) && machines.size() >= 100) throw std::invalid_argument("机器数量已达上限");
  const auto previous = machines.value(id, Json::object());
  machine["ratedPowerKw"] = value.contains("ratedPowerKw") ? number(value, "ratedPowerKw", 0, 10000000) : previous.value("ratedPowerKw", 0.0);
  machine["ratedRpm"] = value.contains("ratedRpm") ? number(value, "ratedRpm", 0, 100000) : previous.value("ratedRpm", 0.0);
  machines[id] = machine;
  add_audit(next, actor, "保存机器 " + machine.at("name").get<std::string>());
  commit(std::move(next));
}

void Monitor::save_binding(const Json &value, const std::string &actor) {
  const auto sensor = field(value, "sensorId", 64);
  const auto machine = field(value, "machineId", 64, false);
  if (!known_sensor(collector_.config(), sensor)) throw std::invalid_argument("未知传感器");
  const auto verification = field(value, "verification", 256, false);
  const std::lock_guard<std::mutex> lock(mutex_);
  auto next = state_;
  if (machine.empty()) {
    next["bindings"].erase(sensor);
  } else {
    if (!next["machines"].contains(machine)) throw std::invalid_argument("未知机器");
    next["bindings"][sensor] = {{"sensorId", sensor}, {"machineId", machine}, {"point", field(value, "point", 128)},
        {"nonRotating", value.value("nonRotating", false)}, {"verification", verification}, {"atUs", utc_now_us()}};
  }
  add_audit(next, actor, "更新测点绑定 " + sensor);
  commit(std::move(next));
}

void Monitor::record_work(const Json &value, const std::string &actor) {
  const auto machine = field(value, "machineId", 64);
  const auto kind = field(value, "kind", 32);
  if (kind != "steady" && kind != "start" && kind != "stop" && kind != "maintenance" && kind != "replacement" && kind != "load")
    throw std::invalid_argument("未知工况类型");
  const auto rpm = kind == "steady" ? number(value, "rpm", 1, 100000) : 0;
  const auto now = utc_now_us();
  Json entry{{"id", "work-" + std::to_string(now)}, {"machineId", machine}, {"kind", kind}, {"rpm", rpm},
      {"note", field(value, "note", 512, false)}, {"actor", actor}, {"at", utc_now()}, {"atUs", now}};
  if (value.contains("loadPercent")) entry["loadPercent"] = number(value, "loadPercent", 0, 200);
  const std::lock_guard<std::mutex> lock(mutex_);
  auto next = state_;
  if (!next["machines"].contains(machine)) throw std::invalid_argument("未知机器");
  next["conditions"][machine] = entry;
  next["work"].push_back(entry);
  trim(next["work"], 500);
  if (kind == "replacement") {
    for (auto &binding : next["bindings"]) {
      if (binding.at("machineId") == machine) binding["verification"] = "";
    }
  }
  add_audit(next, actor, "登记工况 " + machine + " " + kind);
  commit(std::move(next));
}

bool Monitor::acknowledge(const std::string &id, const std::string &actor, const std::string &note) {
  const std::lock_guard<std::mutex> lock(mutex_);
  auto next = state_;
  for (auto &alarm : next["alarms"]) {
    if (alarm.at("id") != id) continue;
    if (alarm.at("acknowledged") == true && alarm.value("note", "") == note) return true;
    alarm["acknowledged"] = true;
    alarm["confirmedBy"] = actor;
    alarm["confirmedAtUs"] = utc_now_us();
    alarm["note"] = note;
    alarm["archivePending"] = true;
    add_audit(next, actor, "确认告警 " + id);
    commit(std::move(next));
    return true;
  }
  return false;
}

void Monitor::audit_device(const DeviceOperation &operation, const std::string &actor) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (std::any_of(state_.at("operations").begin(), state_.at("operations").end(),
      [&](const auto &row) { return row.value("operationId", "") == operation.id; })) return;
  auto next = state_;
  add_audit(next, actor, "提交设备任务 " + operation.sensor_id + " " + operation.request.attribute_key);
  auto &entry = next["operations"].back();
  entry["operationId"] = operation.id;
  entry["sensorId"] = operation.sensor_id;
  entry["state"] = "pending";
  commit(std::move(next));
}

void Monitor::apply_rule(Json &next, const std::string &sensor, const std::string &rule,
                         const std::string &data_type, const std::string &title, const std::string &detail,
                         std::optional<bool> abnormal, std::optional<std::int64_t> sample,
                         bool sample_based, bool critical, const std::string &basis) {
  const auto key = sensor + ":" + rule;
  auto &state = rule_states_[key];
  if (!abnormal || (sample_based && !sample)) { state = {}; return; }
  const auto now = Clock::now();
  if (state.candidate != abnormal) state = {abnormal, now, sample, false};
  if (sample && state.sample && *sample > *state.sample + 100000) state.multiple_samples = true;

  auto &alarms = next["alarms"];
  auto it = std::find_if(alarms.begin(), alarms.end(), [&](const auto &row) {
    return row.at("ruleKey") == key && row.at("condition") == "active";
  });
  if (now - state.since < std::chrono::seconds(config_.hold_seconds) || (sample_based && !state.multiple_samples)) return;
  const auto utc = utc_now_us();
  if (*abnormal && it == alarms.end()) {
    const auto start = std::max<std::int64_t>(0, utc - config_.hold_seconds * 1000000LL);
    alarms.push_back({{"id", "monitor-" + key + "-" + std::to_string(utc)}, {"ruleKey", key}, {"eventType", rule},
      {"sensorId", sensor}, {"dataType", data_type}, {"title", title}, {"source", "监测规则"}, {"detail", detail},
      {"basis", basis}, {"at", utc_now()}, {"startUs", start}, {"endUs", utc + 1}, {"condition", "active"},
      {"acknowledged", false}, {"severity", critical ? "critical" : "warning"}, {"archivePending", true}});
    if (alarms.size() > 500) {
      const auto old = std::find_if(alarms.begin(), alarms.end(), [](const auto &row) {
        return row.at("condition") == "recovered" && row.at("archivePending") == false;
      });
      if (old != alarms.end()) alarms.erase(old);
    }
  } else if (*abnormal && it != alarms.end() && critical && it->at("severity") != "critical") {
    (*it)["severity"] = "critical";
    (*it)["detail"] = detail;
    (*it)["archivePending"] = true;
  } else if (!*abnormal && it != alarms.end()) {
    (*it)["condition"] = "recovered";
    (*it)["recoveredAt"] = utc_now();
    (*it)["endUs"] = std::max(utc + 1, it->at("endUs").get<std::int64_t>());
    (*it)["archivePending"] = true;
  }
}

void Monitor::sync_event(const Json &alarm) {
  const auto text = [&](const char *key) { return alarm.at(key).get<std::string>(); };
  replay::Event event;
  event.id = text("id");
  event.sensor_id = text("sensorId");
  event.data_type = text("dataType");
  event.start = alarm.at("startUs");
  event.end = alarm.at("endUs");
  const bool critical = alarm.at("severity") == "critical";
  event.assessment = critical ? replay::Assessment::abnormal : replay::Assessment::warning;
  event.severity = critical ? replay::Severity::critical : replay::Severity::warning;
  event.event_type = "monitor." + text("eventType");
  event.description = text("detail");
  event.source = "edgesense.monitor";
  event.model_version = text("basis");
  auto current = storage_.get_event(event.id);
  if (!current) {
    if (current.error->code != "not_found") throw std::runtime_error(current.error->message);
    const auto result = storage_.create_event(event, {event.id + ":create", event.end, "monitor", "规则触发"});
    if (!result) throw std::runtime_error(result.error->message);
    current.data = result.data->revision;
  } else if (!current.data->revoked && (current.data->event.end != event.end || current.data->event.severity != event.severity)) {
    const auto result = storage_.revise_event(event, current.data->event.revision,
        {event.id + ":rev-" + std::to_string(current.data->event.revision), event.end, "monitor", "更新严重度或恢复区间"});
    if (!result) throw std::runtime_error(result.error->message);
    current.data = result.data->revision;
  }
  if (!current.data->revoked && alarm.at("acknowledged") == true &&
      (!current.data->confirmed || current.data->note != alarm.value("note", ""))) {
    const auto result = storage_.set_event_confirmation(event.id, current.data->event.revision, true, alarm.value("note", ""),
        {event.id + ":ack-" + std::to_string(current.data->event.revision), alarm.at("confirmedAtUs"), text("confirmedBy"), "确认告警"});
    if (!result) throw std::runtime_error(result.error->message);
  }
}

void Monitor::tick() {
  const auto observations = collector_.observations();
  const auto storage = storage_.status();
  const auto &collection = collector_.config();
  const std::lock_guard<std::mutex> lock(mutex_);
  auto next = state_;
  auto evaluations = Json::object();
  const auto now = utc_now_us();
  for (std::size_t i = 0; i < observations.size(); ++i) {
    const auto &id = collection.sensors.at(i).id;
    const auto &obs = observations[i];
    const auto sample = obs.feature.estimated_sample_utc_us;
    const auto binding = next["bindings"].value(id, Json::object());
    const auto machine_id = binding.value("machineId", "");
    const auto machine = next["machines"].value(machine_id, Json::object());
    const auto work = next["conditions"].value(machine_id, Json::object());
    const auto work_at = work.value("atUs", std::int64_t{0});
    const bool expected_feature = obs.acquisition && obs.acquisition->state.applied_mode == "feature";
    apply_rule(next, id, "offline", "", "传感器离线", "连续未取得在线状态", !obs.online);
    apply_rule(next, id, "stale", "", "特征采集过期", "特征模式下持续未收到有效数据",
        obs.online && expected_feature ? std::optional<bool>(!obs.has_fresh_features(collection.stale_after_ms)) : std::nullopt);
    auto &results = evaluations[id] = Json::array();
    const auto rules = config_.sensors.find(id);
    if (rules == config_.sensors.end()) continue;
    if (const auto limit = rules->second.temperature_c) {
      const auto temperature = reading(obs, "temp", Unit::celsius, collection.stale_after_ms);
      apply_rule(next, id, "temperature", "temp", "温度持续超限",
          temperature ? std::to_string(*temperature) + " °C，阈值 " + std::to_string(*limit) + " °C" : "",
          temperature ? std::optional<bool>(*temperature >= *limit) : std::nullopt, sample, true);
    }
    for (const auto &profile : rules->second.vibration) {
      VibrationContext context;
      context.rated_power_kw = machine.value("ratedPowerKw", 0.0);
      context.rated_rpm = machine.value("ratedRpm", 0.0);
      context.running_rpm = work.value("rpm", 0.0);
      context.steady = work.value("kind", "") == "steady" && work_at > 0 && now >= work_at &&
          now - work_at <= config_.work_valid_seconds * 1000000LL && sample && *sample >= work_at;
      context.non_rotating = binding.value("nonRotating", false);
      context.measurement_verified = !binding.value("verification", "").empty() && sample &&
          *sample >= binding.value("atUs", std::int64_t{0});
      context.velocity_mm_s = reading(obs, profile.channel, Unit::millimetres_per_second, collection.stale_after_ms);
      const auto result = assess_vibration(profile, context);
      const std::string zone(1, result.zone);
      const auto basis = profile.standard + " · " + profile.basis;
      const auto rule = vibration_rule_id(profile);
      results.push_back({{"standard", profile.standard}, {"basis", profile.basis}, {"group", profile.group},
          {"support", profile.support}, {"lowHz", profile.low_hz}, {"highHz", profile.high_hz}, {"channel", profile.channel},
          {"boundariesMmS", profile.boundaries_mm_s},
          {"zone", zone}, {"reason", std::string(result.reason)}, {"sampleUs", sample ? Json(*sample) : Json(nullptr)},
          {"velocityMmS", context.velocity_mm_s ? Json(*context.velocity_mm_s) : Json(nullptr)}});
      const auto detail = basis + " · " + profile.channel + " · 分区 " + zone +
          (context.velocity_mm_s ? " · " + std::to_string(*context.velocity_mm_s) + " mm/s RMS" : "");
      apply_rule(next, id, rule, profile.channel, "振动严重度超限", detail,
          result.zone == '?' ? std::nullopt : std::optional<bool>(result.zone >= 'C'), sample, true, result.zone == 'D', basis);
    }
  }
  if (storage && !collection.sensors.empty()) {
    const auto &ledger = storage.data->ledger;
    const std::pair counts{ledger.dropped_batches, ledger.failed_batches};
    const auto elapsed = Clock::now();
    if ((!storage_errors_ && counts != std::pair<std::uint64_t, std::uint64_t>{}) || (storage_errors_ && counts != *storage_errors_))
      storage_fault_until_ = elapsed + std::chrono::seconds(config_.hold_seconds + 2);
    storage_errors_ = counts;
    apply_rule(next, collection.sensors.front().id, "storage", "", "设备存储入库异常",
        "发现入库失败或丢弃批次。" + (ledger.last_error ? ledger.last_error->message : ""), elapsed < storage_fault_until_);
  }
  for (auto &entry : next["operations"]) {
    if (entry.value("state", "") != "pending") continue;
    const auto sensor = std::find_if(collection.sensors.begin(), collection.sensors.end(),
        [&](const auto &item) { return entry.at("sensorId") == item.id; });
    if (sensor == collection.sensors.end()) { entry["state"] = "unknown"; continue; }
    const auto index = static_cast<std::size_t>(sensor - collection.sensors.begin());
    const auto operation = collector_.operation(index, entry.at("operationId").get<std::string>());
    if (operation.error) { entry["state"] = "unknown"; continue; }
    const auto &task = *operation.operation;
    if (task.state != "succeeded" && task.state != "failed") continue;
    entry["state"] = task.state;
    entry["outcome"] = {{"key", task.request.attribute_key}, {"requestedValue", task.request.requested_value},
        {"requestedSettings", task.request.settings}, {"finishedAt", task.report.finished_at},
        {"message", task.message}, {"cleanupRequired", task.report.cleanup_required}, {"batchId", task.batch_id}};
    auto &readback = entry["readback"] = Json::object();
    for (const auto &[key, value] : task.report.readback)
      readback[key] = {{"value", value.value}, {"at", value.at}};
    entry["message"] = entry.at("message").get<std::string>() + " · " + task.message;
  }
  evaluations_ = std::move(evaluations);
  if (next != state_) commit(std::move(next));

  auto archived = state_;
  for (auto &alarm : archived["alarms"]) {
    if (alarm.at("archivePending") != true) continue;
    try { sync_event(alarm); }
    catch (const std::exception &error) { log_warn("monitor", "事件归档待重试：" + std::string(error.what())); continue; }
    alarm["archivePending"] = false;
    commit(std::move(archived));
    break;
  }
}

} // namespace edgesense
