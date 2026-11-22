#pragma once

#include "domain/units.hpp"
#include <string>
#include <vector>

namespace edgesense {

// 通道描述只说明属性名称及换算单位，不访问设备。
struct FeatureChannelSpec {
  std::string channel_name; // 型号表中的通道基本名，如 "temp"、"accel_x_rms"；读取器拼成 in_<此名>_raw，不填完整属性键。
  Unit iio_unit;         // 应用 scale/offset 后的 IIO 单位。
  Unit output_unit;      // 后端需要的单位。
  bool has_scale = true; // 位字段等无 _scale 属性时设为 false。
};

// 各型号独立定义通道；返回的公共描述表在程序运行期间保持有效。
// model_name 仅 "xyz" 或 "xyzs"，例 "xyzs"；不填传感器 ID 或 "ssf_mems_xyzs"。
const std::vector<FeatureChannelSpec> &feature_channels_for_model(const std::string &model_name);

} // namespace edgesense
