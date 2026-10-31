#pragma once

#include "domain/types.hpp"

namespace edgesense {

// 通道描述只说明属性名称及换算单位，不访问设备。
struct Channel {
  std::string channel_name; // 通道名称：属性名去掉 in_ 前缀和 _raw 后缀，如 temp、accel_x_rms。
  Unit iio_unit;         // 应用 scale/offset 后的 IIO 单位。
  Unit output_unit;      // 后端需要的单位。
  bool has_scale = true; // 位字段等无 _scale 属性时设为 false。
};

// 各型号独立定义通道；返回的公共描述表在程序运行期间保持有效。
const std::vector<Channel> &channels_for_model(const std::string &model_name);

} // namespace edgesense
