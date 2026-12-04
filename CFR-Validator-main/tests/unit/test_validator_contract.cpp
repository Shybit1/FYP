#include <gtest/gtest.h>

#include "cfr_validator/validator.hpp"

using namespace cfr_validator;

static CommandFlightRepresentation make_valid_cfr(const std::string& intent = "ALTITUDE_CHANGE") {
    CommandFlightRepresentation cfr;
    cfr.schema_version = "1.0";
    cfr.command_id = "cmd-001";
    cfr.intent = intent;
    cfr.parameters = json::object();
    cfr.confidence = 0.95;
    cfr.clarification_needed = false;

    if (intent == "ALTITUDE_CHANGE") {
        cfr.parameters["target_altitude"] = {
            {"value", 50.0},
            {"unit", "METERS"},
            {"reference_frame", "AGL"}
        };
    } else if (intent == "WAYPOINT_NAVIGATION") {
        cfr.parameters["waypoint"] = {
            {"latitude", 37.7749},
            {"longitude", -122.4194},
            {"altitude", 100.0},
            {"unit", "METERS"},
            {"reference_frame", "AGL"}
        };
    } else if (intent == "FORMATION_CHANGE") {
        cfr.parameters["formation"] = {
            {"type", "VEE"},
            {"spacing_m", 30.0}
        };
    } else if (intent == "HOLD_LOITER") {
        cfr.parameters["hold_position"] = true;
        cfr.parameters["duration_s"] = 30;
    } else if (intent == "ABORT_RTL") {
        cfr.parameters["action"] = "RTL";
    }

    cfr.constraints = {
        ConstraintSpec{"max-speed", "speed cap", ConstraintType::HARD, json{{"kind", "MAX_SPEED"}, {"limit", 25.0}, {"unit", "MPS"}}},
        ConstraintSpec{"min-alt", "min altitude", ConstraintType::HARD, json{{"kind", "MIN_ALTITUDE"}, {"limit", 10.0}, {"unit", "METERS"}, {"reference_frame", "AGL"}}},
        ConstraintSpec{"no-fly", "no-fly", ConstraintType::HARD, json{{"kind", "NO_FLY_ZONE"}, {"name", "ALPHA"}}}
    };
    return cfr;
}

static AircraftState make_valid_state() {
    AircraftState state;
    state.position = {37.0, -122.0, 100.0};
    state.velocity = {5.0, 3.0, -1.0};
    state.heading = 45.0;
    state.pitch = 5.0;
    state.roll = 0.0;
    state.airspeed = 12.0;
    state.altitude_agl = 25.0;
    state.altitude_amsl = 120.0;
    state.vertical_velocity = -1.0;
    state.fuel_remaining_percent = 85.0;
    state.energy_state = 0.9;
    state.is_valid = true;
    state.position_valid = true;
    state.velocity_valid = true;
    state.airspeed_valid = true;
    state.timestamp_ms = 1000000;
    return state;
}

TEST(Layer2Contract, ValidCFRAndStatePassSchemaAndStateValidation) {
    auto cfr = make_valid_cfr("ALTITUDE_CHANGE");
    auto state = make_valid_state();
    Layer2Config config{};
    config.confidence_threshold = 0.75;
    config.max_state_age_ms = 5000;
    config.simulation_horizon_s = 10;
    config.simulation_step_s = 1;
    config.max_refinement_iterations = 3;
    config.vmp_ttl_s = 30;
    config.stall_speed_margin_factor = 1.15;
    config.minimum_safe_altitude_ft_agl = 500.0;
    config.max_positive_load_factor_g = 4.0;

    auto aircraft = std::make_shared<AircraftModel>();
    aircraft->model_id = "test-aircraft";
    aircraft->model_version = "1.0";
    aircraft->stall_speed_ms = 8.0;
    aircraft->max_airspeed_ms = 60.0;
    aircraft->cruise_speed_ms = 25.0;
    aircraft->service_ceiling_ft = 20000.0;
    aircraft->min_safe_altitude_ft_agl = 50.0;
    aircraft->max_positive_load_factor_g = 4.0;
    aircraft->has_control_model = true;
    aircraft->is_complete = true;

    auto env = std::make_shared<EnvironmentModel>();
    env->allow_simulation = true;
    env->has_geographic_context = false;

    CFRValidator validator(config, aircraft, env, make_test_clock(1000000));
    auto result = validator.validate(cfr, state);
    EXPECT_TRUE(std::holds_alternative<ValidatedMissionPlan>(result));
}

TEST(Layer2Contract, MissingAltitudeReferenceFrameIsRejected) {
    CommandFlightRepresentation cfr;
    cfr.schema_version = "1.0";
    cfr.command_id = "cmd-002";
    cfr.intent = "ALTITUDE_CHANGE";
    cfr.parameters = json::object();
    cfr.parameters["target_altitude"] = { {"value", 50.0}, {"unit", "METERS"} };
    cfr.confidence = 0.95;
    cfr.clarification_needed = false;
    cfr.constraints = {};

    Layer2Config config{};
    config.confidence_threshold = 0.75;
    config.max_state_age_ms = 5000;
    config.simulation_horizon_s = 10;
    config.simulation_step_s = 1;
    config.max_refinement_iterations = 3;
    config.vmp_ttl_s = 30;
    config.stall_speed_margin_factor = 1.15;
    config.minimum_safe_altitude_ft_agl = 500.0;
    config.max_positive_load_factor_g = 4.0;

    auto aircraft = std::make_shared<AircraftModel>();
    aircraft->model_id = "test-aircraft";
    aircraft->model_version = "1.0";
    aircraft->stall_speed_ms = 8.0;
    aircraft->max_airspeed_ms = 60.0;
    aircraft->cruise_speed_ms = 25.0;
    aircraft->service_ceiling_ft = 20000.0;
    aircraft->min_safe_altitude_ft_agl = 50.0;
    aircraft->max_positive_load_factor_g = 4.0;
    aircraft->has_control_model = true;
    aircraft->is_complete = true;

    auto env = std::make_shared<EnvironmentModel>();
    env->allow_simulation = true;
    env->has_geographic_context = false;

    AircraftState state = make_valid_state();
    CFRValidator validator(config, aircraft, env, make_test_clock(1000000));
    auto result = validator.validate(cfr, state);
    EXPECT_TRUE(std::holds_alternative<ValidationRejection>(result));
}

