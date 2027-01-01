/*
 * Unit Test: Motor State Tracking
 *
 */

#ifdef GTEST
#include <gtest/gtest.h>

#include <iostream>

#include "custom_components/cat_feeder_logic/binary_state.h"
#include "custom_components/cat_feeder_logic/feeder_light.h"

using namespace esphome::cat_feeder_logic;

TEST(TestFeederLight, OnOffCycling) {
  FeederLight test_light;
  OnOffState motor_state = OnOffState::kUnknown;  // Motor generally starts up in unknown state
  OnOffState light_state;
  test_light.Initialize(10);  // 10 cycles before off

  for (unsigned int i = 0; i < 5; i++) {
    light_state = test_light.DetermineLightState(motor_state);
    EXPECT_EQ(light_state, OnOffState::kOff);  // Starts off and stays off while motor unknown
  }

  // Motor is now determined off
  motor_state = OnOffState::kOff;
  light_state = test_light.DetermineLightState(motor_state);
  EXPECT_EQ(light_state, OnOffState::kOff);  // still off

  // Motor comes on, so light comes on too
  motor_state = OnOffState::kOn;
  light_state = test_light.DetermineLightState(motor_state);
  EXPECT_EQ(light_state, OnOffState::kOn);

  // Motor state switches to off (or unknown) and lights stay on until timer expires
  motor_state = OnOffState::kOff;
  for (unsigned int i = 0; i < 10; i++) {
    light_state = test_light.DetermineLightState(motor_state);
    EXPECT_EQ(light_state, OnOffState::kOn);
  }

  // Next cycle, light should go off
  light_state = test_light.DetermineLightState(motor_state);
  EXPECT_EQ(light_state, OnOffState::kOff);
}

#endif
