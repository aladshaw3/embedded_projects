#include "lua_web.h"
#include "lua_web_ui.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include "driver/sdmmc_host.h"
#include "esp_vfs_fat.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdmmc_cmd.h"

#if CONFIG_IDF_TARGET_ESP32P4
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#endif

namespace esphome {
namespace lua_web {

static const char *const TAG = "lua_web";

namespace {

class PsramSnapshotResponse : public AsyncWebServerResponse {
 public:
  PsramSnapshotResponse(const AsyncWebServerRequest *request, uint8_t *buf, size_t len)
      : AsyncWebServerResponse(request), buf_(buf), len_(len) {}

  ~PsramSnapshotResponse() override {
    if (this->buf_ != nullptr) {
      heap_caps_free(this->buf_);
      this->buf_ = nullptr;
    }
  }

  const char *get_content_data() const override { return reinterpret_cast<const char *>(this->buf_); }
  size_t get_content_size() const override { return this->len_; }

 private:
  uint8_t *buf_{nullptr};
  size_t len_{0};
};

bool parse_has_white_param(AsyncWebServerRequest *request) {
  if (request->hasParam("has_white")) {
    std::string val = request->getParam("has_white")->value().c_str();
    return val == "1" || val == "true" || val == "TRUE" || val == "rgbw";
  }
  if (request->hasParam("format")) {
    std::string fmt = request->getParam("format")->value().c_str();
    return fmt == "rgbw" || fmt == "RGBW";
  }
  return false;
}

}  // namespace

void LuaScriptSelect::control(const std::string &value) {
  if (this->parent_ != nullptr && this->parent_->select_script_from_ui(value)) {
    this->publish_state(value);
  }
}

void LuaWebComponent::free_buffer() {
  if (this->psram_buf_ != nullptr) {
    heap_caps_free(this->psram_buf_);
    this->psram_buf_ = nullptr;
  }
  this->buf_len_ = 0;
  this->buf_cap_ = 0;
}

std::string LuaWebComponent::sanitize_filename(const std::string &raw) {
  std::string clean;
  for (char c : raw) {
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.') {
      clean.push_back(c);
    }
  }
  if (clean.empty() || clean == "." || clean == "..") {
    return "";
  }
  return clean;
}

void LuaWebComponent::save_active_choice_nvs(const std::string &filename) {
  nvs_handle_t handle;
  if (nvs_open("lua_web", NVS_READWRITE, &handle) == ESP_OK) {
    nvs_set_str(handle, "active", filename.c_str());
    nvs_commit(handle);
    nvs_close(handle);
  }
}

std::string LuaWebComponent::load_active_choice_nvs() {
  nvs_handle_t handle;
  std::string result;
  if (nvs_open("lua_web", NVS_READONLY, &handle) == ESP_OK) {
    size_t len = 0;
    if (nvs_get_str(handle, "active", nullptr, &len) == ESP_OK && len > 1) {
      char *buf = new char[len];
      if (nvs_get_str(handle, "active", buf, &len) == ESP_OK) {
        result = buf;
      }
      delete[] buf;
    }
    nvs_close(handle);
  }
  return result;
}

bool LuaWebComponent::mount_sdcard() {
  esp_vfs_fat_sdmmc_mount_config_t mount_config = {
      .format_if_mount_failed = false,
      .max_files = 5,
      .allocation_unit_size = 16 * 1024,
  };

  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.slot = SDMMC_HOST_SLOT_0;
  host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;

  sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
  slot_config.width = 4;
  slot_config.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

#if CONFIG_IDF_TARGET_ESP32P4
  sd_pwr_ctrl_ldo_config_t ldo_config = {.ldo_chan_id = 4};
  sd_pwr_ctrl_handle_t pwr_ctrl_handle = nullptr;
  if (sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr_ctrl_handle) == ESP_OK) {
    host.pwr_ctrl_handle = pwr_ctrl_handle;
  }
  slot_config.clk = GPIO_NUM_43;
  slot_config.cmd = GPIO_NUM_44;
  slot_config.d0 = GPIO_NUM_39;
  slot_config.d1 = GPIO_NUM_40;
  slot_config.d2 = GPIO_NUM_41;
  slot_config.d3 = GPIO_NUM_42;
#endif

