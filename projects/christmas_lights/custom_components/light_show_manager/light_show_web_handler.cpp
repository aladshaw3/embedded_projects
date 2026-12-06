#include "light_show_web_handler.h"
#include "light_show_manager.h"
#include "esphome/core/log.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <span>
#include <esp_http_server.h>
#include "light_show_web_ui.h"

namespace esphome {
namespace light_show {

static const char *const TAG = "light_show_web";

namespace {

std::string extract_query_param(const std::string &url, const char *key) {
  auto qpos = url.find('?');
  if (qpos == std::string::npos) {
    return "";
  }
  std::string query = url.substr(qpos + 1);
  std::string needle = std::string(key) + "=";
  size_t pos = 0;
  while (pos < query.size()) {
    size_t amp = query.find('&', pos);
    std::string token = (amp == std::string::npos) ? query.substr(pos) : query.substr(pos, amp - pos);
    if (token.compare(0, needle.size(), needle) == 0) {
      std::string raw_val = token.substr(needle.size());
      std::string decoded;
      decoded.reserve(raw_val.size());
      for (size_t i = 0; i < raw_val.size(); ++i) {
        if (raw_val[i] == '+') {
          decoded.push_back(' ');
        } else if (raw_val[i] == '%' && i + 2 < raw_val.size() &&
                   std::isxdigit(static_cast<unsigned char>(raw_val[i + 1])) &&
                   std::isxdigit(static_cast<unsigned char>(raw_val[i + 2]))) {
          char hex[3] = {raw_val[i + 1], raw_val[i + 2], '\0'};
          decoded.push_back(static_cast<char>(std::strtol(hex, nullptr, 16)));
          i += 2;
        } else {
          decoded.push_back(raw_val[i]);
        }
      }
      return decoded;
    }
    if (amp == std::string::npos) {
      break;
    }
    pos = amp + 1;
  }
  return "";
}

std::string strip_query(const std::string &url) {
  auto qpos = url.find('?');
  return (qpos == std::string::npos) ? url : url.substr(0, qpos);
}

std::string json_escape(const std::string &s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (char c : s) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        out.push_back(c);
        break;
    }
  }
  return out;
}

}  // namespace

void LightShowScriptSelect::set_manager(LightShowManager *mgr) { this->mgr_ = mgr; }

void LightShowScriptSelect::control(const std::string &value) {
  if (this->mgr_ == nullptr) {
    ESP_LOGW(TAG, "LightShowScriptSelect::control ignored: mgr_ is null (value='%s')", value.c_str());
    return;
  }
  bool ok = this->mgr_->select_and_run_script(value);
  if (!ok) {
    ESP_LOGW(TAG, "LightShowScriptSelect::control failed to select '%s'", value.c_str());
    return;
  }
  this->publish_state(value);
}

void LightShowWebHandler::setup() {
  ESP_LOGCONFIG(TAG, "Setting up LightShowWebHandler...");
  if (this->base_ == nullptr) {
    ESP_LOGW(TAG, "setup() skipped handler registration: web_server base_ is null");
    return;
  }
  this->base_->add_handler(this);
}

void LightShowWebHandler::loop() {
  if (this->mgr_ != nullptr && this->script_select_ != nullptr) {
    uint32_t gen = this->mgr_->script_generation();
    if (gen != this->last_seen_generation_) {
      this->last_seen_generation_ = gen;
      std::vector<std::string> files;
      this->mgr_->list_scripts(files);
      this->refresh_select_options(files, this->mgr_->active_script());
    }
  }
}

float LightShowWebHandler::get_setup_priority() const { return setup_priority::LATE; }

void LightShowWebHandler::set_manager(LightShowManager *mgr) { this->mgr_ = mgr; }

void LightShowWebHandler::set_web_server(web_server_base::WebServerBase *base) { this->base_ = base; }

void LightShowWebHandler::set_studio_link(text_sensor::TextSensor *sensor) { this->studio_link_ = sensor; }

void LightShowWebHandler::set_script_select(LightShowScriptSelect *sel) { this->script_select_ = sel; }

