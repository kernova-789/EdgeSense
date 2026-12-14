#pragma once

#include "domain/types.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <variant>

namespace edgesense {

inline constexpr std::size_t max_scan_buffer_bytes = 4u * 1024u * 1024u;

// IIO _type 文本解析后的整数编码，例如 le:s16/16>>0。
struct ScanType {
  bool little_endian = true;  // true 为小端，false 为大端。
  bool is_signed = false;    // 有效值是否按有符号整数解释。
  unsigned value_bits = 0;   // 有效数据位数，不包含填充位。
  unsigned storage_bits = 0; // 每个字段实际占用的存储位数。
  unsigned right_shift = 0;  // 提取有效数据前需要右移的位数。
};

// 从 scan_elements 读出的一个启用字段，尚未计算字节偏移。
struct ScanFieldSpec {
  std::string name; // scan_elements 的字段基本名，例 "in_count0_sound" 或 "in_timestamp"；不含 _en/_index/_type 后缀。
  unsigned index = 0;     // 驱动 _index 指定的排序序号。
  std::string type_text; // 从对应 _type 节点原样读回，例 "le:s32/32>>0" 或 "le:s64/64>>0"；不是 C++ 类型名。
};

// 已解析编码和偏移的字段，可直接参与二进制解码。
struct ScanField {
  ScanFieldSpec spec;            // 字段的原始描述。
  ScanType type;                 // 已校验的整数编码。
  std::size_t byte_offset = 0;   // 字段相对一条扫描记录起点的字节偏移。
};

// 按 _index 排序并完成对齐计算的整条扫描记录布局。
struct ScanLayout {
  std::vector<ScanField> fields;      // 按扫描顺序排列的字段。
  std::size_t record_size_bytes = 0; // 一条记录占用的总字节数，包含对齐填充。
  std::shared_ptr<const std::vector<std::string>> field_names; // 会话共享的有序扫描字段名表，例 {"in_accel_x", ..., "in_timestamp"}。
};

// 一条解码记录：≤8 字段（振动 8 项、声音 6 项）完全内联存储，热路径零堆分配。
using ScanValue = std::variant<std::int64_t, std::uint64_t>;

class ScanRecord {
public:
  static constexpr std::size_t inline_capacity = 8;

  ScanRecord() = default;
  ScanRecord(std::shared_ptr<const std::vector<std::string>> names, std::size_t count);

  std::size_t size() const noexcept { return count_; }
  bool empty() const noexcept { return count_ == 0; }

  const ScanValue *value_at(std::size_t index) const noexcept;
  // name 填扫描字段基本名（不含 _en/_index/_type），例 "in_accel_x"、"in_timestamp"。
  const ScanValue *find_value(std::string_view name) const noexcept;
  const ScanValue &at(std::string_view name) const;
  void set_value(std::size_t index, ScanValue value);

private:
  std::shared_ptr<const std::vector<std::string>> names_; // 按 _index 排序的扫描字段基本名列表，例 {"in_accel_x", ..., "in_timestamp"}。
  std::size_t count_ = 0;
  std::array<ScanValue, inline_capacity> inline_values_{};
  std::vector<ScanValue> overflow_values_;
};

template <typename T>
const T *scan_value_at(const ScanRecord &record, std::size_t index) noexcept {
  const auto *val = record.value_at(index);
  return val ? std::get_if<T>(val) : nullptr;
}

template <typename T>
const T *scan_value(const ScanRecord &record, std::string_view name) noexcept {
  const auto *val = record.find_value(name);
  return val ? std::get_if<T>(val) : nullptr;
}

// type_text 为 scan_elements/*_type 原文，例 "le:s16/16>>0" 或 "le:s64/64>>0"。
Result<ScanType> parse_scan_type(const std::string &type_text);
Result<ScanLayout> make_scan_layout(std::vector<ScanFieldSpec> fields);
Result<ScanRecord> decode_scan_record(const ScanLayout &layout,
                                      const std::uint8_t *bytes, std::size_t size);
// 返回扫描布局的稳定文本指纹（含记录字节数与各字段偏移/编码），用于前后比对布局是否变化。
std::string describe_scan_layout(const ScanLayout &layout);

// 短读的残片保留至下一次 feed；支持定长单批上限与连续无界流两种模式。
class ScanStreamDecoder {
public:
  explicit ScanStreamDecoder(ScanLayout layout, std::optional<std::size_t> maximum_records = std::nullopt);
  Result<std::vector<ScanRecord>> feed(const std::uint8_t *bytes, std::size_t size);
  std::optional<Error> finish() const; // 收尾时检查失败状态或未组成完整记录的残片。
  std::size_t decoded_record_count() const { return decoded_record_count_; }
  bool has_pending_fragment() const { return !pending_bytes_.empty(); }
private:
  ScanLayout layout_;
  std::optional<std::size_t> max_record_count_;
  std::size_t decoded_record_count_ = 0;
  bool failed_ = false;
  std::vector<std::uint8_t> pending_bytes_;
};

} // namespace edgesense
