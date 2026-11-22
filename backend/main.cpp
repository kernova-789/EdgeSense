#include "api/serialization.hpp"
#include "api/server.hpp"
#include "collector/collector.hpp"
#include "domain/config.hpp"
#include "sensor/sensor.hpp"

#include <csignal>
#include <iostream>
#include <stdexcept>

namespace {
// 信号回调只写无锁原子标志，实际停止由正常线程执行。
static_assert(std::atomic<bool>::is_always_lock_free, "Signal stop flag must be lock-free");
std::atomic<bool> stopped{false}; // 这里只传递退出请求，不用于发布其他数据。
// 信号处理函数只记录请求，实际清理由主线程和 HTTP 观察线程处理。
void request_shutdown(int) { stopped.store(true, std::memory_order_relaxed); }

// 输出命令行用法；相邻字符串字面量会在编译时连接。
void usage() {
  std::cout << "EdgeSense IIO backend\n"
               "  edgesense_server --discover [--iio-root PATH]\n"
               "  edgesense_server --config FILE --once\n"
               "  edgesense_server --config FILE\n"
               "  --discover: list canonical parent/feature/raw/sound mappings\n"
               "  --once: read once, print snapshot and telemetry, then exit\n"
               "  --config: run cached HTTP service; sound writes require enableSoundCapture\n"
               "            SIGINT/SIGTERM waits for in-flight trigger, drain and restore\n";
}
} // namespace

// 三种路径：发现设备、单次读取、持续采集并提供 HTTP。
int main(int argc, char **argv) {
  try {
    std::filesystem::path config_path, iio_root = "/sys/bus/iio/devices";
    bool discover = false, once = false, custom_root = false;
    // argv[0] 为程序名；带值的选项用 ++i 取下一项，并跳过该参数值。
    for (int argument_index = 1; argument_index < argc; ++argument_index) {
      // 当前命令行选项，如 "--config"、"--once"；--config 后的文件名由下方 ++argument_index 单独取出。
      const std::string argument = argv[argument_index];
      if (argument == "--help" || argument == "-h") { usage(); return 0; }
      if (argument == "--discover") discover = true;
      else if (argument == "--once") once = true;
      else if (argument == "--config" && argument_index + 1 < argc) config_path = argv[++argument_index];
      else if (argument == "--iio-root" && argument_index + 1 < argc) { iio_root = argv[++argument_index]; custom_root = true; }
      else throw std::runtime_error("未知或不完整参数：" + argument);
    }
    // 发现模式不加载传感器配置，只报告实际父设备与 IIO 角色映射。
    if (discover) {
      if (!config_path.empty() || once) throw std::runtime_error("--discover 不能与配置运行模式混用");
      const auto discovery_result = edgesense::discover_devices(iio_root);
      if (!discovery_result) { std::cerr << edgesense::error_json(*discovery_result.error).dump() << '\n'; return 1; }
      auto mappings_document = nlohmann::json::array();
      bool mappings_valid = true;
      for (const auto &device : *discovery_result.data) {
        mappings_document.push_back(edgesense::mapping_json(device));
        mappings_valid = mappings_valid && !device.error;
      }
      std::cout << mappings_document.dump(2) << '\n'; // dump(2) 生成两空格缩进的 JSON 文本。
      // 空列表也可成功返回；此状态只表示发现流程完成，不证明设备在线。
      return mappings_valid ? 0 : 1;
    }
    // 服务模式的 IIO 路径统一从配置读取，避免两个配置来源相互覆盖。
    if (config_path.empty() || custom_root) throw std::runtime_error("需要 --config FILE；--iio-root 仅用于 --discover");
    auto config = edgesense::load_config(config_path);
    edgesense::Collector collector(std::move(config)); // 交给采集器持有；构造时尚未启动线程。
    if (once) {
      // 同步读一轮，不启动后台线程或 HTTP；仍输出每只设备的局部错误。
      collector.collect_once();
      const auto observations = collector.observations();
      nlohmann::json once_document{{"snapshot", edgesense::snapshot_json(collector.config(), observations)},
                             {"telemetry", nlohmann::json::array()}};
      bool all_temperatures_valid = true;
      for (std::size_t sensor_index = 0; sensor_index < observations.size(); ++sensor_index) {
        const auto &observation = observations[sensor_index];
        once_document["telemetry"].push_back(edgesense::telemetry_json(collector.config(), sensor_index, observation));
        // 当前单次模式以“所有传感器都有新鲜且可换算的温度”为成功标准。
        const auto temperature_iterator = observation.feature.measurements.find("temp");
        all_temperatures_valid = all_temperatures_valid && observation.has_fresh_features(collector.config().stale_after_ms) &&
            temperature_iterator != observation.feature.measurements.end() && temperature_iterator->second.quantity.has_value();
      }
      std::cout << once_document.dump(2) << '\n';
      return all_temperatures_valid ? 0 : 1;
    }
    // POSIX 信号回调只置标志，不能在回调中加锁、join 或停止 HTTP。
    struct sigaction action{};
    action.sa_handler = request_shutdown;
    sigemptyset(&action.sa_mask);
    // sigaction 成功返回 0；|| 任一注册失败就退出启动流程。
    if (sigaction(SIGINT, &action, nullptr) || sigaction(SIGTERM, &action, nullptr))
      throw std::runtime_error("无法安装停止信号处理");
    collector.start(); // 启动后采集在后台进行。
    const bool success = edgesense::serve_http(collector, stopped); // 阻塞至 HTTP 结束。
    collector.stop(); // HTTP 返回后唤醒并回收采集线程。
    return success ? 0 : 1;
  } catch (const std::exception &error) {
    // 局部 Collector 在异常展开时也会析构；错误走 stderr，退出状态为 1。
    std::cerr << "EdgeSense: " << error.what() << '\n';
    return 1;
  }
}
