#pragma once

#include "domain/observation.hpp"
#include <edgesense_replay/signal.hpp>
#include <edgesense_replay/types.hpp>

namespace edgesense {

struct PreparedStorageBatch {
  edgesense::replay::BatchKey key;
  std::vector<edgesense::replay::Record> records;
  std::size_t estimated_bytes = 0;
};

// O(1) 估算特征批次入队字节开销；无有效已确认物理量通道时返回 nullopt。
// device_generation 例 "device-9a3f01c8-0-1"；batch_token 为去重批次令牌，例周期 "device-9a3f01c8-0-1-auto-1" 或手动任务 ID "feature-9a3f01c8-0-1"。
std::optional<std::size_t> estimate_feature_batch_bytes(
    const SensorConfig &sensor,
    const FeatureObservation &feature,
    const std::string &device_generation,
    const std::string &batch_token);

// O(1) 估算波形批次入队字节开销（不在采集线程遍历或编码样本）；参数无效时返回 nullopt。
std::optional<std::size_t> estimate_waveform_batch_bytes(
    const SensorConfig &sensor,
    DeviceRole role,
    const WaveformBatch &batch);

// 将一次已校验的特征观察或单次特征刷新映射为 Replay 标量批次（仅入库已确认物理单位的通道）。
// device_generation 例 "device-9a3f01c8-0-1"；batch_token 例 "device-9a3f01c8-0-1-auto-1" 或手动任务 ID "feature-9a3f01c8-0-1"。
std::optional<PreparedStorageBatch> map_feature_observation(
    const SensorConfig &sensor,
    const FeatureObservation &feature,
    const std::string &device_generation,
    const std::string &batch_token,
    bool manual_capture,
    std::int64_t created_at_us = utc_now_us());

// 将完整振动（三轴 s16le + 标定比例）或声音（单声道 s32le）波形批次映射为 Replay 波形块记录。
std::optional<PreparedStorageBatch> map_waveform_batch(
    const SensorConfig &sensor,
    DeviceRole role,
    const WaveformBatch &batch,
    std::int64_t created_at_us = utc_now_us());

} // namespace edgesense
