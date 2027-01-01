/*
 * Unit Test: Time keeper tests
 *
 */

#ifdef GTEST
#include <gtest/gtest.h>

#include <iostream>
#include <thread>  // NOLINT

#include "custom_components/cat_feeder_logic/time_keeper.h"

using namespace esphome::cat_feeder_logic;

TEST(TestTimeKeeper, SystemClock) {
  // System clock tests
  TimeKeeper test_time;
  test_time.Initialize();
  [[maybe_unused]] std::chrono::time_point<std::chrono::system_clock> now = TimeKeeper::RtcNow();
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  // EXPECT_GE(std::chrono::duration_cast<std::chrono::milliseconds>(TimeKeeper::RtcNow() - now).count(), 100);
  // NOTE: The above assertion is not always true, because the system clock is not a steady clock
  EXPECT_GE(test_time.TimeSinceBootMs(), 100);
}

TEST(TestTimeKeeper, SteadyClock) {
  // Steady clock tests
  // Emulate use in "loop" by tracking and incrementing a "fake" steady clock
  TimeKeeper test_time;
  test_time.Initialize();

  // Tracking last cycle time
  std::chrono::time_point<std::chrono::steady_clock> last_cycle = std::chrono::steady_clock::now();
  int64_t ms_elapsed;

  for (unsigned int i = 0; i < 5; i++) {
    // check elapsed time
    ms_elapsed = TimeKeeper::DeltaTimeMs(last_cycle);
    EXPECT_NEAR(ms_elapsed, i * 10, 3);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }

  // update the last_cycle stamp now
  last_cycle = std::chrono::steady_clock::now();
  // When looping, we now have the same deltas as before because our reference point was updated
  for (unsigned int i = 0; i < 5; i++) {
    // check elapsed time
    ms_elapsed = TimeKeeper::DeltaTimeMs(last_cycle);
    EXPECT_NEAR(ms_elapsed, i * 10, 3);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
}

#endif
