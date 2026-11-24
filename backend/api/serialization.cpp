#include "common/support.hpp"
#include "api/serialization.hpp"
#include "sensor/catalog.hpp"
#include "domain/types.hpp"
#include <algorithm>

namespace edgesense {
namespace {
using Json = nlohmann::json;
Json path_json(const std::filesystem::path &path) { return path.empty() ? Json(nullptr) : Json(path.string()); }
Json service_capabilities(const CollectionConfig &config) {
  return {{"readOnly", !config.waveform_capture_enabled()}, {"featureObservation", true}, {"soundCapture", config.enable_sound_capture},
      {"rawCapture", config.enable_raw_capture}, {"configuration", false}, {"firmwareUpdate", false}};
}
Json acquisition_json(const std::optional<AcquisitionSnapshot> &snapshot) {
  if (!snapshot) return nullptr;
  const auto &state = snapshot->state;
  return {{"observedAt", snapshot->observed_at}, {"connection", state.connection}, {"route", state.route},
      {"busy", state.busy}, {"manualActive", state.manual_active}, {"manualPending", state.manual_pending},
      {"idleReason", state.idle_reason}, {"requestedMode", state.requested_mode}, {"appliedMode", state.applied_mode},
      {"configVersion", state.config_version}, {"appliedConfigVersion", state.applied_config_version},
      {"configPending", state.config_pending()}, {"featureValid", state.feature_valid}};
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
Json waveform_status_json(const std::optional<WaveformStatus> &status) {
  if (!status) return nullptr;
  return {{"activeId", std::to_string(status->active_id)}, {"id", std::to_string(status->id)},
      {"source", status->source}, {"expectedSamples", status->expected_samples},
      {"publishedSamples", status->published_samples}, {"samplingRateMillihz", status->sampling_rate_millihz},
      {"packets", status->packets}, {"sequenceGaps", status->sequence_gaps}, {"crcErrors", status->crc_errors},
      {"ignoredBytes", status->ignored_bytes}, {"frameErrors", status->frame_errors},
      {"elapsedMs", status->elapsed_ms}, {"error", status->error}};
}
Json batch_json(const std::shared_ptr<const WaveformBatch> &batch, bool samples) {
  if (!batch) return nullptr;
  Json result{{"id", batch->id}, {"operationId", batch->operation_id}, {"revision", batch->revision},
      {"deviceGeneration", batch->device_generation}, {"at", batch->completed_at}, {"timeBasis", "host_completed"},
      {"sampleRate", batch->sample_rate_hz}, {"expectedSamples", batch->quality.expected_samples}, {"unit", "count"},
      {"sourceClock", batch->source_clock},
      {"firstIioTimestampNs", std::to_string(batch->first_iio_timestamp_ns)},
      {"lastIioTimestampNs", std::to_string(batch->last_iio_timestamp_ns)},
      {"quality", waveform_status_json(batch->quality)}};
  if (const auto *raw = std::get_if<VibrationSamples>(&batch->samples)) {
    result["axisOrder"] = {"x", "y", "z"};
    result["scales"] = {{"x", raw->scales[0]}, {"y", raw->scales[1]}, {"z", raw->scales[2]}};
    result["physicalUnit"] = "m/s²";
    if (samples) result["samples"] = raw->counts;
  } else if (samples) {
    result["samples"] = std::get<SoundSamples>(batch->samples);
  }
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
Json feature_json(const CollectionConfig &config, const DeviceObservation &device, bool detailed) {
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
Json waveform_capability(const CaptureAvailability &capture) {
  return {{"supported", capture.supported}, {"available", !capture.unavailable},
      {"reason", capture.unavailable ? capture.unavailable->code : ""}};
}
Json waveform_json(const WaveformObservation &waveform, bool detailed) {
  return {{"supported", waveform.capture.supported}, {"status", waveform_status_json(waveform.status)},
      {"batch", batch_json(waveform.batch, detailed)}, {"busy", waveform.busy},
      {"waitingCleanup", waveform.waiting_cleanup}, {"cleanupRequired", waveform.cleanup_required}};
}
Json device_capabilities(const DeviceObservation &device) {
  return {{"featureObservation", {{"supported", true}, {"available", device.mapping.has_value()},
          {"reason", device.mapping ? "" : "device_missing"}}},
      {"rawCapture", waveform_capability(device.raw.capture)},
      {"soundCapture", waveform_capability(device.sound.capture)}};
}
Json device_json(const CollectionConfig &config, std::size_t index, const DeviceObservation &device, bool detailed) {
  const auto &sensor = config.sensors.at(index);
  Json result{{"id", sensor.id}, {"name", sensor.name}, {"port", sensor.port}, {"model", sensor.model},
      {"revision", sensor.revision}, {"deviceGeneration", device.device_generation},
      {"receivedAt", device.received_at}, {"online", device.online},
      {"mapping", device.mapping ? mapping_json(*device.mapping) : Json(nullptr)},
      {"acquisition", acquisition_json(device.acquisition)}, {"feature", feature_json(config, device, detailed)},
      {"raw", waveform_json(device.raw, detailed)}, {"sound", waveform_json(device.sound, detailed)},
      {"deviceCapabilities", device_capabilities(device)}};
  result["error"] = device.error ? error_json(*device.error) : Json(nullptr);
  if (detailed) {
    result["attributes"] = attributes_json(device.properties, attributes_for_model(sensor.model));
    result["controlAttributeError"] = device.control_attribute_error ?
        error_json(*device.control_attribute_error) : Json(nullptr);
    result["serviceCapabilities"] = service_capabilities(config);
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
nlohmann::json snapshot_json(const CollectionConfig &config, const std::vector<DeviceObservation> &observations) {
  Json sensors = Json::array();
  for (std::size_t index = 0; index < config.sensors.size(); ++index)
    sensors.push_back(device_json(config, index, observations.at(index), false));
  return {{"sensors", std::move(sensors)}, {"updatedAt", utc_now()},
      {"serviceCapabilities", service_capabilities(config)}};
}
nlohmann::json telemetry_json(const CollectionConfig &config, std::size_t index, const DeviceObservation &observation) {
  return device_json(config, index, observation, true);
}
nlohmann::json operation_json(const DeviceOperation &operation) {
  Json result{{"id", operation.id}, {"sensorId", operation.sensor_id}, {"key", operation.request.attribute_key},
      {"value", operation.request.requested_value}, {"state", operation.state}, {"message", operation.message},
      {"submittedAt", operation.submitted_at}, {"clientRequestId", operation.request.client_request_id},
      {"expectedRevision", operation.request.expected_revision},
      {"expectedDeviceGeneration", operation.request.expected_device_generation}, {"report", report_json(operation.report)}};
  if (!operation.batch_id.empty()) result["batchId"] = operation.batch_id;
  return result;
}
} // namespace edgesense
