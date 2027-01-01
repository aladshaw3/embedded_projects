/*
 * Unit Test: Feed Stats
 *
 */

#ifdef GTEST
#include <gtest/gtest.h>

#include <iostream>
#include <thread>  // NOLINT

#include "custom_components/cat_feeder_logic/feed_stats.h"

using namespace esphome::cat_feeder_logic;

TEST(TestFeedStats, StateMachineLogic) {
  FeedStats test_stats;
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kWaitingForMotor);

  // When motor is off, no data intake is aggregated
  for (unsigned int i = 0; i < 5; i++) {
    test_stats.IngestReadings(OnOffState::kOff, 0.0F, 0U, 1700.0F, 0.1F);
    EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kWaitingForMotor);
    EXPECT_EQ(test_stats.ReadReportBuffer().Size(), 0U);
  }

  // Motor comes on, we start an aggregation
  test_stats.IngestReadings(OnOffState::kOn, 0.1F, 1U, 1700.0F, 0.1F);
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kTrackingStats);
  EXPECT_EQ(test_stats.ReadReportBuffer().Size(), 1U);
  EXPECT_EQ(test_stats.GetNumberOfFeedingEvents(), 1U);

  // Continue ingesting data while motor is on
  test_stats.IngestReadings(OnOffState::kOn, 0.1F, 0U, 1690.0F, 0.09F);
  test_stats.IngestReadings(OnOffState::kOn, 0.1F, 1U, 1680.0F, 0.08F);
  test_stats.IngestReadings(OnOffState::kOn, 0.1F, 0U, 1670.0F, 0.07F);
  test_stats.IngestReadings(OnOffState::kOn, 0.1F, 1U, 1660.0F, 0.06F);
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kTrackingStats);
  EXPECT_EQ(test_stats.ReadReportBuffer().Size(), 1U);

  // NOTE: Adding a sleep to create a timepoint offset
  std::this_thread::sleep_for(std::chrono::milliseconds(1200));
  // Motor goes off, the stats should complete
  test_stats.IngestReadings(OnOffState::kOff, 0.1F, 0U, 1650.0F, 0.05F);
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kReportComplete);
  EXPECT_EQ(test_stats.ReadReportBuffer().Size(), 1U);

  // Check the stats
  EXPECT_EQ(test_stats.GetSecondsBetweenFeedings(), 0);                 // Only 1 feeding
  EXPECT_GE(test_stats.ReadReportBuffer()[0].feed_duration_s, 1);       // feeding lasted for 1 sec of real time
  EXPECT_EQ(test_stats.ReadReportBuffer()[0].switch_state_changes, 3);  // switch state changed 3 times
  EXPECT_NEAR(test_stats.ReadReportBuffer()[0].food_weight_dispensed_g, 50.0F, 1e-2);
  EXPECT_NEAR(test_stats.ReadReportBuffer()[0].food_level_change_m, 0.05F, 1e-2);
  EXPECT_NEAR(test_stats.ReadReportBuffer()[0].power_used_w, 0.1F, 1e-2);

  // Motor stays off, transition to waiting
  test_stats.IngestReadings(OnOffState::kOff, 0.0F, 0U, 1650.0F, 0.05F);
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kWaitingForMotor);
  EXPECT_EQ(test_stats.ReadReportBuffer().Size(), 1U);

  // Next feeding starts, we can now compute time between feedings
  test_stats.IngestReadings(OnOffState::kOn, 0.1F, 1U, 1650.0F, 0.05F);
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kTrackingStats);
  EXPECT_EQ(test_stats.ReadReportBuffer().Size(), 2U);
  EXPECT_EQ(test_stats.GetNumberOfFeedingEvents(), 2U);
  EXPECT_GE(test_stats.GetSecondsBetweenFeedings(), 1);  // timestamps using now() only show diff of ~1 sec
}

TEST(TestFeedStats, BackToBackFeedings) {
  FeedStats test_stats;
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kWaitingForMotor);

  // Quick state changes skips the "waiting" state, but still tracks feedings
  test_stats.IngestReadings(OnOffState::kOn, 0.1F, 1U, 1700.0F, 0.1F);
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kTrackingStats);
  EXPECT_EQ(test_stats.ReadReportBuffer().Size(), 1U);
  EXPECT_EQ(test_stats.GetNumberOfFeedingEvents(), 1U);

  test_stats.IngestReadings(OnOffState::kOff, 0.1F, 1U, 1700.0F, 0.1F);
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kReportComplete);
  EXPECT_EQ(test_stats.ReadReportBuffer().Size(), 1U);
  EXPECT_EQ(test_stats.GetNumberOfFeedingEvents(), 1U);

  test_stats.IngestReadings(OnOffState::kOn, 0.1F, 1U, 1700.0F, 0.1F);
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kTrackingStats);
  EXPECT_EQ(test_stats.ReadReportBuffer().Size(), 2U);
  EXPECT_EQ(test_stats.GetNumberOfFeedingEvents(), 2U);

  test_stats.IngestReadings(OnOffState::kOff, 0.1F, 1U, 1700.0F, 0.1F);
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kReportComplete);
  EXPECT_EQ(test_stats.ReadReportBuffer().Size(), 2U);
  EXPECT_EQ(test_stats.GetNumberOfFeedingEvents(), 2U);

  test_stats.IngestReadings(OnOffState::kOn, 0.1F, 1U, 1700.0F, 0.1F);
  EXPECT_EQ(test_stats.GetAlgorithmStatus(), FeedStats::AlgorithmStatus::kTrackingStats);
  EXPECT_EQ(test_stats.ReadReportBuffer().Size(), 3U);
  EXPECT_EQ(test_stats.GetNumberOfFeedingEvents(), 3U);
}

TEST(TestFeedStats, FeedingCounter) {
  FeedStats test_stats;

  // Test to show the buffer reaching max history while the counter continues going up
  unsigned int count = 0;
  for (unsigned int i = 0; i < 50; i++) {
    OnOffState motor_state = (i % 2) ? OnOffState::kOn : OnOffState::kOff;
    test_stats.IngestReadings(motor_state, 0.1F, 1U, 1700.0F, 0.1F);
    count += (i % 2) ? 1 : 0;
    EXPECT_EQ(test_stats.GetNumberOfFeedingEvents(), count);
    if (count <= FeedStats::kFeedStatsHistorySize) {
      EXPECT_EQ(test_stats.ReadReportBuffer().Size(), count);
    } else {
      EXPECT_EQ(test_stats.ReadReportBuffer().Size(), FeedStats::kFeedStatsHistorySize);
    }
  }
}

#endif
