#pragma once
#include "domain/operation.hpp"
#include "domain/units.hpp"
namespace edgesense {
// 单通道读数；换算失败时仍可保留已取得的原始证据。
// 通道时间统一使用所属 FeatureObservation::estimated_sample_at，不在每个通道重复存储。
struct Measurement {
  std::optional<std::int64_t> raw;    // 已解析的原始整数，允许负温度。
  std::optional<double> scale;        // 原始值到 IIO 单位的缩放比例。
  std::optional<double> offset;       // 先加偏移再缩放；当前属性缺失时按 0。
  std::optional<Quantity> quantity;   // 检查与换算成功后的物理量。
  std::optional<Error> error;         // 本通道读取、解析或换算的问题。
};


// 特征缓存观察结果；并不声明同轮硬件采样或特征 Buffer 帧。
struct FeatureObservation {
  std::map<std::string, Measurement> measurements; // 键是通道业务名，例 "temp"、"accel_x_rms"；不是 "in_temp_raw"；值保留该通道读数和错误。
  std::optional<std::uint64_t> sample_age_ms;
  std::string estimated_sample_at; // 按样本年龄估算的 UTC，例 "2026-11-16T03:20:09Z"；年龄无效时为空；自动计算，不是 IIO 源时间戳。
  std::chrono::steady_clock::time_point age_observed_at{};
  OperationReport report;
};
} // namespace edgesense
