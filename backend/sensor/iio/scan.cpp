#include "sensor/iio/scan.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace edgesense {
namespace {
// 构造扫描布局校验失败的统一返回值。
template <typename T> Result<T> invalid_layout(const char *message) {
  return {std::nullopt, Error{"invalid_scan_layout", message}};
}
// 从正则捕获组解析无符号数，缺省移位为 0，越界返回上限哨兵。
unsigned parse_unsigned_group(const std::ssub_match &part) {
  if (!part.matched) return 0;
  const auto text = part.str();
  unsigned value = 0;
  const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
  return parsed.ec == std::errc{} ? value : std::numeric_limits<unsigned>::max();
}
// 将字节偏移向上对齐到字段要求的边界。
std::size_t align_up(std::size_t offset, std::size_t alignment) {
  return (offset + alignment - 1) / alignment * alignment;
}

std::shared_ptr<const std::vector<std::string>> resolve_field_names(const ScanLayout &layout) {
  if (layout.field_names && layout.field_names->size() == layout.fields.size()) {
    bool matches = true;
    for (std::size_t i = 0; i < layout.fields.size(); ++i) {
      if ((*layout.field_names)[i] != layout.fields[i].spec.name) {
        matches = false;
        break;
      }
    }
    if (matches) return layout.field_names;
  }
  auto names = std::make_shared<std::vector<std::string>>();
  names->reserve(layout.fields.size());
  std::set<std::string> seen;
  for (const auto &field : layout.fields) {
    if (field.spec.name.empty() || !seen.insert(field.spec.name).second)
      return nullptr;
    names->push_back(field.spec.name);
  }
  return names;
}
} // namespace

ScanRecord::ScanRecord(std::shared_ptr<const std::vector<std::string>> names, std::size_t count)
    : names_(std::move(names)), count_(count) {
  if (count_ > inline_capacity) overflow_values_.resize(count_ - inline_capacity);
}

const ScanValue *ScanRecord::value_at(std::size_t index) const noexcept {
  if (index >= count_) return nullptr;
  if (index < inline_capacity) return &inline_values_[index];
  return &overflow_values_[index - inline_capacity];
}

const ScanValue *ScanRecord::find_value(std::string_view name) const noexcept {
  if (!names_) return nullptr;
  const auto limit = std::min(count_, names_->size());
  for (std::size_t i = 0; i < limit; ++i) {
    if ((*names_)[i] == name) return value_at(i);
  }
  return nullptr;
}

const ScanValue &ScanRecord::at(std::string_view name) const {
  const auto *found = find_value(name);
  if (!found) throw std::out_of_range("scan field not found: " + std::string(name));
  return *found;
}

void ScanRecord::set_value(std::size_t index, ScanValue value) {
  if (index >= count_) return;
  if (index < inline_capacity) inline_values_[index] = value;
  else overflow_values_[index - inline_capacity] = value;
}

// 拆解端序、符号、有效位、存储位、重复数及移位，并检查支持范围。
Result<ScanType> parse_scan_type(const std::string &type_text) {
  static const std::regex pattern(R"((le|be):([su])([0-9]+)/([0-9]+)(?:X([0-9]+))?(?:>>([0-9]+))?)");
  std::smatch parts;
  if (type_text.size() > 64 || !std::regex_match(type_text, parts, pattern))
    return invalid_layout<ScanType>("不支持的 IIO 扫描类型");
  ScanType type{parts[1] == "le", parts[2] == "s", parse_unsigned_group(parts[3]), parse_unsigned_group(parts[4]), parse_unsigned_group(parts[6])};
  if ((parts[5].matched && parse_unsigned_group(parts[5]) != 1) ||
      (type.storage_bits != 8 && type.storage_bits != 16 && type.storage_bits != 32 && type.storage_bits != 64) ||
      type.value_bits == 0 || type.value_bits > type.storage_bits || type.right_shift > type.storage_bits - type.value_bits)
    return invalid_layout<ScanType>("不支持的位宽、移位或重复扫描字段");
  return {type, std::nullopt};
}

// 按扫描索引排序，累计字段对齐和整条记录长度。
Result<ScanLayout> make_scan_layout(std::vector<ScanFieldSpec> fields) {
  if (fields.empty() || fields.size() > 128)
    return invalid_layout<ScanLayout>("扫描字段为空或超过上限");
  std::sort(fields.begin(), fields.end(), [](const auto &left, const auto &right) {
    return left.index < right.index;
  });
  ScanLayout layout;
  auto ordered_names = std::make_shared<std::vector<std::string>>();
  ordered_names->reserve(fields.size());
  std::set<std::string> names;
  std::set<unsigned> indices;
  std::size_t alignment = 1;
  for (const auto &spec : fields) {
    if (spec.name.empty() || !names.insert(spec.name).second || !indices.insert(spec.index).second)
      return invalid_layout<ScanLayout>("扫描名称或索引重复");
    const auto type = parse_scan_type(spec.type_text);
    if (!type) return {std::nullopt, type.error};
    const auto field_bytes = type.data->storage_bits / 8;
    layout.record_size_bytes = align_up(layout.record_size_bytes, field_bytes);
    layout.fields.push_back({spec, *type.data, layout.record_size_bytes});
    ordered_names->push_back(spec.name);
    layout.record_size_bytes += field_bytes;
    alignment = std::max(alignment, static_cast<std::size_t>(field_bytes));
  }
  layout.record_size_bytes = align_up(layout.record_size_bytes, alignment);
  layout.field_names = std::move(ordered_names);
  return {std::move(layout), std::nullopt};
}

