#pragma once

#include "collector/collector.hpp"
#include <atomic>

namespace edgesense {
// 前台阻塞运行 HTTP，返回是否正常结束；信号回调只设置 stopped 标志。
// Collector 必须在调用期间存活，采集线程由 main 启动和停止。
bool serve_http(Collector &collector, const std::atomic<bool> &stopped);
} // namespace edgesense
