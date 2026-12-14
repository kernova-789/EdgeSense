#pragma once
#include "domain/operation.hpp"
#include "domain/waveform.hpp"
namespace edgesense {

// 单通道读数；换算失败时仍可保留已取得的原始证据。
// 通道时间统一使用所属 FeatureObservation::estimated_sample_at，不在每个通道重复存储。
struct Measurement {
  std::optional<std::int64_t> raw;    // 已解析的原始整数，允许负温度。
  std::optional<double> scale;        // 原始值到 IIO 单位的缩放比例。
  std::optional<double> offset;       // 先加偏移再缩放；当前属性缺失时按 0。
  std::optional<Quantity> quantity;   // 检查与换算成功后的物理量。
  std::optional<Error> error;         // 本通道读取、解析或换算的问题。
};

// 特征缓存观察或单次特征刷新结果；并不声明同轮硬件采样或特征 Buffer 帧。
struct FeatureObservation {
  std::map<std::string, Measurement> measurements; // 键是通道业务名，例 "temp"、"accel_x_rms"；不是 "in_temp_raw"；值保留该通道读数和错误。
  std::optional<std::uint64_t> sample_age_ms;
  std::string estimated_sample_at; // 按样本年龄估算的 UTC，例 "2026-11-16T03:20:09Z"；年龄无效时为空；自动计算，不是 IIO 源时间戳。
  std::optional<std::int64_t> estimated_sample_utc_us; // 估算采样时刻的 Unix UTC 微秒，供历史入库精确对齐。
  std::chrono::steady_clock::time_point age_observed_at{};
  OperationReport report;
  bool busy = false;
  CaptureAvailability capture{true, Error{"initializing", "等待设备就绪"}};
};

struct FeatureCaptureOutcome {
  std::optional<FeatureObservation> feature;
  OperationReport report;
};

// 设备聚合边界：并列组合各路线结果，公共读取层不依赖此类型。
struct DeviceObservation {
  std::optional<DeviceMapping> mapping;
  AttributeObservations properties;
  std::optional<AcquisitionSnapshot> acquisition;
  std::string verified_device_identity; // 本轮末复核的多行物理端点指纹（含父路径、型号及各角色目录 dev:ino），例 "/sys/.../serial0-0\nxyzs\n/sys/.../iio:device0:21:1042\n..."；仅供内部识别重连。
  std::string device_generation; // Collector 生成，格式 device-运行号-设备下标-代次，例 "device-314159265-0-1"；身份未知为空，不手工编造。
  bool online = false;
  std::optional<Error> error;
  std::optional<Error> control_attribute_error; // 整轮控制属性读回失败。已有读数仍保留原时间。
  std::string received_at; // 后端观察/初始化标记的 UTC，例 "2026-11-16T03:20:10Z"；由服务填充，不等于各通道的采样时刻。
  FeatureObservation feature;
  WaveformObservation raw;
  WaveformObservation sound;
  bool configuration_busy = false;
  CaptureAvailability configuration{true, Error{"initializing", "等待设备就绪"}};
  CaptureAvailability firmware_update{false, Error{"firmware_update_disabled", "OTA 固件升级尚未开放"}};

  WaveformObservation &waveform(DeviceRole role);
  const WaveformObservation &waveform(DeviceRole role) const;

  std::optional<Error> acquisition_error() const;
  bool has_fresh_features(int stale_after_ms) const;
  bool has_ready_features(int stale_after_ms) const;
  bool has_fresh_waveform(DeviceRole role, int stale_after_ms) const;
};
} // namespace edgesense
