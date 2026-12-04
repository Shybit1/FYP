#include "cfr_validator/trajectory_generator.hpp"
#include "cfr_validator/validator.hpp"
#include "cfr_validator/geographic_no_fly.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>
#include <utility>

namespace cfr_validator {
namespace {

std::string normalize_kind(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
    });
    std::replace(value.begin(), value.end(), '-', '_');
    if (value == "MAX_ALT") value = "MAX_ALTITUDE";
    if (value == "MIN_ALT") value = "MIN_ALTITUDE";
    if (value == "NO_FLY") value = "NO_FLY_ZONE";
    return value;
}

double speed_in_mps(double value, const std::string& unit) {
    if (unit == "MPS" || unit == "m/s") return value;
    if (unit == "KMH" || unit == "km/h") return value / 3.6;
    if (unit == "MPH" || unit == "mph") return value * 0.44704;
    if (unit == "KNOTS" || unit == "kts") return value * 0.514444;
    throw std::invalid_argument("Unsupported speed unit: " + unit);
}

double altitude_in_meters(double value, const std::string& unit) {
    if (unit == "METERS" || unit == "m") return value;
    if (unit == "FEET" || unit == "ft") return value * 0.3048;
    throw std::invalid_argument("Unsupported altitude unit: " + unit);
}

bool finite_horizontal_position(const HorizontalPosition& position) {
    return is_finite(position.latitude) && is_finite(position.longitude) &&
           position.latitude >= -90.0 && position.latitude <= 90.0 &&
           position.longitude >= -180.0 && position.longitude <= 180.0;
}

bool finite_referenced_position(const ReferencedPosition& position) {
    return finite_horizontal_position({position.latitude, position.longitude}) &&
           is_finite(position.altitude) &&
           (position.altitude_reference == AltitudeReferenceFrame::AGL ||
            position.altitude_reference == AltitudeReferenceFrame::AMSL);
}

bool finite_json_numbers(const json& value) {
    if (value.is_number_float()) return std::isfinite(value.get<double>());
    if (value.is_array()) {
        return std::all_of(value.begin(), value.end(), finite_json_numbers);
    }
    if (value.is_object()) {
        for (auto entry = value.begin(); entry != value.end(); ++entry) {
            if (!finite_json_numbers(entry.value())) return false;
        }
    }
    return true;
}

bool same_horizontal_position(const HorizontalPosition& lhs, const HorizontalPosition& rhs) {
    return lhs.latitude == rhs.latitude && lhs.longitude == rhs.longitude;
}

std::optional<ReferencedPosition> resolve_symbolic_target(
    const std::string& kind,
    const std::string& name,
    const TargetResolutionContext& targets
) {
    if (!kind.empty()) {
        const auto direct = targets.resolve_target(kind, name);
        if (direct) return direct;
    }
    if (name == "HOME" && targets.home) return targets.home;
    if (name == "BASE" && targets.base) return targets.base;
    if (name == "RALLY" && targets.rally) return targets.rally;
    if (name == "LANDING" && targets.landing) return targets.landing;
    return std::nullopt;
}

bool is_supported_target_kind(const std::string& kind) {
    static const std::vector<std::string> supported = {
        "WAYPOINT", "SECTOR", "ZONE", "POINT", "HOME", "BASE", "RALLY", "LANDING"
    };
    return std::find(supported.begin(), supported.end(), kind) != supported.end();
}

std::uint32_t duration_seconds_for(const json& duration_value);

std::pair<double, double> fixed_frame_displacement_m(
    const HorizontalPosition& origin,
    const HorizontalPosition& target
) {
    constexpr double wgs84_semimajor_axis_m = 6378137.0;
    constexpr double wgs84_eccentricity_squared = 6.69437999014e-3;
    const double latitude_rad = origin.latitude * M_PI / 180.0;
    const double latitude_delta_rad = (target.latitude - origin.latitude) * M_PI / 180.0;
    const double longitude_delta_rad = (target.longitude - origin.longitude) * M_PI / 180.0;
    const double sin_latitude = std::sin(latitude_rad);
    const double denominator = std::sqrt(1.0 - wgs84_eccentricity_squared * sin_latitude * sin_latitude);
    const double prime_vertical_radius_m = wgs84_semimajor_axis_m / denominator;
    const double meridional_radius_m = wgs84_semimajor_axis_m * (1.0 - wgs84_eccentricity_squared) /
        (denominator * denominator * denominator);
    return {
        prime_vertical_radius_m * std::cos(latitude_rad) * longitude_delta_rad,
        meridional_radius_m * latitude_delta_rad
    };
}

