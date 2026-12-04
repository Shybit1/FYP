#include "cfr_validator/json_boundary.hpp"

#include <fstream>
#include <iostream>

using namespace cfr_validator;

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::ifstream stream(argv[1]);
    if (!stream) return 3;

    AircraftState state{};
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
    aircraft->model_id = "cli-aircraft";
    aircraft->model_version = "1.0";
    aircraft->stall_speed_ms = 8.0;
    aircraft->max_airspeed_ms = 60.0;
    aircraft->cruise_speed_ms = 25.0;
    aircraft->service_ceiling_ft = 20000.0;
    aircraft->min_safe_altitude_ft_agl = 50.0;
    aircraft->max_positive_load_factor_g = 4.0;
    aircraft->has_control_model = true;
    aircraft->is_complete = true;
    auto environment = std::make_shared<EnvironmentModel>();
    environment->allow_simulation = true;

    const auto result = validate_canonical_cfr_json(json::parse(stream), state, config, aircraft, environment, make_test_clock(1000000));
    if (std::holds_alternative<ValidatedMissionPlan>(result)) {
        std::cout << "VALIDATED " << std::get<ValidatedMissionPlan>(result).command_id << '\n';
        return 0;
    }
    const auto& rejection = std::get<ValidationRejection>(result);
    std::cout << "REJECTED " << rejection.reason_code << ' ' << rejection.command_id << '\n';
    return 1;
}
