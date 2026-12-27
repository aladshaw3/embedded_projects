/*
 * Motor State Tracker
 *
 */

#include "motor_state_tracker.h"

#include <cmath>
#include <limits>

#include "derivatives.h"

namespace esphome {
namespace cat_feeder_logic {

MotorStateTracker::MotorStateTracker() {
  this->volt_state_ = UpDownState::kUnknown;
  this->curr_state_ = UpDownState::kUnknown;
  this->motor_state_ = OnOffState::kUnknown;
  this->switch_state_ = UpDownState::kUnknown;
  this->volt_per_s_threshold_ = 0.0F;
  this->amps_per_s_threshold_ = 0.0F;
  this->power_w_threshold_ = 0.0F;
  this->switch_timer_limit_ = 1U;
  this->cum_down_time_ = 0U;
  this->delta_time_ = 1.0F;
  this->is_setup_ = false;
  this->is_ready_ = false;
}

void MotorStateTracker::Initialize(float volt_per_s, float amps_per_s, float watt_threshold, uint8_t switch_timer_limit,
                                   float delta_time, float cutoff_freq_hz) {
  // Check for junk
  if (std::isnan(volt_per_s) || std::isinf(volt_per_s) || std::isnan(amps_per_s) || std::isinf(amps_per_s) ||
      std::isnan(delta_time) || std::isinf(delta_time) || std::isnan(watt_threshold) || std::isinf(watt_threshold)) {
    return;
  }
  // Check for lower bounds (could provide constants for these)
  if (volt_per_s <= 2.0F * std::numeric_limits<float>::epsilon()) {  // NOLINT
    volt_per_s = 2.0F * std::numeric_limits<float>::epsilon();       // NOLINT
  }
  if (amps_per_s <= 2.0F * std::numeric_limits<float>::epsilon()) {  // NOLINT
    amps_per_s = 2.0F * std::numeric_limits<float>::epsilon();       // NOLINT
  }
  if (watt_threshold <= 2.0F * std::numeric_limits<float>::epsilon()) {  // NOLINT
    watt_threshold = 2.0F * std::numeric_limits<float>::epsilon();       // NOLINT
  }
  // Less than 0.001 s will be lower bound (arbitrary)
  if (delta_time <= 0.001F) {  // NOLINT
    delta_time = 0.001F;       // NOLINT
  }
  if (switch_timer_limit < 1U) {
    switch_timer_limit = 1U;
  }
  this->voltage_filter_.SetInitialValues(0.0F, cutoff_freq_hz);
  this->amperage_filter_.SetInitialValues(0.0F, cutoff_freq_hz);
  this->power_filter_.SetInitialValues(0.0F, cutoff_freq_hz);
  this->volt_per_s_threshold_ = volt_per_s;
  this->amps_per_s_threshold_ = amps_per_s;
  this->power_w_threshold_ = watt_threshold;
  this->switch_timer_limit_ = switch_timer_limit;
  this->cum_down_time_ = 0U;
  this->delta_time_ = delta_time;
  this->is_setup_ = true;
}

void MotorStateTracker::IngestReadings(float voltage, float amperage, float power, uint8_t switch_state) {
  // If we are not setup yet, don't ingest info
  if (!this->is_setup_) {
    return;
  }
  // Start by filtering the raw inputs (if ready, otherwise initialize filter to first observations)
  if (!this->is_ready_) {
    this->voltage_filter_.SetInitialValues(voltage, this->voltage_filter_.ReadCutoffFreqHz());
    this->amperage_filter_.SetInitialValues(amperage, this->amperage_filter_.ReadCutoffFreqHz());
    this->power_filter_.SetInitialValues(power, this->power_filter_.ReadCutoffFreqHz());
  } else {
    voltage = this->voltage_filter_.Filter(voltage, this->delta_time_);
    amperage = this->amperage_filter_.Filter(amperage, this->delta_time_);
    power = this->power_filter_.Filter(power, this->delta_time_);
  }

  // If buffers are not ready, don't start doing the slope calculations yet
  if (this->past_voltage_.Size() < kHistoryBufferSize && this->past_current_.Size() < kHistoryBufferSize) {
    this->past_voltage_.Push(voltage);
    this->past_current_.Push(amperage);
    return;
  }
  this->is_ready_ = true;

  // If we are here, that means the buffers are full and we can calculate slopes with the new info
  this->volt_state_ = DetermineMeasurementState(voltage, this->past_voltage_[0], this->past_voltage_[1],
                                                this->volt_per_s_threshold_, this->volt_state_);
  this->curr_state_ = DetermineMeasurementState(amperage, this->past_current_[0], this->past_current_[1],
                                                this->amps_per_s_threshold_, this->curr_state_);

  // Voting schema:
  // 1. Up/Down states of current and voltage
  // 2. Power level threshold
  // 3. Limit switch state changes with a timeout
  //    Each submethod can either vote on, off, or no vote
  uint8_t on_votes = 0U;
  uint8_t off_votes = 0U;

  // First vote is based on the states of current and voltage
  // where a down voltage that coincides with an up current implies motor is on
  if (this->volt_state_ == UpDownState::kDown && this->curr_state_ == UpDownState::kUp) {
    on_votes++;
  }
  if (this->volt_state_ == UpDownState::kUp && this->curr_state_ == UpDownState::kDown) {
    off_votes++;
  }

  // Next vote is based on the filtered power readings
  // The power threshold will always issue a vote
  if (power >= this->power_w_threshold_) {
    on_votes++;
  } else {
    off_votes++;
  }

  // Last vote is based on a combination of the limit switch state, and
  // an amount of time that has passed since it was last in an Up state
  if (switch_state == 1U) {
    this->switch_state_ = UpDownState::kUp;
    // Any instance of an up state observed will reset the timer
    this->cum_down_time_ = 0U;
    on_votes++;
  } else {
    this->switch_state_ = UpDownState::kDown;
    // Any instance of a down state will increment the timer
    // but only add to the timer count if it is not saturated
    if (this->cum_down_time_ <= this->switch_timer_limit_) {
      this->cum_down_time_++;
    }
    // Then vote the motor off if the switch has been in the off
    // position for a time exceeding the off time limit
    if (this->cum_down_time_ >= this->switch_timer_limit_) {
      off_votes++;
    }
  }

  // Final state for the motor is dictated by the vote result
  if (on_votes > off_votes && on_votes >= 2U) {
    this->motor_state_ = OnOffState::kOn;
  }
  if (off_votes > on_votes && off_votes >= 2U) {
    this->motor_state_ = OnOffState::kOff;
  }

  // If motor is determined to be on, push the voltage and amperage into the On buffers for aggregation
  if (this->motor_state_ == OnOffState::kOn) {
    this->on_voltage_.Push(voltage);
    this->on_current_.Push(amperage);
    this->on_power_.Push(power);
  }

  // Update buffers as last step
  this->past_voltage_.Push(voltage);
  this->past_current_.Push(amperage);
}

UpDownState MotorStateTracker::DetermineMeasurementState(float now, float old, float older, float threshold,
                                                         UpDownState last_state) const {
  float derivative = BDF2Method(now, old, older, this->delta_time_);
  if (derivative >= threshold) {
    return UpDownState::kUp;
  }
  if (derivative <= -threshold) {
    return UpDownState::kDown;
  }
  return last_state;
}

OnOffState MotorStateTracker::GetMotorState() const { return this->motor_state_; }

UpDownState MotorStateTracker::GetVoltageState() const { return this->volt_state_; }

UpDownState MotorStateTracker::GetCurrentState() const { return this->curr_state_; }

UpDownState MotorStateTracker::GetSwitchState() const { return this->switch_state_; }

float MotorStateTracker::CalculateAvgVolts() const { return this->on_voltage_.Average(); }

float MotorStateTracker::CalculateAvgCurrent() const { return this->on_current_.Average(); }

float MotorStateTracker::CalculateAvgPower() const { return this->on_power_.Average(); }

bool MotorStateTracker::IsSetup() const { return this->is_setup_; }

bool MotorStateTracker::IsReady() const { return this->is_ready_; }

}  // namespace cat_feeder_logic
}  // namespace esphome
