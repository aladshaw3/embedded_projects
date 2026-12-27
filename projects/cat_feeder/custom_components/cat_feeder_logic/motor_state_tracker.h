/*
 * Motor State Tracker
 *
 */
#pragma once

#include "binary_state.h"
#include "circular_buffer.h"
#include "low_pass_filter.h"

namespace esphome {
namespace cat_feeder_logic {

/// Class to track the state of the feeder motor
/**
    We will have a voltage sense and current sense for the motor.
    Raw voltage and current (DC) will be fed into the algorithm and
    placed into a circular buffer. The circular buffer will be used
    to track signal histeresis. The slope of the signal will be used
    as an indicator of state changes, where the sign of the slope will
    be used to denote if the edge is rising or falling. That will in turn
    be used to determine if the motor is on or off.

    \todo Input sanitization - may want to track whether or not the readings are ok

    \todo Stats tracking - may want to aggregate average voltage/current readings in
    a more efficient way (single sample update stats, instead of buffer)
*/
class MotorStateTracker {
 public:
  constexpr static uint8_t kHistoryBufferSize = 2U;    ///< History buffer size
  constexpr static uint8_t kAggregateBufferSize = 5U;  ///< History buffer size

  /// Constructor
  MotorStateTracker();

  /// Initialization
  void Initialize(float volt_per_s, float amps_per_s, float watt_threshold, uint8_t switch_timer_limit,
                  float delta_time, float cutoff_freq_hz);

  /// Run function
  /// \todo may be useful to add a mechanism to reset the circular buffer
  void IngestReadings(float voltage, float amperage, float power, uint8_t switch_state);

  /// Return the motor state
  OnOffState GetMotorState() const;

  /// Return voltage state
  UpDownState GetVoltageState() const;

  /// Return current state
  UpDownState GetCurrentState() const;

  /// Return switch state
  UpDownState GetSwitchState() const;

  /// Calculate average on voltage
  float CalculateAvgVolts() const;

  /// Calculate average on current
  float CalculateAvgCurrent() const;

  /// Calculate average on power
  float CalculateAvgPower() const;

  /// Return if we are setup or not
  bool IsSetup() const;

  /// Return if we are ready or not
  bool IsReady() const;

 private:
  /// Helper function for up/down states
  UpDownState DetermineMeasurementState(float now, float old, float older, float threshold,
                                        UpDownState last_state) const;

  // Tracking of past voltages and current are used to estimate the slopes with BDF2
  CircularBuffer<float, kHistoryBufferSize> past_voltage_;  ///< Prior voltage readings
  CircularBuffer<float, kHistoryBufferSize> past_current_;  ///< Prior current readings

  // Used to maintain a rolling average on voltages/currents while the motor is determined to be on
  CircularBuffer<float, kAggregateBufferSize> on_voltage_;  ///< Rolling buffer of voltages when motor is on
  CircularBuffer<float, kAggregateBufferSize> on_current_;  ///< Rolling buffer of currents when motor is on
  CircularBuffer<float, kAggregateBufferSize> on_power_;    ///< Rolling buffer of powers when motor is on

  // Low pass filter for each measurement
  LowPassFilter voltage_filter_;
  LowPassFilter amperage_filter_;
  LowPassFilter power_filter_;

  // State tracking for each signal - aggregated to agree on a motor state
  UpDownState volt_state_;    ///< Voltage state tracking
  UpDownState curr_state_;    ///< Current state tracking
  OnOffState motor_state_;    ///< Motor state
  UpDownState switch_state_;  ///< Switch state

  // Thresholds for determination of slopes that dictate an edge
  /// \note If the waveform is symmetric in rise & fall, then we only need 1 threshold each
  float volt_per_s_threshold_;  ///< Threshold above which we assert a state change
  float amps_per_s_threshold_;  ///< Threshold above which we assert a state change
  float power_w_threshold_;     ///< Threshold above which the power is asserted as on
  uint8_t switch_timer_limit_;  ///< Number of cycles before we consider the limit switch as off
  uint8_t cum_down_time_;       ///< Cummulative number of cycles the switch state has been down
  float delta_time_;            ///< Run rate of the algorithm in seconds (assuming no jitter)
  bool is_setup_;               ///< Boolean state of the setup for the algorithm
  bool is_ready_;               ///< Boolean state of the readiness of the buffers
};

}  // namespace cat_feeder_logic
}  // namespace esphome
