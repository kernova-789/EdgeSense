#include "sensor/feature/units.hpp"

#include <cmath>

namespace edgesense {

// 只转换单位标签，不修改数值；每个 return 都直接结束函数。
const char *unit_name(Unit unit) {
  switch (unit) {
  case Unit::milli_celsius: return "m°C";
  case Unit::celsius: return "°C";
  case Unit::acceleration: return "m/s²";
  case Unit::gravity: return "g";
  case Unit::velocity: return "m/s";
  case Unit::millimetres_per_second: return "mm/s";
  case Unit::distance: return "m";
  case Unit::micrometres: return "µm";
  case Unit::dimensionless: return "1";
  case Unit::device_defined: return "device-defined";
  }
  return "unknown";
}

// 调用者提供真实 scale/offset 和通道单位，本函数只负责检查与计算。
Result<Quantity> convert_raw(double raw_value, double scale_factor, double offset_value,
                             Unit iio_unit, Unit output_unit) {
  // 无捕获 lambda 统一组装失败结果，错误中没有系统调用 errno。
  // message 填可读失败原因，如 "原始值、scale 或 offset 无效"；机器码固定为 invalid_quantity。
  const auto invalid_quantity = [](const std::string &message) -> Result<Quantity> {
    return {std::nullopt, Error{"invalid_quantity", message}};
  };
  // 拒绝 NaN/无穷大；scale > 0 是当前支持通道的约束。
  if (!std::isfinite(raw_value) || !std::isfinite(scale_factor) || scale_factor <= 0 ||
      !std::isfinite(offset_value))
    return invalid_quantity("原始值、scale 或 offset 无效");
  // 暂缓元数据未确认的转换；并非 IIO 自定义通道天然没有单位。
  if (iio_unit == Unit::device_defined || output_unit == Unit::device_defined)
    return invalid_quantity("自定义通道的物理单位尚未确认，不能推断为 Pa 或 dB");
  const double iio_value = (raw_value + offset_value) * scale_factor; // 先加偏移，再缩放为 IIO 单位。
  double output_value; // 相同单位直接保留；否则匹配下方支持的转换方向。
  if (iio_unit == Unit::milli_celsius && output_unit == Unit::celsius)
    output_value = iio_value / 1000.0;
  else if (iio_unit == Unit::acceleration && output_unit == Unit::gravity)
    output_value = iio_value / 9.80665; // m/s² 转为标准重力加速度倍数 g。
  else if (iio_unit == Unit::velocity && output_unit == Unit::millimetres_per_second)
    output_value = iio_value * 1000.0;
  else if (iio_unit == Unit::distance && output_unit == Unit::micrometres)
    output_value = iio_value * 1000000.0;
  else if (iio_unit == output_unit)
    output_value = iio_value;
  else
  // 未实现的方向也拒绝，例如 °C → 毫摄氏度，不能只更换单位标签。
    return invalid_quantity("不兼容的物理量单位转换");
  // 有限输入在乘法或单位转换后仍可能溢出，因此再次检查结果。
  if (!std::isfinite(iio_value) || !std::isfinite(output_value))
    return invalid_quantity("物理量换算溢出");
  // 同时保存 IIO 值与业务值，Result 的 error 无值表示成功。
  return {Quantity{iio_value, iio_unit, output_value, output_unit}, std::nullopt};
}

} // namespace edgesense
