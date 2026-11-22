#pragma once

#include "domain/observation.hpp"

namespace edgesense {

std::optional<Error> sound_device_error(const DeviceObservation &device);
// 查询立即启动的可用性。任务提交还单独校验请求和队列容量。
std::optional<Error> sound_start_error(const DeviceObservation &device, const Config &config, bool model_supports_sound);

} // namespace edgesense
