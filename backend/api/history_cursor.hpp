#pragma once

#include <edgesense_replay/store.hpp>
#include <string>
#include <string_view>

namespace edgesense {

// 记录和系列游标使用不同的续页位置。事件游标由 Replay 直接生成和解析。
std::string encode_cursor(const replay::Cursor &cursor);
std::string encode_cursor(const replay::SeriesCursor &cursor);
bool decode_cursor(std::string_view token, replay::Cursor &cursor);
bool decode_cursor(std::string_view token, replay::SeriesCursor &cursor);

} // namespace edgesense
