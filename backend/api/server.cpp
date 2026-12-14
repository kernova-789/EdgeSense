#include "api/server.hpp"
#include "api/history_routes.hpp"
#include "api/http_support.hpp"
#include "api/serialization.hpp"
#include "collector/collector.hpp"
#include "common/support.hpp"
#include "storage/storage.hpp"

#include <httplib.h>

#include <algorithm>
#include <atomic>
#include <exception>
#include <iostream>
#include <regex>
#include <thread>

namespace edgesense {
namespace {
using Json = nlohmann::json;

int http_status_for(OperationDisposition disposition) {
  switch (disposition) {
  case OperationDisposition::found: return 200;
  case OperationDisposition::accepted: return 202;
  case OperationDisposition::invalid_request: return 400;
  case OperationDisposition::not_found: return 404;
  case OperationDisposition::conflict: return 409;
  case OperationDisposition::capacity_exhausted: return 429;
  case OperationDisposition::unsupported: return 501;
  case OperationDisposition::stopped: return 503;
  }
  return 500;
}

// path 为 HTTP 请求路径，例 "/api/v1/snapshot" 或 "/index.html"。
bool is_api(const std::string &path) {
  return path == "/api" || path.rfind("/api/", 0) == 0;
}

// path 例 "/api/v1/sensors/sensor-1/iio/operations"。
bool is_operation_path(const std::string &path) {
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
  for (const auto &part : relative) {
    if (part.string().rfind(".", 0) == 0) {
      error_response(response, 404, "not_found", "资源不存在");
      return;
    }
  }
  std::error_code ec;
  const auto canonical_root = std::filesystem::canonical(root, ec);
  if (ec) { error_response(response, 503, "web_unavailable", "静态资源目录不可用"); return; }
  auto file = std::filesystem::weakly_canonical(canonical_root / relative, ec);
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
    if (!relative.has_extension() && request.get_header_value("Accept").find("text/html") != std::string::npos)
      file = canonical_root / "index.html";
    else { error_response(response, 404, "not_found", "资源不存在"); return; }
  }
  file = std::filesystem::canonical(file, ec);
  if (ec || !contains(file) || !std::filesystem::is_regular_file(file, ec)) {
    error_response(response, 404, "not_found", "资源不存在");
    return;
  }
  response.set_file_content(file.string());
  response.set_header("X-Content-Type-Options", "nosniff");
}

// body 为 POST /iio/operations 的原始 JSON 请求体，例 "{\"key\":\"feature/sensor_raw_capture\",\"value\":\"4096\",...}"。
bool parse_operation_body(const std::string &body, OperationRequest &out) {
  const auto document = Json::parse(body, nullptr, false);
  if (!document.is_object()) return false;
  for (const char *meta : {"expectedRevision", "expectedDeviceGeneration", "clientRequestId"}) {
    if (!document.contains(meta) || !document.at(meta).is_string()) return false;
  }
  out.expected_revision = document.at("expectedRevision").get<std::string>();
  out.expected_device_generation = document.at("expectedDeviceGeneration").get<std::string>();
  out.client_request_id = document.at("clientRequestId").get<std::string>();

  if (document.contains("settings")) {
    if (document.size() != 4 || !document.at("settings").is_object() ||
        document.at("settings").empty() || document.at("settings").size() > 32)
      return false;
    out.attribute_key = "configuration";
    out.requested_value.clear();
    for (const auto &[key, value] : document.at("settings").items()) {
      if (!value.is_string()) return false;
      out.settings.emplace(key, value.get<std::string>());
    }
    return true;
  }

  if (document.size() != 5 || !document.contains("key") || !document.at("key").is_string() ||
      !document.contains("value") || !document.at("value").is_string())
    return false;
  out.attribute_key = document.at("key").get<std::string>();
  out.requested_value = document.at("value").get<std::string>();
  return true;
}

} // namespace

