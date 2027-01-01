#include "cat_feeder_logic.h"

#include <algorithm>

#include "esphome/core/log.h"

namespace esphome {
namespace cat_feeder_logic {

static const char *const TAG = "cat_feeder_logic";

bool IsSensorReady(sensor::Sensor *sensor) { return (sensor && sensor->has_state()); }

bool IsBinarySensorReady(binary_sensor::BinarySensor *bi_sensor) { return (bi_sensor && bi_sensor->has_state()); }

std::pair<float, bool> GetRawSensorData(sensor::Sensor *sensor) {
  bool is_ready = IsSensorReady(sensor);
  return std::make_pair(is_ready ? sensor->state : 0.0f, is_ready);
}

std::pair<bool, bool> GetRawBinarySensorData(binary_sensor::BinarySensor *bi_sensor) {
  bool is_ready = IsBinarySensorReady(bi_sensor);
  return std::make_pair(is_ready ? bi_sensor->state : false, is_ready);
}

void CatFeederLogic::loop() {
  if (this->is_initialized_ == false) {
    ESP_LOGI(TAG, "[Initializing] Setup algorithm logic...");
    this->time_keeper_.Initialize();
    // Initial Setup: Battery
    this->battery_monitor_.Initialize(/**div_ratio**/ 0.45F,
                                      /**nominal_threshold**/ 6.0F,
                                      /**warning_threshold**/ 5.0F,
                                      /**dead_threshold**/ 4.0F,
                                      /**delta_time**/ this->loop_time_sec_,
                                      /**cutoff_freq_hz**/ 1.0F);
    // Initial Setup: Feeder Scale
    this->feeder_scale_.SetStartupCycles(/**startup_cycles**/ 2U);
    this->feeder_scale_.SetFilterParams(/**delta_time**/ this->loop_time_sec_,
                                        /**cutoff_freq_hz**/ 1.0F);
    this->feeder_scale_.SetCalibrations(/**gain**/ 1.0F,
                                        /**offset**/ 3100.0F);
    this->feeder_scale_.SetFeederWeights(/**empty_weight**/ 1000.0F,
                                         /**full_weight**/ 3000.0F,
                                         /**weight_per_cycle**/ 100.0F);

    // Initial Setup: Motor Tracking
    this->motor_state_tracker_.Initialize(/**volt_per_s_threshold**/ 0.05F,
                                          /**amps_per_s_threshold**/ 0.05F,
                                          /**watts_threshold**/ 0.20F,
                                          /**switch_off_count_limit**/ 5U,
                                          /**delta_time**/ this->loop_time_sec_,
                                          /**cutoff_freq_hz**/ 0.5F);

    // Initial Setup: Feeder Light state
    this->feeder_light_.Initialize(/**max_on_cycles**/ FeederLight::kDefaultMaxCycles);
    // Initial Setup: Feeding Stats Tracker
    this->stats_.Initialize();
    this->is_initialized_ = true;
    this->last_update_ = std::chrono::steady_clock::now();
  }
  // Allow time for signals to stabilize
  if (this->start_up_done_ == false && this->time_keeper_.TimeSinceBootMs() >= static_cast<int64_t>(kStartupTimeMs)) {
    this->start_up_done_ = true;
    this->startup_log_();
    if (this->data_collection_mode_) {
      this->raw_data_out_(true);
    }
  }
  if (this->start_up_done_ == true &&
      TimeKeeper::DeltaTimeMs(this->last_update_) >= static_cast<int64_t>(kLoopTimeMs)) {
    this->last_update_ = std::chrono::steady_clock::now();
    this->update_logic_();
    this->log_count_++;
    if (this->log_count_ >= kCyclesPerLog && this->data_collection_mode_ == false) {
      this->log_data_();
      this->log_count_ = 0;
    }
  }
}

void CatFeederLogic::update_logic_() {
  // Data harvesting (for algorithms and logging)
  this->voltage_ = GetRawSensorData(this->bus_voltage_sensor_);
  this->current_ = GetRawSensorData(this->current_sensor_);
  this->power_ = GetRawSensorData(this->power_sensor_);
  this->d14_val_ = GetRawBinarySensorData(this->digital_sensor_);
  this->a0_val_ = GetRawSensorData(this->analog_sensor_);
  this->weight_ = GetRawSensorData(this->weight_sensor_);
  this->dist_m_ = GetRawSensorData(this->distance_sensor_);

  // TODO(aladshaw3): Consider better handling of bad input readings
  // Run battery monitor
  this->battery_monitor_.IngestReadings(this->a0_val_.first);
  // Run Feeder Scale algo
  this->feeder_scale_.IngestReadings(this->weight_.first);
  // Run motor monitor
  uint8_t switch_state = (this->d14_val_.first) ? 1U : 0U;
  this->motor_state_tracker_.IngestReadings(this->voltage_.first, this->current_.first, this->power_.first,
                                            switch_state);
  // Run the stats aggregator
  this->stats_.IngestReadings(this->motor_state_tracker_.GetMotorState(),
                              this->motor_state_tracker_.CalculateAvgPower(), switch_state,
                              this->feeder_scale_.GetFoodWeight(), this->dist_m_.first);
  // Run feeder light state logic
  // TODO(aladshaw3): Connect this output to the PWM for the feeder lights
  [[maybe_unused]] OnOffState feeder_light_state =
      this->feeder_light_.DetermineLightState(this->motor_state_tracker_.GetMotorState());

  // --- NeoPixel Output Logic: Placeholder ---
  if (this->status_light_) {
    float green_brightness = std::min(1.0f, std::max(0.0f, this->a0_val_.first / 3.3f));
    float red = this->d14_val_.first ? 1.0f : 0.0f;
    float green = this->d14_val_.first ? 1.0f : green_brightness;
    float blue = 0.0f;

    auto call = this->status_light_->turn_on();
    call.set_rgb(red, green, blue);
    call.set_brightness(0.3f);
    call.set_transition_length(0);
    call.perform();
  }

  // If streaming raw data for collection
  if (this->data_collection_mode_) {
    this->raw_data_out_(false);
  }
}

void CatFeederLogic::startup_log_() {
  ESP_LOGI(TAG, "[Initalized] Status Report");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "Sensor      | Status      ");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "Motor Volts | %s ", this->voltage_.second ? "Ok" : "Error");
  ESP_LOGI(TAG, "Motor Amps  | %s ", this->current_.second ? "Ok" : "Error");
  ESP_LOGI(TAG, "Motor Watt  | %s ", this->power_.second ? "Ok" : "Error");
  ESP_LOGI(TAG, "Limit Swth  | %s ", this->d14_val_.second ? "Ok" : "Error");
  ESP_LOGI(TAG, "Batt Volts  | %s ", this->a0_val_.second ? "Ok" : "Error");
  ESP_LOGI(TAG, "Weight Sen  | %s ", this->weight_.second ? "Ok" : "Error");
  ESP_LOGI(TAG, "Lidar Sens  | %s ", this->dist_m_.second ? "Ok" : "Error");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, " ");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "Algo        | IsReady?    ");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "Battery Mon | %s ", this->battery_monitor_.IsSetup() ? "Ready" : "Needs Setup");
  ESP_LOGI(TAG, "Scale Mon   | %s ", this->feeder_scale_.IsScaleReady() ? "Ready" : "Needs Cal");
  ESP_LOGI(TAG, "Feeder Mon  | %s ", this->feeder_scale_.IsFeederLogicReady() ? "Ready" : "Needs Params");
  ESP_LOGI(TAG, "Motor Mon   | %s ", this->motor_state_tracker_.IsSetup() ? "Ready" : "Needs Setup");
  ESP_LOGI(TAG, "Power Mon   | %s ", this->motor_state_tracker_.IsReady() ? "Ready" : "Waiting");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, " ");
}

