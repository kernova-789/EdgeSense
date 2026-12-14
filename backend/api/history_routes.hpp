#pragma once

#include <httplib.h>
#include <functional>
#include <string>

namespace edgesense {

class Collector;
class StorageService;

// path 为 HTTP 请求路径，例 "/api/v1/history/events"、"/api/v1/history/exports/slice" 或 "/api/v1/history/backups"。
bool is_history_post_path(const std::string &path);
// 从 HTTP 请求解析操作员标识的回调：成功返回操作员名（例 "alice" 或 "local"），鉴权失败返回空串。
using HistoryActor = std::function<std::string(const httplib::Request &)>;
void register_history_routes(httplib::Server &server, Collector &collector, StorageService *storage,
                             const HistoryActor &actor, bool verify_actor);

} // namespace edgesense