bool serve_http(Collector &collector, const HttpConfig &http, const std::atomic<bool> &stopped,
                StorageService *storage) {
  const auto &config = collector.config();
  const bool has_storage = storage != nullptr;
  std::unique_ptr<Monitor> monitor;
  if (has_storage && !http.monitoring.state_file.empty())
    monitor = std::make_unique<Monitor>(http.monitoring, collector, *storage);
  const auto actor_for = [&](const httplib::Request &request) -> std::string {
    if (request.remote_addr != "127.0.0.1" && request.remote_addr != "::1" && request.remote_addr != "::ffff:127.0.0.1") return {};
    if (http.monitoring.operators.empty()) return "local";
    const auto header = request.get_header_value("Authorization");
    if (header.rfind("Bearer ", 0) != 0) return {};
    const auto presented = std::string_view(header).substr(7);
    std::string actor;
    for (const auto &[name, token] : http.monitoring.operators) {
      if (token.size() != presented.size()) continue;
      unsigned char difference = 0;
      for (std::size_t i = 0; i < token.size(); ++i)
        difference |= static_cast<unsigned char>(token[i] ^ presented[i]);
      if (difference == 0) actor = name;
    }
    return actor;
  };
  const auto snapshot_document = [&] {
    auto snapshot = snapshot_json(config, collector.observations(), has_storage);
    if (monitor) monitor->decorate_snapshot(snapshot);
    return snapshot;
  };
  httplib::Server server;
  server.new_task_queue = [] { return new httplib::ThreadPool(8, 8, 32); };
  server.set_read_timeout(5);
  server.set_write_timeout(15);
  server.set_keep_alive_timeout(2);
  server.set_keep_alive_max_count(10);
  server.set_payload_max_length(16384);
  server.set_pre_routing_handler([&](const httplib::Request &request, httplib::Response &response) {
    const auto origin = request.get_header_value("Origin");
    if (!origin.empty()) {
      const auto host = request.get_header_value("Host");
      static const std::regex local_authority(R"((?:localhost|127\.0\.0\.1|\[::1\])(?::[0-9]+)?)");
      const bool same_origin = !host.empty() && (origin == "http://" + host || origin == "https://" + host) &&
          (request.method != "POST" || !http.monitoring.operators.empty() || std::regex_match(host, local_authority));
      const bool allowed = std::find(http.cors_origins.begin(), http.cors_origins.end(), origin) != http.cors_origins.end();
      if (!same_origin && !allowed) {
        error_response(response, 403, "origin_forbidden", "未授权的跨域来源");
        return httplib::Server::HandlerResponse::Handled;
      }
      if (allowed) {
        response.set_header("Access-Control-Allow-Origin", origin);
        response.set_header("Vary", "Origin");
      }
    }
    static const std::regex monitor_post(R"(/api/v1/(?:machines|monitoring/(?:bindings|work)|alarms/[A-Za-z0-9_.:-]+/acknowledge))");
    const bool post_allowed = (config.writable() && is_operation_path(request.path)) ||
                              (has_storage && is_history_post_path(request.path)) ||
                              (monitor && std::regex_match(request.path, monitor_post));
    if (is_api(request.path) && request.method == "OPTIONS") {
      const auto requested = request.get_header_value("Access-Control-Request-Method");
      if (!requested.empty() && requested != "GET" && requested != "HEAD" &&
          !(requested == "POST" && post_allowed)) {
        error_response(response, 501, "read_only", "请求未对应已启用的设备或历史操作");
      } else {
        response.status = 204;
        response.set_header("Access-Control-Allow-Methods",
                            post_allowed ? "GET, HEAD, OPTIONS, POST" : "GET, HEAD, OPTIONS");
        if (post_allowed) response.set_header("Access-Control-Allow-Headers", "Content-Type, Authorization");
      }
      return httplib::Server::HandlerResponse::Handled;
    }
    if (is_api(request.path) && request.method != "GET" && request.method != "HEAD" &&
        !(request.method == "POST" && post_allowed)) {
      error_response(response, 501, "read_only", "请求未对应已启用的设备或历史操作");
      return httplib::Server::HandlerResponse::Handled;
    }
    if (request.method == "POST" && post_allowed && actor_for(request).empty()) {
      error_response(response, 403, "operator_required", "写入需要本机连接或由本机 HTTPS 代理转发，并通过操作员授权");
      return httplib::Server::HandlerResponse::Handled;
    }
    return httplib::Server::HandlerResponse::Unhandled;
  });

  const auto sensor_index_for = [&](const std::string &id) -> std::optional<std::size_t> {
    for (std::size_t index = 0; index < config.sensors.size(); ++index)
      if (config.sensors.at(index).id == id) return index;
    return std::nullopt;
  };

  const auto operation_response = [&](httplib::Response &response, std::size_t index, const OperationReply &reply) {
    if (reply.error) {
      error_response(response, http_status_for(reply.disposition), reply.error->code, reply.error->message);
      return;
    }
    auto document = operation_json(*reply.operation);
    if (reply.operation->state == "succeeded") {
      const auto observation = collector.observation(index);
      const auto kind = reply.operation->report.kind;
      if (kind == OperationKind::batch_capture) {
        auto result_obs = observation;
        auto &wf = result_obs.waveform(reply.operation->report.route);
        const auto matched = (wf.batch && wf.batch->operation_id == reply.operation->id) ? wf.batch :
            ((wf.manual_batch && wf.manual_batch->operation_id == reply.operation->id) ? wf.manual_batch : nullptr);
        if (matched) {
          wf.batch = matched;
          document["result"] = telemetry_json(config, index, result_obs, has_storage);
        }
      } else if (observation.device_generation == reply.operation->request.expected_device_generation) {
        document["result"] = telemetry_json(config, index, observation, has_storage);
      }
    }
    json_response(response, document, http_status_for(reply.disposition));
  };

  server.Post(R"(/api/v1/sensors/([A-Za-z0-9_-]+)/iio/operations)",
      [&](const httplib::Request &request, httplib::Response &response) {
    const auto index = sensor_index_for(request.matches[1].str());
    if (!index) { error_response(response, 404, "sensor_not_found", "传感器不存在"); return; }
    OperationRequest operation;
    if (!parse_operation_body(request.body, operation)) {
      error_response(response, 400, "invalid_request",
                     "需要 (key, value) 或非空 settings 字符串映射，以及 expectedRevision、expectedDeviceGeneration 和 clientRequestId 字符串");
      return;
    }
    const auto reply = collector.submit_operation(*index, operation);
    if (monitor && reply.operation) monitor->audit_device(*reply.operation, actor_for(request));
    operation_response(response, *index, reply);
  });

  server.Get(R"(/api/v1/sensors/([A-Za-z0-9_-]+)/iio/operations/([A-Za-z0-9_-]+))",
      [&](const httplib::Request &request, httplib::Response &response) {
    const auto index = sensor_index_for(request.matches[1].str());
    if (!index) { error_response(response, 404, "sensor_not_found", "传感器不存在"); return; }
    operation_response(response, *index, collector.operation(*index, request.matches[2].str()));
  });

  server.Get("/api/v1/snapshot", [&](const httplib::Request &, httplib::Response &response) {
    json_response(response, snapshot_document());
  });

  if (monitor) {
    server.Get("/api/v1/monitoring", [&](const httplib::Request &, httplib::Response &response) {
      json_response(response, monitor->state());
    });
    const auto body = [](const httplib::Request &req) {
      auto value = Json::parse(req.body, nullptr, false);
      if (!value.is_object()) throw std::invalid_argument("需要 JSON 对象");
      return value;
    };
    const auto mutate = [&, body](const httplib::Request &req, httplib::Response &res, auto action) {
      try {
        ((*monitor).*action)(body(req), actor_for(req));
        json_response(res, snapshot_document());
      } catch (const std::invalid_argument &e) { error_response(res, 400, "invalid_request", e.what()); }
      catch (const Json::exception &) { error_response(res, 400, "invalid_request", "监测字段类型无效"); }
    };
    server.Post("/api/v1/machines", [mutate](const auto &req, auto &res) { mutate(req, res, &Monitor::save_machine); });
    server.Post("/api/v1/monitoring/bindings", [mutate](const auto &req, auto &res) { mutate(req, res, &Monitor::save_binding); });
    server.Post("/api/v1/monitoring/work", [mutate](const auto &req, auto &res) { mutate(req, res, &Monitor::record_work); });
    server.Post(R"(/api/v1/alarms/([A-Za-z0-9_.:-]+)/acknowledge)", [&, body](const auto &req, auto &res) {
      try {
        const auto note = body(req).value("note", "");
        if (note.size() > 512) throw std::invalid_argument("告警备注过长");
        if (!monitor->acknowledge(req.matches[1].str(), actor_for(req), note)) {
          error_response(res, 404, "alarm_not_found", "告警不存在");
          return;
        }
        json_response(res, snapshot_document());
      } catch (const std::invalid_argument &e) { error_response(res, 400, "invalid_request", e.what()); }
      catch (const Json::exception &) { error_response(res, 400, "invalid_request", "备注字段类型无效"); }
    });
  }

  server.Get(R"(/api/v1/sensors/([A-Za-z0-9_-]+)/telemetry)",
             [&](const httplib::Request &request, httplib::Response &response) {
    const auto index = sensor_index_for(request.matches[1].str());
    if (!index) { error_response(response, 404, "sensor_not_found", "传感器不存在"); return; }
    json_response(response, telemetry_json(config, *index, collector.observation(*index), has_storage));
  });

  server.Get("/api/v1/health/live", [&](const httplib::Request &, httplib::Response &response) {
    json_response(response, {{"status", "alive"}, {"readOnly", !config.writable()},
      {"featureCapture", config.enable_feature_capture},
      {"rawCapture", config.enable_raw_capture},
      {"soundCapture", config.enable_sound_capture},
      {"configuration", config.enable_configuration},
      {"historyStorage", has_storage}});
  });

  server.Get("/api/v1/health/ready", [&](const httplib::Request &, httplib::Response &response) {
    const auto health = collector.readiness();
    json_response(response, {{"status", health.ready() ? "ready" : "degraded"},
      {"readySensors", health.ready_sensors}, {"acquiringSensors", health.acquiring_sensors},
      {"configuredSensors", health.configured_sensors}, {"readOnly", !config.writable()},
      {"featureCapture", config.enable_feature_capture},
      {"rawCapture", config.enable_raw_capture},
      {"soundCapture", config.enable_sound_capture},
      {"configuration", config.enable_configuration},
      {"historyStorage", has_storage}},
      health.ready() ? 200 : 503);
  });

  register_history_routes(server, collector, storage, actor_for, !http.monitoring.operators.empty());

  server.Get(R"(/api(?:/.*)?)", [](const httplib::Request &, httplib::Response &response) {
    error_response(response, 404, "not_found", "接口不存在或尚未实现");
  });
  server.Get(R"(/.*)", [&](const httplib::Request &request, httplib::Response &response) {
    static_response(request, response, http.web_root);
  });
  server.set_error_handler([](const httplib::Request &, httplib::Response &response) {
    if (response.body.empty())
      error_response(response, response.status, "http_error", "HTTP 请求无法处理");
  });
  server.set_exception_handler([](const httplib::Request &request, httplib::Response &response,
                                  std::exception_ptr eptr) {
    std::string detail = "未知异常";
    if (eptr) {
      try {
        std::rethrow_exception(eptr);
      } catch (const std::exception &err) {
        detail = err.what();
      } catch (...) {
      }
    }
    log_error("http", request.method + " " + request.path + " 未捕获异常：" + detail);
    error_response(response, 500, "internal_error", "服务内部错误，请检查设备日志");
  });

  const int port = http.port == 0 ? server.bind_to_any_port(http.host) :
      (server.bind_to_port(http.host, http.port) ? http.port : -1);
  if (port < 0) { std::cerr << "HTTP 监听失败\n"; return false; }
  std::cout << "Listening on http://" << http.host << ':' << port
            << (config.writable() ? " (operations enabled)" : " (read-only)") << std::endl;
  std::atomic<bool> finished{false};
  std::thread monitoring_worker;
  if (monitor) monitoring_worker = std::thread([&] {
    while (!finished.load()) {
      try { monitor->tick(); }
      catch (const std::exception &error) { log_warn("monitor", error.what()); }
      for (int i = 0; i < 10 && !finished.load(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  });
  std::thread signal_watcher([&] {
    while (!finished.load()) {
      if (stopped.load(std::memory_order_relaxed) && server.is_running()) { server.stop(); return; }
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
  });
  bool success = false;
  try { success = server.listen_after_bind(); }
  catch (...) {
    finished = true;
    signal_watcher.join();
    if (monitoring_worker.joinable()) monitoring_worker.join();
    throw;
  }
  finished = true;
  signal_watcher.join();
  if (monitoring_worker.joinable()) monitoring_worker.join();
  return success;
}

} // namespace edgesense
