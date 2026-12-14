#include "api/history_cursor.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <limits>
#include <optional>

namespace edgesense {
namespace {
using Json = nlohmann::json;

// URL 安全无填充 Base64 编解码，用于封装分页游标。
constexpr std::string_view cursor_alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

std::string base64url_encode(std::string_view input) {
  std::string out;
  out.reserve((input.size() * 4 + 2) / 3);
  std::uint32_t val = 0;
  int bits = -6;
  for (unsigned char c : input) {
    val = (val << 8) + c;
    bits += 8;
    while (bits >= 0) {
      out.push_back(cursor_alphabet[(val >> bits) & 0x3fu]);
      bits -= 6;
    }
  }
  if (bits > -6) out.push_back(cursor_alphabet[((val << 8) >> (bits + 8)) & 0x3fu]);
  return out;
}

std::optional<std::string> base64url_decode(std::string_view input) {
  if (input.empty() || input.size() > 4096) return std::nullopt;
  // 兼容标准补位，但拒绝在补位后附加其他数据。
  if (const auto pad = input.find('='); pad != input.npos) {
    if (input.size() % 4 || (input.substr(pad) != "=" && input.substr(pad) != "=="))
      return std::nullopt;
    input = input.substr(0, pad);
  }
  if (input.size() % 4 == 1) return std::nullopt;
  static const auto table = [] {
    std::array<int, 256> t{};
    t.fill(-1);
    for (std::size_t i = 0; i < cursor_alphabet.size(); ++i)
      t[static_cast<unsigned char>(cursor_alphabet[i])] = static_cast<int>(i);
    return t;
  }();

  std::string out;
  out.reserve(input.size() * 3 / 4);
  std::uint32_t val = 0;
  int bits = -8;
  for (unsigned char c : input) {
    const int d = table[c];
    if (d < 0) return std::nullopt;
    val = (val << 6) + static_cast<std::uint32_t>(d);
    bits += 6;
    if (bits >= 0) {
      out.push_back(static_cast<char>((val >> bits) & 0xffu));
      bits -= 8;
    }
  }
  return out;
}

Json encode_snapshot_json(const replay::Snapshot &snap) {
  return {{"r", snap.records}, {"e", snap.events}, {"g", snap.generation}, {"db", snap.database_id}};
}

bool field(const Json &doc, const char *key, std::string &out) {
  const auto it = doc.find(key);
  if (it == doc.end() || !it->is_string()) return false;
  it->get_to(out);
  return true;
}

// nlohmann::json 的整数转换允许窄化，游标不能在转换中改变数值。
template <typename Int>
bool field(const Json &doc, const char *key, Int &out) {
  const auto it = doc.find(key);
  if (it == doc.end() || !it->is_number_integer()) return false;
  if (it->is_number_unsigned()) {
    if (it->get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<Int>::max())) return false;
  } else {
    const auto n = it->get<std::int64_t>();
    if (n < std::numeric_limits<Int>::min() || n > std::numeric_limits<Int>::max()) return false;
  }
  it->get_to(out);
  return true;
}

Json cursor_document(std::string_view token, replay::Snapshot &snapshot) {
  const auto raw = base64url_decode(token);
  if (!raw) return nullptr;
  auto doc = Json::parse(*raw, nullptr, false);
  const auto s = doc.find("s");
  if (s == doc.end() || !field(*s, "r", snapshot.records) || !field(*s, "e", snapshot.events) ||
      !field(*s, "g", snapshot.generation) || !field(*s, "db", snapshot.database_id)) return nullptr;
  return doc;
}

} // namespace

std::string encode_cursor(const replay::Cursor &c) {
  const Json doc{{"s", encode_snapshot_json(c.snapshot)}, {"t", c.timestamp},
                 {"q", c.sequence}, {"d", c.edge}, {"k", c.query_key}};
  return base64url_encode(doc.dump());
}

bool decode_cursor(std::string_view token, replay::Cursor &c) {
  const auto doc = cursor_document(token, c.snapshot);
  return field(doc, "t", c.timestamp) && field(doc, "q", c.sequence) &&
         field(doc, "d", c.edge) && field(doc, "k", c.query_key);
}

std::string encode_cursor(const replay::SeriesCursor &c) {
  const auto &s = c.after;
  const Json doc{{"s", encode_snapshot_json(c.snapshot)}, {"id", s.sensor_id},
                 {"dt", s.data_type}, {"u", s.unit}, {"iv", s.expected_interval_us}};
  return base64url_encode(doc.dump());
}

bool decode_cursor(std::string_view token, replay::SeriesCursor &c) {
  const auto doc = cursor_document(token, c.snapshot);
  auto &s = c.after;
  return field(doc, "id", s.sensor_id) && field(doc, "dt", s.data_type) &&
         field(doc, "u", s.unit) && field(doc, "iv", s.expected_interval_us);
}

} // namespace edgesense
