/*
 * Time Keeper
 *
 */
#include "time_keeper.h"

namespace esphome {
namespace cat_feeder_logic {

TimeKeeper::TimeKeeper() { this->start_up_time_ = std::chrono::time_point<std::chrono::steady_clock>{}; }

void TimeKeeper::Initialize() { this->start_up_time_ = std::chrono::steady_clock::now(); }

std::chrono::time_point<std::chrono::system_clock> TimeKeeper::RtcNow() { return std::chrono::system_clock::now(); }

int64_t TimeKeeper::TimeSinceBootMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - this->start_up_time_)
      .count();
}

int64_t TimeKeeper::DeltaTimeMs(const std::chrono::time_point<std::chrono::steady_clock> &prior_timestamp) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - prior_timestamp)
      .count();
}

}  // namespace cat_feeder_logic
}  // namespace esphome
