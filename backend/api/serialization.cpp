#include "api/serialization.hpp"

#include "sensor/units.hpp"
#include <algorithm>

namespace edgesense {
namespace {
using Json = nlohmann::json;

// 可选路径用 null 表示缺失，避免空字符串被误当成有效设备路径。
Json path_json(const std::filesystem::path &device_path) {
  return device_path.empty() ? Json(nullptr) : Json(device_path.string());
}

// 当前未接入诊断模型，保留契约结构但明确标记未就绪。
Json model_binding() { return {{"source", "generic"}, {"version", ""}, {"ready", false}}; }

// 摘要只展示新鲜且换算成功的业务值；0 是有效值，缺值才输出 null。
Json quantity_value(const Observation &observation, const std::string &channel_key, bool inputs_fresh) {
  const auto measurement_iterator = observation.measurements.find(channel_key);
  return inputs_fresh && measurement_iterator != observation.measurements.end() && measurement_iterator->second.quantity
      ? Json(measurement_iterator->second.quantity->output_value) : Json(nullptr);
}
} // namespace

Json error_json(const Error &error) {
  return {{"code", error.code}, {"message", error.message}, {"errno", error.system_errno}};
}

// 发现模式复用此函数，报告实际路径及映射歧义。
Json mapping_json(const DeviceMapping &device_mapping) {
  Json mapping_document{{"parent", device_mapping.parent}, {"model", device_mapping.model},
              {"featureDevice", path_json(device_mapping.feature_path)}, {"rawDevice", path_json(device_mapping.raw_path)},
              {"soundDevice", path_json(device_mapping.sound_path)}};
  if (device_mapping.error) mapping_document["error"] = error_json(*device_mapping.error);
  return mapping_document;
}

bool observation_fresh(const Config &config, const Observation &observation) {
  if (!observation.online || !observation.sample_age_ms || observation.error) return false;
  // steady_clock 不受校时影响；HTTP 再次访问缓存不会刷新它的年龄。
  const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - observation.age_observed_at).count();
  return elapsed_ms >= 0 && static_cast<std::uint64_t>(elapsed_ms) + *observation.sample_age_ms <
                             static_cast<std::uint64_t>(config.stale_after_ms);
}

// 首页快照：将设备观察结果适配到前端契约，不在此进行诊断或硬件配置。
Json snapshot_json(const Config &config, const std::vector<Observation> &observations) {
  Json sensors = Json::array();
  for (std::size_t i = 0; i < config.sensors.size(); ++i) {
    const auto &sensor = config.sensors.at(i);
    const auto &observation = observations.at(i); // 同一下标对应同一个配置传感器。
    const bool inputs_fresh = observation_fresh(config, observation);
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - observation.age_observed_at).count();
    // 连接状态和测量值分别判断：在线设备也可能暂时没有新鲜测量值。
    const bool status_fresh = observation.mapping && !observation.error &&
        elapsed_ms >= 0 && elapsed_ms < config.stale_after_ms;
    const auto acquisition_reason = observation.error ? observation.error->message :
        !observation.online ? "设备连接未确认或已离线" :
        !inputs_fresh ? "暂无新鲜输入，等待有效特征" :
        "只读特征观察；尚未接入诊断模型";
    // baudRate/sampleRate 来自期望配置；address/parity 目前为固定占位值。
    // configurationConfirmed=false，monitoring=false，结果 unknown 表明尚未实现的能力。
    sensors.push_back({
      {"id", sensor.id}, {"revision", sensor.revision}, {"port", sensor.port}, {"name", sensor.name},
      {"type", sensor.model}, {"machineId", ""}, {"point", ""}, {"enabled", true},
      {"baudRate", sensor.baud_rate}, {"sampleRate", sensor.sample_rate},
      {"configurationConfirmed", false}, {"mode", observation.acquisition_mode}, {"address", 1}, {"parity", "none"},
      {"online", status_fresh && observation.online},
      {"connection", status_fresh ? (observation.online ? "online" : "offline") : "unknown"},
      {"acquisition", inputs_fresh ? "collecting" : "waiting"}, {"acquisitionReason", acquisition_reason},
      {"monitoring", false}, {"monitoringState", "unavailable"}, {"phase", observation.acquisition_phase},
      {"temperature", quantity_value(observation, "temp", inputs_fresh)},
      {"rms", quantity_value(observation, "accel_x_rms", inputs_fresh)}, {"rmsUnit", "m/s²"},
      {"rmsDefinition", "X axis acceleration RMS"}, {"sound", nullptr},
      {"rawResult", "unknown"}, {"featureResult", "unknown"},
      {"rawAt", ""}, {"featureAt", observation.feature_at},
      {"models", {{"raw", model_binding()}, {"feature", model_binding()}}}
    });
  }
  // 从本机配置汇总、去重参数；不是硬件支持范围或当前读回值的证明。
  Json capabilities = Json::array();
  for (const auto *model_name : {"xyzs", "xyz"}) {
    Json baud_rates = Json::array(), sample_rates = Json::array();
    for (const auto &sensor : config.sensors) {
      if (sensor.model != model_name) continue;
      if (std::find(baud_rates.begin(), baud_rates.end(), Json(sensor.baud_rate)) == baud_rates.end())
        baud_rates.push_back(sensor.baud_rate);
      if (std::find(sample_rates.begin(), sample_rates.end(), Json(sensor.sample_rate)) == sample_rates.end())
        sample_rates.push_back(sensor.sample_rate);
    }
    capabilities.push_back({{"id", model_name}, {"name", std::string("SSF-MEMS-") + (std::string(model_name) == "xyzs" ? "XYZS" : "XYZ")},
      {"description", "只读 IIO 特征观察；参数为本机期望配置，未执行硬件配置读回"},
      {"available", !sample_rates.empty()}, {"baudRates", baud_rates}, {"sampleRates", sample_rates},
      {"features", {{"rawWaveform", false}, {"featureHistory", false}, {"soundFeatures", false}}}});
  }
  // 未接入的资产、任务等返回空集合；能力开关用于说明首版只读边界。
  return {{"sensors", sensors}, {"machines", Json::array()}, {"tasks", Json::array()},
          {"jobs", Json::array()}, {"alarms", Json::array()}, {"operations", Json::array()},
          {"capabilities", capabilities}, {"updatedAt", utc_now()}, {"jointAvailable", false},
          {"serviceCapabilities", {{"readOnly", true}, {"configuration", false},
            {"learning", false}, {"history", false}, {"remoteSupport", false}}}};
}

