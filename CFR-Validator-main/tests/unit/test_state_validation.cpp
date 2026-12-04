#include <gtest/gtest.h>
#include "cfr_validator/types.hpp"

using namespace cfr_validator;

TEST(StateValidation, AircraftState_NegativeAirspeed) {
    AircraftState state;
    state.position = {37.0, -122.0, 100.0};
    state.velocity = {5.0, 3.0, -1.0};
    state.heading = 45.0;
    state.pitch = 5.0;
    state.roll = 0.0;
    state.airspeed = -5.0;  // Negative airspeed
    state.altitude_agl = 100.0;
    state.altitude_amsl = 500.0;
    state.vertical_velocity = -1.0;
    state.fuel_remaining_percent = 85.0;
    state.energy_state = 0.9;
    state.is_valid = true;
    state.position_valid = true;
    state.velocity_valid = true;
    state.airspeed_valid = true;
    state.timestamp_ms = 1000000;
    
    EXPECT_THROW(state.validate(), std::invalid_argument);
}

TEST(StateValidation, AircraftState_FuelOutOfRange_TooHigh) {
    AircraftState state;
    state.position = {37.0, -122.0, 100.0};
    state.velocity = {5.0, 3.0, -1.0};
    state.heading = 45.0;
    state.pitch = 5.0;
    state.roll = 0.0;
    state.airspeed = 20.0;
    state.altitude_agl = 100.0;
    state.altitude_amsl = 500.0;
    state.vertical_velocity = -1.0;
    state.fuel_remaining_percent = 105.0;  // Over 100%
    state.energy_state = 0.9;
    state.is_valid = true;
    state.position_valid = true;
    state.velocity_valid = true;
    state.airspeed_valid = true;
    state.timestamp_ms = 1000000;
    
    EXPECT_THROW(state.validate(), std::invalid_argument);
}

TEST(StateValidation, AircraftState_InfinityInAltitude) {
    AircraftState state;
    state.position = {37.0, -122.0, std::numeric_limits<Float>::infinity()};
    state.velocity = {5.0, 3.0, -1.0};
    state.heading = 45.0;
    state.pitch = 5.0;
    state.roll = 0.0;
    state.airspeed = 20.0;
    state.altitude_agl = 100.0;
    state.altitude_amsl = 500.0;
    state.vertical_velocity = -1.0;
    state.fuel_remaining_percent = 85.0;
    state.energy_state = 0.9;
    state.is_valid = true;
    state.position_valid = true;
    state.velocity_valid = true;
    state.airspeed_valid = true;
    state.timestamp_ms = 1000000;
    
    EXPECT_THROW(state.validate(), std::invalid_argument);
}
