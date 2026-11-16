#pragma once
#include "domain/feature.hpp"
#include "domain/sound.hpp"
namespace edgesense {
// 设备聚合边界：并列组合各路线结果，公共读取层不依赖此类型。
struct DeviceObservation {
  std::optional<DeviceMapping> mapping;
  AttributeObservations properties;
  std::optional<AcquisitionSnapshot> acquisition;
  std::string device_generation; // Collector 生成，格式 device-运行号-设备下标-代次，例 "device-314159265-0-1"；身份未知为空，不手工编造。
  bool online = false;
  std::optional<Error> error;
  std::string received_at; // 后端观察/初始化标记的 UTC，例 "2026-11-16T03:20:10Z"；由服务填充，不等于各通道的采样时刻。
  FeatureObservation feature;
  SoundObservation sound;
};
} // namespace edgesense
