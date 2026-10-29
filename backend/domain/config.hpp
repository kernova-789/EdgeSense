#pragma once

#include "domain/types.hpp"

namespace edgesense {
// 加载并校验配置，失败抛异常给 main；不读取或修改硬件参数。
Config load_config(const std::filesystem::path &config_path);
} // namespace edgesense
