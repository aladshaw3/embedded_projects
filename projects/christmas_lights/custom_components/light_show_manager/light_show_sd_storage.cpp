#include "light_show_sd_storage.h"
#include "esphome/core/log.h"
#include <cstring>
#include <esp_heap_caps.h>
#include "nvs.h"
#include "nvs_flash.h"

namespace esphome {
namespace light_show {

static const char *const TAG = "light_show_sdcard";

LightShowSdcardStorage::LightShowSdcardStorage(size_t max_script_size) : max_script_size_(max_script_size) {
  if (this->max_script_size_ > 0) {
    this->read_scratch_buf_ = static_cast<char *>(
        heap_caps_malloc(this->max_script_size_ + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
}

LightShowSdcardStorage::~LightShowSdcardStorage() {
  if (this->read_scratch_buf_ != nullptr) {
    heap_caps_free(this->read_scratch_buf_);
    this->read_scratch_buf_ = nullptr;
  }
}

void LightShowSdcardStorage::setup() {
  this->mounted_ = false;
  ESP_LOGCONFIG(TAG, "SD card storage disabled (RAM-only mode)");
}

float LightShowSdcardStorage::get_setup_priority() const { return setup_priority::DATA; }

void LightShowSdcardStorage::set_mount_path(const std::string &path) { this->mount_path_ = path; }

bool LightShowSdcardStorage::is_mounted() const { return this->mounted_; }

bool LightShowSdcardStorage::mount_sdcard() {
  this->mounted_ = false;
  return false;
}

bool LightShowSdcardStorage::save_script(const std::string &filename, const char *data, size_t len) {
  (void) filename;
  (void) data;
  (void) len;
  return false;
}

bool LightShowSdcardStorage::load_script_into(const std::string &filename, char *dst, size_t dst_cap, size_t &out_len) {
  (void) filename;
  (void) dst;
  (void) dst_cap;
  out_len = 0;
  return false;
}

bool LightShowSdcardStorage::read_script_text(const std::string &filename, size_t max_len, std::string &out_text,
                                              int &out_code) {
  (void) filename;
  (void) max_len;
  out_text.clear();
  out_code = 404;
  return false;
}

bool LightShowSdcardStorage::delete_script(const std::string &filename) {
  (void) filename;
  return false;
}

void LightShowSdcardStorage::list_lua_files(std::vector<std::string> &out_files) const {
  out_files.clear();
}

void LightShowSdcardStorage::save_active_script(const std::string &filename) {
  nvs_handle_t handle;
  if (nvs_open("light_show", NVS_READWRITE, &handle) == ESP_OK) {
    nvs_set_str(handle, "active", filename.c_str());
    nvs_commit(handle);
    nvs_close(handle);
  }
}

bool LightShowSdcardStorage::load_active_script(char *buf, size_t buf_cap) {
  if (buf == nullptr || buf_cap == 0) {
    return false;
  }
  buf[0] = '\0';
  nvs_handle_t handle;
  bool ok = false;
  if (nvs_open("light_show", NVS_READONLY, &handle) == ESP_OK) {
    size_t len = buf_cap;
    if (nvs_get_str(handle, "active", buf, &len) == ESP_OK && len > 1) {
      ok = true;
    }
    nvs_close(handle);
  }
  return ok;
}

}  // namespace light_show
}  // namespace esphome