  sdmmc_card_t *card = nullptr;
  esp_err_t ret = esp_vfs_fat_sdmmc_mount(this->sd_mount_path_.c_str(), &host, &slot_config, &mount_config, &card);
  if (ret != ESP_OK) {
    ESP_LOGW(TAG, "SD mount failed (%s); falling back to RAM-only mode", esp_err_to_name(ret));
    return false;
  }

  this->sd_mounted_ = true;
  ESP_LOGI(TAG, "Mounted SD card at %s", this->sd_mount_path_.c_str());
  return true;
}

void LuaWebComponent::refresh_select_options() {
  if (!this->sd_mounted_ || this->script_select_ == nullptr) {
    return;
  }
  this->script_options_.clear();
  DIR *dir = opendir(this->sd_mount_path_.c_str());
  if (dir != nullptr) {
    struct dirent *entry;
    while ((entry = readdir(dir)) != nullptr) {
      std::string name = entry->d_name;
      if (name.size() > 4 && name.substr(name.size() - 4) == ".lua") {
        this->script_options_.push_back(std::move(name));
      }
    }
    closedir(dir);
  }
  if (this->script_options_.empty()) {
    this->script_options_.push_back(this->active_script_);
  }

  this->script_option_ptrs_.init(this->script_options_.size());
  for (const auto &opt : this->script_options_) {
    this->script_option_ptrs_.push_back(opt.c_str());
  }
  this->script_select_->traits.set_options(this->script_option_ptrs_);
  this->script_select_->publish_state(this->active_script_);
}

bool LuaWebComponent::save_script_to_sd(const std::string &filename, const char *data, size_t len) {
  if (!this->sd_mounted_) {
    return false;
  }
  std::string full_path = this->sd_mount_path_ + "/" + filename;
  std::string tmp_path = full_path + ".tmp";

  FILE *f = std::fopen(tmp_path.c_str(), "wb");
  if (f == nullptr) {
    return false;
  }
  size_t written = std::fwrite(data, 1, len, f);
  std::fflush(f);
  std::fclose(f);

  if (written != len) {
    return false;
  }
  std::remove(full_path.c_str());
  std::rename(tmp_path.c_str(), full_path.c_str());
  return true;
}

