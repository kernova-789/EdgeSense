#pragma once

#include "sensor/attributes.hpp"
#include "sensor/channels.hpp"

namespace edgesense {

std::vector<AttributeSpec> xyz_attributes(); // 构建 XYZ 的完整属性清单。
std::vector<AttributeSpec> xyzs_attributes(); // 构建 XYZS 的完整属性清单。

// 追加公共状态、通道属性以及 feature/raw 扫描元数据。
void append_common_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                   const std::vector<Channel> &channel_list);
// 追加某角色的 name、时钟和 buffer 状态属性。
void append_buffer_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                   const std::string &device_role);
// 追加一个扫描字段的开关、顺序和编码描述。
void append_scan_attribute_specs(std::vector<AttributeSpec> &attribute_list,
                                 const std::string &device_role,
                                 const std::string &channel_base);

} // namespace edgesense