void LightShowWebHandler::refresh_select_options(const std::vector<std::string> &files, const std::string &active) {
  if (this->script_select_ == nullptr) {
    return;
  }
  this->script_options_ = files;
  this->script_option_ptrs_.clear();
  this->script_option_ptrs_.init(this->script_options_.size());
  for (const auto &f : this->script_options_) {
    this->script_option_ptrs_.push_back(f.c_str());
  }
  this->script_select_->traits.set_options(this->script_option_ptrs_);
  if (!active.empty()) {
    bool found = std::find(this->script_options_.begin(), this->script_options_.end(), active) !=
                 this->script_options_.end();
    if (found) {
      this->script_select_->publish_state(active);
    } else {
      ESP_LOGW(TAG, "Skipping publish_state for active script '%s' not in select options (count=%zu)",
               active.c_str(), this->script_options_.size());
    }
  }
}

bool LightShowWebHandler::canHandle(AsyncWebServerRequest *request) const {
  if (request == nullptr) {
    return false;
  }
  char url_buf[AsyncWebServerRequest::URL_BUF_SIZE]{};
  auto path_ref = request->url_to(std::span<char, AsyncWebServerRequest::URL_BUF_SIZE>(url_buf));
  std::string path(path_ref.c_str(), path_ref.size());
  return path == "/lua" || path == "/lua/" || path == "/lua/run" || path == "/lua/upload" ||
         path == "/lua/scripts" || path == "/lua/files" || path == "/lua/read" || path == "/lua/select" ||
         path == "/lua/delete" || path == "/lua/logs" || path == "/lua/vram" || path == "/lua/clear";
}

void LightShowWebHandler::handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index,
                                   size_t total) {
  (void) request;
  if (this->mgr_ == nullptr || data == nullptr) {
    ESP_LOGW(TAG, "handleBody skipped: mgr=%p data=%p", this->mgr_, data);
    return;
  }
  if (index == 0) {
    this->mgr_->reset_staging();
  }
  bool ok = this->mgr_->append_staging(data, len, total);
  if (!ok) {
    ESP_LOGE(TAG, "handleBody append failed: index=%zu len=%zu total=%zu staging_len=%zu overflow=%d",
             index, len, total, this->mgr_->staging_len(), this->mgr_->staging_overflow() ? 1 : 0);
    return;
  }
  ESP_LOGI(TAG, "handleBody index=%zu len=%zu total=%zu staging_len=%zu ok=1",
           index, len, total, this->mgr_->staging_len());
}