bool LuaWebComponent::load_and_run_script(const std::string &filename) {
  if (!this->sd_mounted_ || filename.empty()) {
    return false;
  }
  std::string full_path = this->sd_mount_path_ + "/" + filename;

  struct stat st;
  if (stat(full_path.c_str(), &st) != 0 || st.st_size <= 0 ||
      static_cast<size_t>(st.st_size) > this->max_script_size_) {
    ESP_LOGW(TAG, "Script %s missing, empty, or exceeds max size", full_path.c_str());
    return false;
  }

  size_t len = static_cast<size_t>(st.st_size);
  char *buf = static_cast<char *>(heap_caps_malloc(len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (buf == nullptr) {
    return false;
  }

  FILE *f = std::fopen(full_path.c_str(), "rb");
  if (f == nullptr) {
    heap_caps_free(buf);
    return false;
  }
  size_t read_bytes = std::fread(buf, 1, len, f);
  std::fclose(f);
  buf[read_bytes] = '\0';

  this->active_script_ = filename;
  this->save_active_choice_nvs(filename);
  this->engine_->queue_psram_script(buf, read_bytes);
  ESP_LOGI(TAG, "Switched active Lua script to %s (%zu bytes)", filename.c_str(), read_bytes);
  return true;
}

void LuaWebComponent::setup() {
  if (!this->sd_mount_path_.empty()) {
    if (this->mount_sdcard()) {
      std::string saved = this->load_active_choice_nvs();
      if (!saved.empty()) {
        this->active_script_ = saved;
      }
      this->load_and_run_script(this->active_script_);
      this->refresh_select_options();
    }
  } else {
    ESP_LOGI(TAG, "No sd_mount_path configured; running in RAM-only mode");
  }

  this->base_->init();
  this->base_->add_handler(this);
}

void LuaWebComponent::loop() {
  if (!this->link_published_ && this->studio_link_ != nullptr && network::is_connected()) {
    for (const auto &ip : network::get_ip_addresses()) {
      if (ip.is_set()) {
        char ip_buf[network::IP_ADDRESS_BUFFER_SIZE];
        ip.str_to(ip_buf);
        this->studio_link_->publish_state(std::string("http://") + ip_buf + "/lua");
        this->link_published_ = true;
        break;
      }
    }
  }
}

bool LuaWebComponent::canHandle(AsyncWebServerRequest *request) const {
  char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = request->url_to(url_buf);
  return url == "/lua" || url == "/lua/files" || url == "/lua/read" || url == "/lua/logs" ||
         url == "/lua/upload" || url == "/lua/select" || url == "/lua/delete" || url == "/lua/vram";
}

void LuaWebComponent::handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
  char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = request->url_to(url_buf);
  if (url != "/lua/upload" && url != "/lua/vram") {
    return;
  }

  if (index == 0) {
    this->free_buffer();
    this->size_exceeded_ = false;
    if (this->max_script_size_ > 0 && total > this->max_script_size_) {
      this->size_exceeded_ = true;
      return;
    }
    size_t fallback_cap = (this->max_script_size_ > 0 && this->max_script_size_ < 4096)
                              ? this->max_script_size_
                              : 4096;
    size_t initial_cap = (total > 0) ? total : fallback_cap;
    this->psram_buf_ = static_cast<char *>(
        heap_caps_malloc(initial_cap + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (this->psram_buf_ == nullptr) {
      this->size_exceeded_ = true;
      return;
    }
    this->buf_cap_ = initial_cap;
  }

  if (this->size_exceeded_ || this->psram_buf_ == nullptr) {
    return;
  }
  if (this->buf_len_ + len > this->buf_cap_) {
    this->free_buffer();
    this->size_exceeded_ = true;
    return;
  }

  std::memcpy(this->psram_buf_ + this->buf_len_, data, len);
  this->buf_len_ += len;
  this->psram_buf_[this->buf_len_] = '\0';
}

void LuaWebComponent::handleRequest(AsyncWebServerRequest *request) {
  char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = request->url_to(url_buf);

  if (url == "/lua" && request->method() == HTTP_GET) {
    request->send(200, "text/html", LUA_WEB_UI_HTML);
    return;
  }

  if (url == "/lua/logs" && request->method() == HTTP_GET) {
    request->send(200, "application/json", this->engine_->get_logs_json().c_str());
    return;
  }

  if (url == "/lua/vram") {
    if (request->method() == HTTP_GET) {
      size_t snap_len = 0;
      uint8_t *snap = this->engine_->build_vram_snapshot(&snap_len);
      if (snap == nullptr || snap_len == 0) {
        if (snap != nullptr) {
          heap_caps_free(snap);
        }
        request->send(503, "text/plain", "VRAM unavailable");
        return;
      }
      request->send(new PsramSnapshotResponse(request, snap, snap_len));
      return;
    }

    if (request->method() == HTTP_POST) {
      if (this->size_exceeded_ || this->psram_buf_ == nullptr || this->buf_len_ == 0) {
        this->size_exceeded_ = false;
        this->free_buffer();
        request->send(400, "text/plain", "Empty or oversized VRAM payload");
        return;
      }

      std::string strip_id = request->hasParam("strip") ? request->getParam("strip")->value().c_str() : "";
      size_t offset = request->hasParam("offset")
                          ? static_cast<size_t>(std::max(0L, std::strtol(request->getParam("offset")->value().c_str(), nullptr, 10)))
                          : 0;
      bool has_white = parse_has_white_param(request);
      bool show = !request->hasParam("show") || request->getParam("show")->value() != "0";

      bool ok = this->engine_->write_vram_bytes(
          strip_id, offset, reinterpret_cast<const uint8_t *>(this->psram_buf_), this->buf_len_, has_white, show);
      this->free_buffer();

      if (ok) {
        request->send(200, "text/plain", "OK");
      } else {
        request->send(400, "text/plain", "Invalid strip or offset");
      }
      return;
    }
  }

  if (url == "/lua/files" && request->method() == HTTP_GET) {
    if (!this->sd_mounted_) {
      request->send(200, "application/json", "{\"sd_enabled\":false,\"files\":[]}");
      return;
    }
    std::string json = "{\"sd_enabled\":true,\"active\":\"" + this->active_script_ + "\",\"files\":[";
    DIR *dir = opendir(this->sd_mount_path_.c_str());
    bool first = true;
    if (dir != nullptr) {
      struct dirent *entry;
      while ((entry = readdir(dir)) != nullptr) {
        std::string name = entry->d_name;
        if (name.size() > 4 && name.substr(name.size() - 4) == ".lua") {
          if (!first) {
            json += ",";
          }
          json += "\"" + name + "\"";
          first = false;
        }
      }
      closedir(dir);
    }
    json += "]}";
    request->send(200, "application/json", json.c_str());
    return;
  }

  std::string raw_name = request->hasParam("name") ? request->getParam("name")->value().c_str() : "";
  std::string filename = this->sanitize_filename(raw_name);

  if (url == "/lua/read" && request->method() == HTTP_GET) {
    if (!this->sd_mounted_) {
      request->send(400, "text/plain", "SD card not configured or not mounted");
      return;
    }
    if (filename.empty()) {
      request->send(400, "text/plain", "Invalid filename");
      return;
    }
    std::string full_path = this->sd_mount_path_ + "/" + filename;
    FILE *f = std::fopen(full_path.c_str(), "rb");
    if (f == nullptr) {
      request->send(404, "text/plain", "File not found");
      return;
    }
    std::fseek(f, 0, SEEK_END);
    long fsize = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (fsize < 0 || static_cast<size_t>(fsize) > this->max_script_size_) {
      std::fclose(f);
      request->send(413, "text/plain", "File too large");
      return;
    }
    std::string content(static_cast<size_t>(fsize), '\0');
    if (fsize > 0) {
      std::fread(&content[0], 1, static_cast<size_t>(fsize), f);
    }
    std::fclose(f);
    request->send(200, "text/plain", content.c_str());
    return;
  }

  if (url == "/lua/upload" && request->method() == HTTP_POST) {
    if (this->size_exceeded_ || this->psram_buf_ == nullptr) {
      this->size_exceeded_ = false;
      this->free_buffer();
      request->send(413, "text/plain", "Payload Too Large");
      return;
    }
    if (this->sd_mounted_) {
      if (filename.empty()) {
        this->free_buffer();
        request->send(400, "text/plain", "Missing or invalid ?name= parameter");
        return;
      }
      if (!this->save_script_to_sd(filename, this->psram_buf_, this->buf_len_)) {
        this->free_buffer();
        request->send(500, "text/plain", "Failed to save script to SD card");
        return;
      }
      this->active_script_ = filename;
      this->save_active_choice_nvs(filename);
      this->refresh_select_options();
    }
    this->engine_->queue_psram_script(this->psram_buf_, this->buf_len_);
    this->psram_buf_ = nullptr;
    this->buf_len_ = 0;
    this->buf_cap_ = 0;
    request->send(200, "text/plain",
                  this->sd_mounted_ ? ("Saved to SD and running " + filename).c_str()
                                    : "Running script in RAM (no SD card configured).");
    return;
  }

  if (url == "/lua/select" && request->method() == HTTP_POST) {
    if (!this->sd_mounted_) {
      request->send(400, "text/plain", "SD card not configured or not mounted");
      return;
    }
    if (filename.empty()) {
      request->send(400, "text/plain", "Missing or invalid ?name= parameter");
      return;
    }
    if (this->load_and_run_script(filename)) {
      if (this->script_select_ != nullptr) {
        this->script_select_->publish_state(filename);
      }
      request->send(200, "text/plain", ("Switched to " + filename).c_str());
    } else {
      request->send(404, "text/plain", "Script not found or unreadable");
    }
    return;
  }

  if (url == "/lua/delete" && (request->method() == HTTP_DELETE || request->method() == HTTP_POST)) {
    if (!this->sd_mounted_) {
      request->send(400, "text/plain", "SD card not configured or not mounted");
      return;
    }
    if (filename.empty()) {
      request->send(400, "text/plain", "Missing or invalid ?name= parameter");
      return;
    }
    std::string full_path = this->sd_mount_path_ + "/" + filename;
    if (std::remove(full_path.c_str()) == 0) {
      this->refresh_select_options();
      request->send(200, "text/plain", ("Deleted " + filename).c_str());
    } else {
      request->send(404, "text/plain", "File not found");
    }
    return;
  }

  request->send(404, "text/plain", "Not Found");
}

}  // namespace lua_web
}  // namespace esphome
