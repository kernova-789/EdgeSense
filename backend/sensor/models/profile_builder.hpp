#pragma once

#include "sensor/iio/attributes.hpp"
#include "sensor/models/channels.hpp"

namespace edgesense {

std::vector<AttributeSpec> xyz_attributes(); // 构建 XYZ 的完整属性清单。
std::vector<AttributeSpec> xyzs_attributes(); // 构建 XYZS 的完整属性清单。

// 追加公共状态、通道属性以及 feature/raw 扫描元数据。
void append_common_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                   const std::vector<FeatureChannelSpec> &channel_list);
// 追加某角色的 name、时钟和 buffer 状态属性。
// device_role 仅 "feature"/"raw"/"sound"，例 "raw"；生成 raw/name、raw/buffer/enable 等完整键。
void append_buffer_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                   const std::string &device_role);
// 追加一个扫描字段的开关、顺序和编码描述。
// device_role 如 "sound"；channel_base 如 "in_count0_sound"，不含 scan_elements/ 或 _type 等后缀。
void append_scan_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                 const std::string &device_role,
                                 const std::string &channel_base);

std::vector<FeatureChannelSpec> xyz_channels(); // 构建 XYZ 的测量通道和单位约定。
std::vector<FeatureChannelSpec> xyzs_channels(); // 构建 XYZS 的测量通道和单位约定。

// 两款型号共有的单轴特征；型号专属通道由各自函数追加。
void append_common_axis_channels(std::vector<FeatureChannelSpec> &channel_list, char axis);

} // namespace edgesense
