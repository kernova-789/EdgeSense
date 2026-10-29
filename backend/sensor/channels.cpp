#include "sensor/channels.hpp"

#include "sensor/models/channels.hpp"

namespace edgesense {

void append_common_axis_channels(std::vector<Channel> &channel_list, char axis) {
  const std::string axis_name(1, axis);
  for (const auto *feature_kind : {"rms", "peak", "peak_to_peak"})
    channel_list.push_back({"accel_" + axis_name + "_" + feature_kind,
                            Unit::acceleration, Unit::acceleration});
  channel_list.push_back({"velocity_" + axis_name + "_rms",
                          Unit::velocity, Unit::millimetres_per_second});
  channel_list.push_back({"index_" + axis_name + "_kurtosis",
                          Unit::dimensionless, Unit::dimensionless});
}

const std::vector<Channel> &channels_for_model(const std::string &model_name) {
  // 统一登记型号与通道表；采集流程不再包含型号专属分支。
  static const std::map<std::string, std::vector<Channel>> channel_tables{
      {"xyz", xyz_channels()},
      {"xyzs", xyzs_channels()}
  };
  return channel_tables.at(model_name);
}

} // namespace edgesense
