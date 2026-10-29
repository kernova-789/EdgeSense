#pragma once

#include "domain/types.hpp"
#include <nlohmann/json.hpp>

namespace edgesense {
// 领域数据 → API JSON；只处理传入数据，不在请求中读取 sysfs。
nlohmann::json error_json(const Error &error);
nlohmann::json mapping_json(const DeviceMapping &mapping);
// observations 的数量与顺序必须对应 config.sensors。
nlohmann::json snapshot_json(const Config &config, const std::vector<Observation> &observations);
// index 用于取得该观察值对应的稳定 ID、型号和配置修订。
nlohmann::json telemetry_json(const Config &config, std::size_t index, const Observation &observation);
// 在线、无整体错误且“驱动样本年龄 + 缓存经过时间”未达阈值才算新鲜。
bool observation_fresh(const Config &config, const Observation &observation);
} // namespace edgesense