void validate_tcs_parameters(const std::string& intent, const json& parameters) {
    if (intent == "ALTITUDE_CHANGE") {
        if (parameters.size() != 2 || !parameters.contains("direction") || !parameters["direction"].is_string() ||
            (parameters["direction"] != "UP" && parameters["direction"] != "DOWN") ||
            !parameters.contains("target_altitude") || !parameters["target_altitude"].is_object()) {
            throw std::invalid_argument("ALTITUDE_CHANGE parameters are incomplete");
        }
        const auto& altitude = parameters["target_altitude"];
        if (altitude.size() != 3 || !altitude.contains("value") || !altitude["value"].is_number() ||
            !altitude.contains("unit") || !altitude["unit"].is_string() ||
            (altitude["unit"] != "METERS" && altitude["unit"] != "FEET") ||
            !altitude.contains("reference_frame") || !altitude["reference_frame"].is_string() ||
            (altitude["reference_frame"] != "AGL" && altitude["reference_frame"] != "AMSL")) {
            throw std::invalid_argument("ALTITUDE_CHANGE target altitude is malformed");
        }
    } else if (intent == "WAYPOINT_NAVIGATION") {
        if (parameters.size() != 1 || !parameters.contains("target") || !parameters["target"].is_object()) {
            throw std::invalid_argument("WAYPOINT_NAVIGATION target is missing");
        }
        const auto& target = parameters["target"];
        if (target.size() != 2 || !target.contains("kind") || !target["kind"].is_string() ||
            !is_supported_target_kind(target["kind"].get<std::string>()) ||
            !target.contains("name") || !target["name"].is_string() || target["name"].get<std::string>().empty()) {
            throw std::invalid_argument("WAYPOINT_NAVIGATION target is malformed");
        }
    } else if (intent == "FORMATION_CHANGE") {
        if (parameters.size() != 1 || !parameters.contains("formation") || !parameters["formation"].is_object() ||
            parameters["formation"].size() != 1 || !parameters["formation"].contains("type") ||
            !parameters["formation"]["type"].is_string() || parameters["formation"]["type"].get<std::string>().empty()) {
            throw std::invalid_argument("FORMATION_CHANGE parameters are incomplete");
        }
    } else if (intent == "HOLD_LOITER") {
        if (!parameters.contains("mode") || !parameters["mode"].is_string() ||
            (parameters["mode"] != "HOLD" && parameters["mode"] != "LOITER") ||
            !parameters.contains("hold_position") || parameters["hold_position"] != true ||
            !parameters.contains("duration_seconds") || !parameters["duration_seconds"].is_number_integer() ||
            parameters["duration_seconds"].get<std::int64_t>() <= 0) {
            throw std::invalid_argument("HOLD_LOITER parameters are incomplete");
        }
        if (parameters["duration_seconds"].get<std::uint64_t>() > MAX_TRAJECTORY_HORIZON_S) {
            throw std::invalid_argument("HOLD_LOITER duration exceeds the 300-second maximum horizon");
        }
        const std::vector<std::string> allowed = {"mode", "hold_position", "duration_seconds", "duration", "altitude"};
        for (auto entry = parameters.begin(); entry != parameters.end(); ++entry) {
            if (std::find(allowed.begin(), allowed.end(), entry.key()) == allowed.end()) {
                throw std::invalid_argument("HOLD_LOITER contains an unsupported parameter");
            }
        }
        if (parameters.contains("duration")) {
            const auto& duration = parameters["duration"];
            if (!duration.is_object() || duration.size() != 2 || !duration.contains("value") ||
                !duration["value"].is_number() || duration["value"].get<double>() <= 0.0 ||
                !duration.contains("unit") || !duration["unit"].is_string() ||
                (duration["unit"] != "SECONDS" && duration["unit"] != "MINUTES" && duration["unit"] != "HOURS")) {
                throw std::invalid_argument("HOLD_LOITER duration is malformed");
            }
            if (duration_seconds_for(duration) != parameters["duration_seconds"].get<std::uint32_t>()) {
                throw std::invalid_argument("HOLD_LOITER duration fields are inconsistent");
            }
        }
        if (parameters.contains("altitude")) {
            const auto& altitude = parameters["altitude"];
            if (!altitude.is_object() || altitude.size() != 3 || !altitude.contains("value") ||
                !altitude["value"].is_number() || !altitude.contains("unit") || !altitude["unit"].is_string() ||
                (altitude["unit"] != "METERS" && altitude["unit"] != "FEET") ||
                !altitude.contains("reference_frame") || !altitude["reference_frame"].is_string() ||
                (altitude["reference_frame"] != "AGL" && altitude["reference_frame"] != "AMSL")) {
                throw std::invalid_argument("HOLD_LOITER altitude is malformed");
            }
        }
    } else if (intent == "ABORT_RTL") {
        if (parameters.size() != 1 || !parameters.contains("action") || parameters["action"] != "RTL") {
            throw std::invalid_argument("ABORT_RTL action is malformed");
        }
    }
}

std::uint32_t duration_seconds_for(const json& duration_value) {
    if (!duration_value.is_object() || !duration_value.contains("value") || !duration_value.contains("unit")) {
        throw std::invalid_argument("Duration must be an object with value and unit");
    }
    const double value = duration_value.at("value").get<double>();
    const std::string unit = duration_value.at("unit").get<std::string>();
    if (!std::isfinite(value) || value <= 0.0) {
        throw std::invalid_argument("Duration must be positive and finite");
    }
    double seconds = 0.0;
    if (unit == "SECONDS") seconds = value;
    else if (unit == "MINUTES") seconds = value * 60.0;
    else if (unit == "HOURS") seconds = value * 3600.0;
    else throw std::invalid_argument("Unsupported duration unit: " + unit);
    if (!std::isfinite(seconds) || seconds > static_cast<double>(std::numeric_limits<std::uint32_t>::max()) ||
        std::floor(seconds) != seconds) {
        throw std::invalid_argument("Duration exceeds Layer 3 range");
    }
    return static_cast<std::uint32_t>(seconds);
}

void add_interpolated_points(
    std::vector<TrajectoryPointCommand>& points,
    const HorizontalPosition& start,
    const HorizontalPosition& target,
    double start_altitude,
    double target_altitude,
    double speed,
    std::uint32_t start_time,
    std::uint32_t duration,
    AltitudeReferenceFrame frame,
    double heading
) {
    const std::uint32_t end_time = start_time + duration;
    const auto [east_displacement_m, north_displacement_m] = fixed_frame_displacement_m(start, target);
    // Velocity must describe the displacement over the actual rounded duration.
    // Cruise speed is used by the caller to choose duration, not as a reported velocity.
    (void)speed;
    for (std::uint32_t time = start_time; time <= end_time; ++time) {
        const double fraction = duration == 0 ? 1.0 : static_cast<double>(time - start_time) / duration;
        TrajectoryPointCommand point;
        point.position.latitude = start.latitude + (target.latitude - start.latitude) * fraction;
        point.position.longitude = start.longitude + (target.longitude - start.longitude) * fraction;
        point.altitude = start_altitude + (target_altitude - start_altitude) * fraction;
        point.altitude_reference = frame;
        if (duration > 0 && time != end_time) {
            point.velocity.east = east_displacement_m / duration;
            point.velocity.north = north_displacement_m / duration;
        }
        if (duration > 0 && time != end_time) {
            point.velocity.down = (start_altitude - target_altitude) / duration;
        }
        if ((same_horizontal_position(start, target) && start_altitude == target_altitude) || time == end_time) point.velocity = {};
        point.heading = heading;
        point.time_from_start_s = time;
        points.push_back(point);
    }
}

} // namespace

