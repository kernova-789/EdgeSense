#pragma once

#include <httplib.h>
#include <string>

namespace edgesense {

class Collector;
class StorageService;

bool is_history_post_path(const std::string &path);
void register_history_routes(httplib::Server &server, Collector &collector, StorageService *storage);

} // namespace edgesense
