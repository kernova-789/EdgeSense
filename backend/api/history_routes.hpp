#pragma once

#include <httplib.h>
#include <functional>
#include <string>

namespace edgesense {

class Collector;
class StorageService;

bool is_history_post_path(const std::string &path);
using HistoryActor = std::function<std::string(const httplib::Request &)>;
void register_history_routes(httplib::Server &server, Collector &collector, StorageService *storage,
                             const HistoryActor &actor, bool verify_actor);

} // namespace edgesense
