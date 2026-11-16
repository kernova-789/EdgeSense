#include "sensor/feature/channels.hpp"

#include "sensor/models/channels.hpp"

namespace edgesense {

// 追加指定轴的加速度、速度和峭度共用通道。
void append_common_axis_channels(std::vector<Channel> &channel_list, char axis) {
  // 将轴字符转成单字母字符串，例如 axis='x' 得到 "x"，用于生成 "accel_x_rms" 等名称。
  const std::string axis_name(1, axis);
  for (const auto *feature_kind : {"rms", "peak", "peak_to_peak"})
    channel_list.push_back({"accel_" + axis_name + "_" + feature_kind,
                            Unit::acceleration, Unit::acceleration});
  channel_list.push_back({"velocity_" + axis_name + "_rms",
                          Unit::velocity, Unit::millimetres_per_second});
  channel_list.push_back({"index_" + axis_name + "_kurtosis",
                          Unit::dimensionless, Unit::dimensionless});
}

// 查找型号通道表；表仅描述名称和单位，不执行设备访问。
// model_name 仅 "xyz"/"xyzs"，例 "xyzs"；使用未知型号会由表查询失败，不自动回退。
const std::vector<Channel> &channels_for_model(const std::string &model_name) {
  // 统一登记型号与通道表；采集流程不再包含型号专属分支。
  // 键是配置型号，如 "xyzs"；值为该型号的通道表，通道基本名如 "temp"。
  static const std::map<std::string, std::vector<Channel>> channel_tables{
      {"xyz", xyz_channels()},
      {"xyzs", xyzs_channels()}
  };
  return channel_tables.at(model_name);
}

} // namespace edgesense
