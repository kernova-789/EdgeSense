#include "sensor/iio/text.hpp"
#include "domain/config.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>

namespace edgesense {
namespace {
using Json = nlohmann::json; // 仅给类型起别名，方便当前文件书写。

// 配置校验统一抛异常，由 main 输出错误并中止启动。
// message 是配置错误说明，如 "model 只支持 xyzs / xyz"；不填机器错误码或配置值本身。
void check(bool condition, const std::string &message) {
  if (!condition) throw std::runtime_error("配置错误：" + message);
}

// 白名单检查，避免拼错配置项后被悄悄忽略。
// allowed_fields 是 JSON 字段名集合，如 {"id", "name", "model"}；不是这些字段的值。
void keys(const Json &json_object, const std::set<std::string> &allowed_fields) {
  for (const auto &field_entry : json_object.items())
    check(allowed_fields.count(field_entry.key()) != 0, "未知配置项：" + field_entry.key());
}

// 读取必填字符串，同时检查长度及部分控制字符。
// 返回 field_name 对应的配置文本；例 text(json, "id") 得到 "sensor-1"，必须非空且不含控制字符。
std::string text(const Json &json_object, const char *field_name, std::size_t max_length = 256) {
  check(json_object.contains(field_name) && json_object.at(field_name).is_string(), std::string(field_name) + " 必须为字符串");
  // 实际配置值，如字段 name 的 "电机轴承传感器"；这里只做通用字符串校验，具体枚举由调用方检查。
  const auto configured_text = json_object.at(field_name).get<std::string>();
  check(!configured_text.empty() && configured_text.size() <= max_length &&
            configured_text.find_first_of("\r\n\t") == std::string::npos &&
            configured_text.find('\0') == std::string::npos,
        std::string(field_name) + " 为空、过长或包含控制字符");
  return configured_text;
}

// 可选整数：缺失用默认值，提供时必须满足类型与范围要求。
int integer(const Json &json_object, const char *field_name, int default_value, int minimum, int maximum) {
  if (!json_object.contains(field_name)) return default_value;
  check(json_object.at(field_name).is_number_integer(), std::string(field_name) + " 必须为整数");
  const auto configured_integer = json_object.at(field_name).get<std::int64_t>();
  check(configured_integer >= minimum && configured_integer <= maximum, std::string(field_name) + " 超出范围");
  return static_cast<int>(configured_integer);
}
} // namespace

// 系统时间转 UTC 文本，当前输出到秒；不用于计算超时。
// 返回 UTC 秒级文本，如 "2026-11-16T03:20:10Z"；末尾 Z 固定，不输出 +08:00 本地时间。
std::string iso_time(std::chrono::system_clock::time_point system_time) {
  const auto unix_seconds = std::chrono::system_clock::to_time_t(system_time);
  std::tm utc_parts{};
  gmtime_r(&unix_seconds, &utc_parts); // 把结果写入调用者提供的 tm，供各线程独立使用。
  std::ostringstream formatted_time;
  formatted_time << std::put_time(&utc_parts, "%Y-%m-%dT%H:%M:%SZ"); // 末尾 Z 表示 UTC。
  return formatted_time.str();
}

// 取得当前系统时间，仅用于可读 UTC 标记，不用于计算超时。
// 返回本机当前系统时钟的 UTC 文本，例如 "2026-11-16T03:20:10Z"，不是超时计时值。
std::string utc_now() { return iso_time(std::chrono::system_clock::now()); }

// 文本 → JSON → Config；这里保存期望配置，不代表已在硬件读回。
Config load_config(const std::filesystem::path &config_path) {
  const auto config_read_result = read_attribute(config_path);
  if (!config_read_result) throw std::runtime_error("无法读取配置：" + config_read_result.error->message);
  const auto config_json = Json::parse(*config_read_result.data); // 格式错误由 JSON 库抛异常。
  check(config_json.is_object(), "根节点必须为对象");
  keys(config_json, {"schemaVersion", "iioRoot", "webRoot", "host", "port", "pollIntervalMs",
              "staleAfterMs", "corsOrigins", "sensors", "enableSoundCapture"});
  check(config_json.value("schemaVersion", 0) == 1, "schemaVersion 必须为 1");
  Config service_config; // 先使用 types.hpp 的默认值，再覆盖提供的字段。
  if (config_json.contains("enableSoundCapture")) {
    check(config_json.at("enableSoundCapture").is_boolean(), "enableSoundCapture 必须为布尔值");
    service_config.enable_sound_capture = config_json.at("enableSoundCapture").get<bool>();
  }
  if (config_json.contains("iioRoot")) service_config.iio_root = text(config_json, "iioRoot", 1024);
  check(service_config.iio_root.is_absolute(), "iioRoot 必须为绝对路径");
  // 静态网页托管是可选项；启用时要求目录中确实存在入口文件。
  if (config_json.contains("webRoot")) {
    service_config.web_root = text(config_json, "webRoot", 1024);
    check(service_config.web_root.is_absolute(), "webRoot 必须为绝对路径");
    check(std::filesystem::is_regular_file(service_config.web_root / "index.html"),
          "webRoot 中缺少 index.html");
  }
  if (config_json.contains("host")) service_config.host = text(config_json, "host");
  service_config.port = integer(config_json, "port", 8080, 0, 65535);
  service_config.poll_interval_ms = integer(config_json, "pollIntervalMs", 1000, 100, 60000);
  service_config.stale_after_ms = integer(config_json, "staleAfterMs", 15000, 100, 3600000);
  check(service_config.stale_after_ms >= service_config.poll_interval_ms, "staleAfterMs 不应小于轮询周期");
  // origin 只允许明确的协议与主机/端口，不接受通配符或 URL 路径。
  if (config_json.contains("corsOrigins")) {
    check(config_json.at("corsOrigins").is_array() && config_json.at("corsOrigins").size() <= 8,
          "corsOrigins 必须为至多 8 项的数组");
    for (const auto &origin_json : config_json.at("corsOrigins")) {
      check(origin_json.is_string(), "origin 必须为字符串");
      // 配置输入的 origin，例如 "http://localhost:5173"；不能带尾斜杠、网页路径、通配符或查询串。
      const auto allowed_origin = origin_json.get<std::string>();
      const auto scheme_position = allowed_origin.find("://");
      check((allowed_origin.rfind("http://", 0) == 0 || allowed_origin.rfind("https://", 0) == 0) &&
                allowed_origin.find_first_of("\r\n\t *?#@") == std::string::npos &&
                allowed_origin.find('\0') == std::string::npos &&
                allowed_origin.find('/', scheme_position + 3) == std::string::npos &&
                allowed_origin.size() > scheme_position + 3 && allowed_origin.size() <= 256,
            "origin 必须为明确的 HTTP(S) origin，不支持通配符或路径");
      service_config.cors_origins.push_back(allowed_origin);
    }
  }
  // 限制配置规模；每只传感器后续会拥有独立采集线程。
  check(config_json.contains("sensors") && config_json.at("sensors").is_array() &&
            !config_json.at("sensors").empty() && config_json.at("sensors").size() <= 16,
        "sensors 需要 1 至 16 项");
  std::set<std::string> seen_sensor_ids, seen_port_labels, seen_parent_selectors; // 三组去重键分别如 "sensor-1"、"RS485-1"、"serial0-0"；原样检查各类映射是否重复。
  for (const auto &sensor_json : config_json.at("sensors")) {
    check(sensor_json.is_object(), "传感器配置必须为对象");
    keys(sensor_json, {"id", "name", "port", "model", "parent", "baudRate", "sampleRate"});
    SensorConfig sensor_config;
    sensor_config.id = text(sensor_json, "id", 64);
    // ID 限制为可直接匹配 HTTP 路由的 ASCII 字符，不使用设备编号作 ID。
    check(std::all_of(sensor_config.id.begin(), sensor_config.id.end(), [](unsigned char ch) {
      return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
             (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
    }), "传感器 ID 只能含 ASCII 字母、数字、连字符和下划线");
    sensor_config.name = text(sensor_json, "name");
    sensor_config.port = text(sensor_json, "port", 64);
    sensor_config.model = text(sensor_json, "model", 16);
    check(sensor_config.model == "xyzs" || sensor_config.model == "xyz", "model 只支持 xyzs / xyz");
    sensor_config.parent = text(sensor_json, "parent", 1024); // 完整实际父路径或 serdev 末级名称。
    check(sensor_config.parent != "." && sensor_config.parent != ".." &&
              (std::filesystem::path(sensor_config.parent).is_absolute() ||
               sensor_config.parent.find('/') == std::string::npos),
          "parent 必须为绝对路径或无歧义的 serdev 名称");
    sensor_config.baud_rate = integer(sensor_json, "baudRate", 128000, 2400, 1000000);
    sensor_config.sample_rate = sensor_json.value("sampleRate", sensor_config.model == "xyzs" ? 5333.4 : 1333.35);
    check(std::isfinite(sensor_config.sample_rate) && sensor_config.sample_rate > 0 && sensor_config.sample_rate <= 1000000,
          "sampleRate 必须为合理的正数");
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
    check(seen_sensor_ids.insert(sensor_config.id).second && seen_port_labels.insert(sensor_config.port).second &&
              seen_parent_selectors.insert(std::filesystem::path(sensor_config.parent).lexically_normal().string()).second,
          "传感器 ID、端口或父设备映射重复");
    // 防止一个别名和另一个完整路径可能指向同一物理实例。
    for (const auto &previous_sensor : service_config.sensors) {
      const std::filesystem::path current_parent(sensor_config.parent), previous_parent(previous_sensor.parent);
      check((current_parent.is_absolute() && previous_parent.is_absolute()) ||
                current_parent.filename() != previous_parent.filename(),
            "父设备别名和完整路径可能指向同一物理实例");
    }
    service_config.sensors.push_back(std::move(sensor_config)); // 将本项配置交给服务配置列表。
  }
  return service_config;
}

} // namespace edgesense
