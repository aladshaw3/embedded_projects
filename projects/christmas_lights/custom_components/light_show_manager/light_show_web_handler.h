#pragma once

#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/components/select/select.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include <cstdint>
#include <string>
#include <vector>

namespace esphome {
namespace light_show {

class LightShowManager;

class LightShowScriptSelect : public select::Select {
 public:
  void set_manager(LightShowManager *mgr);

 protected:
  void control(const std::string &value) override;
  LightShowManager *mgr_{nullptr};
};

class LightShowWebHandler : public Component, public AsyncWebHandler {
 public:
  void set_manager(LightShowManager *mgr);
  void set_web_server(web_server_base::WebServerBase *base);
  void set_studio_link(text_sensor::TextSensor *sensor);
  void set_script_select(LightShowScriptSelect *sel);

  void refresh_select_options(const std::vector<std::string> &files, const std::string &active);

  void setup() override;
  void loop() override;
  float get_setup_priority() const override;

  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) override;
  void handleRequest(AsyncWebServerRequest *request) override;

 protected:
  LightShowManager *mgr_{nullptr};
  web_server_base::WebServerBase *base_{nullptr};
  text_sensor::TextSensor *studio_link_{nullptr};
  LightShowScriptSelect *script_select_{nullptr};

  std::vector<std::string> script_options_;
  FixedVector<const char *> script_option_ptrs_;
  uint32_t last_seen_generation_{0};
  bool link_published_{false};
};

}  // namespace light_show
}  // namespace esphome