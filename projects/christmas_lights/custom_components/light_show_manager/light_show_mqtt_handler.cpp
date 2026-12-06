#include "light_show_mqtt_handler.h"
#include "light_show_manager.h"
#include "esphome/core/log.h"
#include <cstdint>

namespace esphome {
namespace light_show {

static const char *const TAG = "light_show_mqtt";

void LightShowMqttHandler::set_manager(LightShowManager *mgr) { this->mgr_ = mgr; }

void LightShowMqttHandler::set_mqtt_client(mqtt::MQTTClientComponent *client) { this->client_ = client; }

void LightShowMqttHandler::set_base_topic(const std::string &topic) { this->base_topic_ = topic; }

float LightShowMqttHandler::get_setup_priority() const { return setup_priority::AFTER_WIFI; }

void LightShowMqttHandler::setup() {
  if (this->client_ == nullptr) {
    ESP_LOGW(TAG, "No MQTT client configured");
    return;
  }

  std::string select_topic = this->base_topic_ + "/script/select";
  this->client_->subscribe(
      select_topic, [this](const std::string &topic, const std::string &payload) {
        this->on_select_message(topic, payload);
      });

  std::string upload_topic = this->base_topic_ + "/script/upload";
  this->client_->subscribe(
      upload_topic, [this](const std::string &topic, const std::string &payload) {
        this->on_upload_message(topic, payload);
      });

  std::string delete_topic = this->base_topic_ + "/script/delete";
  this->client_->subscribe(
      delete_topic, [this](const std::string &topic, const std::string &payload) {
        this->on_delete_message(topic, payload);
      });
}

void LightShowMqttHandler::loop() {
  if (this->mgr_ == nullptr || this->client_ == nullptr) {
    return;
  }

  uint32_t gen = this->mgr_->script_generation();
  if (!this->initial_published_ || this->last_published_generation_ != gen) {
    this->last_published_generation_ = gen;
    this->initial_published_ = true;
    this->publish_active_script(this->mgr_->active_script());
  }
}

void LightShowMqttHandler::publish_active_script(const std::string &script_name) {
  if (this->client_ == nullptr) {
    return;
  }
  this->client_->publish(this->base_topic_ + "/state/active_script", script_name, 0, true);
}

void LightShowMqttHandler::publish_status(const std::string &status) {
  if (this->client_ == nullptr) {
    return;
  }
  this->client_->publish(this->base_topic_ + "/state/status", status, 0, false);
}

void LightShowMqttHandler::on_select_message(const std::string & /*topic*/, const std::string &payload) {
  if (this->mgr_ == nullptr || payload.empty()) {
    return;
  }
  if (this->mgr_->select_and_run_script(payload)) {
    this->last_published_generation_ = this->mgr_->script_generation();
    this->publish_active_script(this->mgr_->active_script());
    this->publish_status("OK: selected " + this->mgr_->active_script());
  } else {
    this->publish_status("ERR: failed to select " + payload);
  }
}

void LightShowMqttHandler::on_upload_message(const std::string & /*topic*/, const std::string &payload) {
  if (this->mgr_ == nullptr) {
    return;
  }
  // Expects "<filename>\n<script_body>"
  size_t nl = payload.find('\n');
  if (nl == std::string::npos || nl == 0) {
    this->publish_status("ERR: upload format requires <filename>\\n<body>");
    return;
  }
  std::string filename = payload.substr(0, nl);
  size_t body_len = payload.size() - (nl + 1);
  const uint8_t *body_ptr = reinterpret_cast<const uint8_t *>(payload.data() + nl + 1);

  std::string status;
  if (this->mgr_->upload_and_run_script(filename, body_ptr, body_len, status)) {
    this->last_published_generation_ = this->mgr_->script_generation();
    this->publish_active_script(this->mgr_->active_script());
  }
  this->publish_status(status);
}

void LightShowMqttHandler::on_delete_message(const std::string & /*topic*/, const std::string &payload) {
  if (this->mgr_ == nullptr || payload.empty()) {
    return;
  }
  std::string status;
  this->mgr_->delete_script(payload, status);
  this->publish_status(status);
}

}  // namespace light_show
}  // namespace esphome