namespace {
Result<ScanRecord> decode_scan_record_with_names(
    const ScanLayout &layout,
    const std::shared_ptr<const std::vector<std::string>> &field_names,
    const std::uint8_t *bytes, std::size_t size) {
  if (layout.record_size_bytes == 0 || layout.fields.empty() || size != layout.record_size_bytes || !bytes)
    return invalid_layout<ScanRecord>("扫描记录长度无效");
  if (!field_names)
    return invalid_layout<ScanRecord>("扫描字段名称重复");
  ScanRecord record(field_names, layout.fields.size());
  for (std::size_t idx = 0; idx < layout.fields.size(); ++idx) {
    const auto &field = layout.fields[idx];
    const auto field_bytes = field.type.storage_bits / 8;
    if ((field.type.storage_bits != 8 && field.type.storage_bits != 16 &&
         field.type.storage_bits != 32 && field.type.storage_bits != 64) ||
        field.type.value_bits == 0 || field.type.value_bits > field.type.storage_bits ||
        field.type.right_shift > field.type.storage_bits - field.type.value_bits ||
        field.byte_offset > size || field_bytes > size - field.byte_offset)
      return invalid_layout<ScanRecord>("扫描字段越过记录边界");
    std::uint64_t raw = 0;
    for (unsigned i = 0; i < field_bytes; ++i) {
      const auto byte_index = field.type.little_endian ? i : field_bytes - i - 1;
      raw |= static_cast<std::uint64_t>(bytes[field.byte_offset + byte_index]) << (i * 8);
    }
    raw >>= field.type.right_shift;
    const auto mask = field.type.value_bits == 64 ? std::numeric_limits<std::uint64_t>::max()
                                          : (std::uint64_t{1} << field.type.value_bits) - 1;
    raw &= mask;
    ScanValue value = raw;
    if (field.type.is_signed) {
      const auto sign = std::uint64_t{1} << (field.type.value_bits - 1);
      value = (raw & sign) ? -1 - static_cast<std::int64_t>((~raw) & mask) :
          static_cast<std::int64_t>(raw);
    }
    record.set_value(idx, value);
  }
  return {std::move(record), std::nullopt};
}
} // namespace

// 逐字节组合整数，再执行右移、掩码和符号扩展。
Result<ScanRecord> decode_scan_record(const ScanLayout &layout,
                                      const std::uint8_t *bytes, std::size_t size) {
  if (layout.record_size_bytes == 0 || layout.fields.empty() || size != layout.record_size_bytes || !bytes)
    return invalid_layout<ScanRecord>("扫描记录长度无效");
  return decode_scan_record_with_names(layout, resolve_field_names(layout), bytes, size);
}

// 保存实际字段顺序、编码和字节偏移，便于对照采集证据。
std::string describe_scan_layout(const ScanLayout &layout) {
  std::ostringstream text;
  text << "record_bytes=" << layout.record_size_bytes;
  for (const auto &field : layout.fields)
    text << ";" << field.spec.name << ":index=" << field.spec.index << ",type="
         << field.spec.type_text << ",offset=" << field.byte_offset;
  return text.str();
}

// 每个会话独立保存布局和可选记录预算。
ScanStreamDecoder::ScanStreamDecoder(ScanLayout layout, std::optional<std::size_t> max_record_count)
    : layout_(std::move(layout)), max_record_count_(max_record_count) {
  layout_.field_names = resolve_field_names(layout_);
}

// 拼接短读残片并解码完整记录；任何失败都会封闭当前解码会话。
Result<std::vector<ScanRecord>> ScanStreamDecoder::feed(const std::uint8_t *bytes, std::size_t size) {
  if (failed_) return invalid_layout<std::vector<ScanRecord>>("扫描流已失败，需建立新会话");
  if (!layout_.record_size_bytes || (!bytes && size) || size > max_scan_buffer_bytes ||
      pending_bytes_.size() > max_scan_buffer_bytes - size)
    { failed_ = true; return invalid_layout<std::vector<ScanRecord>>("无效或过大的扫描输入块"); }
  const auto incoming_records = (pending_bytes_.size() + size) / layout_.record_size_bytes;
  if (max_record_count_ &&
      (decoded_record_count_ > *max_record_count_ || incoming_records > *max_record_count_ - decoded_record_count_)) {
    failed_ = true;
    return {std::nullopt, Error{"extra_samples", "扫描记录超过本批上限"}};
  }
  if (size) pending_bytes_.insert(pending_bytes_.end(), bytes, bytes + size);
  const auto complete = pending_bytes_.size() / layout_.record_size_bytes;
  std::vector<ScanRecord> decoded_records;
  decoded_records.reserve(complete);
  for (std::size_t index = 0; index < complete; ++index) {
    auto decoded = decode_scan_record_with_names(
        layout_, layout_.field_names,
        pending_bytes_.data() + index * layout_.record_size_bytes,
        layout_.record_size_bytes);
    if (!decoded) { failed_ = true; return {std::nullopt, decoded.error}; }
    decoded_records.push_back(std::move(*decoded.data));
  }
  pending_bytes_.erase(pending_bytes_.begin(), pending_bytes_.begin() + complete * layout_.record_size_bytes);
  decoded_record_count_ += complete;
  return {std::move(decoded_records), std::nullopt};
}

// 收尾只确认当前流没有错误或残片，目标点数由采集器另外检查。
std::optional<Error> ScanStreamDecoder::finish() const {
  if (failed_) return Error{"invalid_scan_stream", "扫描流已失败，不能作为完整批次"};
  if (!pending_bytes_.empty()) return Error{"partial_scan_record", "IIO 流在扫描记录中间结束"};
  return std::nullopt;
}
} // namespace edgesense
