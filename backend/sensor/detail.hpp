#pragma once

#include "domain/observation.hpp"
#include <atomic>

namespace edgesense {

class AttributeReader;
class AttributeCache;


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

FeatureObservation observe_features(AttributeReader &reader,
    const std::vector<FeatureChannelSpec> &channels, bool online, int stale_after_ms,
    const Result<AcquisitionSnapshot> &initial_state);
Result<Quantity> convert_feature_value(double raw_value, double scale_factor, double offset_value,
    Unit iio_unit, Unit output_unit);


struct WaveformField {
  const char *name;
  unsigned bits;
  bool is_signed;
};

struct WaveformRoute {
  DeviceRole role;
  const char *trigger;
  const char *alternating_enable;
  const char *status;
  const char *manual_status;
  const char *history;
  std::vector<WaveformField> fields; // 驱动 _index 顺序，末尾五项为公共波形元字段。
};

const WaveformRoute &waveform_route(DeviceRole role);

DeviceObservation observe_sensor(const std::filesystem::path &iio_root, const SensorConfig &config,
    int stale_after_ms, AttributeCache *cache = nullptr);

std::optional<std::pair<std::string, DeviceRole>> match_iio_device(const std::string &name);
} // namespace edgesense
