#include "cfr_validator/validator.hpp"

#include <cmath>
#include <string>

namespace cfr_validator {

std::pair<bool, std::string> Simulator::check_feasibility(
    const CommandFlightRepresentation& cfr,
    const AircraftState& state,
    const AircraftModel& model
) {
    const auto has_key = [](const json& obj, const std::string& key) {
        return obj.is_object() && obj.contains(key);
    };

    if (!model.has_control_model || !model.is_complete) {
        return {false, "Aircraft model is incomplete"};
    }

    if (cfr.intent == "ALTITUDE_CHANGE") {
        if (has_key(cfr.parameters, "target_altitude") || has_key(cfr.parameters, "altitude")) {
            const json& alt_obj = has_key(cfr.parameters, "target_altitude") ? cfr.parameters["target_altitude"] : cfr.parameters["altitude"];
            if (alt_obj.contains("value") && alt_obj.contains("unit")) {
                const double value = alt_obj["value"].get<double>();
                const std::string unit = alt_obj["unit"].get<std::string>();
                const double meters = (unit == "FEET" || unit == "ft") ? value * 0.3048 : value;
                const double ceiling_m = model.service_ceiling_ft * 0.3048;
                if (meters > ceiling_m) {
                    return {false, "Requested altitude exceeds aircraft service ceiling"};
                }
            }
        }
    }

    if (state.airspeed_valid && state.airspeed && model.max_airspeed_ms > 0.0 &&
        *state.airspeed > model.max_airspeed_ms * 1.05) {
        return {false, "Aircraft airspeed exceeds model maximum"};
    }

    if (state.airspeed_valid && state.airspeed && model.stall_speed_ms > 0.0 &&
        *state.airspeed < model.stall_speed_ms * 0.5) {
        return {false, "Aircraft speed is below realistic operating envelope"};
    }

    return {true, "Requested operation is feasible within the supplied model"};
}

std::vector<TrajectoryPoint> Simulator::simulate(
    const CommandFlightRepresentation& cfr,
    const AircraftState& state,
    const AircraftModel& model,
    std::uint32_t horizon_s,
    std::uint32_t step_s
) {
    (void)cfr;
    (void)model;
    std::vector<TrajectoryPoint> points;
    if (horizon_s == 0 || step_s == 0) return points;

    const double seconds_per_degree_latitude = 111111.0;
    const double ground_speed = std::sqrt(state.velocity.east * state.velocity.east + state.velocity.north * state.velocity.north);
    for (std::uint32_t time_s = 0; time_s <= horizon_s; time_s += step_s) {
        const double elapsed_s = static_cast<double>(time_s);
        TrajectoryPoint point;
        point.time_s = time_s;
        point.position = state.position;
        point.position.latitude += state.velocity.north * elapsed_s / seconds_per_degree_latitude;
        point.position.longitude += state.velocity.east * elapsed_s /
            (seconds_per_degree_latitude * std::max(0.1, std::cos(state.position.latitude * M_PI / 180.0)));
        point.position.altitude += -state.velocity.down * elapsed_s;
        if (state.altitude_agl) {
            point.altitude_agl = *state.altitude_agl - state.velocity.down * elapsed_s;
        }
        point.altitude_amsl = state.altitude_amsl - state.velocity.down * elapsed_s;
        point.airspeed = state.airspeed;
        point.ground_speed = ground_speed;
        point.heading = state.heading;
        point.vertical_velocity = state.vertical_velocity;
        point.load_factor = 1.0;
        point.fuel_remaining_percent = state.fuel_remaining_percent;
        points.push_back(point);
        if (horizon_s - time_s < step_s) break;
    }
    return points;
}

} // namespace cfr_validator
