#pragma once

#include "domain/types.hpp"
#include <cstddef>
#include <cstdint>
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
};

// 一条解码记录：扫描字段名 → 已解释符号的整数值。
// 键是 ScanFieldSpec::name，例 {"in_count0_sound", 42}；声音时间戳键为 "in_timestamp"。
using ScanValue = std::variant<std::int64_t, std::uint64_t>;
using ScanRecord = std::map<std::string, ScanValue>;

template<typename T>
const T *scan_value(const ScanRecord &record, const std::string &name) {
  const auto field = record.find(name);
  return field == record.end() ? nullptr : std::get_if<T>(&field->second);
}


// 当前支持标量整数，8/16/32/64 位存储；repeat>1、浮点等明确拒绝。
// 保留字段的符号类型与完整有效位宽。
// type_text 例 "le:s32/32>>0"：小端、有符号、有效/存储均 32 位、不移位；格式和位宽必须通过校验。
Result<ScanType> parse_scan_type(const std::string &type_text);
// 排序、检查重复项并计算字段对齐和记录总长度。
Result<ScanLayout> make_scan_layout(std::vector<ScanFieldSpec> fields);
// 按布局解码恰好一条记录，不要求输入地址天然对齐。
Result<ScanRecord> decode_scan_record(const ScanLayout &layout,
                                      const std::uint8_t *bytes, std::size_t size);
// 将布局转换为任务证据使用的可读文本。
// 返回布局描述，例前缀 "record_bytes=16;in_count0_sound:index=0,type=le:s32/32>>0,offset=0"；后续字段以分号追加，自动生成。
std::string describe_scan_layout(const ScanLayout &layout);

// 短读的残片保留至下一次 feed；finish 拒绝非完整记录，不跨会话复用。
class ScanStreamDecoder {
public:
  // 每个采集会话创建一个解码器，设置允许接收的记录数量上限。
  explicit ScanStreamDecoder(ScanLayout layout, std::size_t maximum_records);
  // 输入任意长度的字节块，返回其中完整记录，保留末尾残片。
  Result<std::vector<ScanRecord>> feed(const std::uint8_t *bytes, std::size_t size);
  std::optional<Error> finish() const; // 收尾时检查失败状态或未组成完整记录的残片。
  std::size_t decoded_record_count() const { return decoded_record_count_; } // 已成功解码的记录数。
private:
  ScanLayout layout_;                     // 本次会话固定使用的扫描布局。
  std::size_t max_record_count_;          // 防止多余数据被拼入当前批次的数量上限。
  std::size_t decoded_record_count_ = 0;  // 已返回给调用方的完整记录数量。
  bool failed_ = false;                  // 解码失败后不再接受新数据。
  std::vector<std::uint8_t> pending_bytes_; // 下一次输入需要继续拼接的末尾字节。
};

} // namespace edgesense
