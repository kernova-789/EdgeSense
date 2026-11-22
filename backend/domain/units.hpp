#pragma once

namespace edgesense {

// 单位标识；实际换算由 units.cpp 完成。
enum class Unit {
  milli_celsius,          // 毫摄氏度。
  celsius,                // 摄氏度。
  acceleration,           // m/s²。
  gravity,                // 以标准重力加速度为基准的 g。
  velocity,               // m/s。
  millimetres_per_second, // mm/s。
  distance,               // m。
  micrometres,            // µm。
  dimensionless,          // 无量纲指标或位字段。
  device_defined          // 自定义通道，物理单位尚未确认。
};

// 一次完整换算的结果，同时保留 IIO 值与业务值；各成员需初始化。
struct Quantity {
  double iio_value;     // (raw + offset) × scale 得到的 IIO 值。
  Unit iio_unit;        // IIO 层单位。
  double output_value; // 转换为后端目标单位后的数值。
  Unit output_unit;    // 后端目标单位。
};

// 返回单位的显示符号。
inline const char *unit_symbol(Unit unit) {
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

} // namespace edgesense