void Layer3Config::validate() const {
    if (max_trajectory_horizon_s == 0 ||
        max_trajectory_horizon_s > MAX_TRAJECTORY_HORIZON_S ||
        trajectory_step_s == 0 || trajectory_step_s > max_trajectory_horizon_s) {
        throw std::invalid_argument("Layer 3 trajectory horizon and step are invalid");
    }
    if (!is_finite(max_climb_rate_ms) || !is_finite(max_descent_rate_ms) ||
        !is_finite(default_cruise_speed_ms) || max_climb_rate_ms <= 0.0 ||
        max_descent_rate_ms <= 0.0 || default_cruise_speed_ms <= 0.0) {
        throw std::invalid_argument("Layer 3 motion limits are invalid");
    }
}

void TrajectoryCommandSequence::validate(std::uint64_t current_time_ms) const {
    static const std::vector<std::string> supported_intents = {
        "ALTITUDE_CHANGE", "WAYPOINT_NAVIGATION", "FORMATION_CHANGE", "HOLD_LOITER", "ABORT_RTL"
    };
    if (contract_version != "2.0") {
        throw std::invalid_argument("Unsupported trajectory contract version");
    }
    if (generation_status != GenerationStatus::GENERATED || command_id.empty() || sequence_id.empty() ||
        std::find(supported_intents.begin(), supported_intents.end(), intent) == supported_intents.end() ||
        !parameters.is_object() || !finite_json_numbers(parameters) || points.empty() || valid_until_ms <= generated_at_ms ||
        generated_at_ms > current_time_ms || current_time_ms >= valid_until_ms) {
        throw std::invalid_argument("Trajectory command sequence metadata is invalid");
    }
    validate_tcs_parameters(intent, parameters);
    if (velocity_frame.identifier != "WGS84_LOCAL_NED_FIXED" ||
        !finite_horizontal_position({velocity_frame.origin_latitude, velocity_frame.origin_longitude}) ||
        velocity_frame.origin_latitude != points.front().position.latitude ||
        velocity_frame.origin_longitude != points.front().position.longitude) {
        throw std::invalid_argument("Trajectory velocity frame metadata is invalid");
    }
    for (const auto& constraint : constraints) {
        constraint.validate();
        if (!constraint.parameters.is_object() ||
            constraint.parameters.size() != 3 ||
            !constraint.parameters.contains("kind") || !constraint.parameters["kind"].is_string() ||
            !constraint.parameters.contains("operator") || !constraint.parameters["operator"].is_string() ||
            !constraint.parameters.contains("operand") || constraint.parameters["operand"].is_null() ||
            !finite_json_numbers(constraint.parameters)) {
            throw std::invalid_argument("Trajectory constraint is malformed");
        }
        const auto& kind = constraint.parameters["kind"].get_ref<const std::string&>();
        const auto& op = constraint.parameters["operator"].get_ref<const std::string&>();
        const bool valid_speed = (kind == "MAX_SPEED" && op == "LE") || (kind == "MIN_SPEED" && op == "GE");
        const bool valid_altitude = (kind == "MAX_ALTITUDE" && op == "LE") || (kind == "MIN_ALTITUDE" && op == "GE");
        const bool valid_no_fly = kind == "NO_FLY_ZONE" && op == "EXCLUDES";
        if (!(valid_speed || valid_altitude || valid_no_fly)) {
            throw std::invalid_argument("Trajectory constraint kind and operator are inconsistent");
        }
        const auto& operand = constraint.parameters["operand"];
        if (valid_speed) {
            if (!operand.is_object() || operand.size() != 2 || !operand.contains("value") ||
                !operand["value"].is_number() || !operand.contains("unit") || !operand["unit"].is_string() ||
                (operand["unit"] != "MPS" && operand["unit"] != "KMH" &&
                 operand["unit"] != "MPH" && operand["unit"] != "KNOTS")) {
                throw std::invalid_argument("Speed constraint operand is malformed");
            }
        } else if (valid_altitude) {
            if (!operand.is_object() || operand.size() != 3 || !operand.contains("value") ||
                !operand["value"].is_number() || !operand.contains("unit") || !operand["unit"].is_string() ||
                (operand["unit"] != "METERS" && operand["unit"] != "FEET") ||
                !operand.contains("reference_frame") || !operand["reference_frame"].is_string() ||
                (operand["reference_frame"] != "AGL" && operand["reference_frame"] != "AMSL")) {
                throw std::invalid_argument("Altitude constraint operand is malformed");
            }
        } else if (!operand.is_object() || operand.size() != 2 ||
                   !operand.contains("kind") || operand["kind"] != "ZONE" ||
                   !operand.contains("name") || !operand["name"].is_string() || operand["name"].get<std::string>().empty()) {
            throw std::invalid_argument("No-fly constraint operand is malformed");
        }
    }
    std::int64_t previous_time = 0;
    bool first = true;
    for (const auto& point : points) {
        if (!finite_horizontal_position(point.position) || !is_finite(point.altitude) ||
            !is_finite(point.velocity.east) || !is_finite(point.velocity.north) ||
            !is_finite(point.velocity.down) || !is_finite(point.heading) ||
            point.heading < 0.0 || point.heading >= 360.0 ||
            (point.altitude_reference != AltitudeReferenceFrame::AGL &&
             point.altitude_reference != AltitudeReferenceFrame::AMSL) ||
            point.time_from_start_s < 0 ||
            (!first && point.time_from_start_s <= previous_time)) {
            throw std::invalid_argument("Trajectory point is invalid or unordered");
        }
        if (point.time_from_start_s > MAX_TRAJECTORY_HORIZON_S) {
            throw std::invalid_argument("Trajectory point exceeds the 300-second maximum horizon");
        }
        previous_time = point.time_from_start_s;
        first = false;
    }
}

