#include "sensor/models/channels.hpp"

namespace edgesense {

std::vector<Channel> xyz_channels() {
  std::vector<Channel> channel_list{{"temp", Unit::milli_celsius, Unit::celsius}};
  for (const char axis : std::string("xyz")) {
    append_common_axis_channels(channel_list, axis);
    const std::string axis_name(1, axis);
    channel_list.push_back({"distance_" + axis_name + "_peak_to_peak",
                            Unit::distance, Unit::micrometres});
  }
  return channel_list;
}

} // namespace edgesense
