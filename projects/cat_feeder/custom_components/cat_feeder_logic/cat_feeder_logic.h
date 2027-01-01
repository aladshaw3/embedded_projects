#pragma once

#include <utility>

// HW Components
#include "../ht16k33_alpha/ht16k33_display.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/light/light_state.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/core/component.h"

// Logic Components
#include "battery_monitor.h"
#include "feed_stats.h"
#include "feeder_light.h"
#include "feeder_scale.h"
#include "motor_state_tracker.h"
#include "time_keeper.h"

namespace esphome {
namespace cat_feeder_logic {

// Helper functions for sensor availability
bool IsSensorReady(sensor::Sensor *sensor);
bool IsBinarySensorReady(binary_sensor::BinarySensor *bi_sensor);

std::pair<float, bool> GetRawSensorData(sensor::Sensor *sensor);
std::pair<bool, bool> GetRawBinarySensorData(binary_sensor::BinarySensor *bi_sensor);

class CatFeederLogic : public Component {
 public:
  constexpr static uint32_t kLoopTimeMs = 250U;
  constexpr static uint32_t kStartupTimeMs = 1000U;
  constexpr static uint32_t kCyclesPerLog = 2000U / kLoopTimeMs;
  void set_distance_sensor(sensor::Sensor *s) { this->distance_sensor_ = s; }
  void set_bus_voltage_sensor(sensor::Sensor *s) { this->bus_voltage_sensor_ = s; }
  void set_current_sensor(sensor::Sensor *s) { this->current_sensor_ = s; }
  void set_power_sensor(sensor::Sensor *s) { this->power_sensor_ = s; }
  void set_analog_sensor(sensor::Sensor *s) { this->analog_sensor_ = s; }
  void set_digital_sensor(binary_sensor::BinarySensor *s) { this->digital_sensor_ = s; }
  void set_weight_sensor(sensor::Sensor *s) { this->weight_sensor_ = s; }
  void set_display(ht16k33_alpha::HT16K33AlphaDisplay *d) { this->display_ = d; }
  void set_status_light(light::LightState *l) { this->status_light_ = l; }

  void loop() override;
  float get_setup_priority() const override { return setup_priority::LATE; }

 protected:
  sensor::Sensor *distance_sensor_{nullptr};              ///< For Lidar
  sensor::Sensor *bus_voltage_sensor_{nullptr};           ///< For motor voltage
  sensor::Sensor *current_sensor_{nullptr};               ///< For motor current
  sensor::Sensor *power_sensor_{nullptr};                 ///< For motor power
  sensor::Sensor *analog_sensor_{nullptr};                ///< For ADC battery voltage
  binary_sensor::BinarySensor *digital_sensor_{nullptr};  ///< For limit switch
  sensor::Sensor *weight_sensor_{nullptr};                ///< For feeder scale
  ht16k33_alpha::HT16K33AlphaDisplay *display_{nullptr};  ///< For LCD display
  light::LightState *status_light_{nullptr};              ///< For LED status light

  // Control loop + clock info
  std::chrono::time_point<std::chrono::steady_clock> last_update_;
  float loop_time_sec_{static_cast<float>(kLoopTimeMs) / 1000.0F};
  uint32_t log_count_{0};
  void update_logic_();
  void startup_log_();
  void log_data_();
  void raw_data_out_(bool only_header);
  bool start_up_done_{false};
  bool is_initialized_{false};
  bool data_collection_mode_{false};

  // Logic Components
  BatteryMonitor battery_monitor_;
  FeederScale feeder_scale_;
  MotorStateTracker motor_state_tracker_;
  TimeKeeper time_keeper_;
  FeederLight feeder_light_;
  FeedStats stats_;

  // Raw data
  std::pair<float, bool> voltage_{0.0F, false};
  std::pair<float, bool> current_{0.0F, false};
  std::pair<float, bool> power_{0.0F, false};
  std::pair<bool, bool> d14_val_{false, false};
  std::pair<float, bool> a0_val_{0.0F, false};
  std::pair<float, bool> weight_{0.0F, false};
  std::pair<float, bool> dist_m_{0.0F, false};
};

}  // namespace cat_feeder_logic
}  // namespace esphome