MockFlightControllerAdapter::MockFlightControllerAdapter(FlightControllerCapabilities capabilities)
    : capabilities_(std::move(capabilities)) {}

ExecutionResult MockFlightControllerAdapter::submit(
    const TrajectoryCommandSequence& sequence,
    std::uint64_t current_time_ms
) {
    ExecutionResult result{
        sequence.command_id,
        sequence.sequence_id,
        ExecutionState::RECEIVED,
        current_time_ms,
        ContractErrorCategory::NONE,
        "",
        {ExecutionState::RECEIVED}
    };
    try {
        sequence.validate(current_time_ms);
        result.state = ExecutionState::VALIDATED;
        result.state_history.push_back(ExecutionState::VALIDATED);
    } catch (const std::exception& exception) {
        result.state = ExecutionState::REJECTED;
        if (sequence.contract_version != "2.0") {
            result.error = ContractErrorCategory::UNSUPPORTED_VERSION;
        } else if (current_time_ms >= sequence.valid_until_ms) {
            result.error = ContractErrorCategory::EXPIRED_COMMAND;
        } else if (sequence.command_id.empty() || sequence.sequence_id.empty() ||
                   sequence.valid_until_ms <= sequence.generated_at_ms || sequence.generated_at_ms > current_time_ms) {
            result.error = ContractErrorCategory::INVALID_CONTRACT;
        } else {
            result.error = ContractErrorCategory::INVALID_TRAJECTORY;
        }
        result.reason = exception.what();
        result.state_history.push_back(ExecutionState::REJECTED);
        return result;
    }

    if (std::find(capabilities_.supported_intents.begin(), capabilities_.supported_intents.end(), sequence.intent) ==
        capabilities_.supported_intents.end()) {
        result.state = ExecutionState::REJECTED;
        result.error = ContractErrorCategory::UNSUPPORTED_CAPABILITY;
        result.reason = "Adapter does not support the requested intent";
        result.state_history.push_back(ExecutionState::REJECTED);
        return result;
    }
    for (const auto& point : sequence.points) {
        if (std::find(capabilities_.supported_altitude_references.begin(),
                      capabilities_.supported_altitude_references.end(), point.altitude_reference) ==
            capabilities_.supported_altitude_references.end()) {
            result.state = ExecutionState::REJECTED;
            result.error = ContractErrorCategory::UNSUPPORTED_CAPABILITY;
            result.reason = "Adapter does not support a trajectory altitude reference";
            result.state_history.push_back(ExecutionState::REJECTED);
            return result;
        }
    }
    if (std::find(capabilities_.supported_velocity_frames.begin(), capabilities_.supported_velocity_frames.end(),
                  sequence.velocity_frame.identifier) == capabilities_.supported_velocity_frames.end()) {
        result.state = ExecutionState::REJECTED;
        result.error = ContractErrorCategory::UNSUPPORTED_CAPABILITY;
        result.reason = "Adapter does not support the trajectory velocity frame";
        result.state_history.push_back(ExecutionState::REJECTED);
        return result;
    }

    result.state = ExecutionState::DISPATCHED;
    result.state_history.push_back(ExecutionState::DISPATCHED);
    result.state = ExecutionState::EXECUTING;
    result.state_history.push_back(ExecutionState::EXECUTING);
    result.state = ExecutionState::COMPLETED;
    result.state_history.push_back(ExecutionState::COMPLETED);
    return result;
}

const FlightControllerCapabilities& MockFlightControllerAdapter::capabilities() const {
    return capabilities_;
}

TrajectoryGenerator::TrajectoryGenerator(
    Layer3Config config,
    std::shared_ptr<const EnvironmentModel> environment,
    std::shared_ptr<Clock> clock,
    std::shared_ptr<AuditLogger> logger
) : config_(config), environment_(std::move(environment)), clock_(clock ? std::move(clock) : make_system_clock()), logger_(std::move(logger)) {
    config_.validate();
}

GenerationResult TrajectoryGenerator::failure(
    const std::string& command_id,
    const std::string& reason_code,
    const std::string& failed_stage,
    const std::string& reason_text
) const {
    if (logger_) logger_->record(clock_->now_ms(), command_id, "GENERATION_FAILED", reason_code, failed_stage);
    return GenerationFailure{command_id, reason_code, failed_stage, reason_text};
}

