#include "common/support.hpp"
#include "api/server.hpp"
#include "domain/types.hpp"
#include "sensor/catalog/catalog.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>
#include <sstream>
#include <stdexcept>

namespace edgesense {
namespace {
using Json = nlohmann::json; // 仅给类型起别名，方便当前文件书写。

// 配置校验统一抛异常，由 main 输出错误并中止启动。
// message 是配置错误说明，如 "model 只支持 xyzs / xyz"；不填机器错误码或配置值本身。
void require_config(bool condition, const std::string &message) {
  if (!condition) throw std::runtime_error("配置错误：" + message);
}

// 白名单检查，避免拼错配置项后被悄悄忽略。
// allowed_fields 是 JSON 字段名集合，如 {"id", "name", "model"}；不是这些字段的值。
void validate_keys(const Json &json_object, const std::set<std::string> &allowed_fields) {
  for (const auto &field_entry : json_object.items())
    require_config(allowed_fields.count(field_entry.key()) != 0, "未知配置项：" + field_entry.key());
}

// 读取必填字符串，同时检查长度及部分控制字符。
// 返回 field_name 对应的配置文本；例 required_string(json, "id") 得到 "sensor-1"，必须非空且不含控制字符。
std::string required_string(const Json &json_object, const char *field_name, std::size_t max_length = 256) {
  require_config(json_object.contains(field_name) && json_object.at(field_name).is_string(), std::string(field_name) + " 必须为字符串");
  // 实际配置值，如字段 name 的 "电机轴承传感器"；这里只做通用字符串校验，具体枚举由调用方检查。
  const auto configured_text = json_object.at(field_name).get<std::string>();
  require_config(!configured_text.empty() && configured_text.size() <= max_length &&
            configured_text.find_first_of("\r\n\t") == std::string::npos &&
            configured_text.find('\0') == std::string::npos,
        std::string(field_name) + " 为空、过长或包含控制字符");
  return configured_text;
}

// 可选整数：缺失用默认值，提供时必须满足类型与范围要求。
int optional_integer(const Json &json_object, const char *field_name, int default_value, int minimum, int maximum) {
  if (!json_object.contains(field_name)) return default_value;
  require_config(json_object.at(field_name).is_number_integer(), std::string(field_name) + " 必须为整数");
  const auto configured_integer = json_object.at(field_name).get<std::int64_t>();
  require_config(configured_integer >= minimum && configured_integer <= maximum, std::string(field_name) + " 超出范围");
  return static_cast<int>(configured_integer);
}

std::uint64_t optional_u64(const Json &json_object, const char *field_name,
                           std::uint64_t default_value, std::uint64_t minimum, std::uint64_t maximum) {
  if (!json_object.contains(field_name)) return default_value;
  require_config(json_object.at(field_name).is_number_integer() || json_object.at(field_name).is_number_unsigned(),
                 std::string(field_name) + " 必须为非负整数");
  if (json_object.at(field_name).is_number_integer())
    require_config(json_object.at(field_name).get<std::int64_t>() >= 0, std::string(field_name) + " 不能为负数");
  const auto val = json_object.at(field_name).get<std::uint64_t>();
  require_config(val >= minimum && val <= maximum, std::string(field_name) + " 超出范围");
  return val;
}
} // namespace

// 从同一份 JSON 读取设备采集配置、历史存储配置和 HTTP 监听配置。
BackendConfig load_config(const std::filesystem::path &config_path) {
  const auto config_read_result = read_text_file(config_path);
  if (!config_read_result) throw std::runtime_error("无法读取配置：" + config_read_result.error->message);
  const auto config_json = Json::parse(*config_read_result.data); // 格式错误由 JSON 库抛异常。
  require_config(config_json.is_object(), "根节点必须为对象");
  validate_keys(config_json, {"schemaVersion", "iioRoot", "webRoot", "host", "port", "pollIntervalMs",
              "staleAfterMs", "corsOrigins", "sensors", "storage",
              "enableFeatureCapture", "enableRawCapture", "enableSoundCapture", "enableConfiguration", "monitoring"});
  require_config(config_json.value("schemaVersion", 0) == 1, "schemaVersion 必须为 1");
  BackendConfig settings;
  auto &service_config = settings.collection;
  auto &storage_config = settings.storage;
  auto &http_config = settings.http;
  for (const auto &[name, enabled] : std::array{
      std::pair{"enableFeatureCapture", &service_config.enable_feature_capture},
      std::pair{"enableRawCapture", &service_config.enable_raw_capture},
      std::pair{"enableSoundCapture", &service_config.enable_sound_capture},
      std::pair{"enableConfiguration", &service_config.enable_configuration}}) {
    if (!config_json.contains(name)) continue;
    require_config(config_json.at(name).is_boolean(), std::string(name) + " 必须为布尔值");
    *enabled = config_json.at(name).get<bool>();
  }
  if (config_json.contains("storage")) {
    const auto &st = config_json.at("storage");
    require_config(st.is_object(), "storage 必须为对象");
    validate_keys(st, {"enabled", "directory", "exportDirectory", "maxDatabaseBytes", "minFreeBytes",
                       "maxBlockBytes", "maxBatchBytes", "retentionSeconds", "receiptRetentionSeconds",
                       "maintenanceIntervalSeconds", "maxQueueBatches", "maxQueueBytes"});
    if (st.contains("enabled")) {
      require_config(st.at("enabled").is_boolean(), "storage.enabled 必须为布尔值");
      storage_config.enabled = st.at("enabled").get<bool>();
    } else {
      storage_config.enabled = true;
    }
    if (st.contains("directory"))
      storage_config.directory = required_string(st, "directory", 1024);
    if (st.contains("exportDirectory"))
      storage_config.export_directory = required_string(st, "exportDirectory", 1024);
    storage_config.max_database_bytes = optional_u64(
        st, "maxDatabaseBytes", storage_config.max_database_bytes, 1024ULL * 1024ULL, 1024ULL * 1024 * 1024 * 1024);
    storage_config.min_free_bytes = optional_u64(
        st, "minFreeBytes", storage_config.min_free_bytes, 0ULL, 1024ULL * 1024 * 1024 * 64);
    storage_config.max_block_bytes = static_cast<std::size_t>(optional_u64(
        st, "maxBlockBytes", storage_config.max_block_bytes, 65536ULL, 64ULL * 1024 * 1024));
    storage_config.max_batch_bytes = static_cast<std::size_t>(optional_u64(
        st, "maxBatchBytes", storage_config.max_batch_bytes, storage_config.max_block_bytes, 256ULL * 1024 * 1024));
    if (st.contains("retentionSeconds") && !st.at("retentionSeconds").is_null())
      storage_config.retention_seconds = static_cast<std::int64_t>(
          optional_u64(st, "retentionSeconds", 0ULL, 1ULL, 86400ULL * 3650));
    if (st.contains("receiptRetentionSeconds") && !st.at("receiptRetentionSeconds").is_null())
      storage_config.receipt_retention_seconds = static_cast<std::int64_t>(
          optional_u64(st, "receiptRetentionSeconds", 0ULL, 1ULL, 86400ULL * 3650));
    storage_config.maintenance_interval_seconds = optional_integer(
        st, "maintenanceIntervalSeconds", storage_config.maintenance_interval_seconds, 1, 86400);
    storage_config.max_queue_batches = static_cast<std::size_t>(
        optional_u64(st, "maxQueueBatches", storage_config.max_queue_batches, 1ULL, 8192ULL));
    storage_config.max_queue_bytes = static_cast<std::size_t>(
        optional_u64(st, "maxQueueBytes", storage_config.max_queue_bytes, 65536ULL, 1024ULL * 1024 * 1024));
    if (storage_config.enabled) {
      require_config(!storage_config.directory.empty() && storage_config.directory.is_absolute(),
                     "storage 启用时 directory 必须为绝对路径");
      if (!storage_config.export_directory.empty()) {
        require_config(storage_config.export_directory.is_absolute() &&
                       storage_config.export_directory.lexically_normal() !=
                           storage_config.directory.lexically_normal(),
                       "storage.exportDirectory 必须为独立于工作库的绝对路径");
      }
    }
  }
  if (config_json.contains("iioRoot")) service_config.iio_root = required_string(config_json, "iioRoot", 1024);
  require_config(service_config.iio_root.is_absolute(), "iioRoot 必须为绝对路径");
  // 静态网页托管是可选项；启用时要求目录中确实存在入口文件。
  if (config_json.contains("webRoot")) {
    http_config.web_root = required_string(config_json, "webRoot", 1024);
    require_config(http_config.web_root.is_absolute(), "webRoot 必须为绝对路径");
    require_config(std::filesystem::is_regular_file(http_config.web_root / "index.html"),
          "webRoot 中缺少 index.html");
  }
  if (config_json.contains("host")) http_config.host = required_string(config_json, "host");
  http_config.port = optional_integer(config_json, "port", 8080, 0, 65535);
  service_config.poll_interval_ms = optional_integer(config_json, "pollIntervalMs", 1000, 100, 60000);
  service_config.stale_after_ms = optional_integer(config_json, "staleAfterMs", 15000, 100, 3600000);
  require_config(service_config.stale_after_ms >= service_config.poll_interval_ms, "staleAfterMs 不应小于轮询周期");
  // origin 只允许明确的协议与主机/端口，不接受通配符或 URL 路径。
  if (config_json.contains("corsOrigins")) {
    require_config(config_json.at("corsOrigins").is_array() && config_json.at("corsOrigins").size() <= 8,
          "corsOrigins 必须为至多 8 项的数组");
    for (const auto &origin_json : config_json.at("corsOrigins")) {
      require_config(origin_json.is_string(), "origin 必须为字符串");
      // 配置输入的 origin，例如 "http://localhost:5173"；不能带尾斜杠、网页路径、通配符或查询串。
      const auto allowed_origin = origin_json.get<std::string>();
      const auto scheme_position = allowed_origin.find("://");
      require_config((allowed_origin.rfind("http://", 0) == 0 || allowed_origin.rfind("https://", 0) == 0) &&
                allowed_origin.find_first_of("\r\n\t *?#@") == std::string::npos &&
                allowed_origin.find('\0') == std::string::npos &&
                allowed_origin.find('/', scheme_position + 3) == std::string::npos &&
                allowed_origin.size() > scheme_position + 3 && allowed_origin.size() <= 256,
            "origin 必须为明确的 HTTP(S) origin，不支持通配符或路径");
      http_config.cors_origins.push_back(allowed_origin);
    }
  }
  // 限制配置规模；每只传感器后续会拥有独立采集线程。
  require_config(config_json.contains("sensors") && config_json.at("sensors").is_array() &&
            !config_json.at("sensors").empty() && config_json.at("sensors").size() <= 16,
        "sensors 需要 1 至 16 项");
  std::set<std::string> seen_sensor_ids, seen_port_labels, seen_parent_selectors; // 三组去重键分别如 "sensor-1"、"RS485-1"、"serial0-0"；原样检查各类映射是否重复。
  for (const auto &sensor_json : config_json.at("sensors")) {
    require_config(sensor_json.is_object(), "传感器配置必须为对象");
    validate_keys(sensor_json, {"id", "name", "port", "model", "parent"});
    SensorConfig sensor_config;
    sensor_config.id = required_string(sensor_json, "id", 64);
    // ID 限制为可直接匹配 HTTP 路由的 ASCII 字符，不使用设备编号作 ID。
    require_config(std::all_of(sensor_config.id.begin(), sensor_config.id.end(), [](unsigned char ch) {
      return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
             (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
    }), "传感器 ID 只能含 ASCII 字母、数字、连字符和下划线");
    sensor_config.name = required_string(sensor_json, "name");
    sensor_config.port = required_string(sensor_json, "port", 64);
    sensor_config.model = required_string(sensor_json, "model", 16);
    require_config(model_supports_role(sensor_config.model, DeviceRole::feature), "不支持此传感器型号");
    sensor_config.parent = required_string(sensor_json, "parent", 1024); // 完整实际父路径或 serdev 末级名称。
    require_config(sensor_config.parent != "." && sensor_config.parent != ".." &&
              (std::filesystem::path(sensor_config.parent).is_absolute() ||
               sensor_config.parent.find('/') == std::string::npos),
          "parent 必须为绝对路径或无歧义的 serdev 名称");
    // 配置内容生成稳定指纹作为 revision，仅标识变化，不承担安全校验。
    std::uint64_t config_fingerprint = 14695981039346656037ULL;
    for (const unsigned char byte : sensor_json.dump()) {
      config_fingerprint ^= byte;
      config_fingerprint *= 1099511628211ULL;
    }
    std::ostringstream revision_text;
    revision_text << "cfg-" << std::hex << config_fingerprint;
    sensor_config.revision = revision_text.str();
    // insert().second 为 false 表示已有同值；发现重复立即拒绝配置。
    require_config(seen_sensor_ids.insert(sensor_config.id).second && seen_port_labels.insert(sensor_config.port).second &&
              seen_parent_selectors.insert(std::filesystem::path(sensor_config.parent).lexically_normal().string()).second,
          "传感器 ID、端口或父设备映射重复");
    // 防止一个别名和另一个完整路径可能指向同一物理实例。
    for (const auto &previous_sensor : service_config.sensors) {
      const std::filesystem::path current_parent(sensor_config.parent), previous_parent(previous_sensor.parent);
      require_config((current_parent.is_absolute() && previous_parent.is_absolute()) ||
                current_parent.filename() != previous_parent.filename(),
            "父设备别名和完整路径可能指向同一物理实例");
    }
    service_config.sensors.push_back(std::move(sensor_config)); // 将本项配置交给服务配置列表。
  }
  if (config_json.contains("monitoring")) {
    require_config(storage_config.enabled, "monitoring 需要启用历史存储");
    http_config.monitoring = load_monitoring_config(config_json.at("monitoring"), service_config);
  }
  return settings;
}

} // namespace edgesense
