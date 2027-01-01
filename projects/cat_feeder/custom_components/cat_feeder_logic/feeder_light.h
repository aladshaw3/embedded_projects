/*
 * Feeder Light
 *
 */
#pragma once

#include <cstdint>

#include "binary_state.h"

namespace esphome {
namespace cat_feeder_logic {

/// Class to control the timing of the feeding LEDs
class FeederLight {
 public:
  constexpr static uint32_t kDefaultMaxCycles = 1200U;  ///< Default cycles == 5 min at 250 ms cycles

  /// Constructor
  FeederLight();

  /// Initialization function
  void Initialize(uint32_t max_on_cycles);

  /// Return desired Light state
  /**
      Connect to the output of the motor state tracking algorithm.

      \param feeder_motor_state the current state of the feeder motor

      \return State for the lights
  */
  OnOffState DetermineLightState(OnOffState feeder_motor_state);

 private:
  uint32_t max_on_cycles_;
  uint32_t on_cycles_;
};

}  // namespace cat_feeder_logic
}  // namespace esphome
