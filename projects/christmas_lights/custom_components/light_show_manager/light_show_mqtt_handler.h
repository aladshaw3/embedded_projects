#pragma once

#include "esphome/core/component.h"
#include "esphome/components/mqtt/mqtt_client.h"
#include <cstdint>
#include <string>

namespace esphome {
namespace light_show {

class LightShowManager;

class LightShowMqttHandler : public Component {
 public:
  void set_manager(LightShowManager *mgr);
  void set_mqtt_client(mqtt::MQTTClientComponent *client);
  void set_base_topic(const std::string &topic);

  void setup() override;
  void loop() override;
  float get_setup_priority() const override;

  void publish_active_script(const std::string &script_name);
  void publish_status(const std::string &status);

 protected:
  void on_select_message(const std::string &topic, const std::string &payload);
  void on_upload_message(const std::string &topic, const std::string &payload);
  void on_delete_message(const std::string &topic, const std::string &payload);

  LightShowManager *mgr_{nullptr};
  mqtt::MQTTClientComponent *client_{nullptr};
  std::string base_topic_{"light_show"};
  uint32_t last_published_generation_{0};
  bool initial_published_{false};
};

}  // namespace light_show
}  // namespace esphome