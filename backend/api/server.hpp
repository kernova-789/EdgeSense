#pragma once

#include <atomic>
#include "domain/types.hpp"
#include "monitoring/monitor.hpp"

namespace edgesense {
class Collector;
class StorageService;

struct HttpConfig {
  std::filesystem::path web_root;
  std::string host = "127.0.0.1";
  int port = 8080;
  std::vector<std::string> cors_origins;
  MonitoringConfig monitoring;
};

struct BackendConfig {
  CollectionConfig collection;
  StorageConfig storage;
  HttpConfig http;
};

BackendConfig load_config(const std::filesystem::path &path);

// 前台阻塞运行 HTTP，返回是否正常结束；信号回调只设置 stopped 标志。
// Collector 与可选的 StorageService 必须在调用期间存活。
bool serve_http(Collector &collector, const HttpConfig &http, const std::atomic<bool> &stopped,
                StorageService *storage = nullptr);
} // namespace edgesense
