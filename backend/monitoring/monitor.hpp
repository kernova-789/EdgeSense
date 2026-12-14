#pragma once

#include "monitoring/standards.hpp"

#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace edgesense {

class Collector;
class StorageService;
struct CollectionConfig;
struct DeviceOperation;

struct SensorRules {
  std::optional<double> temperature_c;
  std::vector<VibrationProfile> vibration;
};

struct MonitoringConfig {
  std::filesystem::path state_file;
  std::map<std::string, std::string> operators; // 键为具名操作员 ID（1～48 字节，例 "alice"），值为环境变量加载的 32～256 字符鉴权令牌。
  std::map<std::string, SensorRules> sensors;   // 键为传感器配置 ID（SensorConfig::id，例 "sensor-1"），值为该传感器监测规则。
  int hold_seconds = 10;
  int work_valid_seconds = 28800;
};

MonitoringConfig load_monitoring_config(const nlohmann::json &value, const CollectionConfig &collection);

class Monitor {
public:
  Monitor(const MonitoringConfig &config, Collector &collector, StorageService &storage);
  ~Monitor();
  nlohmann::json state() const;
  void decorate_snapshot(nlohmann::json &snapshot) const;
  // 以下各写接口的 actor 为操作员标识，例 "alice" 或本地免鉴权时的 "local"；
  // acknowledge 的 id 为告警 ID，note 为人工确认说明（例 "现场已核查"）。
  void save_machine(const nlohmann::json &value, const std::string &actor);
  void save_binding(const nlohmann::json &value, const std::string &actor);
  void record_work(const nlohmann::json &value, const std::string &actor);
  bool acknowledge(const std::string &id, const std::string &actor, const std::string &note);
  void audit_device(const DeviceOperation &operation, const std::string &actor);
  void tick();

private:
  class StateLock;
  struct RuleState {
    std::optional<bool> candidate;
    std::chrono::steady_clock::time_point since;
    std::optional<std::int64_t> sample;
    bool multiple_samples = false;
  };

  // actor 例 "alice"/"local"；message 为可读审计内容，例 "保存机器 motor-1"。
  static void add_audit(nlohmann::json &state, const std::string &actor, const std::string &message);
  void commit(nlohmann::json next);
  // sensor 例 "sensor-1"；rule 例 "temperature" 或 "gb6075-2011-velocity_x_rms"；data_type 例 "feature_scalar"；
  // title/detail 为告警标题与详情文本；basis 为适用的标准/条款依据说明（无标准依据时为空串）。
  void apply_rule(nlohmann::json &next, const std::string &sensor, const std::string &rule,
                  const std::string &data_type, const std::string &title, const std::string &detail,
                  std::optional<bool> abnormal, std::optional<std::int64_t> sample = {},
                  bool sample_based = false, bool critical = false, const std::string &basis = {});
  void sync_event(const nlohmann::json &alarm);

  const MonitoringConfig &config_;
  std::unique_ptr<StateLock> state_lock_;
  Collector &collector_;
  StorageService &storage_;
  mutable std::mutex mutex_;
  nlohmann::json state_;
  nlohmann::json evaluations_ = nlohmann::json::object();
  std::map<std::string, RuleState> rule_states_; // 键为 "<sensor_id>:<rule>"，例 "sensor-1:temperature"，保存各规则防抖状态。
  std::optional<std::pair<std::uint64_t, std::uint64_t>> storage_errors_;
  std::chrono::steady_clock::time_point storage_fault_until_{};
};

} // namespace edgesense