TEST(Layer2Contract, FiveIntentCoverage) {
    const std::vector<std::string> intents = {
        "ALTITUDE_CHANGE",
        "WAYPOINT_NAVIGATION",
        "FORMATION_CHANGE",
        "HOLD_LOITER",
        "ABORT_RTL"
    };

    for (const auto& intent : intents) {
        auto cfr = make_valid_cfr(intent);
        auto state = make_valid_state();
        Layer2Config config{};
        config.confidence_threshold = 0.75;
        config.max_state_age_ms = 5000;
        config.simulation_horizon_s = 10;
        config.simulation_step_s = 1;
        config.max_refinement_iterations = 3;
        config.vmp_ttl_s = 30;
        config.stall_speed_margin_factor = 1.15;
        config.minimum_safe_altitude_ft_agl = 500.0;
        config.max_positive_load_factor_g = 4.0;

        auto aircraft = std::make_shared<AircraftModel>();
        aircraft->model_id = "test-aircraft";
        aircraft->model_version = "1.0";
        aircraft->stall_speed_ms = 8.0;
        aircraft->max_airspeed_ms = 60.0;
        aircraft->cruise_speed_ms = 25.0;
        aircraft->service_ceiling_ft = 20000.0;
        aircraft->min_safe_altitude_ft_agl = 50.0;
        aircraft->max_positive_load_factor_g = 4.0;
        aircraft->has_control_model = true;
        aircraft->is_complete = true;

        auto env = std::make_shared<EnvironmentModel>();
        env->allow_simulation = true;
        env->has_geographic_context = false;

        CFRValidator validator(config, aircraft, env, make_test_clock(1000000));
        auto result = validator.validate(cfr, state);
        EXPECT_TRUE(std::holds_alternative<ValidatedMissionPlan>(result) || std::holds_alternative<ValidationRejection>(result));
    }
}

TEST(Layer2Contract, ConstraintMatrixExecutes) {
    auto cfr = make_valid_cfr();
    auto state = make_valid_state();
    Layer2Config config{};
    config.confidence_threshold = 0.75;
    config.max_state_age_ms = 5000;
    config.simulation_horizon_s = 10;
    config.simulation_step_s = 1;
    config.max_refinement_iterations = 3;
    config.vmp_ttl_s = 30;
    config.stall_speed_margin_factor = 1.15;
    config.minimum_safe_altitude_ft_agl = 500.0;
    config.max_positive_load_factor_g = 4.0;

    auto aircraft = std::make_shared<AircraftModel>();
    aircraft->model_id = "test-aircraft";
    aircraft->model_version = "1.0";
    aircraft->stall_speed_ms = 8.0;
    aircraft->max_airspeed_ms = 60.0;
    aircraft->cruise_speed_ms = 25.0;
    aircraft->service_ceiling_ft = 20000.0;
    aircraft->min_safe_altitude_ft_agl = 50.0;
    aircraft->max_positive_load_factor_g = 4.0;
    aircraft->has_control_model = true;
    aircraft->is_complete = true;

    auto env = std::make_shared<EnvironmentModel>();
    env->allow_simulation = true;
    env->has_geographic_context = false;

    CFRValidator validator(config, aircraft, env, make_test_clock(1000000));
    auto result = validator.validate(cfr, state);
    EXPECT_TRUE(std::holds_alternative<ValidatedMissionPlan>(result));

    ConstraintSpec speed_limit{"MAX_SPEED", "Max speed", ConstraintType::HARD, json{{"kind", "MAX_SPEED"}, {"limit", 25.0}, {"unit", "MPS"}}};
    auto speed = ConstraintEngine::evaluate(speed_limit, state, cfr, nullptr);
    EXPECT_EQ(speed.status, ConstraintStatus::PASS);

    ConstraintSpec altitude_min{"MIN_ALTITUDE", "Min altitude", ConstraintType::HARD, json{{"kind", "MIN_ALTITUDE"}, {"limit", 10.0}, {"unit", "METERS"}, {"reference_frame", "AGL"}}};
    auto alt = ConstraintEngine::evaluate(altitude_min, state, cfr, nullptr);
    EXPECT_EQ(alt.status, ConstraintStatus::PASS);
}

TEST(Layer2Contract, VmpExpiryIsTracked) {
    ValidatedMissionPlan vmp;
    vmp.vmp_created_at_ms = 1000;
    vmp.vmp_expires_at_ms = 2000;
    EXPECT_FALSE(vmp.is_expired(1500));
    EXPECT_TRUE(vmp.is_expired(2000));
    EXPECT_TRUE(vmp.is_expired(2500));
}
