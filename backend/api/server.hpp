#pragma once

#include <atomic>
#include "domain/types.hpp"

namespace edgesense {
class Collector;
struct HttpConfig {
  std::filesystem::path web_root;
  std::string host = "127.0.0.1";
  int port = 8080;
  std::vector<std::string> cors_origins;
};

struct BackendConfig {
  CollectionConfig collection;
  HttpConfig http;
};

BackendConfig load_config(const std::filesystem::path &path);

// 前台阻塞运行 HTTP，返回是否正常结束；信号回调只设置 stopped 标志。
// Collector 必须在调用期间存活，采集线程由 main 启动和停止。
bool serve_http(Collector &collector, const HttpConfig &http, const std::atomic<bool> &stopped);
} // namespace edgesense
