#include "common/time.hpp"
#include "api/serialization.hpp"
#include "sensor/models/attributes.hpp"
#include "domain/units.hpp"
#include "collector/sound_policy.hpp"
#include <algorithm>

namespace edgesense {
namespace {
using Json = nlohmann::json;
Json path_json(const std::filesystem::path &path) { return path.empty() ? Json(nullptr) : Json(path.string()); }
Json service_capabilities(bool sound) {
  return {{"readOnly", !sound}, {"featureObservation", true}, {"soundCapture", sound},
      {"rawCapture", false}, {"configuration", false}, {"firmwareUpdate", false}};
}
Json acquisition_json(const std::optional<AcquisitionSnapshot> &snapshot) {
  if (!snapshot) return nullptr;
  const auto &state = snapshot->state;
  return {{"observedAt", snapshot->observed_at}, {"connection", state.connection}, {"route", state.route},
      {"busy", state.busy}, {"manualActive", state.manual_active}, {"manualPending", state.manual_pending},
      {"idleReason", state.idle_reason}, {"requestedMode", state.requested_mode}, {"appliedMode", state.applied_mode},
      {"configVersion", state.config_version}, {"appliedConfigVersion", state.applied_config_version},
      {"configPending", state.config_pending()}};
}
Json report_json(const OperationReport &report) {
  if (report.started_at.empty() && !report.error) return nullptr;
  Json result{{"route", device_role_name(report.route)},
      {"kind", report.kind == OperationKind::observation ? "observation" : "batch_capture"},
      {"phase", operation_phase_name(report.phase)}, {"startedAt", report.started_at},
      {"finishedAt", report.finished_at}, {"beforeState", acquisition_json(report.before_state)},
      {"afterState", acquisition_json(report.after_state)}, {"cleanupRequired", report.cleanup_required},
      {"cleanupErrors", Json::array()}};
  result["error"] = report.error ? error_json(*report.error) : Json(nullptr);
  for (const auto &error : report.cleanup_errors) result["cleanupErrors"].push_back(error_json(error));
  return result;
}
Json sound_status_json(const std::optional<SoundStatus> &status) {
  if (!status) return nullptr;
  return {{"active", status->active}, {"packets", status->packets}, {"sequenceGaps", status->sequence_gaps},
      {"crcErrors", status->crc_errors}, {"ignoredBytes", status->ignored_bytes},
      {"bufferDrops", status->buffer_drops}, {"captures", status->captures}, {"error", status->error}};
}
Json batch_json(const std::shared_ptr<const SoundBatch> &batch, bool samples) {
  if (!batch) return nullptr;
  Json result{{"id", batch->id}, {"operationId", batch->operation_id}, {"revision", batch->revision},
      {"deviceGeneration", batch->device_generation}, {"at", batch->completed_at}, {"timeBasis", "host_completed"},
      {"sampleRate", batch->sample_rate_hz}, {"expectedSamples", SoundHardwareContract::batch_samples}, {"unit", "count"},
      {"sourceClock", batch->source_clock},
      {"firstIioTimestampNs", std::to_string(batch->first_iio_timestamp_ns)},
      {"lastIioTimestampNs", std::to_string(batch->last_iio_timestamp_ns)},
      {"quality", sound_status_json(batch->quality)}};
  if (samples) result["samples"] = batch->samples;
  return result;
}
Json attributes_json(const AttributeObservations &values, const AttributeProfile &profile) {
  Json result = Json::object();
  for (const auto &known : all_attribute_specs()) {
    const auto supported = profile.find(known.first);
    const auto &spec = supported == profile.end() ? known.second : supported->second;
    const auto observed = values.find(known.first);
    const auto *value = supported != profile.end() && observed != values.end() ? &observed->second : nullptr;
    result[known.first] = {{"supported", supported != profile.end()},
        {"access", attribute_access_name(spec.access)}, {"readPolicy", attribute_read_policy_name(spec.read_policy)},
        {"required", spec.required}, {"present", value && value->present ? Json(*value->present) : Json(nullptr)},
        {"value", value && value->text ? Json(*value->text) : Json(nullptr)},
        {"at", value && !value->read_at.empty() ? Json(value->read_at) : Json(nullptr)},
        {"error", value && value->error ? error_json(*value->error) : Json(nullptr)}};
  }
  return result;
}
Json feature_json(const Config &config, const DeviceObservation &device, bool detailed) {
  const auto &feature = device.feature;
  Json values = Json::object();
  const bool fresh = device.has_fresh_features(config.stale_after_ms);
  for (const auto &entry : feature.measurements) {
    const auto &measurement = entry.second;
    Json item{{"value", nullptr}, {"unit", nullptr}, {"at", feature.estimated_sample_at}};
    if (fresh && measurement.quantity) {
      item["value"] = measurement.quantity->output_value;
      item["unit"] = unit_symbol(measurement.quantity->output_unit);
    }
    if (detailed) {
      item["raw"] = measurement.raw ? Json(*measurement.raw) : Json(nullptr);
      item["scale"] = measurement.scale ? Json(*measurement.scale) : Json(nullptr);
      item["offset"] = measurement.offset ? Json(*measurement.offset) : Json(nullptr);
      item["iioValue"] = measurement.quantity ? Json(measurement.quantity->iio_value) : Json(nullptr);
      item["iioUnit"] = measurement.quantity ? Json(unit_symbol(measurement.quantity->iio_unit)) : Json(nullptr);
      item["error"] = measurement.error ? error_json(*measurement.error) : Json(nullptr);
    }
    values[entry.first] = std::move(item);
  }
  return {{"at", feature.estimated_sample_at}, {"sampleAgeMs", feature.sample_age_ms ? Json(*feature.sample_age_ms) : Json(nullptr)},
      {"fresh", fresh}, {"coherent", false}, {"values", std::move(values)}, {"report", report_json(feature.report)}};
}
// model 是已校验的配置型号，如 "xyzs"；不是 IIO 的 name 或稳定设备 ID。
Json device_capabilities(const Config &config, const DeviceObservation &device, const std::string &model, bool sound_supported) {
  const bool raw_supported = model_supports_role(model, DeviceRole::raw);
  const auto sound_error = sound_start_error(device, config, sound_supported);
  return {{"featureObservation", {{"supported", true}, {"available", device.mapping.has_value()},
          {"reason", device.mapping ? "" : "device_missing"}}},
      {"soundCapture", {{"supported", sound_supported}, {"available", !sound_error}, {"reason", sound_error ? sound_error->code : ""}}},
      {"rawCapture", {{"supported", raw_supported},
          {"available", false}, {"reason", "service_not_implemented"}}}};
}
Json device_json(const Config &config, std::size_t index, const DeviceObservation &device, bool detailed) {
  const auto &sensor = config.sensors.at(index);
  const bool sound_supported = model_supports_role(sensor.model, DeviceRole::sound);
  Json result{{"id", sensor.id}, {"name", sensor.name}, {"port", sensor.port}, {"model", sensor.model},
      {"revision", sensor.revision}, {"deviceGeneration", device.device_generation},
      {"receivedAt", device.received_at}, {"online", device.online},
      {"desiredConfiguration", {{"baudRate", sensor.baud_rate}, {"samplingFrequency", sensor.sample_rate_hz}}},
      {"mapping", device.mapping ? mapping_json(*device.mapping) : Json(nullptr)},
      {"acquisition", acquisition_json(device.acquisition)}, {"feature", feature_json(config, device, detailed)},
      {"sound", {{"supported", sound_supported}, {"status", sound_status_json(device.sound.status)},
          {"batch", batch_json(device.sound.batch, detailed)}, {"busy", device.sound.busy},
          {"waitingCleanup", device.sound.waiting_cleanup}, {"cleanupRequired", device.sound.cleanup_required}}},
      {"deviceCapabilities", device_capabilities(config, device, sensor.model, sound_supported)}};
  result["error"] = device.error ? error_json(*device.error) : Json(nullptr);
  if (detailed) {
    result["attributes"] = attributes_json(device.properties, attributes_for_model(sensor.model));
    result["serviceCapabilities"] = service_capabilities(config.enable_sound_capture);
  }
  return result;
}
} // namespace

nlohmann::json error_json(const Error &error) {
  return {{"code", error.code}, {"message", error.message}, {"errno", error.system_errno}};
}
nlohmann::json mapping_json(const DeviceMapping &mapping) {
  nlohmann::json result{{"parent", mapping.parent}, {"model", mapping.model},
      {"featureDevice", path_json(mapping.feature_path)}, {"rawDevice", path_json(mapping.raw_path)},
      {"soundDevice", path_json(mapping.sound_path)}};
  if (mapping.error) result["error"] = error_json(*mapping.error);
  return result;
}
nlohmann::json snapshot_json(const Config &config, const std::vector<DeviceObservation> &observations) {
  Json sensors = Json::array();
  for (std::size_t index = 0; index < config.sensors.size(); ++index)
    sensors.push_back(device_json(config, index, observations.at(index), false));
  return {{"sensors", std::move(sensors)}, {"updatedAt", utc_now()},
      {"serviceCapabilities", service_capabilities(config.enable_sound_capture)}};
}
nlohmann::json telemetry_json(const Config &config, std::size_t index, const DeviceObservation &observation) {
  return device_json(config, index, observation, true);
}
nlohmann::json sound_operation_json(const SoundOperation &operation) {
  Json result{{"id", operation.id}, {"sensorId", operation.sensor_id}, {"key", operation.request.attribute_key},
      {"value", operation.request.requested_value}, {"state", operation.state}, {"message", operation.message},
      {"submittedAt", operation.submitted_at}, {"clientRequestId", operation.request.client_request_id},
      {"expectedRevision", operation.request.expected_revision},
      {"expectedDeviceGeneration", operation.request.expected_device_generation}, {"report", report_json(operation.report)}};
  if (!operation.batch_id.empty()) result["batchId"] = operation.batch_id;
  return result;
}
} // namespace edgesense
