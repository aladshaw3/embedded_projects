/*
 * Feeder Light
 *
 */
#include "feeder_light.h"

#include <limits>

namespace esphome {
namespace cat_feeder_logic {

FeederLight::FeederLight() {
  this->max_on_cycles_ = kDefaultMaxCycles;
  this->on_cycles_ = kDefaultMaxCycles;
}

void FeederLight::Initialize(uint32_t max_on_cycles) {
  if (max_on_cycles <= 1U) {
    max_on_cycles = 1U;
  }
  // Overflow protection
  if (max_on_cycles == std::numeric_limits<uint32_t>::max()) {
    max_on_cycles = std::numeric_limits<uint32_t>::max() - 1U;
  }
  this->max_on_cycles_ = max_on_cycles;
  this->on_cycles_ = max_on_cycles;  // Forces lights initially off
}

OnOffState FeederLight::DetermineLightState(OnOffState feeder_motor_state) {
  // When the motor is on, we return on and reset the counter
  if (feeder_motor_state == OnOffState::kOn) {
    this->on_cycles_ = 0U;
    return OnOffState::kOn;
  }

  // Otherwise, we increment the on_cycles counter
  // While the on_cycles < max_on_cycles, return on
  // Once on_cycles >= max_on_cycles, return off
  if (this->on_cycles_ >= this->max_on_cycles_) {
    return OnOffState::kOff;
  }
  this->on_cycles_++;
  return OnOffState::kOn;
}

}  // namespace cat_feeder_logic
}  // namespace esphome
