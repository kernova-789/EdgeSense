#include "common/support.hpp"
#include "api/serialization.hpp"
#include "sensor/catalog/catalog.hpp"
#include "domain/types.hpp"
#include <algorithm>
#include <sstream>

namespace edgesense {
namespace {
using Json = nlohmann::json;

Json path_json(const std::filesystem::path &path) {
  return path.empty() ? Json(nullptr) : Json(path.string());
}

Json service_capabilities(const CollectionConfig &config, bool history_storage) {
  return {{"readOnly", !config.writable()}, {"featureObservation", true},
          {"featureCapture", config.enable_feature_capture},
          {"soundCapture", config.enable_sound_capture},
          {"rawCapture", config.enable_raw_capture},
          {"configuration", config.enable_configuration},
          {"historyStorage", history_storage},
          {"firmwareUpdate", false}};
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
      {"kind", operation_kind_name(report.kind)},
      {"phase", operation_phase_name(report.phase)}, {"startedAt", report.started_at},
      {"finishedAt", report.finished_at}, {"beforeState", acquisition_json(report.before_state)},
      {"afterState", acquisition_json(report.after_state)}, {"cleanupRequired", report.cleanup_required},
      {"cleanupErrors", Json::array()}};
  result["error"] = report.error ? error_json(*report.error) : Json(nullptr);
  for (const auto &error : report.cleanup_errors) result["cleanupErrors"].push_back(error_json(error));
  if (!report.readback.empty()) {
    result["readback"] = Json::object();
    for (const auto &[key, value] : report.readback)
      result["readback"][key] = {{"value", value.value}, {"at", value.at}};
  }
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

Json waveform_history_json(const std::optional<WaveformHistory> &history) {
  if (!history) return nullptr;
  Json entries = Json::array();
  for (const auto &entry : history->entries) {
    auto item = waveform_status_json(entry.result);
    item.erase("activeId");
    item["sequence"] = std::to_string(entry.sequence);
    entries.push_back(std::move(item));
  }
  return {{"firstSequence", std::to_string(history->first_sequence)},
          {"lastSequence", std::to_string(history->last_sequence)},
          {"entries", std::move(entries)}};
}

Json batch_json(const std::shared_ptr<const WaveformBatch> &batch, bool samples) {
  if (!batch) return nullptr;
  Json result{{"id", batch->id}, {"operationId", batch->operation_id},
      {"source", waveform_source_name(batch->source)},
      {"revision", batch->revision},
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

// 从已观察的动态属性表提取结构化配置与可选项摘要，方便前端直接渲染配置面板。
Json configuration_json(const SensorConfig &sensor, const AttributeObservations &values) {
  const auto read_string = [&](const std::string &key) -> std::optional<std::string> {
    const auto it = values.find(key);
    if (it == values.end() || it->second.error || !it->second.text) return std::nullopt;
    return *it->second.text;
  };
  const auto string_json = [&](const std::string &key) -> Json {
    const auto val = read_string(key);
    return val ? Json(*val) : Json(nullptr);
  };
  const auto integer_json = [&](const std::string &key) -> Json {
    const auto val = read_string(key);
    if (!val) return nullptr;
    const auto parsed = parse_integer(*val);
    return parsed ? Json(*parsed.data) : Json(nullptr);
  };
  const auto decimal_json = [&](const std::string &key) -> Json {
    const auto val = read_string(key);
    if (!val) return nullptr;
    const auto parsed = parse_decimal(*val);
    return parsed ? Json(*parsed.data) : Json(nullptr);
  };
  const auto bool_flag_json = [&](const std::string &key) -> Json {
    const auto val = read_string(key);
    if (!val || (*val != "0" && *val != "1")) return nullptr;
    return *val == "1";
  };
  const auto split_strings = [](const std::string &text) {
    Json arr = Json::array();
    std::istringstream stream(text);
    for (std::string token; stream >> token;) arr.push_back(token);
    return arr;
  };
  const auto split_integers = [](const std::string &text) {
    Json arr = Json::array();
    std::istringstream stream(text);
    for (std::string token; stream >> token;) {
      if (const auto parsed = parse_integer(token)) arr.push_back(*parsed.data);
    }
    return arr;
  };

  Json available_modes = Json::array();
  if (const auto text = read_string("feature/sensor_acquisition_mode_available")) {
    available_modes = split_strings(*text);
  } else {
    for (const char *mode : acquisition_modes())
      if (model_supports_mode(sensor.model, mode)) available_modes.push_back(mode);
  }

  Json available_raw_samples = Json::array();
  if (const auto text = read_string("feature/sensor_raw_batch_samples_available")) {
    available_raw_samples = split_integers(*text);
  } else {
    const auto limit = model_max_raw_samples(sensor.model);
    for (std::size_t count = 1024; count <= limit; count *= 2)
      available_raw_samples.push_back(count);
  }

  Json available_bauds = Json::array();
  if (const auto text = read_string("feature/sensor_baudrate_available")) {
    available_bauds = split_integers(*text);
  } else {
    for (const auto baud : supported_baudrates()) available_bauds.push_back(baud);
  }

  Json available_rates = Json::array();
  const auto &freqs = sampling_frequencies_hz();
  if (const auto text = read_string("feature/sensor_sampling_rate_index_available")) {
    std::istringstream stream(*text);
    for (std::string token; stream >> token;) {
      const auto parsed = parse_integer(token);
      if (parsed && *parsed.data >= 0 && static_cast<std::size_t>(*parsed.data) < freqs.size()) {
        const auto idx = static_cast<std::size_t>(*parsed.data);
        available_rates.push_back({{"index", idx}, {"frequencyHz", freqs[idx]}});
      }
    }
  } else {
    for (std::size_t idx = 0; idx < freqs.size(); ++idx)
      available_rates.push_back({{"index", idx}, {"frequencyHz", freqs[idx]}});
  }

  Json available_lengths = Json::array();
  const auto &lengths = sampling_lengths_samples();
  for (std::size_t idx = 0; idx < lengths.size(); ++idx)
    available_lengths.push_back({{"index", idx}, {"samples", lengths[idx]}});

  Json available_poll_modes = Json::array();
  if (const auto text = read_string("feature/sensor_poll_mode_available")) {
    available_poll_modes = split_strings(*text);
  } else {
    for (const char *mode : poll_modes()) available_poll_modes.push_back(mode);
  }

  const bool sound_supported = model_supports_role(sensor.model, DeviceRole::sound);
  Json feature_enable_obj{{"supported", model_supports_feature_enable(sensor.model)},
                          {"mask", nullptr}, {"flags", nullptr}};
  if (model_supports_feature_enable(sensor.model)) {
    feature_enable_obj["range"] = {{"min", 0}, {"max", max_feature_enable_mask}};
    Json flags = Json::object();
    const auto mask_text = read_string("feature/sensor_feature_enable");
    std::optional<std::uint32_t> mask_val;
    if (mask_text) {
      if (const auto parsed = parse_integer(*mask_text); parsed && *parsed.data >= 0 &&
          *parsed.data <= max_feature_enable_mask) {
        mask_val = static_cast<std::uint32_t>(*parsed.data);
        feature_enable_obj["mask"] = *mask_val;
      }
    }
    for (const auto &bit : feature_enable_bits())
      flags[bit.name] = mask_val ? Json((*mask_val & bit.mask) != 0) : Json(nullptr);
    feature_enable_obj["flags"] = std::move(flags);
  }

  Json available_clocks = Json::array();
  for (const char *clock : supported_timestamp_clocks()) available_clocks.push_back(clock);

  return {
      {"schedule", {
          {"mode", string_json("feature/sensor_acquisition_mode")},
          {"availableModes", std::move(available_modes)},
          {"durationRangeMs", {{"min", min_window_duration_ms}, {"max", max_window_duration_ms}}},
          {"routes", {
              {"feature", {{"supported", true},
                           {"alternatingEnabled", bool_flag_json("feature/sensor_alternating_feature_en")},
                           {"durationMs", integer_json("feature/sensor_feature_duration_ms")}}},
              {"raw", {{"supported", true},
                       {"alternatingEnabled", bool_flag_json("feature/sensor_alternating_raw_en")},
                       {"durationMs", integer_json("feature/sensor_raw_duration_ms")}}},
              {"sound", {{"supported", sound_supported},
                         {"alternatingEnabled", sound_supported ? bool_flag_json("feature/sensor_alternating_sound_en") : Json(nullptr)},
                         {"durationMs", sound_supported ? integer_json("feature/sensor_sound_duration_ms") : Json(nullptr)}}}
          }},
          {"rawBatchSamples", integer_json("feature/sensor_raw_batch_samples")},
          {"availableRawBatchSamples", std::move(available_raw_samples)}
      }},
      {"poll", {
          {"mode", string_json("feature/sensor_poll_mode")},
          {"availableModes", std::move(available_poll_modes)},
          {"effectiveIntervalMs", integer_json("feature/sensor_poll_interval_ms")},
          {"fixedIntervalMs", integer_json("feature/sensor_poll_fixed_interval_ms")},
          {"minIntervalMs", integer_json("feature/sensor_poll_min_interval_ms")},
          {"maxIntervalMs", integer_json("feature/sensor_poll_max_interval_ms")},
          {"intervalRangeMs", {{"min", min_poll_interval_ms}, {"max", max_poll_interval_ms}}}
      }},
      {"sensor", {
          {"baudrate", integer_json("feature/sensor_baudrate")},
          {"availableBaudrates", std::move(available_bauds)},
          {"samplingRateIndex", integer_json("feature/sensor_sampling_rate_index")},
          {"samplingFrequencyHz", decimal_json("feature/sensor_sampling_frequency")},
          {"availableSamplingRates", std::move(available_rates)},
          {"samplingLengthIndex", integer_json("feature/sensor_sampling_length_index")},
          {"availableSamplingLengths", std::move(available_lengths)},
          {"featureEnable", std::move(feature_enable_obj)},
          {"parameterSwitch", string_json("feature/sensor_parameter_switch")},
          {"firmwareVersion", integer_json("feature/sensor_firmware_version")}
      }},
      {"clocks", {
          {"availableClocks", std::move(available_clocks)},
          {"feature", string_json("feature/current_timestamp_clock")},
          {"raw", string_json("raw/current_timestamp_clock")},
          {"sound", sound_supported ? string_json("sound/current_timestamp_clock") : Json(nullptr)}
      }}
  };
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
  return {{"at", feature.estimated_sample_at},
      {"sampleAgeMs", feature.sample_age_ms ? Json(*feature.sample_age_ms) : Json(nullptr)},
      {"fresh", fresh}, {"coherent", false}, {"busy", feature.busy},
      {"values", std::move(values)}, {"report", report_json(feature.report)}};
}

Json capability_json(const CaptureAvailability &capture) {
  return {{"supported", capture.supported}, {"available", !capture.unavailable},
      {"reason", capture.unavailable ? capture.unavailable->code : ""}};
}

Json waveform_json(const WaveformObservation &waveform, bool detailed) {
  Json result{{"supported", waveform.capture.supported},
      {"status", waveform_status_json(waveform.status)},
      {"manualStatus", waveform_status_json(waveform.manual_status)},
      {"batch", batch_json(waveform.batch, detailed)},
      {"busy", waveform.busy},
      {"streaming", waveform.streaming},
      {"streamError", waveform.stream_error ? error_json(*waveform.stream_error) : Json(nullptr)},
      {"waitingCleanup", waveform.waiting_cleanup},
      {"cleanupRequired", waveform.cleanup_required}};
  if (detailed) result["history"] = waveform_history_json(waveform.history);
  return result;
}

Json device_capabilities(const DeviceObservation &device) {
  return {{"featureObservation", {{"supported", true}, {"available", device.mapping.has_value()},
          {"reason", device.mapping ? "" : "device_missing"}}},
      {"featureCapture", capability_json(device.feature.capture)},
      {"rawCapture", capability_json(device.raw.capture)},
      {"soundCapture", capability_json(device.sound.capture)},
      {"configuration", capability_json(device.configuration)},
      {"firmwareUpdate", capability_json(device.firmware_update)}};
}

Json device_json(const CollectionConfig &config, std::size_t index, const DeviceObservation &device,
                 bool detailed, bool history_storage) {
  const auto &sensor = config.sensors.at(index);
  Json result{{"id", sensor.id}, {"name", sensor.name}, {"port", sensor.port}, {"model", sensor.model},
      {"revision", sensor.revision}, {"deviceGeneration", device.device_generation},
      {"receivedAt", device.received_at}, {"online", device.online},
      {"mapping", device.mapping ? mapping_json(*device.mapping) : Json(nullptr)},
      {"acquisition", acquisition_json(device.acquisition)}, {"feature", feature_json(config, device, detailed)},
      {"raw", waveform_json(device.raw, detailed)}, {"sound", waveform_json(device.sound, detailed)},
      {"configurationBusy", device.configuration_busy},
      {"deviceCapabilities", device_capabilities(device)}};
  result["validForMs"] = config.stale_after_ms;
  const auto read_number = [&](const std::string &key) -> Json {
    const auto found = device.properties.find(key);
    if (found == device.properties.end() || found->second.error || !found->second.text) return nullptr;
    const auto parsed = parse_decimal(*found->second.text);
    return parsed ? Json(*parsed.data) : Json(nullptr);
  };
  result["baudRate"] = read_number("feature/sensor_baudrate");
  result["sampleRate"] = read_number("feature/sensor_sampling_frequency");
  result["error"] = device.error ? error_json(*device.error) : Json(nullptr);
  if (detailed) {
    result["configuration"] = configuration_json(sensor, device.properties);
    result["attributes"] = attributes_json(device.properties, attributes_for_model(sensor.model));
    result["controlAttributeError"] = device.control_attribute_error ?
        error_json(*device.control_attribute_error) : Json(nullptr);
    result["serviceCapabilities"] = service_capabilities(config, history_storage);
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

nlohmann::json snapshot_json(const CollectionConfig &config, const std::vector<DeviceObservation> &observations,
                             bool history_storage) {
  Json sensors = Json::array();
  for (std::size_t index = 0; index < config.sensors.size(); ++index)
    sensors.push_back(device_json(config, index, observations.at(index), false, history_storage));
  return {{"sensors", std::move(sensors)}, {"updatedAt", utc_now()},
      {"serviceCapabilities", service_capabilities(config, history_storage)}};
}

nlohmann::json telemetry_json(const CollectionConfig &config, std::size_t index,
                              const DeviceObservation &observation, bool history_storage) {
  return device_json(config, index, observation, true, history_storage);
}

nlohmann::json operation_json(const DeviceOperation &operation) {
  Json result{{"id", operation.id}, {"sensorId", operation.sensor_id},
      {"kind", operation_kind_name(operation.report.kind)},
      {"key", operation.request.attribute_key},
      {"value", operation.request.requested_value}, {"state", operation.state}, {"message", operation.message},
      {"submittedAt", operation.submitted_at}, {"clientRequestId", operation.request.client_request_id},
      {"expectedRevision", operation.request.expected_revision},
      {"expectedDeviceGeneration", operation.request.expected_device_generation}, {"report", report_json(operation.report)}};
  if (!operation.request.settings.empty()) result["settings"] = operation.request.settings;
  if (!operation.batch_id.empty()) result["batchId"] = operation.batch_id;
  return result;
}
} // namespace edgesense
