#pragma once
#include "domain/feature.hpp"
#include "domain/sound.hpp"
namespace edgesense {
// 设备聚合边界：并列组合各路线结果，公共读取层不依赖此类型。
struct DeviceObservation {
  std::optional<DeviceMapping> mapping;
  AttributeObservations properties;
  std::optional<AcquisitionSnapshot> acquisition;
  std::string device_generation;
  bool online = false;
  std::optional<Error> error;
  std::string received_at;
  FeatureObservation feature;
  SoundObservation sound;
};
} // namespace edgesense
