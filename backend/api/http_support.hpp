#pragma once

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <string>

namespace edgesense {

// 统一 JSON 响应头、状态码与编码；no-store 避免浏览器缓存实时观察或历史结果。
inline void json_response(httplib::Response &response, const nlohmann::json &body, int status = 200) {
  response.status = status;
  response.set_header("Cache-Control", "no-store");
  response.set_header("X-Content-Type-Options", "nosniff");
  response.set_content(body.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace),
                       "application/json; charset=utf-8");
}

// code 为机器错误码（例 "invalid_request"、"not_found"）；message 为可读错误说明（例 "接口或静态资源不存在"）。
inline void error_response(httplib::Response &response, int status,
                           const std::string &code, const std::string &message) {
  json_response(response, {{"code", code}, {"message", message}}, status);
}

} // namespace edgesense
