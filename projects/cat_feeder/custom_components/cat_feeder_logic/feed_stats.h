/*
 * Feed Stats
 *
 */
#pragma once

#include <cstdint>
#include <ctime>

#include "binary_state.h"
#include "circular_buffer.h"
#include "time_keeper.h"

namespace esphome {
namespace cat_feeder_logic {

/// Class to track feed stats
/**
    Inputs: motor state, motor stats, switch state, food weight, lidar readings

    Outputs: Reports statistics for the feedings and maintains a feeding history
*/
class FeedStats {
 public:
  constexpr static uint8_t kFeedStatsHistorySize = 5U;  ///< Number of reports to store

  /// Data struct for reporting stats
  struct Report {
    std::chrono::time_point<std::chrono::system_clock> timestamp;
    int32_t feed_duration_s;
    uint32_t switch_state_changes;
    float food_weight_dispensed_g;
    float power_used_w;
    float food_level_change_m;
  };

  /// Enum for Report creation state
  enum class AlgorithmStatus : uint8_t {
    kWaitingForMotor = 0,
    kTrackingStats = 1,
    kReportComplete = 2,
  };

  /// Constructor
  FeedStats();

  /// Initialize day marker
  void Initialize();

  /// Run algorithm
  void IngestReadings(OnOffState motor_state, float avg_power_w, uint8_t switch_state, float food_weight_g,
                      float lidar_depth_m);

  /// Return current algorithm status
  AlgorithmStatus GetAlgorithmStatus() const;

  /// Return read-only reference to the reports
  const CircularBuffer<Report, kFeedStatsHistorySize>& ReadReportBuffer() const;

  /// Return number of observed feedings since last reset
  uint32_t GetNumberOfFeedingEvents() const;

  /// Return number of seconds between 2 most recent feedings
  int32_t GetSecondsBetweenFeedings() const;

 private:
  /// Helper function to start a report
  void StartReport(uint8_t switch_state, float food_weight_g, float lidar_depth_m);

  /// Helper function to continue report
  void ContinueReport(uint8_t switch_state);

  /// Helper function to complete a report
  void CompleteReport(float avg_power_w, uint8_t switch_state, float food_weight_g, float lidar_depth_m);

  CircularBuffer<Report, kFeedStatsHistorySize> reports_;
  AlgorithmStatus status_;
  uint8_t prior_switch_state_;
  uint32_t feedings_count_;
};

}  // namespace cat_feeder_logic
}  // namespace esphome
