#include "api/serialization.hpp"

#include "sensor/units.hpp"
#include "sensor/attributes.hpp"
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

// 输出本服务已实现且已启用的动作，声音开关不放开其他写入。
Json service_capabilities_json(bool sound_enabled) {
  return {{"readOnly", !sound_enabled}, {"configuration", false}, {"learning", false},
          {"history", false}, {"remoteSupport", false}, {"iioWrite", false},
          {"soundCapture", sound_enabled}, {"rawCapture", false}, {"firmwareUpdate", false},
          {"monitoring", false}, {"assetManagement", false}, {"alarmAcknowledgement", false}};
}

// 合并型号支持、实际节点和运行状态，计算当前实例的可执行能力。
Json device_capabilities_json(const SensorConfig &sensor, const Observation &observation, bool sound_enabled) {
  const auto &specs = attributes_for_model(sensor.model);
  const auto declares = [&](const std::string &role, const std::string &path) {
    return std::any_of(specs.begin(), specs.end(), [&](const auto &spec) {
      return spec.device_role == role && spec.attribute_path == path;
    });
  };
  const auto state = [&](bool supported, const std::string &role,
                         const std::string &status_key = "") -> Json {
    std::string reason = "service_not_implemented";
    if (!supported) reason = "model_not_supported";
    else if (!observation.mapping) reason = "device_unavailable";
    else if ((role == "raw" && observation.mapping->raw_path.empty()) ||
             (role == "sound" && observation.mapping->sound_path.empty())) reason = "device_missing";
    else if (!status_key.empty()) {
      const auto attribute = observation.attributes.find(status_key);
      if (attribute != observation.attributes.end() && attribute->second.error)
        reason = attribute->second.error->code;
    }
    // 基础状态保持不可执行；声音在下面按服务及实例条件单独开放。
    return {{"supported", supported}, {"available", false}, {"reason", reason}};
  };
  auto sound = state(declares("feature", "sensor_sound_capture"), "sound", "sound/sound_capture_status");
  if (sound_enabled && sound.at("supported").get<bool>() && observation.mapping &&
      !observation.mapping->sound_path.empty()) {
    std::string reason;
    if (observation.recovery_required) reason = "recovery_required";
    else if (observation.sound_capture_waiting_cleanup) reason = "operation_pending_cleanup";
    else if (observation.sound_capture_busy) reason = "device_busy";
    else if (!observation.online) reason = "offline";
    else if (!observation.sound_status) reason = "invalid_sound_status";
    else if (observation.sound_status->active) reason = "device_busy";
    for (const auto *role : {"feature", "raw", "sound"}) {
      if (!reason.empty()) break;
      if (std::string(role) == "raw" && observation.mapping->raw_path.empty()) continue;
      const auto setting = observation.attributes.find(std::string(role) + "/buffer/enable");
      if (setting == observation.attributes.end() || !setting->second.text || setting->second.error)
        reason = "buffer_state_unknown";
      else if (*setting->second.text != "0") reason = "external_buffer_active";
    }
    sound["available"] = reason.empty();
    sound["reason"] = reason;
  }
  return {{"configuration", state(true, "feature")},
          {"rawCapture", state(declares("feature", "sensor_raw_capture"), "raw")},
          {"soundCapture", sound},
          {"firmwareUpdate", state(declares("feature", "sensor_firmware_update"), "feature")},
          {"featureHistory", state(true, "feature")}};
}

// 将驱动状态转换为前端字段，未取得有效状态时返回 null。
Json sound_status_json(const std::optional<SoundStatus> &status) {
  if (!status) return nullptr;
  return {{"active", status->active}, {"packets", status->packets},
          {"sequenceGaps", status->sequence_gaps}, {"crcErrors", status->crc_errors},
          {"ignoredBytes", status->ignored_bytes}, {"bufferDrops", status->buffer_drops},
          {"captures", status->captures}, {"error", status->error}};
}

// 序列化最近完整声音；纳秒时间戳使用字符串保持整数精度。
Json sound_batch_json(const std::shared_ptr<const SoundBatch> &batch) {
  if (!batch) return nullptr;
  return {{"id", batch->id}, {"operationId", batch->operation_id}, {"revision", batch->revision},
    {"deviceGeneration", batch->device_generation}, {"at", batch->at}, {"timeBasis", "host_completed"},
    {"sampleRate", batch->sample_rate}, {"expectedSamples", batch->expected_samples}, {"unit", "count"},
    {"complete", batch->complete}, {"samples", batch->samples}, {"sourceClock", batch->source_clock},
    {"firstIioTimestampNs", std::to_string(batch->first_iio_timestamp_ns)},
    {"lastIioTimestampNs", std::to_string(batch->last_iio_timestamp_ns)},
    {"quality", {{"packets", batch->quality.packets}, {"sequenceGaps", batch->quality.sequence_gaps},
      {"crcErrors", batch->quality.crc_errors}, {"ignoredBytes", batch->quality.ignored_bytes},
      {"bufferDrops", batch->quality.buffer_drops}, {"driverError", batch->quality.error},
      {"receivedSamples", batch->samples.size()}}}};
}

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
      {"deviceCapabilities", device_capabilities_json(sensor, observation, config.enable_sound_capture)},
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
          {"serviceCapabilities", service_capabilities_json(config.enable_sound_capture)}};
}

