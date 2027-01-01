/*
 * Time Keeper
 *
 */
#pragma once

#include <chrono>  // NOLINT
#include <cstdint>

namespace esphome {
namespace cat_feeder_logic {

/// Class to encapsulate clock management
class TimeKeeper {
 public:
  /// Constructor
  TimeKeeper();

  /// Initialize function (logs the start up time point)
  void Initialize();

  /// Return time point for current system time
  static std::chrono::time_point<std::chrono::system_clock> RtcNow();

  /// Return time elapsed since boot in ms
  int64_t TimeSinceBootMs();

  /// Return time elapsed between prior time point and now
  static int64_t DeltaTimeMs(const std::chrono::time_point<std::chrono::steady_clock> &prior_timestamp);

 private:
  std::chrono::time_point<std::chrono::steady_clock> start_up_time_;
};

}  // namespace cat_feeder_logic
}  // namespace esphome
