#include "sensor/feature/observe.hpp"
#include "api/server.hpp"

#include "api/serialization.hpp"
#include <httplib.h>

#include <algorithm>
#include <atomic>
#include <iostream>
#include <regex>
#include <thread>

namespace edgesense {
namespace {
using Json = nlohmann::json;

// 统一 JSON 响应头、状态码与编码；no-store 避免浏览器缓存实时观察结果。
void json_response(httplib::Response &response, const Json &body, int status = 200) {
  response.status = status;
  response.set_header("Cache-Control", "no-store");
  response.set_header("X-Content-Type-Options", "nosniff");
  // dump(-1) 不缩进；异常 UTF-8 用替代字符输出，避免序列化再次失败。
  response.set_content(body.dump(-1, ' ', false, Json::error_handler_t::replace),
                       "application/json; charset=utf-8");
}

// 对外错误采用 code/message 结构；此处不是 sysfs 读取错误的完整证据。
// code/message 如 "sensor_not_found" / "传感器不存在"；HTTP 状态由 status 单独指定，不把 "404" 当 code。
void error_response(httplib::Response &response, int status,
                    const std::string &code, const std::string &message) {
  json_response(response, {{"code", code}, {"message", message}}, status);
}

// 区分 API 路径与静态网页路径。
// path 是 HTTP 请求路径，如 "/api/v1/snapshot"；不是带协议/主机的完整 URL，也不是本地文件路径。
bool is_api(const std::string &path) {
  // rfind(..., 0) == 0 判断前缀，/apix 不会被误认为 /api。
  return path == "/api" || path.rfind("/api/", 0) == 0;
}

// 只匹配可以受理受控声音任务的精确路由形状。
// path 例 "/api/v1/sensors/sensor-1/iio/operations" 或其任务查询路径；不传完整 http:// URL。
bool is_sound_operation_path(const std::string &path) {
  static const std::regex pattern(R"(/api/v1/sensors/[A-Za-z0-9_-]+/iio/operations)");
  return std::regex_match(path, pattern);
}

// 可选托管前端构建；API 不能回退成 HTML，文件必须位于 webRoot 内。
void static_response(const httplib::Request &request, httplib::Response &response,
                     const std::filesystem::path &root) {
  if (root.empty() || is_api(request.path)) {
    error_response(response, 404, "not_found", "接口或静态资源不存在");
    return;
  }
  const auto relative = std::filesystem::path(request.path).relative_path();
  // 拒绝 ..、.hidden 等以点开头的路径组件。
  for (const auto &part : relative) {
    if (part.string().rfind(".", 0) == 0) {
      error_response(response, 404, "not_found", "资源不存在");
      return;
    }
  }
  std::error_code ec;
  // canonical 解析真实路径和符号链接；ec 接收文件系统错误，避免这里直接抛异常。
  const auto canonical_root = std::filesystem::canonical(root, ec);
  if (ec) { error_response(response, 503, "web_unavailable", "静态资源目录不可用"); return; }
  auto file = std::filesystem::weakly_canonical(canonical_root / relative, ec);
  // 按路径组件比较前缀，防止 /web-other 被当成 /web 的子目录。
  const auto contains = [&](const std::filesystem::path &candidate) {
    const auto pair = std::mismatch(canonical_root.begin(), canonical_root.end(), candidate.begin(), candidate.end());
    return pair.first == canonical_root.end();
  };
  if (ec || !contains(file)) {
    error_response(response, 404, "not_found", "资源不存在");
    return;
  }
  if (request.path == "/") file /= "index.html";
  if (!std::filesystem::is_regular_file(file, ec)) {
    // SPA 前端路由回退到入口页，缺失的 .js/.css 等资源仍返回 404。
    if (!relative.has_extension() && request.get_header_value("Accept").find("text/html") != std::string::npos)
      file = canonical_root / "index.html";
    else { error_response(response, 404, "not_found", "资源不存在"); return; }
  }
  // 选择入口页后再次解析符号链接并检查目录边界。
  file = std::filesystem::canonical(file, ec);
  if (ec || !contains(file) || !std::filesystem::is_regular_file(file, ec)) {
    error_response(response, 404, "not_found", "资源不存在");
    return;
  }
  response.set_file_content(file.string()); // 交给 HTTP 库读取文件并发送。
  response.set_header("X-Content-Type-Options", "nosniff");
}
} // namespace

bool serve_http(Collector &collector, const std::atomic<bool> &stopped) {
  const auto &config = collector.config();
  httplib::Server server;
  // 固定 4 个 HTTP 工作线程、最多 16 个排队任务，并限制超时及请求体大小。
  server.new_task_queue = [] { return new httplib::ThreadPool(4, 4, 16); };
  server.set_read_timeout(2);
  server.set_write_timeout(2);
  server.set_keep_alive_timeout(1);
  server.set_keep_alive_max_count(5);
  server.set_payload_max_length(16384);
  // 路由前统一处理来源与只读限制；[&] 按引用访问本函数中仍存活的对象。
  server.set_pre_routing_handler([&](const httplib::Request &request, httplib::Response &response) {
    const auto origin = request.get_header_value("Origin");
    if (!origin.empty()) {
      if (std::find(config.cors_origins.begin(), config.cors_origins.end(), origin) == config.cors_origins.end()) {
        // Origin 必须精确匹配配置；CORS 是浏览器跨域规则，不是身份认证。
        error_response(response, 403, "origin_forbidden", "未授权的跨域来源");
        return httplib::Server::HandlerResponse::Handled;
      }
      response.set_header("Access-Control-Allow-Origin", origin);
      response.set_header("Vary", "Origin");
    }
    const bool sound_post = config.enable_sound_capture && is_sound_operation_path(request.path);
    // 仅对声音任务入口增加 POST；其余修改仍拒绝。
    if (is_api(request.path) && request.method == "OPTIONS") {
      const auto requested = request.get_header_value("Access-Control-Request-Method");
      if (!requested.empty() && requested != "GET" && requested != "HEAD" &&
          !(requested == "POST" && sound_post)) {
        error_response(response, 501, "read_only", "首版服务只支持只读观察，配置与训练尚未开放");
      } else {
        response.status = 204;
        response.set_header("Access-Control-Allow-Methods", sound_post ? "GET, HEAD, OPTIONS, POST" : "GET, HEAD, OPTIONS");
        if (sound_post) response.set_header("Access-Control-Allow-Headers", "Content-Type");
      }
      return httplib::Server::HandlerResponse::Handled;
    }
    if (is_api(request.path) && request.method != "GET" && request.method != "HEAD" &&
        !(request.method == "POST" && sound_post)) {
      error_response(response, 501, "read_only", "首版服务只支持只读观察，配置、训练与远程操作尚未开放");
      return httplib::Server::HandlerResponse::Handled;
    }
    // Handled 表示已生成响应；Unhandled 才继续匹配下面的具体路由。
    return httplib::Server::HandlerResponse::Unhandled;
  });
  // id 是 URL 中的配置设备 ID，如 "sensor-1"；不使用 iio:deviceN 或 serial0-0。
  const auto sensor_index_for = [&](const std::string &id) -> std::optional<std::size_t> {
    for (std::size_t index = 0; index < config.sensors.size(); ++index)
      if (config.sensors.at(index).id == id) return index;
    return std::nullopt;
  };
  const auto operation_response = [&](httplib::Response &response, std::size_t index, const OperationReply &reply) {
    if (reply.error) {
      error_response(response, reply.http_status, reply.error->code, reply.error->message);
      return;
    }
    auto document = sound_operation_json(*reply.operation);
    if (reply.operation->state == "succeeded") {
      const auto observation = collector.observations().at(index);
      // 旧任务查询不会拿另一任务的新批次冒充自己的结果。
      if (observation.sound.batch && observation.sound.batch->operation_id == reply.operation->id)
        document["result"] = telemetry_json(config, index, observation);
    }
    json_response(response, document, reply.http_status);
  };
  server.Post(R"(/api/v1/sensors/([A-Za-z0-9_-]+)/iio/operations)",
      [&](const httplib::Request &request, httplib::Response &response) {
    const auto index = sensor_index_for(request.matches[1].str());
    if (!index) { error_response(response, 404, "sensor_not_found", "传感器不存在"); return; }
    const auto document = Json::parse(request.body, nullptr, false);
    // 请求 JSON 必需的字段名，如 "clientRequestId"；它们不是字段值，字段值由下方解析。
    const std::vector<std::string> fields{"key", "value", "expectedRevision", "expectedDeviceGeneration", "clientRequestId"};
    if (!document.is_object() || document.size() != fields.size() ||
        !std::all_of(fields.begin(), fields.end(), [&](const auto &field) {
          return document.contains(field) && document.at(field).is_string();
        })) {
      error_response(response, 400, "invalid_request", "需要 key、value、expectedRevision、expectedDeviceGeneration 和 clientRequestId 字符串");
      return;
    }
    SoundOperationRequest operation{document.at("key").get<std::string>(), document.at("value").get<std::string>(),
      document.at("expectedRevision").get<std::string>(), document.at("expectedDeviceGeneration").get<std::string>(),
      document.at("clientRequestId").get<std::string>()};
    operation_response(response, *index, collector.submit_sound(*index, operation));
  });
  server.Get(R"(/api/v1/sensors/([A-Za-z0-9_-]+)/iio/operations/([A-Za-z0-9_-]+))",
      [&](const httplib::Request &request, httplib::Response &response) {
    const auto index = sensor_index_for(request.matches[1].str());
    if (!index) { error_response(response, 404, "sensor_not_found", "传感器不存在"); return; }
    operation_response(response, *index, collector.sound_operation(*index, request.matches[2].str()));
  });
  // 设备数据接口只复制采集缓存，不在 HTTP 工作线程内访问 sysfs。
  server.Get("/api/v1/snapshot", [&](const httplib::Request &, httplib::Response &response) {
    json_response(response, snapshot_json(config, collector.observations()));
  });
  // R"(...)" 是原始字符串；正则括号捕获稳定传感器 ID，matches[1] 取该组。
  server.Get(R"(/api/v1/sensors/([A-Za-z0-9_-]+)/telemetry)",
             [&](const httplib::Request &request, httplib::Response &response) {
    const auto sensor_id = request.matches[1].str();
    const auto sensor_iterator = std::find_if(config.sensors.begin(), config.sensors.end(),
                                   [&](const SensorConfig &sensor) { return sensor.id == sensor_id; });
    if (sensor_iterator == config.sensors.end()) {
      error_response(response, 404, "sensor_not_found", "传感器不存在"); return;
    }
    // 迭代器位置转为下标，对应 Collector 中相同顺序的观察值。
    const auto sensor_index = static_cast<std::size_t>(std::distance(config.sensors.begin(), sensor_iterator));
    json_response(response, telemetry_json(config, sensor_index, collector.observations().at(sensor_index)));
  });
  // live 说明进程存活；ready 独立判断特征和声音路线。
  server.Get("/api/v1/health/live", [&](const httplib::Request &, httplib::Response &response) {
    json_response(response, {{"status", "alive"}, {"readOnly", !config.enable_sound_capture}});
  });
  server.Get("/api/v1/health/ready", [&](const httplib::Request &, httplib::Response &response) {
    const auto observations = collector.observations();
    std::size_t ready_sensor_count = 0;
    std::size_t acquiring_sensor_count = 0;
    for (const auto &observation : observations) {
      const bool has_converted_measurement = std::any_of(observation.feature.measurements.begin(), observation.feature.measurements.end(),
          [](const auto &measurement_entry) { return measurement_entry.second.quantity.has_value(); });
      const bool connected = observation.mapping && observation.online;
      const bool acquiring_sound = config.enable_sound_capture && connected &&
          observation.sound.busy && !observation.sound.waiting_cleanup && !observation.sound.cleanup_required;
      if (acquiring_sound) ++acquiring_sensor_count;
      const auto sound_age = std::chrono::steady_clock::now() - observation.sound.batch_observed_at;
      const bool fresh_sound = config.enable_sound_capture && connected && !observation.sound.cleanup_required && observation.sound.batch &&
          observation.sound.batch->device_generation == observation.device_generation &&
          sound_age >= std::chrono::steady_clock::duration::zero() &&
          sound_age < std::chrono::milliseconds{config.stale_after_ms};
      if ((feature_fresh(observation.feature, observation.online, config.stale_after_ms, observation.acquisition ? &observation.acquisition->state : nullptr) && has_converted_measurement) ||
           acquiring_sound || fresh_sound) ++ready_sensor_count;
    }
    json_response(response, {{"status", ready_sensor_count == observations.size() ? "ready" : "degraded"},
      {"readySensors", ready_sensor_count}, {"acquiringSensors", acquiring_sensor_count},
      {"configuredSensors", observations.size()}, {"readOnly", !config.enable_sound_capture}},
      ready_sensor_count == observations.size() ? 200 : 503);
  });
  // 先注册具体接口，再兜底 API 404，最后处理静态资源。
  server.Get(R"(/api(?:/.*)?)", [](const httplib::Request &, httplib::Response &response) {
    error_response(response, 404, "not_found", "接口不存在或尚未实现");
  });
  server.Get(R"(/.*)", [&](const httplib::Request &request, httplib::Response &response) {
    static_response(request, response, config.web_root);
  });
  // 保留已生成的具体错误；仅为空响应补充通用错误 JSON。
  server.set_error_handler([](const httplib::Request &, httplib::Response &response) {
    if (response.body.empty())
      error_response(response, response.status, "http_error", "HTTP 请求无法处理");
  });
  // 未捕获的请求异常转为 500，响应不直接暴露内部异常细节。
  server.set_exception_handler([](const httplib::Request &, httplib::Response &response, std::exception_ptr) {
    error_response(response, 500, "internal_error", "服务内部错误，请检查设备日志");
  });
  // port=0 由系统选择空闲端口，便于测试；失败用 -1 表示。
  const int port = config.port == 0 ? server.bind_to_any_port(config.host) :
      (server.bind_to_port(config.host, config.port) ? config.port : -1);
  if (port < 0) { std::cerr << "HTTP 监听失败\n"; return false; }
  std::cout << "Listening on http://" << config.host << ':' << port
            << (config.enable_sound_capture ? " (sound capture enabled)" : " (read-only)") << std::endl;
  std::atomic<bool> finished{false}; // HTTP 结束后通知观察线程退出。
  // 正常线程检查信号标志并调用 stop，信号回调本身不操作 HTTP 对象。
  std::thread signal_watcher([&] {
    while (!finished.load()) {
      if (stopped.load(std::memory_order_relaxed) && server.is_running()) { server.stop(); return; }
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
  });
  bool success = false;
  try { success = server.listen_after_bind(); } // 主线程阻塞在监听循环。
  catch (...) {
    // 异常路径也必须 join，否则销毁仍可 join 的 std::thread 会终止程序。
    finished = true;
    signal_watcher.join();
    throw;
  }
  finished = true;
  signal_watcher.join();
  return success;
}

} // namespace edgesense
