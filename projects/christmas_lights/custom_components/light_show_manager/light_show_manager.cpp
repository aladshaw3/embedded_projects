#include "light_show_manager.h"
#include "light_show_storage.h"
#include "../light_controller/light_controller.h"
#include "esphome/core/log.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <esp_heap_caps.h>

namespace esphome {
namespace light_show {

static const char *const TAG = "light_show_manager";

LightShowManager::LightShowManager(size_t max_script_size, size_t max_vram_snap_size)
    : max_script_size_(max_script_size),
      staging_cap_(max_script_size),
      script_load_cap_(max_script_size),
      snap_cap_(max_vram_snap_size) {
  if (this->staging_cap_ > 0) {
    this->staging_buf_ = static_cast<char *>(
        heap_caps_malloc(this->staging_cap_ + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (this->staging_buf_ == nullptr) {
      ESP_LOGE(TAG, "Failed to allocate staging_buf_ (%zu bytes) in PSRAM (free=%zu, largest=%zu)",
               this->staging_cap_ + 1, heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
               heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    }
  }
  if (this->script_load_cap_ > 0) {
    this->script_load_buf_ = static_cast<char *>(
        heap_caps_malloc(this->script_load_cap_ + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (this->script_load_buf_ == nullptr) {
      ESP_LOGE(TAG, "Failed to allocate script_load_buf_ (%zu bytes) in PSRAM (free=%zu, largest=%zu)",
               this->script_load_cap_ + 1, heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
               heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    }
  }
  if (this->snap_cap_ > 0) {
    this->snap_buf_ = static_cast<uint8_t *>(
        heap_caps_malloc(this->snap_cap_, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (this->snap_buf_ == nullptr) {
      ESP_LOGE(TAG, "Failed to allocate snap_buf_ (%zu bytes) in PSRAM (free=%zu, largest=%zu)",
               this->snap_cap_, heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
               heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    }
  }
}

LightShowManager::~LightShowManager() {
  if (this->staging_buf_ != nullptr) {
    heap_caps_free(this->staging_buf_);
    this->staging_buf_ = nullptr;
  }
  if (this->script_load_buf_ != nullptr) {
    heap_caps_free(this->script_load_buf_);
    this->script_load_buf_ = nullptr;
  }
  if (this->snap_buf_ != nullptr) {
    heap_caps_free(this->snap_buf_);
    this->snap_buf_ = nullptr;
  }
}

float LightShowManager::get_setup_priority() const { return setup_priority::DATA - 1.0f; }

void LightShowManager::set_scripting_engine(light_scripting_engine::LightScriptingEngineComponent *engine) {
  this->engine_ = engine;
}

void LightShowManager::set_storage(LightShowStorage *storage) { this->storage_ = storage; }

void LightShowManager::setup() {
  ESP_LOGCONFIG(TAG, "Setting up LightShowManager...");

  if (this->storage_ != nullptr && this->storage_->is_mounted()) {
    char saved_buf[128]{};
    if (this->storage_->load_active_script(saved_buf, sizeof(saved_buf)) && saved_buf[0] != '\0') {
      std::string clean = this->sanitize_filename(saved_buf);
      if (!clean.empty()) {
        this->active_script_ = clean;
      } else {
        ESP_LOGW(TAG, "Saved active script filename '%s' sanitized to empty", saved_buf);
      }
    }

    size_t len = 0;
    if (this->script_load_buf_ != nullptr && this->engine_ != nullptr &&
        this->storage_->load_script_into(this->active_script_, this->script_load_buf_,
                                         this->script_load_cap_ + 1, len)) {
      this->engine_->QueueScript(this->script_load_buf_, len);
      ++this->script_generation_;
    } else if (this->script_load_buf_ == nullptr) {
      ESP_LOGE(TAG, "setup() could not load '%s': script_load_buf_ is null", this->active_script_.c_str());
    } else if (this->engine_ == nullptr) {
      ESP_LOGE(TAG, "setup() could not queue '%s': engine_ is null", this->active_script_.c_str());
    }
  }
}

void LightShowManager::loop() {}

bool LightShowManager::select_and_run_script(const std::string &filename) {
  std::string clean = this->sanitize_filename(filename);
  if (clean.empty()) {
    ESP_LOGE(TAG, "select_and_run_script failed: invalid filename '%s'", filename.c_str());
    return false;
  }
  if (this->storage_ == nullptr || !this->storage_->is_mounted()) {
    ESP_LOGE(TAG, "select_and_run_script failed for '%s': storage not mounted", clean.c_str());
    return false;
  }
  if (this->engine_ == nullptr || this->script_load_buf_ == nullptr) {
    ESP_LOGE(TAG, "select_and_run_script failed for '%s': engine=%p script_load_buf_=%p",
             clean.c_str(), this->engine_, this->script_load_buf_);
    return false;
  }

  size_t read_bytes = 0;
  if (!this->storage_->load_script_into(clean, this->script_load_buf_, this->script_load_cap_ + 1, read_bytes)) {
    ESP_LOGW(TAG, "Failed to load script %s", clean.c_str());
    return false;
  }

  this->active_script_ = clean;
  ++this->script_generation_;
  this->storage_->save_active_script(clean);
  this->engine_->QueueScript(this->script_load_buf_, read_bytes);
  ESP_LOGI(TAG, "Switched active script to %s (%zu bytes)", clean.c_str(), read_bytes);
  return true;
}

bool LightShowManager::upload_and_run_script(const std::string &raw_filename, const uint8_t *data, size_t len,
                                             std::string &status_out) {
  std::string clean = this->sanitize_filename(raw_filename);
  ESP_LOGI(TAG, "upload_and_run_script raw=\"%s\" clean=\"%s\" len=%zu max=%zu engine=%p storage=%p mounted=%d",
           raw_filename.c_str(), clean.c_str(), len, this->max_script_size_, this->engine_,
           this->storage_, (this->storage_ != nullptr && this->storage_->is_mounted()) ? 1 : 0);

  if (this->engine_ == nullptr || data == nullptr) {
    status_out = "ERR: engine or payload missing";
    ESP_LOGE(TAG, "%s (engine=%p, data=%p)", status_out.c_str(), this->engine_, data);
    return false;
  }
  if (len > this->max_script_size_) {
    status_out = "ERR: script exceeds max_script_size";
    ESP_LOGE(TAG, "%s (%zu > %zu)", status_out.c_str(), len, this->max_script_size_);
    return false;
  }
  if (this->script_load_buf_ == nullptr || len > this->script_load_cap_) {
    status_out = (this->script_load_buf_ == nullptr)
                     ? "ERR: script_load_buf_ not allocated"
                     : "ERR: script exceeds script_load_cap_";
    ESP_LOGE(TAG, "%s (load_buf=%p, len=%zu, cap=%zu)",
             status_out.c_str(), this->script_load_buf_, len, this->script_load_cap_);
    return false;
  }

  if (this->storage_ != nullptr && this->storage_->is_mounted()) {
    if (clean.empty()) {
      status_out = "ERR: missing or invalid filename";
      ESP_LOGE(TAG, "%s", status_out.c_str());
      return false;
    }
    if (!this->storage_->save_script(clean, reinterpret_cast<const char *>(data), len)) {
      status_out = "ERR: failed to save script to storage";
      ESP_LOGE(TAG, "%s", status_out.c_str());
      return false;
    }
    this->active_script_ = clean;
    this->storage_->save_active_script(clean);
    status_out = "Saved and running " + clean;
  } else {
    ESP_LOGW(TAG, "Running script in RAM only (storage=%p, mounted=%d)",
             this->storage_, (this->storage_ != nullptr && this->storage_->is_mounted()) ? 1 : 0);
    status_out = "Running script in RAM (no storage mounted)";
  }

  std::memcpy(this->script_load_buf_, data, len);
  this->script_load_buf_[len] = '\0';
  ESP_LOGI(TAG, "Calling engine->QueueScript len=%zu load_buf=%p", len, this->script_load_buf_);
  this->engine_->QueueScript(this->script_load_buf_, len);
  ++this->script_generation_;
  return true;
}

bool LightShowManager::delete_script(const std::string &raw_filename, std::string &status_out) {
  if (this->storage_ == nullptr || !this->storage_->is_mounted()) {
    status_out = "ERR: storage not configured or not mounted";
    ESP_LOGW(TAG, "%s", status_out.c_str());
    return false;
  }
  std::string clean = this->sanitize_filename(raw_filename);
  if (clean.empty()) {
    status_out = "ERR: missing or invalid filename";
    ESP_LOGW(TAG, "%s (raw='%s')", status_out.c_str(), raw_filename.c_str());
    return false;
  }
  if (this->storage_->delete_script(clean)) {
    ++this->script_generation_;
    status_out = "Deleted " + clean;
    return true;
  }
  status_out = "ERR: file not found";
  ESP_LOGW(TAG, "%s: %s", status_out.c_str(), clean.c_str());
  return false;
}

bool LightShowManager::read_script(const std::string &raw_filename, std::string &content_out, int &http_code) {
  if (this->storage_ == nullptr) {
    http_code = 400;
    content_out = "Storage not configured";
    ESP_LOGW(TAG, "read_script failed: storage_ is null");
    return false;
  }
  std::string clean = this->sanitize_filename(raw_filename);
  return this->storage_->read_script_text(clean, this->max_script_size_, content_out, http_code);
}

std::string LightShowManager::list_scripts_json() const {
  if (this->storage_ == nullptr || !this->storage_->is_mounted()) {
    return "{\"sd_enabled\":false,\"files\":[]}";
  }
  std::vector<std::string> files;
  this->storage_->list_lua_files(files);
  std::string json = "{\"sd_enabled\":true,\"active\":\"" + this->active_script_ + "\",\"files\":[";
  for (size_t i = 0; i < files.size(); ++i) {
    if (i > 0) {
      json += ",";
    }
    json += "\"" + files[i] + "\"";
  }
  json += "]}";
  return json;
}

void LightShowManager::list_scripts(std::vector<std::string> &out_files) const {
  out_files.clear();
  if (this->storage_ != nullptr && this->storage_->is_mounted()) {
    this->storage_->list_lua_files(out_files);
  }
}

std::string LightShowManager::get_logs_json() const {
  if (this->engine_ == nullptr) {
    ESP_LOGW(TAG, "get_logs_json called while engine_ is null");
    return "[]";
  }
  return this->engine_->GetJsonLogs();
}

bool LightShowManager::write_vram(const std::string &strip_id, size_t offset, const uint8_t *data, size_t len,
                                  bool has_white, bool show) {
  if (this->controller_ == nullptr) {
    ESP_LOGW(TAG, "write_vram failed: LightControllerComponent not attached");
    return false;
  }
  return this->controller_->WriteVramBytes(strip_id, offset, data, len, has_white, show);
}

void LightShowManager::set_controller(light_controller::LightControllerComponent *controller) {
  this->controller_ = controller;
}

const uint8_t *LightShowManager::prepare_vram_snapshot(size_t &out_len) {
  out_len = 0;
  if (this->controller_ == nullptr || this->snap_buf_ == nullptr || this->snap_cap_ == 0) {
    ESP_LOGW(TAG, "prepare_vram_snapshot null guard: ctrl=%p buf=%p cap=%zu",
             this->controller_, this->snap_buf_, this->snap_cap_);
    return nullptr;
  }

  size_t raw_len = 0;
  const uint8_t *raw = this->controller_->BuildVramSnapshot(&raw_len);
  if (raw == nullptr || raw_len == 0 || raw_len > this->snap_cap_) {
    ESP_LOGW(TAG, "prepare_vram_snapshot bad snap: raw=%p raw_len=%zu cap=%zu",
             raw, raw_len, this->snap_cap_);
    return nullptr;
  }

  std::memcpy(this->snap_buf_, raw, raw_len);
  out_len = raw_len;
  return this->snap_buf_;
}

char *LightShowManager::staging_buffer() { return this->staging_buf_; }

size_t LightShowManager::staging_capacity() const { return this->staging_cap_; }

void LightShowManager::reset_staging() {
  this->staging_len_ = 0;
  this->staging_overflow_ = false;
}

bool LightShowManager::append_staging(const uint8_t *data, size_t len, size_t expected_total) {
  if (this->staging_buf_ == nullptr) {
    this->staging_overflow_ = true;
    ESP_LOGE(TAG, "append_staging failed: staging_buf_ is null");
    return false;
  }
  if (expected_total > 0 && expected_total > this->staging_cap_) {
    this->staging_overflow_ = true;
    ESP_LOGE(TAG, "append_staging overflow: expected_total=%zu exceeds cap=%zu",
             expected_total, this->staging_cap_);
    return false;
  }
  if (this->staging_overflow_ || this->staging_len_ + len > this->staging_cap_) {
    this->staging_overflow_ = true;
    ESP_LOGE(TAG, "append_staging overflow: cur=%zu + len=%zu exceeds cap=%zu",
             this->staging_len_, len, this->staging_cap_);
    return false;
  }
  std::memcpy(this->staging_buf_ + this->staging_len_, data, len);
  this->staging_len_ += len;
  this->staging_buf_[this->staging_len_] = '\0';
  return true;
}

size_t LightShowManager::staging_len() const { return this->staging_len_; }

bool LightShowManager::staging_overflow() const { return this->staging_overflow_; }

const std::string &LightShowManager::active_script() const { return this->active_script_; }

uint32_t LightShowManager::script_generation() const { return this->script_generation_; }

light_scripting_engine::LightScriptingEngineComponent *LightShowManager::engine() const { return this->engine_; }

std::string LightShowManager::sanitize_filename(const std::string &raw) const {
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
bool LightShowManager::clear_script(std::string &status_out) {
  if (this->engine_ == nullptr) {
    status_out = "ERR: engine not initialized";
    ESP_LOGW(TAG, "%s", status_out.c_str());
    return false;
  }

  // Use your engine's dedicated stop/clear method if available (e.g. StopScript()),
  // or queue an empty script to stop execution.
  this->engine_->QueueScript("--", 2);

  this->active_script_.clear();
  if (this->storage_ != nullptr && this->storage_->is_mounted()) {
    this->storage_->save_active_script("");
  }

  ++this->script_generation_;
  status_out = "Cleared active script";
  ESP_LOGI(TAG, "%s", status_out.c_str());
  return true;
}

}  // namespace light_show
}  // namespace esphome