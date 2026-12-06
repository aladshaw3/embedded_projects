#pragma once
#include "esphome/core/application.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/components/network/util.h"
#include "esphome/components/select/select.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "../light_scripting_engine/light_scripting_engine.h"
#include <cstdint>
#include <esp_heap_caps.h>
#include <string>
#include <vector>

namespace esphome {
namespace lua_web {

class LuaWebComponent;

class LuaScriptSelect : public select::Select {
 public:
  void set_parent(LuaWebComponent *parent) { this->parent_ = parent; }

 protected:
  void control(const std::string &value) override;
  LuaWebComponent *parent_{nullptr};
};

class LuaWebComponent : public Component, public AsyncWebHandler {
 public:
  ~LuaWebComponent() { this->free_buffer(); }

  void setup() override;
  void loop() override;
  float get_setup_priority() const override { return setup_priority::WIFI - 1.0f; }

  void set_web_server(web_server_base::WebServerBase *base) { this->base_ = base; }
  void set_lua_engine(lua_engine::LuaEngineComponent *engine) { this->engine_ = engine; }
  void set_max_script_size(size_t max_size) { this->max_script_size_ = max_size; }
  void set_sd_mount_path(const std::string &path) { this->sd_mount_path_ = path; }
  void set_default_script(const std::string &name) { this->active_script_ = name; }
  void set_studio_link(text_sensor::TextSensor *sensor) { this->studio_link_ = sensor; }
  void set_script_select(LuaScriptSelect *sel) { this->script_select_ = sel; }

  bool select_script_from_ui(const std::string &filename) { return this->load_and_run_script(filename); }

  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) override;
  void handleRequest(AsyncWebServerRequest *request) override;

 protected:
  bool mount_sdcard();
  void refresh_select_options();
  bool load_and_run_script(const std::string &filename);
  bool save_script_to_sd(const std::string &filename, const char *data, size_t len);
  void save_active_choice_nvs(const std::string &filename);
  std::string load_active_choice_nvs();
  std::string sanitize_filename(const std::string &raw);
  void free_buffer();

  web_server_base::WebServerBase *base_{nullptr};
  lua_engine::LuaEngineComponent *engine_{nullptr};
  text_sensor::TextSensor *studio_link_{nullptr};
  LuaScriptSelect *script_select_{nullptr};

  size_t max_script_size_{1048576};
  std::string sd_mount_path_{""};
  std::string active_script_{"main.lua"};
  std::vector<std::string> script_options_;
  FixedVector<const char *> script_option_ptrs_;
  bool sd_mounted_{false};
  bool link_published_{false};

  char *psram_buf_{nullptr};
  size_t buf_len_{0};
  size_t buf_cap_{0};
  bool size_exceeded_{false};
};

}  // namespace lua_web
}  // namespace esphome