// 单只设备遥测：保留读取证据与错误，便于追踪数值和单位的来源。
Json telemetry_json(const Config &config, std::size_t index, const Observation &observation) {
  const auto &sensor = config.sensors.at(index);
  const bool inputs_fresh = observation_fresh(config, observation);
  // attributes 保留 sysfs 文本及读取时间，解析/换算结果放在 latestValues。
  Json attributes = Json::object();
  for (const auto &attribute_entry : observation.attributes) {
    Json attribute_document{{"value", attribute_entry.second.text ? Json(*attribute_entry.second.text) : Json(nullptr)},
               {"at", attribute_entry.second.read_at}};
    if (attribute_entry.second.error)
      attribute_document["error"] = attribute_entry.second.error->code + ": " +
                                     attribute_entry.second.error->message;
    attributes[attribute_entry.first] = std::move(attribute_document);
  }
  Json measurements = Json::object();
  for (const auto &measurement_entry : observation.measurements) {
    const auto &measurement = measurement_entry.second;
    Json measurement_document{{"raw", measurement.raw ? Json(*measurement.raw) : Json(nullptr)},
      {"scale", measurement.scale ? Json(*measurement.scale) : Json(nullptr)},
      {"offset", measurement.offset ? Json(*measurement.offset) : Json(nullptr)},
      // 通道共享本轮 feature_at；保留原有 API 的 at 字段。
      {"at", observation.feature_at}, {"value", nullptr}, {"iioValue", nullptr},
      {"iioUnit", nullptr}, {"unit", nullptr}};
    if (measurement.quantity) {
      measurement_document["iioUnit"] = unit_name(measurement.quantity->iio_unit);
      measurement_document["unit"] = unit_name(measurement.quantity->output_unit);
      if (inputs_fresh) { // 过期时保留 raw/scale/offset 证据，但物理值保持 null。
        measurement_document["value"] = measurement.quantity->output_value;
        measurement_document["iioValue"] = measurement.quantity->iio_value;
      }
    }
    // 优先保留具体通道错误，没有具体错误时才标记缓存过期。
    if (measurement.error) measurement_document["error"] = error_json(*measurement.error);
    else if (!inputs_fresh) measurement_document["error"] = error_json({"stale_input", "缓存输入已过期"});
    measurements[measurement_entry.first] = std::move(measurement_document);
  }
  // 逐项 sysfs 读取不保证同轮，故 coherent=false；波形批次尚未接入。
  Json telemetry_document{{"sensorId", sensor.id}, {"source", "device"}, {"model", sensor.model},
      {"revision", sensor.revision}, {"receivedAt", observation.received_at},
      {"mapping", {{"featureDevice", observation.mapping ? path_json(observation.mapping->feature_path) : Json(nullptr)},
                   {"rawDevice", observation.mapping ? path_json(observation.mapping->raw_path) : Json(nullptr)},
                   {"featureName", "ssf_mems_" + sensor.model},
                   {"rawName", "ssf_mems_" + sensor.model + "_raw"}}},
      {"attributes", attributes}, {"features", Json::array()}, {"rawBatch", nullptr},
      {"latestValues", measurements}, {"coherent", false}, {"fresh", inputs_fresh}};
  if (observation.error) telemetry_document["error"] = error_json(*observation.error);
  return telemetry_document;
}

} // namespace edgesense
