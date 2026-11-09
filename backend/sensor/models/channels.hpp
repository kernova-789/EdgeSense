#pragma once

#include "sensor/feature/channels.hpp"

namespace edgesense {

std::vector<Channel> xyz_channels(); // 构建 XYZ 的测量通道和单位约定。
std::vector<Channel> xyzs_channels(); // 构建 XYZS 的测量通道和单位约定。

// 两款型号共有的单轴特征；型号专属通道由各自函数追加。
void append_common_axis_channels(std::vector<Channel> &channel_list, char axis);

} // namespace edgesense