void CatFeederLogic::log_data_() {
  ESP_LOGI(TAG, "[Running] Telemetry Report");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "Sensor      | Raw Readings");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "Motor Volts | %.4f ", this->voltage_.first);
  ESP_LOGI(TAG, "Motor Amps  | %.4f ", this->current_.first);
  ESP_LOGI(TAG, "Motor Watt  | %.4f ", this->power_.first);
  ESP_LOGI(TAG, "Limit Swth  | %s ", this->d14_val_.first ? "High" : "Low");
  ESP_LOGI(TAG, "Batt Volts  | %.4f ", this->a0_val_.first);
  ESP_LOGI(TAG, "Weight Sen  | %.4f ", this->weight_.first);
  ESP_LOGI(TAG, "Lidar Sens  | %.4f ", this->dist_m_.first);
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, " ");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "  Battery Monitor Report  ");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "Status      | %s ",
           (this->battery_monitor_.GetBatteryStatus() == BatteryStatus::kUnknown) ? "Unknown"
           : (this->battery_monitor_.GetBatteryStatus() == BatteryStatus::kOk)    ? "Ok"
                                                                                  : "Alarmed");
  ESP_LOGI(TAG, "Voltage     | %.3f ", this->battery_monitor_.GetBatteryVoltage());
  ESP_LOGI(TAG, "Percentage  | %.3f ", this->battery_monitor_.GetBatteryPercentage());
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, " ");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "  Feeder Scale Mon Report ");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "Tot Wt (g)  | %.3f ", this->feeder_scale_.GetTotalWeight());
  ESP_LOGI(TAG, "Food Wt (g) | %.3f ", this->feeder_scale_.GetFoodWeight());
  ESP_LOGI(TAG, "Food Percent| %.3f ", this->feeder_scale_.GetFoodPercentage());
  ESP_LOGI(TAG, "Feeds Rem   | %u ", static_cast<unsigned int>(this->feeder_scale_.GetFoodCyclesRemaining()));
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, " ");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "   Motor Monitor Report   ");
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, "Mtr State   | %s ",
           (this->motor_state_tracker_.GetMotorState() == OnOffState::kUnknown) ? "Unknown"
           : (this->motor_state_tracker_.GetMotorState() == OnOffState::kOn)    ? "On"
                                                                                : "Off");
  ESP_LOGI(TAG, "Volt State  | %s ",
           (this->motor_state_tracker_.GetVoltageState() == UpDownState::kUnknown) ? "Unknown"
           : (this->motor_state_tracker_.GetVoltageState() == UpDownState::kUp)    ? "Up"
                                                                                   : "Down");
  ESP_LOGI(TAG, "Curr State  | %s ",
           (this->motor_state_tracker_.GetCurrentState() == UpDownState::kUnknown) ? "Unknown"
           : (this->motor_state_tracker_.GetCurrentState() == UpDownState::kUp)    ? "Up"
                                                                                   : "Down");
  ESP_LOGI(TAG, "Swth State  | %s ",
           (this->motor_state_tracker_.GetSwitchState() == UpDownState::kUnknown) ? "Unknown"
           : (this->motor_state_tracker_.GetSwitchState() == UpDownState::kUp)    ? "Up"
                                                                                  : "Down");
  ESP_LOGI(TAG, "Avg On Volt | %.4f ", this->motor_state_tracker_.CalculateAvgVolts());
  ESP_LOGI(TAG, "Avg On Amps | %.4f ", this->motor_state_tracker_.CalculateAvgCurrent());
  ESP_LOGI(TAG, "Avg On Watt | %.4f ", this->motor_state_tracker_.CalculateAvgPower());
  ESP_LOGI(TAG, "--------------------------");
  ESP_LOGI(TAG, " ");
}

void CatFeederLogic::raw_data_out_(bool only_header) {
  if (only_header) {
    ESP_LOGI(
        TAG,
        "TimeMs,MotorVolts,MotorAmps,MotorWatts,LimitSwitchState,BatteryADCVolts,LoadCellADCReading,LidarDistMeters");
  } else {
    ESP_LOGI(TAG, "%u,%.4f,%.4f,%.4f,%i,%.4f,%.4f,%.4f",
             static_cast<unsigned int>(this->time_keeper_.TimeSinceBootMs()), this->voltage_.first,
             this->current_.first, this->power_.first, (this->d14_val_.first) ? 1 : 0, this->a0_val_.first,
             this->weight_.first, this->dist_m_.first);
  }
}

}  // namespace cat_feeder_logic
}  // namespace esphome
