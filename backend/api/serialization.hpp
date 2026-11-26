#pragma once

#include "domain/observation.hpp"
#include <nlohmann/json.hpp>

namespace edgesense {
// 本文件只做领域数据 → API JSON，不在序列化时读取 sysfs。
// 输出稳定错误码、说明和系统 errno。
nlohmann::json error_json(const Error &error);
// 输出发现到的物理父路径、型号及三个角色路径。
nlohmann::json mapping_json(const DeviceMapping &mapping);
// 输出首页摘要，不携带波形样本；观察数组与配置顺序必须一致。
nlohmann::json snapshot_json(const CollectionConfig &config, const std::vector<DeviceObservation> &observations,
                             bool history_storage = false);
// index 用于取得该观察值对应的稳定 ID、型号和配置修订。
nlohmann::json telemetry_json(const CollectionConfig &config, std::size_t index,
                              const DeviceObservation &observation, bool history_storage = false);
// 输出一次波形任务的进度、失败原因和独立采集证据。
nlohmann::json operation_json(const DeviceOperation &operation);
} // namespace edgesense
