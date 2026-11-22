#pragma once

#include "common/result.hpp"
#include "domain/units.hpp"

namespace edgesense {

// 先算 (raw + offset) * scale 得到 IIO 值，再做已支持的同量纲转换。
// 数值、单位或计算结果无效时返回 error，不读取设备或判断新鲜度。
Result<Quantity> convert_feature_value(double raw_value, double scale_factor, double offset_value,
                             Unit iio_unit, Unit output_unit);

} // namespace edgesense
