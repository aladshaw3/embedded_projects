/*
 * Feed Stats
 *
 */
#include "feed_stats.h"

namespace esphome {
namespace cat_feeder_logic {

FeedStats::FeedStats() {
  this->status_ = AlgorithmStatus::kWaitingForMotor;
  this->prior_switch_state_ = 0U;
  this->feedings_count_ = 0U;
}

void FeedStats::Initialize() {
  this->status_ = AlgorithmStatus::kWaitingForMotor;
  this->prior_switch_state_ = 0U;
  this->feedings_count_ = 0U;
}

void FeedStats::IngestReadings(OnOffState motor_state, float avg_power_w, uint8_t switch_state, float food_weight_g,
                               float lidar_depth_m) {
  // Check state machine
  switch (this->status_) {
    case AlgorithmStatus::kWaitingForMotor:
      // If motor is on, start a report and transition to tracking stats
      this->prior_switch_state_ = 0U;
      if (motor_state == OnOffState::kOn) {
        this->StartReport(switch_state, food_weight_g, lidar_depth_m);
        this->status_ = AlgorithmStatus::kTrackingStats;
      }
      break;
    case AlgorithmStatus::kTrackingStats:
      // If motor is still on, then continue aggregating into current report
      if (motor_state == OnOffState::kOn) {
        this->ContinueReport(switch_state);
      } else {
        // Complete the current stat set, then transition to report complete
        this->CompleteReport(avg_power_w, switch_state, food_weight_g, lidar_depth_m);
        this->status_ = AlgorithmStatus::kReportComplete;
        this->prior_switch_state_ = 0U;
      }
      break;
    case AlgorithmStatus::kReportComplete:
      // If motor is on, then start new report and skip to tracking stats
      if (motor_state == OnOffState::kOn) {
        this->StartReport(switch_state, food_weight_g, lidar_depth_m);
        this->status_ = AlgorithmStatus::kTrackingStats;
      } else {
        // Transition to waiting
        this->status_ = AlgorithmStatus::kWaitingForMotor;
        this->prior_switch_state_ = 0U;
      }
      break;
  }
}

FeedStats::AlgorithmStatus FeedStats::GetAlgorithmStatus() const { return this->status_; }

const CircularBuffer<FeedStats::Report, FeedStats::kFeedStatsHistorySize>& FeedStats::ReadReportBuffer() const {
  return this->reports_;
}

uint32_t FeedStats::GetNumberOfFeedingEvents() const { return this->feedings_count_; }

int32_t FeedStats::GetSecondsBetweenFeedings() const {
  if (this->reports_.Size() < 2) {
    return 0U;
  }
  return std::chrono::duration_cast<std::chrono::seconds>(this->reports_[0].timestamp - this->reports_[1].timestamp)
      .count();
}

void FeedStats::StartReport(uint8_t switch_state, float food_weight_g, float lidar_depth_m) {
  this->reports_.Push(Report{.timestamp = TimeKeeper::RtcNow(),
                             .feed_duration_s = 0U,
                             .switch_state_changes = 1U,
                             .food_weight_dispensed_g = food_weight_g,
                             .power_used_w = 0.0F,
                             .food_level_change_m = lidar_depth_m});
  this->prior_switch_state_ = switch_state;
  this->feedings_count_++;
}

void FeedStats::ContinueReport(uint8_t switch_state) {
  // Only increment if the switch state has changed and if it changed to the 1 position (otherwise we double count)
  this->reports_[0].switch_state_changes += (switch_state != this->prior_switch_state_ && switch_state == 1) ? 1U : 0U;
  this->prior_switch_state_ = switch_state;
}

void FeedStats::CompleteReport(float avg_power_w, uint8_t switch_state, float food_weight_g, float lidar_depth_m) {
  this->ContinueReport(switch_state);
  int32_t duration =
      std::chrono::duration_cast<std::chrono::seconds>(TimeKeeper::RtcNow() - this->reports_[0].timestamp).count();
  this->reports_[0].feed_duration_s = duration;
  this->reports_[0].food_weight_dispensed_g -= food_weight_g;
  this->reports_[0].food_level_change_m -= lidar_depth_m;
  this->reports_[0].power_used_w = avg_power_w;
  this->prior_switch_state_ = 0U;
}

}  // namespace cat_feeder_logic
}  // namespace esphome