std::variant<L3Mission, GenerationFailure> L2ToL3Adapter::adapt(
    const ValidatedMissionPlan& vmp,
    const TargetResolutionContext& targets
) {
    const std::string command_id = vmp.command_id;
    if (vmp.status != "VALIDATED" || vmp.schema_version != "1.0" || command_id.empty() ||
        vmp.validated_cfr.command_id != command_id ||
        vmp.validated_cfr.intent.empty() ||
        !vmp.validated_cfr.parameters.is_object()) {
        return GenerationFailure{command_id, "INVALID_VMP", "vmp_gate", "VMP is missing required validated fields"};
    }

    const auto& cfr = vmp.validated_cfr;
    L3Mission mission;
    mission.command_id = cfr.command_id;
    mission.schema_version = cfr.schema_version;
    mission.intent = cfr.intent;
    mission.mission_parameters = cfr.parameters;
    mission.valid_until_ms = vmp.vmp_expires_at_ms;

    for (const auto& constraint : cfr.constraints) {
        if (!constraint.parameters.is_object() ||
            !constraint.parameters.contains("kind") ||
            !constraint.parameters.contains("operator") ||
            !constraint.parameters.contains("operand")) {
            return GenerationFailure{command_id, "CONSTRAINT_MAPPING_FAILURE", "adapter", "Constraint payload is not canonical"};
        }
        L3Constraint mapped;
        mapped.constraint_id = constraint.constraint_id;
        mapped.kind = constraint.parameters["kind"].get<std::string>();
        mapped.op = constraint.parameters["operator"].get<std::string>();
        mapped.operand = constraint.parameters["operand"];
        if (mapped.constraint_id.empty() || mapped.operand.is_null()) {
            return GenerationFailure{command_id, "CONSTRAINT_MAPPING_FAILURE", "adapter", "Constraint identity or operand is missing"};
        }
        const bool valid_speed = (mapped.kind == "MAX_SPEED" && mapped.op == "LE") ||
                                 (mapped.kind == "MIN_SPEED" && mapped.op == "GE");
        const bool valid_altitude = (mapped.kind == "MAX_ALTITUDE" && mapped.op == "LE") ||
                                    (mapped.kind == "MIN_ALTITUDE" && mapped.op == "GE");
        const bool valid_no_fly = mapped.kind == "NO_FLY_ZONE" && mapped.op == "EXCLUDES";
        if (!(valid_speed || valid_altitude || valid_no_fly)) {
            return GenerationFailure{command_id, "CONSTRAINT_MAPPING_FAILURE", "adapter", "Constraint kind and operator are not canonical"};
        }
        mission.constraints.push_back(mapped);
    }

    if (cfr.intent == "ALTITUDE_CHANGE") {
        if (!cfr.parameters.contains("direction") || !cfr.parameters["direction"].is_string() ||
            !cfr.parameters.contains("target_altitude") || !cfr.parameters["target_altitude"].is_object()) {
            return GenerationFailure{command_id, "INVALID_VMP", "adapter", "ALTITUDE_CHANGE is missing target_altitude or direction"};
        }
        const auto& altitude = cfr.parameters["target_altitude"];
        const auto direction = cfr.parameters["direction"].get<std::string>();
        if ((direction != "UP" && direction != "DOWN") ||
            !altitude.contains("value") || !altitude.contains("unit") || !altitude.contains("reference_frame") ||
            !altitude["value"].is_number() || !altitude["unit"].is_string() || !altitude["reference_frame"].is_string() ||
            (altitude["reference_frame"] != "AGL" && altitude["reference_frame"] != "AMSL")) {
            return GenerationFailure{command_id, "INVALID_L3_MAPPING", "adapter", "ALTITUDE_CHANGE mapping is not canonical"};
        }
        mission.mission_parameters["direction"] = cfr.parameters["direction"];
        mission.mission_parameters["target_altitude"] = cfr.parameters["target_altitude"];
    } else if (cfr.intent == "WAYPOINT_NAVIGATION") {
        if (!cfr.parameters.contains("target") || !cfr.parameters["target"].is_object()) {
            return GenerationFailure{command_id, "INVALID_VMP", "adapter", "WAYPOINT_NAVIGATION is missing canonical target"};
        }
        const auto& target = cfr.parameters["target"];
        if (!target.contains("kind") || !target.contains("name")) {
            return GenerationFailure{command_id, "INVALID_VMP", "adapter", "WAYPOINT_NAVIGATION target is malformed"};
        }
        const std::string kind = target.at("kind").get<std::string>();
        const std::string name = target.at("name").get<std::string>();
        if (!is_supported_target_kind(kind)) {
            return GenerationFailure{command_id, "UNSUPPORTED_TARGET", "target_resolution", "Target kind is not supported"};
        }
        const auto resolved = resolve_symbolic_target(kind, name, targets);
        if (!resolved) {
            return GenerationFailure{command_id, "TARGET_RESOLUTION_FAILURE", "target_resolution", "Symbolic target geometry is unavailable"};
        }
        mission.resolved_targets.push_back(L3TargetRef{kind, name, *resolved});
    } else if (cfr.intent == "FORMATION_CHANGE") {
        if (!cfr.parameters.contains("formation") || !cfr.parameters["formation"].contains("type")) {
            return GenerationFailure{command_id, "INVALID_VMP", "adapter", "FORMATION_CHANGE is missing formation type"};
        }
        mission.mission_parameters["formation"] = cfr.parameters["formation"];
    } else if (cfr.intent == "HOLD_LOITER") {
        if (!cfr.parameters.contains("mode") || !cfr.parameters.contains("hold_position")) {
            return GenerationFailure{command_id, "INVALID_VMP", "adapter", "HOLD_LOITER is missing required canonical fields"};
        }
        if (!cfr.parameters.contains("duration")) {
            return GenerationFailure{command_id, "INVALID_L3_MAPPING", "adapter", "HOLD_LOITER is missing required duration"};
        }
        if (!cfr.parameters["duration"].is_object()) {
            return GenerationFailure{command_id, "INVALID_L3_MAPPING", "adapter", "HOLD_LOITER duration is malformed"};
        }
        std::uint32_t duration_seconds = 0;
        try {
            duration_seconds = duration_seconds_for(cfr.parameters["duration"]);
        } catch (const std::exception& exception) {
            return GenerationFailure{command_id, "INVALID_L3_MAPPING", "adapter", exception.what()};
        }
        mission.mission_parameters["duration"] = cfr.parameters["duration"];
        mission.mission_parameters["duration_seconds"] = duration_seconds;
        if (cfr.parameters.contains("altitude") && cfr.parameters["altitude"].is_object()) {
            mission.mission_parameters["altitude"] = cfr.parameters["altitude"];
        }
    } else if (cfr.intent == "ABORT_RTL") {
        if (!cfr.parameters.contains("action") || cfr.parameters["action"] != "RTL") {
            return GenerationFailure{command_id, "INVALID_VMP", "adapter", "ABORT_RTL action is not RTL"};
        }
        if (!targets.home) {
            return GenerationFailure{command_id, "TARGET_RESOLUTION_FAILURE", "target_resolution", "HOME position is unavailable for RTL"};
        }
        mission.resolved_targets.push_back(L3TargetRef{"HOME", "HOME", *targets.home});
    } else {
        return GenerationFailure{command_id, "UNSUPPORTED_INTENT", "intent_generation", "VMP intent has no Layer 3 generator"};
    }

    for (const auto& target : mission.resolved_targets) {
        if (!target.geometry || !finite_referenced_position(*target.geometry)) {
            return GenerationFailure{command_id, "TARGET_RESOLUTION_FAILURE", "target_resolution", "Resolved target geometry is invalid"};
        }
    }
    for (const auto& constraint : mission.constraints) {
        if (constraint.kind == "NO_FLY_ZONE") {
            if (!constraint.operand.is_object() ||
                !constraint.operand.contains("kind") ||
                !constraint.operand.contains("name") ||
                constraint.operand["kind"] != "ZONE") {
                return GenerationFailure{command_id, "CONSTRAINT_MAPPING_FAILURE", "adapter", "NO_FLY_ZONE operand is not canonical"};
            }
            const auto zone_kind = constraint.operand["kind"].get<std::string>();
            const auto zone_name = constraint.operand["name"].get<std::string>();
            if (!is_supported_target_kind(zone_kind) || !resolve_symbolic_target(zone_kind, zone_name, targets)) {
                return GenerationFailure{command_id, "TARGET_RESOLUTION_FAILURE", "target_resolution", "NO_FLY_ZONE target geometry is unavailable"};
            }
        }
    }

    return mission;
}