// 单只设备遥测：保留读取证据与错误，便于追踪数值和单位的来源。
Json telemetry_json(const Config &config, std::size_t index, const Observation &observation) {
  const auto &sensor = config.sensors.at(index);
  const auto &attribute_specs = attributes_for_model(sensor.model);
  const bool supports_sound = std::any_of(attribute_specs.begin(), attribute_specs.end(),
      [](const auto &spec) { return spec.device_role == "sound"; });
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
  Json attribute_capabilities = Json::object();
  for (const auto &entry : observation.attribute_capabilities) {
    const auto &capability = entry.second;
    attribute_capabilities[entry.first] = {{"supported", capability.supported},
      {"present", capability.present ? Json(*capability.present) : Json(nullptr)},
      {"access", capability.access}, {"readPolicy", capability.read_policy},
      {"required", capability.required}, {"reason", capability.reason}};
  }
  // 逐项 sysfs 读取不保证同轮，故 coherent=false；波形批次尚未接入。
  Json telemetry_document{{"sensorId", sensor.id}, {"source", "device"}, {"model", sensor.model},
      {"revision", sensor.revision}, {"receivedAt", observation.received_at},
      {"deviceGeneration", observation.device_generation}, {"soundBatch", sound_batch_json(observation.sound_batch)},
      {"soundCaptureBusy", observation.sound_capture_busy}, {"recoveryRequired", observation.recovery_required},
      {"soundCaptureWaitingCleanup", observation.sound_capture_waiting_cleanup},
      {"mapping", {{"featureDevice", observation.mapping ? path_json(observation.mapping->feature_path) : Json(nullptr)},
                   {"rawDevice", observation.mapping ? path_json(observation.mapping->raw_path) : Json(nullptr)},
                   {"soundDevice", observation.mapping ? path_json(observation.mapping->sound_path) : Json(nullptr)},
                   {"featureName", "ssf_mems_" + sensor.model},
                   {"rawName", "ssf_mems_" + sensor.model + "_raw"},
                   {"soundName", supports_sound
                        ? Json("ssf_mems_" + sensor.model + "_sound") : Json(nullptr)}}},
      {"attributes", attributes}, {"features", Json::array()}, {"rawBatch", nullptr},
      {"latestValues", measurements}, {"coherent", false}, {"fresh", inputs_fresh},
      {"attributeCapabilities", attribute_capabilities}, {"soundStatus", sound_status_json(observation.sound_status)},
      {"serviceCapabilities", service_capabilities_json(config.enable_sound_capture)},
      {"deviceCapabilities", device_capabilities_json(sensor, observation, config.enable_sound_capture)}};
  if (observation.error) telemetry_document["error"] = error_json(*observation.error);
  return telemetry_document;
}

// 输出任务、错误及独立证据，不把另一个任务的声音数组混入。
Json sound_operation_json(const SoundOperation &operation) {
  Json document{{"id", operation.id}, {"sensorId", operation.sensor_id}, {"key", operation.attribute_key},
    {"value", operation.requested_value}, {"state", operation.state}, {"message", operation.message},
    {"submittedAt", operation.submitted_at}, {"clientRequestId", operation.request.client_request_id},
    {"expectedRevision", operation.request.expected_revision},
    {"expectedDeviceGeneration", operation.request.expected_device_generation}};
  if (!operation.finished_at.empty()) document["finishedAt"] = operation.finished_at;
  if (operation.error) {
    document["error"] = operation.error->code + ": " + operation.error->message;
    document["errorDetail"] = error_json(*operation.error);
  }
  if (!operation.batch_id.empty()) document["batchId"] = operation.batch_id;
  if (operation.evidence) {
    const auto &evidence = *operation.evidence;
    Json errors = Json::array();
    for (const auto &error : evidence.restore_errors) errors.push_back(error_json(error));
    document["evidence"] = {{"savedSettings", evidence.saved_settings}, {"scanLayout", evidence.scan_layout},
      {"sourceClock", evidence.source_clock}, {"beforeStatus", sound_status_json(evidence.before_status)},
      {"afterStatus", sound_status_json(evidence.after_status)}, {"triggerAttempted", evidence.trigger_attempted},
      {"triggerSucceeded", evidence.trigger_succeeded}, {"receivedSamples", evidence.received_samples},
      {"receivedBytes", evidence.received_bytes}, {"restoreErrors", errors}};
  }
  return document;
}

} // namespace edgesense