void LightShowWebHandler::handleRequest(AsyncWebServerRequest *request) {
  if (request == nullptr || this->mgr_ == nullptr) {
    if (request != nullptr) {
      ESP_LOGE(TAG, "handleRequest failed: LightShowManager not initialized");
      request->send(500, "text/plain", "LightShowManager not initialized");
    }
    return;
  }

  httpd_req_t *raw_req = *request;
  const std::string full_url = (raw_req != nullptr && raw_req->uri[0] != '\0') ? raw_req->uri : "";
  const std::string path = strip_query(full_url);

  if ((path == "/lua" || path == "/lua/") && request->method() == HTTP_GET) {
    request->send(200, "text/html", lua_web::LUA_WEB_UI_HTML);
    return;
  }

  if (path == "/lua/files" && request->method() == HTTP_GET) {
    std::vector<std::string> files;
    this->mgr_->list_scripts(files);
    std::string json = "{\"sd_enabled\":false,\"active\":\"";
    json += json_escape(this->mgr_->active_script());
    json += "\",\"files\":[";
    for (size_t i = 0; i < files.size(); ++i) {
      if (i > 0) json += ",";
      json += "\"" + json_escape(files[i]) + "\"";
    }
    json += "]}";
    request->send(200, "application/json", json.c_str());
    return;
  }

  if (path == "/lua/scripts" && request->method() == HTTP_GET) {
    std::string json = this->mgr_->list_scripts_json();
    request->send(200, "application/json", json.c_str());
    return;
  }

  if (path == "/lua/read" && request->method() == HTTP_GET) {
    std::string name = extract_query_param(full_url, "name");
    if (name.empty()) {
      name = extract_query_param(full_url, "filename");
    }
    std::string content;
    int http_code = 404;
    if (this->mgr_->read_script(name, content, http_code)) {
      request->send(200, "text/plain", content.c_str());
    } else {
      ESP_LOGW(TAG, "GET /lua/read failed for '%s' (code=%d): %s",
               name.c_str(), http_code, content.empty() ? "Script not found" : content.c_str());
      request->send(http_code > 0 ? http_code : 404, "text/plain",
                    content.empty() ? "Script not found" : content.c_str());
    }
    return;
  }

  if (path == "/lua/select" && request->method() == HTTP_POST) {
    std::string name = extract_query_param(full_url, "name");
    if (name.empty()) {
      name = extract_query_param(full_url, "filename");
    }
    bool ok = this->mgr_->select_and_run_script(name);
    if (!ok) {
      ESP_LOGW(TAG, "POST /lua/select failed for '%s'", name.c_str());
    }
    request->send(ok ? 200 : 400, "text/plain", ok ? "Selected and running" : "Failed to select script");
    return;
  }

  if (path == "/lua/delete" && (request->method() == HTTP_DELETE || request->method() == HTTP_POST)) {
    std::string name = extract_query_param(full_url, "name");
    if (name.empty()) {
      name = extract_query_param(full_url, "filename");
    }
    std::string status;
    bool ok = this->mgr_->delete_script(name, status);
    if (!ok) {
      ESP_LOGW(TAG, "DELETE/POST /lua/delete failed for '%s': %s", name.c_str(), status.c_str());
    }
    request->send(ok ? 200 : 400, "text/plain", status.empty() ? (ok ? "Deleted" : "Delete failed") : status.c_str());
    return;
  }

  if (path == "/lua/vram" && request->method() == HTTP_GET) {
    size_t snap_len = 0;
    const uint8_t *snap = this->mgr_->prepare_vram_snapshot(snap_len);
    if (snap == nullptr || snap_len == 0) {
      if (raw_req != nullptr) {
        httpd_resp_set_status(raw_req, "204 No Content");
        httpd_resp_set_type(raw_req, "application/octet-stream");
        httpd_resp_set_hdr(raw_req, "Access-Control-Allow-Origin", "*");
        httpd_resp_send(raw_req, nullptr, 0);
      } else {
        request->send(204, "application/octet-stream", "");
      }
      return;
    }

    if (raw_req != nullptr) {
      httpd_resp_set_status(raw_req, "200 OK");
      httpd_resp_set_type(raw_req, "application/octet-stream");
      httpd_resp_set_hdr(raw_req, "Access-Control-Allow-Origin", "*");
      httpd_resp_send(raw_req, reinterpret_cast<const char *>(snap),
                      static_cast<ssize_t>(snap_len));
      return;
    }

    std::string payload(reinterpret_cast<const char *>(snap), snap_len);
    request->send(200, "application/octet-stream", payload.c_str());
    return;
  }
  if (path == "/lua/vram" && request->method() == HTTP_POST) {
    const char *buf = this->mgr_->staging_buffer();
    size_t len = this->mgr_->staging_len();
    bool overflow = this->mgr_->staging_overflow();
    if (overflow || buf == nullptr) {
      ESP_LOGE(TAG, "POST /lua/vram rejected: overflow=%d buf=%p len=%zu",
               overflow ? 1 : 0, buf, len);
      this->mgr_->reset_staging();
      request->send(413, "text/plain", "Payload too large or staging buffer unavailable");
      return;
    }
    if (len == 0) {
      ESP_LOGW(TAG, "POST /lua/vram received empty payload");
      this->mgr_->reset_staging();
      request->send(400, "text/plain", "ERR: empty VRAM payload");
      return;
    }

    std::string strip_id = extract_query_param(full_url, "strip");
    if (strip_id.empty()) {
      strip_id = extract_query_param(full_url, "channel");
    }
    if (strip_id.empty()) {
      this->mgr_->reset_staging();
      request->send(400, "text/plain", "ERR: missing strip parameter");
      return;
    }

    std::string offset_str = extract_query_param(full_url, "offset");
    size_t offset = offset_str.empty() ? 0 : static_cast<size_t>(std::strtoull(offset_str.c_str(), nullptr, 10));

    std::string white_str = extract_query_param(full_url, "white");
    bool has_white = (white_str == "1" || white_str == "true");

    std::string show_str = extract_query_param(full_url, "show");
    bool show = show_str.empty() ? true : (show_str == "1" || show_str == "true");

    bool ok = this->mgr_->write_vram(strip_id, offset, reinterpret_cast<const uint8_t *>(buf),
                                     len, has_white, show);
    this->mgr_->reset_staging();
    if (!ok) {
      ESP_LOGW(TAG, "POST /lua/vram failed: strip='%s' offset=%zu len=%zu white=%d show=%d",
               strip_id.c_str(), offset, len, has_white ? 1 : 0, show ? 1 : 0);
      request->send(400, "text/plain", "ERR: write_vram failed");
      return;
    }

    request->send(200, "text/plain", "OK");
    return;
  }

  if (path == "/lua/logs" && request->method() == HTTP_GET) {
    std::string json = this->mgr_->get_logs_json();
    request->send(200, "application/json", json.c_str());
    return;
  }

  if (path == "/lua/run" && request->method() == HTTP_POST) {
    const char *buf = this->mgr_->staging_buffer();
    size_t len = this->mgr_->staging_len();
    bool overflow = this->mgr_->staging_overflow();
    if (overflow || buf == nullptr) {
      ESP_LOGE(TAG, "POST /lua/run rejected: overflow=%d buf=%p len=%zu",
               overflow ? 1 : 0, buf, len);
      this->mgr_->reset_staging();
      request->send(413, "text/plain", "Payload too large or staging buffer unavailable");
      return;
    }
    if (len == 0) {
      ESP_LOGW(TAG, "POST /lua/run received empty body (staging_len=0)");
      this->mgr_->reset_staging();
      request->send(400, "text/plain", "ERR: empty script payload");
      return;
    }

    std::string status;
    std::string filename = extract_query_param(full_url, "filename");
    if (filename.empty()) {
      filename = "ram_script.lua";
    }
    ESP_LOGI(TAG, "Run request path=%s filename=%s staging_len=%zu", path.c_str(), filename.c_str(), len);
    bool ok = this->mgr_->upload_and_run_script(filename, reinterpret_cast<const uint8_t *>(buf), len, status);
    this->mgr_->reset_staging();
    if (!ok) {
      ESP_LOGE(TAG, "POST /lua/run failed: status=\"%s\"", status.c_str());
    } else {
      ESP_LOGI(TAG, "POST /lua/run ok=1 status=\"%s\"", status.c_str());
    }
    request->send(ok ? 200 : 400, "text/plain", status.c_str());
    return;
  }
  if (path == "/lua/clear" && request->method() == HTTP_POST) {
    std::string status;
    bool ok = this->mgr_->clear_script(status);
    if (!ok) {
      ESP_LOGW(TAG, "POST /lua/clear failed: %s", status.c_str());
    }
    request->send(ok ? 200 : 400, "text/plain",
                  status.empty() ? (ok ? "Cleared active script" : "Failed to clear script")
                                 : status.c_str());
    return;
  }
  if (path == "/lua/upload" && request->method() == HTTP_POST) {
    const char *buf = this->mgr_->staging_buffer();
    size_t len = this->mgr_->staging_len();
    bool overflow = this->mgr_->staging_overflow();
    if (overflow || buf == nullptr) {
      ESP_LOGE(TAG, "POST /lua/upload rejected: overflow=%d buf=%p len=%zu",
               overflow ? 1 : 0, buf, len);
      this->mgr_->reset_staging();
      request->send(413, "text/plain", "Payload too large or staging buffer unavailable");
      return;
    }
    if (len == 0) {
      ESP_LOGW(TAG, "POST /lua/upload received empty body (staging_len=0)");
      this->mgr_->reset_staging();
      request->send(400, "text/plain", "ERR: empty script payload");
      return;
    }

    std::string filename = extract_query_param(full_url, "name");
    if (filename.empty()) {
      filename = extract_query_param(full_url, "filename");
    }
    if (filename.empty()) {
      filename = "uploaded.lua";
    }

    ESP_LOGI(TAG, "Upload request path=%s filename=%s staging_len=%zu overflow=%d",
             path.c_str(), filename.c_str(), len, overflow ? 1 : 0);
    std::string status;
    bool ok = this->mgr_->upload_and_run_script(filename, reinterpret_cast<const uint8_t *>(buf), len, status);
    this->mgr_->reset_staging();
    if (!ok) {
      ESP_LOGE(TAG, "POST /lua/upload failed: status=\"%s\"", status.c_str());
    } else {
      ESP_LOGI(TAG, "upload_and_run_script ok=1 status=\"%s\"", status.c_str());
    }
    request->send(ok ? 200 : 400, "text/plain", status.c_str());
    return;
  }

  ESP_LOGW(TAG, "Unhandled route method=%d path=%s full_url=%s",
           static_cast<int>(request->method()), path.c_str(), full_url.c_str());
  request->send(404, "text/plain", "Not found");
}

}  // namespace light_show
}  // namespace esphome