GenerationResult TrajectoryGenerator::generate(
    const ValidatedMissionPlan& vmp,
    const AircraftState& state,
    const TargetResolutionContext& targets
) const {
    const std::string command_id = vmp.command_id;
    if (vmp.status != "VALIDATED" || vmp.schema_version != "1.0" || command_id.empty() ||
        vmp.validated_cfr.command_id != command_id ||
        (!vmp.original_cfr.command_id.empty() && vmp.original_cfr.command_id != command_id) ||
        vmp.validated_cfr.intent.empty() ||
        !vmp.validated_cfr.parameters.is_object()) {
        return failure(command_id, "INVALID_VMP", "vmp_gate", "VMP is missing required validated fields");
    }

    const std::uint64_t now_ms = clock_->now_ms();
    if (now_ms >= vmp.vmp_expires_at_ms) {
        return failure(command_id, "EXPIRED_VMP", "vmp_gate", "VMP validity interval has expired");
    }

    try {
        state.validate();
    } catch (const std::exception& exception) {
        return failure(command_id, "INVALID_RUNTIME_CONTEXT", "runtime_context", exception.what());
    }
    if (state.heading < 0.0 || state.heading >= 360.0) {
        return failure(command_id, "INVALID_RUNTIME_CONTEXT", "runtime_context", "Aircraft heading must be in [0, 360) degrees");
    }

    const auto adapted = adapt_vmp_to_l3(vmp, targets);
    if (std::holds_alternative<GenerationFailure>(adapted)) {
        return std::get<GenerationFailure>(adapted);
    }
    const auto& mission = std::get<L3Mission>(adapted);
    std::vector<TrajectoryPointCommand> points;

    try {
        if (mission.intent == "ALTITUDE_CHANGE") {
            if (!mission.mission_parameters.contains("target_altitude") || !mission.mission_parameters["target_altitude"].is_object()) {
                return failure(command_id, "INVALID_L3_MAPPING", "adapter", "Altitude target is missing from the L3 mission");
            }
            const auto& target = mission.mission_parameters.at("target_altitude");
            const double target_altitude = altitude_in_meters(target.at("value").get<double>(), target.at("unit").get<std::string>());
            const std::string reference = target.at("reference_frame").get<std::string>();
            const auto frame = reference == "AGL" ? AltitudeReferenceFrame::AGL : AltitudeReferenceFrame::AMSL;
            if (frame == AltitudeReferenceFrame::AGL && !state.altitude_agl) {
                return failure(command_id, "REQUIRED_FIELD_UNAVAILABLE", "runtime_context", "AGL altitude is required by this mission");
            }
            const double current_altitude = frame == AltitudeReferenceFrame::AGL ? *state.altitude_agl : state.altitude_amsl;
            const double delta = target_altitude - current_altitude;
            const auto direction = mission.mission_parameters.at("direction").get<std::string>();
            if ((direction == "UP" && delta < 0.0) || (direction == "DOWN" && delta > 0.0)) {
                return failure(command_id, "INVALID_L3_MAPPING", "trajectory_generation", "Altitude direction contradicts target altitude");
            }
            const double rate = delta >= 0.0 ? config_.max_climb_rate_ms : config_.max_descent_rate_ms;
            const auto duration = static_cast<std::uint32_t>(std::max(1.0, std::ceil(std::abs(delta) / rate)));
            if (duration > config_.max_trajectory_horizon_s) return failure(command_id, "TRAJECTORY_GENERATION_FAILURE", "trajectory_generation", "Altitude transition exceeds configured horizon");
            const HorizontalPosition position{state.position.latitude, state.position.longitude};
            add_interpolated_points(points, position, position, current_altitude, target_altitude,
                                    config_.default_cruise_speed_ms, 0, duration, frame, state.heading);
        } else if (mission.intent == "WAYPOINT_NAVIGATION") {
            if (mission.resolved_targets.empty() || !mission.resolved_targets.front().geometry.has_value()) {
                return failure(command_id, "TARGET_RESOLUTION_FAILURE", "target_resolution", "Waypoint target geometry is unavailable");
            }
            const ReferencedPosition& resolved_target = *mission.resolved_targets.front().geometry;
            if (!finite_referenced_position(resolved_target)) return failure(command_id, "TRAJECTORY_INVALID", "trajectory_validation", "Waypoint geometry is invalid");
            const HorizontalPosition start{state.position.latitude, state.position.longitude};
            const HorizontalPosition target{resolved_target.latitude, resolved_target.longitude};
            const auto [east_distance, north_distance] = fixed_frame_displacement_m(start, target);
            const double distance = std::hypot(east_distance, north_distance);
            const auto frame = resolved_target.altitude_reference;
            if (frame == AltitudeReferenceFrame::AGL && !state.altitude_agl) {
                return failure(command_id, "REQUIRED_FIELD_UNAVAILABLE", "runtime_context", "AGL altitude is required by this waypoint");
            }
            const double start_altitude = frame == AltitudeReferenceFrame::AGL ? *state.altitude_agl : state.altitude_amsl;
            const double altitude_delta = resolved_target.altitude - start_altitude;
            const double vertical_limit = altitude_delta >= 0.0 ? config_.max_climb_rate_ms : config_.max_descent_rate_ms;
            const double horizontal_duration = std::ceil(distance / config_.default_cruise_speed_ms);
            const double vertical_duration = std::ceil(std::abs(altitude_delta) / vertical_limit);
            const double required_duration = std::max({2.0, horizontal_duration, vertical_duration});
            if (!std::isfinite(required_duration) || required_duration > config_.max_trajectory_horizon_s ||
                required_duration > static_cast<double>(std::numeric_limits<std::uint32_t>::max())) {
                return failure(command_id, "TRAJECTORY_GENERATION_FAILURE", "trajectory_generation", "Waypoint route exceeds configured horizon or vertical-rate limits");
            }
            const auto duration = static_cast<std::uint32_t>(required_duration);
            add_interpolated_points(points, start, target, start_altitude, resolved_target.altitude,
                                    config_.default_cruise_speed_ms, 0, duration, frame, state.heading);
        } else if (mission.intent == "FORMATION_CHANGE") {
            return failure(command_id, "UNSUPPORTED_EXECUTION_CAPABILITY", "execution_capability", "Formation execution capability is unavailable");
        } else if (mission.intent == "HOLD_LOITER") {
            std::uint32_t duration = 0U;
            if (mission.mission_parameters.contains("duration_seconds")) {
                duration = mission.mission_parameters["duration_seconds"].get<std::uint32_t>();
            } else if (mission.mission_parameters.contains("duration") && mission.mission_parameters["duration"].is_object()) {
                duration = duration_seconds_for(mission.mission_parameters["duration"]);
            } else {
                return failure(command_id, "INVALID_L3_MAPPING", "trajectory_generation", "Hold duration is required");
            }
            if (duration == 0) {
                return failure(command_id, "INVALID_L3_MAPPING", "trajectory_generation", "Hold duration must be positive");
            }
            if (duration > config_.max_trajectory_horizon_s) return failure(command_id, "TRAJECTORY_GENERATION_FAILURE", "trajectory_generation", "Hold duration exceeds configured horizon");
            const HorizontalPosition position{state.position.latitude, state.position.longitude};
            AltitudeReferenceFrame hold_frame = AltitudeReferenceFrame::AGL;
            std::optional<double> current_altitude = state.altitude_agl;
            std::optional<double> hold_target_altitude;
            if (mission.mission_parameters.contains("altitude")) {
                const auto& altitude = mission.mission_parameters.at("altitude");
                if (!altitude.is_object() || !altitude.contains("value") || !altitude.contains("unit") ||
                    !altitude.contains("reference_frame")) {
                    return failure(command_id, "INVALID_L3_MAPPING", "trajectory_generation", "Hold altitude mapping is incomplete");
                }
                const auto reference = altitude.at("reference_frame").get<std::string>();
                if (reference != "AGL" && reference != "AMSL") {
                    return failure(command_id, "INVALID_L3_MAPPING", "trajectory_generation", "Hold altitude reference frame is invalid");
                }
                hold_frame = reference == "AMSL" ? AltitudeReferenceFrame::AMSL : AltitudeReferenceFrame::AGL;
                if (hold_frame == AltitudeReferenceFrame::AGL && !state.altitude_agl) {
                    return failure(command_id, "REQUIRED_FIELD_UNAVAILABLE", "runtime_context", "AGL altitude is required by this hold");
                }
                current_altitude = hold_frame == AltitudeReferenceFrame::AMSL
                    ? std::optional<double>(state.altitude_amsl)
                    : state.altitude_agl;
                hold_target_altitude = altitude_in_meters(
                    altitude.at("value").get<double>(), altitude.at("unit").get<std::string>());
            }
            if (!current_altitude) {
                return failure(command_id, "REQUIRED_FIELD_UNAVAILABLE", "runtime_context", "AGL altitude is required by this hold");
            }
            if (!hold_target_altitude) hold_target_altitude = current_altitude;
            add_interpolated_points(points, position, position, *current_altitude, *hold_target_altitude,
                                    0.0, 0, duration, hold_frame, state.heading);
        } else if (mission.intent == "ABORT_RTL") {
            if (mission.resolved_targets.empty() || !mission.resolved_targets.front().geometry.has_value()) {
                return failure(command_id, "TARGET_RESOLUTION_FAILURE", "target_resolution", "HOME position is unavailable for RTL");
            }
            const ReferencedPosition& home = *mission.resolved_targets.front().geometry;
            if (!finite_referenced_position(home)) return failure(command_id, "TRAJECTORY_INVALID", "trajectory_validation", "HOME geometry is invalid");
            const auto frame = home.altitude_reference;
            const HorizontalPosition start{state.position.latitude, state.position.longitude};
            const HorizontalPosition target{home.latitude, home.longitude};
            if (frame == AltitudeReferenceFrame::AGL && !state.altitude_agl) {
                return failure(command_id, "REQUIRED_FIELD_UNAVAILABLE", "runtime_context", "AGL altitude is required by this mission");
            }
            const double start_altitude = frame == AltitudeReferenceFrame::AGL ? *state.altitude_agl : state.altitude_amsl;
            const auto [east_distance, north_distance] = fixed_frame_displacement_m(start, target);
            const double horizontal_duration = std::ceil(std::hypot(east_distance, north_distance) / config_.default_cruise_speed_ms);
            const double vertical_rate = home.altitude >= start_altitude ? config_.max_climb_rate_ms : config_.max_descent_rate_ms;
            const double vertical_duration = std::ceil(std::abs(home.altitude - start_altitude) / vertical_rate);
            const auto duration = static_cast<std::uint32_t>(std::max({2.0, horizontal_duration, vertical_duration}));
            if (duration > config_.max_trajectory_horizon_s) {
                return failure(command_id, "TRAJECTORY_GENERATION_FAILURE", "trajectory_generation", "RTL route exceeds configured horizon");
            }
            add_interpolated_points(points, start, target, start_altitude, home.altitude,
                                    config_.default_cruise_speed_ms, 0, duration, frame, state.heading);
        } else {
            return failure(command_id, "UNSUPPORTED_INTENT", "intent_generation", "VMP intent has no Layer 3 generator");
        }
    } catch (const std::exception& exception) {
        return failure(command_id, "TRAJECTORY_GENERATION_FAILURE", "trajectory_generation", exception.what());
    }

    if (points.empty()) return failure(command_id, "TRAJECTORY_GENERATION_FAILURE", "trajectory_generation", "Generator produced no trajectory points");

    // Defense in depth: no generated segment may violate configured vertical limits.
    for (const auto& point : points) {
        if (!std::isfinite(point.velocity.down) ||
            point.velocity.down > config_.max_descent_rate_ms + 1e-9 ||
            -point.velocity.down > config_.max_climb_rate_ms + 1e-9) {
            return failure(command_id, "TRAJECTORY_CONSTRAINT_VIOLATION", "trajectory_validation", "Generated vertical velocity exceeds configured climb/descent rate");
        }
    }

    // Geographic safety is evaluated over entire segments, independently of
    // named constraints. Legacy name-only restrictions cannot certify clearance.
    if (environment_) {
        for (const auto& zone : environment_->geographic_no_fly_zones) {
            const auto result = geographic_safety::check(zone, points);
            if (result != geographic_safety::Result::CLEAR) {
                return failure(command_id, "TRAJECTORY_CONSTRAINT_VIOLATION", "geographic_validation",
                    result == geographic_safety::Result::CONFLICT
                        ? "Trajectory intersects geographic no-fly zone: " + zone.name
                        : "Geographic no-fly clearance cannot be established: " + zone.name);
            }
        }
    }

    for (const auto& constraint : mission.constraints) {
        const auto& parameters = constraint.operand;
        const std::string kind = normalize_kind(constraint.kind);
        if (kind == "NO_FLY_ZONE") {
            if (!environment_ || environment_->no_fly_zones.empty()) continue;
            if (constraint.operand.is_object() && constraint.operand.contains("name") && environment_->contains_no_fly_zone(constraint.operand["name"].get<std::string>())) {
                return failure(command_id, "TRAJECTORY_CONSTRAINT_VIOLATION", "constraint_validation", "Generated route intersects a no-fly zone");
            }
            continue;
        }
        if (!parameters.contains("value") || !parameters.contains("unit")) return failure(command_id, "TRAJECTORY_INVALID", "constraint_validation", "Trajectory constraint is malformed");
        const double limit = kind.find("SPEED") != std::string::npos
            ? speed_in_mps(parameters.at("value").get<double>(), parameters.at("unit").get<std::string>())
            : altitude_in_meters(parameters.at("value").get<double>(), parameters.at("unit").get<std::string>());
        for (const auto& point : points) {
            if (kind == "MAX_SPEED" && point.velocity.total_speed() > limit + 1e-9) return failure(command_id, "TRAJECTORY_CONSTRAINT_VIOLATION", "constraint_validation", "Generated speed exceeds MAX_SPEED");
            if (kind == "MIN_SPEED" && point.velocity.total_speed() + 1e-9 < limit && point.time_from_start_s != points.back().time_from_start_s) return failure(command_id, "TRAJECTORY_CONSTRAINT_VIOLATION", "constraint_validation", "Generated speed violates MIN_SPEED");
            if (kind == "MAX_ALTITUDE" || kind == "MIN_ALTITUDE") {
                if (!parameters.contains("reference_frame")) return failure(command_id, "TRAJECTORY_INVALID", "constraint_validation", "Altitude constraint lacks reference_frame");
                const auto frame = parameters.at("reference_frame").get<std::string>() == "AMSL" ? AltitudeReferenceFrame::AMSL : AltitudeReferenceFrame::AGL;
                for (const auto& altitude_point : points) {
                    if (altitude_point.altitude_reference != frame) return failure(command_id, "TRAJECTORY_CONSTRAINT_VIOLATION", "constraint_validation", "Trajectory altitude reference does not match inherited constraint");
                }
            }
            if (kind == "MAX_ALTITUDE" && point.altitude > limit + 1e-9) return failure(command_id, "TRAJECTORY_CONSTRAINT_VIOLATION", "constraint_validation", "Generated altitude exceeds MAX_ALTITUDE");
            if (kind == "MIN_ALTITUDE" && point.altitude + 1e-9 < limit) return failure(command_id, "TRAJECTORY_CONSTRAINT_VIOLATION", "constraint_validation", "Generated altitude violates MIN_ALTITUDE");
        }
    }

    TrajectoryCommandSequence sequence;
    sequence.command_id = command_id;
    std::ostringstream sequence_id;
    sequence_id << "tcs-" << command_id << "-" << now_ms;
    sequence.sequence_id = sequence_id.str();
    sequence.generated_at_ms = now_ms;
    sequence.valid_until_ms = vmp.vmp_expires_at_ms;
    sequence.intent = mission.intent;
    sequence.parameters = mission.mission_parameters;
    sequence.velocity_frame.origin_latitude = points.front().position.latitude;
    sequence.velocity_frame.origin_longitude = points.front().position.longitude;
    for (const auto& constraint : mission.constraints) {
        ConstraintSpec inherited;
        inherited.constraint_id = constraint.constraint_id;
        inherited.description = constraint.kind;
        inherited.type = ConstraintType::HARD;
        inherited.parameters = {
            {"kind", constraint.kind},
            {"operator", constraint.op},
            {"operand", constraint.operand}
        };
        sequence.constraints.push_back(std::move(inherited));
    }
    sequence.generation_status = GenerationStatus::GENERATED;
    sequence.points = std::move(points);
    try {
        sequence.validate(now_ms);
    } catch (const std::exception& exception) {
        return failure(command_id, "TRAJECTORY_INVALID", "trajectory_validation", exception.what());
    }
    if (logger_) logger_->record(now_ms, command_id, "GENERATED", "", "");
    return sequence;
}

} // namespace cfr_validator
