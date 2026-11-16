#include "sensor/models/channels.hpp"
#include "sensor/models/attributes.hpp"

namespace edgesense {

// 构建 XYZ 的温度、共用单轴特征和位移通道。
std::vector<Channel> xyz_channels() {
  std::vector<Channel> channel_list{{"temp", Unit::milli_celsius, Unit::celsius}};
  for (const char axis : std::string("xyz")) {
    append_common_axis_channels(channel_list, axis);
    // 轴名字符串仅 "x"/"y"/"z"，如 "x"；用来组合位移或通道属性名，不带 in_ 前缀。
    const std::string axis_name(1, axis);
    channel_list.push_back({"distance_" + axis_name + "_peak_to_peak",
                            Unit::distance, Unit::micrometres});
  }
  return channel_list;
}

// XYZ 使用公共属性描述，不声明 XYZS 专有声音/升级入口。
std::vector<AttributeSpec> xyz_attributes() {
  std::vector<AttributeSpec> attribute_list;
  append_common_attribute_specs(attribute_list, xyz_channels());
  return attribute_list;
}

} // namespace edgesense
