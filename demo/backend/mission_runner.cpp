#include "cfr_validator/json_boundary.hpp"
#include "cfr_validator/ardupilot/ardupilot_adapter.hpp"
#include "cfr_validator/ardupilot/canonical_state_handoff.hpp"
#include "cfr_validator/ardupilot/sitl_network_safety.hpp"
#include "cfr_validator/mock_flight_controller_adapter.hpp"
#include "cfr_validator/trajectory_generator.hpp"
#include "cfr_validator/webots/webots_adapter.hpp"
#include "cfr_validator/layer5/runtime_advisory.hpp"

#include <ardupilotmega/mavlink.h>

#include <chrono>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <exception>
#include <iostream>
#include <memory>
#include <set>
#include <thread>
#include <string>
#include <fstream>

using namespace cfr_validator;

namespace {

constexpr int MAV_TYPE_QUADROTOR = 2;

std::uint64_t wall_time_ms() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

AircraftState demo_state(std::uint64_t timestamp_ms) {
    AircraftState value{};
    value.position = {37.0, -122.0, 100.0};
    value.velocity = {3.0, 4.0, 0.0};
    value.heading = 90.0;
    value.pitch = 0.0;
    value.roll = 0.0;
    value.airspeed = 10.0;
    value.altitude_agl = 50.0;
    value.altitude_amsl = 150.0;
    value.vertical_velocity = 0.0;
    value.fuel_remaining_percent = 80.0;
    value.energy_state = 0.9;
    value.is_valid = true;
    value.position_valid = true;
    value.velocity_valid = true;
    value.airspeed_valid = true;
    value.timestamp_ms = timestamp_ms;
    return value;
}

Layer2Config demo_config() {
    Layer2Config value{};
    value.confidence_threshold = 0.75;
    value.max_state_age_ms = 5000;
    value.simulation_horizon_s = 10;
    value.simulation_step_s = 1;
    value.max_refinement_iterations = 3;
    value.vmp_ttl_s = 30;
    value.stall_speed_margin_factor = 1.15;
    value.minimum_safe_altitude_ft_agl = 500.0;
    value.max_positive_load_factor_g = 4.0;
    return value;
}

std::shared_ptr<AircraftModel> demo_aircraft() {
    auto value = std::make_shared<AircraftModel>();
    value->model_id = "mission-console-aircraft";
    value->model_version = "1.0";
    value->stall_speed_ms = 8.0;
    value->max_airspeed_ms = 60.0;
    value->cruise_speed_ms = 25.0;
    value->service_ceiling_ft = 20000.0;
    value->min_safe_altitude_ft_agl = 50.0;
    value->max_positive_load_factor_g = 4.0;
    value->has_control_model = true;
    value->is_complete = true;
    return value;
}

std::shared_ptr<AircraftModel> sitl_aircraft(int vehicle_type) {
    if (vehicle_type != MAV_TYPE_QUADROTOR) {
        throw std::invalid_argument(
            "The live SITL planning model is configured only for ArduCopter quadrotors");
    }
    auto value = demo_aircraft();
    value->model_id = "ardupilot-sitl-quadrotor";
    value->stall_speed_ms = 0.0;
    return value;
}

std::shared_ptr<EnvironmentModel> demo_environment() {
    auto value = std::make_shared<EnvironmentModel>();
    value->allow_simulation = true;
    return value;
}

TargetResolutionContext demo_targets() {
    TargetResolutionContext value;
    value.home = ReferencedPosition{37.001, -122.001, 100.0, AltitudeReferenceFrame::AGL};
    value.base = ReferencedPosition{37.002, -122.002, 100.0, AltitudeReferenceFrame::AGL};
    value.rally = ReferencedPosition{37.003, -122.003, 100.0, AltitudeReferenceFrame::AGL};
    value.landing = ReferencedPosition{37.004, -122.004, 100.0, AltitudeReferenceFrame::AGL};
    value.named_targets["ALPHA"] = ReferencedPosition{37.0001, -121.9999, 56.0, AltitudeReferenceFrame::AGL};
    value.named_targets["WAYPOINT:ALPHA"] = ReferencedPosition{37.0001, -121.9999, 56.0, AltitudeReferenceFrame::AGL};
    return value;
}

bool has_only_keys(const json& value, const std::set<std::string>& allowed) {
    if (!value.is_object()) return false;
    for (const auto& item : value.items()) {
        if (!allowed.contains(item.key())) return false;
    }
    return true;
}

TargetResolutionContext parse_test_targets(
    const json& document,
    TargetResolutionContext targets
) {
    if (!has_only_keys(document, {"named_targets"}) ||
        !document.contains("named_targets") || !document["named_targets"].is_array()) {
        throw std::invalid_argument("targets must contain only a named_targets array");
    }
    for (const auto& item : document["named_targets"]) {
        if (!has_only_keys(item, {"name", "latitude_deg", "longitude_deg",
                                  "altitude_m", "altitude_reference"}) ||
            !item.contains("name") || !item["name"].is_string() ||
            !item.contains("latitude_deg") || !item["latitude_deg"].is_number() ||
            !item.contains("longitude_deg") || !item["longitude_deg"].is_number() ||
            !item.contains("altitude_m") || !item["altitude_m"].is_number() ||
            !item.contains("altitude_reference") || !item["altitude_reference"].is_string()) {
            throw std::invalid_argument("Invalid synthetic target definition");
        }
        const double latitude = item["latitude_deg"].get<double>();
        const double longitude = item["longitude_deg"].get<double>();
        const double altitude = item["altitude_m"].get<double>();
        const std::string name = item["name"].get<std::string>();
        const std::string reference = item["altitude_reference"].get<std::string>();
        if (name.empty() || !std::isfinite(latitude) || !std::isfinite(longitude) ||
            !std::isfinite(altitude) || latitude < -90.0 || latitude > 90.0 ||
            longitude < -180.0 || longitude > 180.0 ||
            (reference != "AMSL" && reference != "AGL")) {
            throw std::invalid_argument("Synthetic target values are out of range");
        }
        const auto frame = reference == "AMSL"
            ? AltitudeReferenceFrame::AMSL
            : AltitudeReferenceFrame::AGL;
        const ReferencedPosition position{latitude, longitude, altitude, frame};
        targets.named_targets[name] = position;
        targets.named_targets["WAYPOINT:" + name] = position;
    }
    return targets;
}

ReferencedPosition parse_explicit_target_position(const json& input, const json& cfr) {
    const std::set<std::string> keys{
        "name", "latitude_deg", "longitude_deg", "altitude_m", "altitude_reference"};
    if (!has_only_keys(input, keys) || input.size() != keys.size() ||
        !input["name"].is_string() || !input["latitude_deg"].is_number() ||
        !input["longitude_deg"].is_number() || !input["altitude_m"].is_number() ||
        !input["altitude_reference"].is_string()) {
        throw std::invalid_argument(
            "target_position requires name, latitude_deg, longitude_deg, altitude_m, and altitude_reference");
    }
    if (cfr.value("intent", std::string{}) != "WAYPOINT_NAVIGATION" ||
        !cfr.contains("parameters") || !cfr["parameters"].is_object() ||
        !cfr["parameters"].contains("target") ||
        !cfr["parameters"]["target"].is_object() ||
        cfr["parameters"]["target"].value("kind", std::string{}) != "WAYPOINT") {
        throw std::invalid_argument(
            "target_position is supported only for WAYPOINT_NAVIGATION to a WAYPOINT");
    }
    const std::string name = input["name"].get<std::string>();
    if (name.empty() ||
        name != cfr["parameters"]["target"].value("name", std::string{})) {
        throw std::invalid_argument(
            "target_position name must match the canonical waypoint target");
    }
    const double latitude = input["latitude_deg"].get<double>();
    const double longitude = input["longitude_deg"].get<double>();
    const double altitude = input["altitude_m"].get<double>();
    const std::string reference = input["altitude_reference"].get<std::string>();
    if (!std::isfinite(latitude) || !std::isfinite(longitude) ||
        !std::isfinite(altitude) || latitude < -90.0 || latitude > 90.0 ||
        longitude < -180.0 || longitude > 180.0 ||
        (reference != "AMSL" && reference != "AGL")) {
        throw std::invalid_argument("target_position values or altitude reference are invalid");
    }
    return ReferencedPosition{
        latitude, longitude, altitude,
        reference == "AMSL" ? AltitudeReferenceFrame::AMSL : AltitudeReferenceFrame::AGL};
}

TargetResolutionContext sitl_upload_test_targets() {
    auto value = demo_targets();
    const ReferencedPosition waypoint{
        37.0001, -121.9999, 100.0, AltitudeReferenceFrame::AMSL};
    value.named_targets["ALPHA"] = waypoint;
    value.named_targets["WAYPOINT:ALPHA"] = waypoint;
    return value;
}

bool sitl_upload_test_origin_matches(const AircraftState& state) {
    const double north_m = (state.position.latitude - 37.0) * 111320.0;
    const double east_m = (state.position.longitude + 122.0) * 111320.0 *
                          std::cos(37.0 * 3.14159265358979323846 / 180.0);
    return std::hypot(north_m, east_m) <= 25.0 &&
           std::abs(state.altitude_amsl - 100.0) <= 10.0;
}

json constraint_result_json(const ConstraintResult& value) {
    std::string status = "UNKNOWN";
    if (value.status == ConstraintStatus::PASS) status = "PASS";
    if (value.status == ConstraintStatus::FAIL) status = "FAIL";
    return {
        {"constraint_id", value.constraint_id},
        {"status", status},
        {"message", value.message},
        {"actual_value", value.actual_value},
        {"limit_value", value.limit_value},
        {"margin", value.margin},
        {"worst_time_s", value.worst_time_s}
    };
}

json cfr_json(const CommandFlightRepresentation& value) {
    return serialize_canonical_cfr(value);
}

json trajectory_point_json(const TrajectoryPointCommand& value) {
    return {
        {"position", {{"latitude", value.position.latitude}, {"longitude", value.position.longitude}}},
        {"altitude", value.altitude},
        {"altitude_reference_frame", value.altitude_reference == AltitudeReferenceFrame::AMSL ? "AMSL" : "AGL"},
        {"velocity", {{"east", value.velocity.east}, {"north", value.velocity.north}, {"down", value.velocity.down}}},
        {"heading", value.heading},
        {"time_from_start_s", value.time_from_start_s}
    };
}

json l3_mission_json(const L3Mission& value) {
    json targets = json::array();
    for (const auto& target : value.resolved_targets) {
        json item = {{"kind", target.kind}, {"name", target.name}};
        if (target.geometry) {
            item["geometry"] = {
                {"latitude", target.geometry->latitude},
                {"longitude", target.geometry->longitude},
                {"altitude", target.geometry->altitude},
                {"altitude_reference_frame", target.geometry->altitude_reference == AltitudeReferenceFrame::AMSL ? "AMSL" : "AGL"}
            };
        }
        targets.push_back(item);
    }
    json constraints = json::array();
    for (const auto& constraint : value.constraints) {
        constraints.push_back({
            {"constraint_id", constraint.constraint_id},
            {"kind", constraint.kind},
            {"operator", constraint.op},
            {"operand", constraint.operand}
        });
    }
    return {
        {"command_id", value.command_id},
        {"schema_version", value.schema_version},
        {"intent", value.intent},
        {"mission_parameters", value.mission_parameters},
        {"resolved_targets", targets},
        {"constraints", constraints},
        {"valid_until_ms", value.valid_until_ms}
    };
}

json tcs_json(const TrajectoryCommandSequence& value) {
    json points = json::array();
    for (const auto& point : value.points) points.push_back(trajectory_point_json(point));
    json constraints = json::array();
    for (const auto& constraint : value.constraints) {
        constraints.push_back({
            {"constraint_id", constraint.constraint_id},
            {"description", constraint.description},
            {"type", constraint.type == ConstraintType::HARD ? "HARD" : "SOFT"},
            {"parameters", constraint.parameters}
        });
    }
    return {
        {"contract_version", value.contract_version},
        {"command_id", value.command_id},
        {"sequence_id", value.sequence_id},
        {"generated_at_ms", value.generated_at_ms},
        {"valid_until_ms", value.valid_until_ms},
        {"intent", value.intent},
        {"parameters", value.parameters},
        {"velocity_frame", {
            {"identifier", value.velocity_frame.identifier},
            {"origin", {
                {"latitude", value.velocity_frame.origin_latitude},
                {"longitude", value.velocity_frame.origin_longitude}
            }}
        }},
        {"constraints", constraints},
        {"generation_status", "GENERATED"},
        {"points", points}
    };
}

TrajectoryCommandSequence trajectory_from_json(const json& value) {
    TrajectoryCommandSequence sequence;
    sequence.contract_version = value.at("contract_version").get<std::string>();
    sequence.command_id = value.at("command_id").get<std::string>();
    sequence.sequence_id = value.at("sequence_id").get<std::string>();
    sequence.generated_at_ms = value.at("generated_at_ms").get<std::uint64_t>();
    sequence.valid_until_ms = value.at("valid_until_ms").get<std::uint64_t>();
    sequence.intent = value.at("intent").get<std::string>();
    sequence.parameters = value.at("parameters");
    const auto& velocity_frame = value.at("velocity_frame");
    sequence.velocity_frame.identifier = velocity_frame.at("identifier").get<std::string>();
    sequence.velocity_frame.origin_latitude =
        velocity_frame.at("origin").at("latitude").get<double>();
    sequence.velocity_frame.origin_longitude =
        velocity_frame.at("origin").at("longitude").get<double>();
    if (value.at("generation_status").get<std::string>() != "GENERATED") {
        sequence.generation_status = GenerationStatus::GENERATION_FAILED;
    }
    for (const auto& point_value : value.at("points")) {
        TrajectoryPointCommand point;
        const auto& position = point_value.at("position");
        point.position = {
            position.at("latitude").get<double>(),
            position.at("longitude").get<double>()
        };
        point.altitude = point_value.at("altitude").get<double>();
        const auto altitude_reference =
            point_value.at("altitude_reference_frame").get<std::string>();
        if (altitude_reference == "AMSL") {
            point.altitude_reference = AltitudeReferenceFrame::AMSL;
        } else if (altitude_reference == "AGL") {
            point.altitude_reference = AltitudeReferenceFrame::AGL;
        }
        const auto& velocity = point_value.at("velocity");
        point.velocity = {
            velocity.at("east").get<double>(),
            velocity.at("north").get<double>(),
            velocity.at("down").get<double>()
        };
        point.heading = point_value.at("heading").get<double>();
        point.time_from_start_s =
            point_value.at("time_from_start_s").get<std::int64_t>();
        sequence.points.push_back(point);
    }
    for (const auto& constraint_value : value.at("constraints")) {
        ConstraintSpec constraint;
        constraint.constraint_id =
            constraint_value.at("constraint_id").get<std::string>();
        constraint.description =
            constraint_value.at("description").get<std::string>();
        const auto type = constraint_value.at("type").get<std::string>();
        if (type != "HARD" && type != "SOFT") {
            throw std::invalid_argument("TCS contains an invalid constraint type");
        }
        constraint.type = type == "HARD" ? ConstraintType::HARD : ConstraintType::SOFT;
        constraint.parameters = constraint_value.at("parameters");
        sequence.constraints.push_back(std::move(constraint));
    }
    return sequence;
}

json vmp_json(const ValidatedMissionPlan& value) {
    json results = json::array();
    for (const auto& result : value.constraint_results) results.push_back(constraint_result_json(result));
    json trajectory = json::array();
    for (const auto& point : value.predicted_trajectory) {
        json point_json = {
            {"time_s", point.time_s},
            {"latitude", point.position.latitude},
            {"longitude", point.position.longitude},
            {"altitude_amsl", point.altitude_amsl},
            {"ground_speed", point.ground_speed},
            {"heading", point.heading},
            {"vertical_velocity", point.vertical_velocity}
        };
        point_json["altitude_agl"] = point.altitude_agl
            ? json(*point.altitude_agl)
            : json(nullptr);
        point_json["airspeed"] = point.airspeed
            ? json(*point.airspeed)
            : json(nullptr);
        if (point.fuel_remaining_percent) {
            point_json["fuel_remaining_percent"] = *point.fuel_remaining_percent;
        } else {
            point_json["fuel_remaining_percent"] = nullptr;
        }
        trajectory.push_back(point_json);
    }
    return {
        {"status", value.status},
        {"vmp_id", value.vmp_id},
        {"command_id", value.command_id},
        {"schema_version", value.schema_version},
        {"vmp_created_at_ms", value.vmp_created_at_ms},
        {"vmp_expires_at_ms", value.vmp_expires_at_ms},
        {"aircraft_state_timestamp_ms", value.aircraft_state_timestamp_ms},
        {"original_cfr", cfr_json(value.original_cfr)},
        {"validated_cfr", cfr_json(value.validated_cfr)},
        {"constraint_results", results},
        {"predicted_trajectory", trajectory}
    };
}

std::string mode_label(const std::string& adapter_mode) {
    if (adapter_mode == "software_pipeline_test") {
        return "Software-only integration test (mock Layer 4, no simulator I/O)";
    }
    if (adapter_mode == "offline_software") {
        return "Offline software mission (mock Layer 4, no sockets or simulator I/O)";
    }
    return adapter_mode == "webots_simple"
        ? "kinematic simulation, no flight dynamics"
        : "ArduPilot SITL (fail-closed adapter)";
}

std::string adapter_error_code(layer4::AdapterErrorCode code) {
    switch (code) {
        case layer4::AdapterErrorCode::INVALID_TCS: return "INVALID_TCS";
        case layer4::AdapterErrorCode::UNSUPPORTED_VERSION: return "UNSUPPORTED_VERSION";
        case layer4::AdapterErrorCode::UNSUPPORTED_CAPABILITY: return "UNSUPPORTED_CAPABILITY";
        case layer4::AdapterErrorCode::CAPABILITY_UNKNOWN: return "CAPABILITY_UNKNOWN";
        case layer4::AdapterErrorCode::FRAME_MISMATCH: return "FRAME_MISMATCH";
        case layer4::AdapterErrorCode::ALTITUDE_REFERENCE_ERROR: return "ALTITUDE_REFERENCE_ERROR";
        case layer4::AdapterErrorCode::CONNECTION_FAILED: return "CONNECTION_FAILED";
        case layer4::AdapterErrorCode::PRECONDITION_FAILED: return "PRECONDITION_FAILED";
        case layer4::AdapterErrorCode::IDENTITY_CONFLICT: return "IDENTITY_CONFLICT";
        case layer4::AdapterErrorCode::COMMAND_REJECTED: return "COMMAND_REJECTED";
        case layer4::AdapterErrorCode::ACK_TIMEOUT: return "ACK_TIMEOUT";
        case layer4::AdapterErrorCode::EXECUTION_FAILED: return "EXECUTION_FAILED";
        case layer4::AdapterErrorCode::EXECUTION_UNKNOWN: return "EXECUTION_UNKNOWN";
        case layer4::AdapterErrorCode::CANCELLATION_FAILED: return "CANCELLATION_FAILED";
        case layer4::AdapterErrorCode::INVALID_STATE_TRANSITION: return "INVALID_STATE_TRANSITION";
        case layer4::AdapterErrorCode::EXECUTION_NOT_FOUND: return "EXECUTION_NOT_FOUND";
        case layer4::AdapterErrorCode::INTERNAL_ERROR: return "INTERNAL_ERROR";
        case layer4::AdapterErrorCode::NONE: return "NONE";
    }
    return "INTERNAL_ERROR";
}

std::unique_ptr<layer4::IFlightControllerAdapter> build_adapter(const std::string& adapter_mode) {
    if (adapter_mode == "software_pipeline_test" ||
        adapter_mode == "offline_software") {
        return std::make_unique<layer4::MockFlightControllerAdapter>();
    }
    if (adapter_mode == "webots_simple") {
        return std::make_unique<webots::WebotsAdapter>();
    }
    if (adapter_mode == "ardupilot_sitl") {
        auto config = ardupilot::ArduPilotAdapterConfig::deterministic_default();
        return std::make_unique<ardupilot::ArduPilotAdapter>(
            std::make_shared<ardupilot::MavlinkArduPilotTransport>(config), config);
    }
    throw std::invalid_argument("adapter_mode must be webots_simple or ardupilot_sitl");
}

std::uint16_t required_loopback_target_port() {
    const char* configured = std::getenv("MISSION_CONSOLE_SITL_MISSION_TARGET_PORT");
    if (configured == nullptr || *configured == '\0') {
        throw std::invalid_argument(
            "MISSION_CONSOLE_SITL_MISSION_TARGET_PORT is required for upload-only mode");
    }
    unsigned int port = 0;
    const std::string value(configured);
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), port);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
        port == 0 || port > 65535) {
        throw std::invalid_argument(
            "MISSION_CONSOLE_SITL_MISSION_TARGET_PORT must be a valid UDP port");
    }
    return static_cast<std::uint16_t>(port);
}

std::string required_loopback_target_host() {
    const char* configured = std::getenv("MISSION_CONSOLE_SITL_MISSION_TARGET_HOST");
    if (configured == nullptr || std::string(configured) != "127.0.0.1") {
        throw std::invalid_argument(
            "MISSION_CONSOLE_SITL_MISSION_TARGET_HOST must explicitly be 127.0.0.1");
    }
    return configured;
}

std::uint16_t required_loopback_listen_port() {
    const char* configured = std::getenv("MISSION_CONSOLE_SITL_MAVLINK_LISTEN_PORT");
    if (configured == nullptr || *configured == '\0') {
        throw std::invalid_argument(
            "MISSION_CONSOLE_SITL_MAVLINK_LISTEN_PORT is required for upload-only mode");
    }
    unsigned int port = 0;
    const std::string value(configured);
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), port);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
        port == 0 || port > 65535) {
        throw std::invalid_argument(
            "MISSION_CONSOLE_SITL_MAVLINK_LISTEN_PORT must be a valid UDP port");
    }
    return static_cast<std::uint16_t>(port);
}

ardupilot::SitlNetworkIsolationEvidence sitl_network_isolation_from_environment() {
    const char* configured = std::getenv("MISSION_CONSOLE_SITL_PID");
    if (configured == nullptr || *configured == '\0') {
        ardupilot::SitlNetworkIsolationEvidence evidence;
        evidence.reason = "MISSION_CONSOLE_SITL_PID must identify the ArduCopter SITL process";
        return evidence;
    }
    const std::string value(configured);
    std::uint32_t process_id = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), process_id);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || process_id == 0) {
        ardupilot::SitlNetworkIsolationEvidence evidence;
        evidence.reason = "MISSION_CONSOLE_SITL_PID must be a positive process ID";
        return evidence;
    }
    return ardupilot::verify_sitl_network_isolation(process_id);
}

json mission_upload_result_json(const ardupilot::MissionUploadResult& result) {
    std::string outcome = "REJECTED";
    if (result.outcome == ardupilot::MissionUploadOutcome::VERIFIED) outcome = "VERIFIED";
    if (result.outcome == ardupilot::MissionUploadOutcome::UNKNOWN) outcome = "UNKNOWN";
    return {
        {"outcome", outcome},
        {"upload_id", result.upload_id},
        {"endpoint", result.endpoint},
        {"scope", result.scope},
        {"reason", result.reason},
        {"system_id", result.system_id},
        {"component_id", result.component_id},
        {"vehicle_mode", result.vehicle_mode},
        {"vehicle_mode_valid_at_submission", result.vehicle_mode_valid_at_submission},
        {"vehicle_armed_at_submission", result.vehicle_armed_at_submission},
        {"vehicle_armed_valid_at_submission", result.vehicle_armed_valid_at_submission},
        {"telemetry_readiness", result.telemetry_readiness},
        {"isolation_before_readback", result.isolation_before_readback},
        {"safety_gate_passed", result.safety_gate_passed},
        {"item_count", result.item_count},
        {"submitted_at_ms", result.submitted_at_ms},
        {"acknowledged_at_ms", result.acknowledged_at_ms},
        {"verified_at_ms", result.verified_at_ms},
        {"upload_acknowledged", result.upload_acknowledged},
        {"upload_ack", result.upload_ack},
        {"readback_verified", result.readback_verified},
        {"readback_item_count", result.readback_item_count},
        {"item_comparisons", result.item_comparisons},
        {"lifecycle", result.lifecycle}
    };
}

json pre_upload_controller_mission_items_json(const TrajectoryCommandSequence& sequence) {
    json items = json::array();
    for (std::size_t index = 0; index < sequence.points.size(); ++index) {
        const auto& point = sequence.points[index];
        const auto sequence_number = static_cast<std::uint16_t>(index + 1U);
        const auto latitude = static_cast<double>(std::llround(point.position.latitude * 1.0e7));
        const auto longitude = static_cast<double>(std::llround(point.position.longitude * 1.0e7));
        items.push_back({
            {"sequence", sequence_number},
            {"frame", MAV_FRAME_GLOBAL_INT},
            {"command", MAV_CMD_NAV_WAYPOINT},
            {"latitude_deg", static_cast<double>(latitude) / 1.0e7},
            {"longitude_deg", static_cast<double>(longitude) / 1.0e7},
            {"altitude_amsl_m", point.altitude},
            {"heading_deg_true_north", point.heading},
            {"current", 0},
            {"autocontinue", 1},
            {"mission_type", MAV_MISSION_TYPE_MISSION}
        });
    }
    return items;
}

void write_pre_upload_evidence(
    const std::string& path,
    const json& cfr,
    const ValidatedMissionPlan& vmp,
    const L3Mission& mission,
    const TrajectoryCommandSequence& sequence
) {
    if (path.empty()) return;
    if (std::filesystem::exists(path)) {
        throw std::invalid_argument("Pre-upload evidence path already exists");
    }
    std::ofstream output(path, std::ios::out | std::ios::binary);
    if (!output) throw std::runtime_error("Unable to create pre-upload evidence file");
    output << json{
        {"contract", "prd25_pre_upload_evidence.v1"},
        {"recorded_at_epoch_ms", wall_time_ms()},
        {"cfr", cfr},
        {"layer2_validation", vmp_json(vmp)},
        {"layer3_mission", l3_mission_json(mission)},
        {"tcs", tcs_json(sequence)},
        {"controller_mission", {
            {"protocol", "MAVLink MISSION_ITEM_INT"},
            {"frame_semantics", "MAV_FRAME_GLOBAL_INT"},
            {"command_semantics", "MAV_CMD_NAV_WAYPOINT"},
            {"items", pre_upload_controller_mission_items_json(sequence)}
        }}
    }.dump(2) << '\n';
    output.flush();
    if (!output) throw std::runtime_error("Unable to persist pre-upload evidence file");
}

json mission_verification_result_json(
    const ardupilot::MissionVerificationResult& result
) {
    std::string outcome = "REJECTED";
    if (result.outcome == ardupilot::MissionUploadOutcome::VERIFIED) outcome = "VERIFIED";
    if (result.outcome == ardupilot::MissionUploadOutcome::UNKNOWN) outcome = "UNKNOWN";
    return {
        {"outcome", outcome},
        {"verification_id", result.verification_id},
        {"endpoint", result.endpoint},
        {"reason", result.reason},
        {"system_id", result.system_id},
        {"component_id", result.component_id},
        {"expected_item_count", result.expected_item_count},
        {"stored_item_count", result.stored_item_count},
        {"started_at_ms", result.started_at_ms},
        {"completed_at_ms", result.completed_at_ms},
        {"identity_verified", result.identity_verified},
        {"safety_gate_passed", result.safety_gate_passed},
        {"readback_completed", result.readback_completed},
        {"readiness", result.readiness.to_json()},
        {"item_comparisons", result.item_comparisons}
    };
}

using SteadyClock = std::chrono::steady_clock;

void record_duration(json& timing, const std::string& name,
                     SteadyClock::time_point start, SteadyClock::time_point end,
                     const std::string& category, const std::string& status = "MEASURED");

json upload_sitl_mission(
    const TrajectoryCommandSequence& sequence,
    const std::string& source_host,
    int source_port,
    json& timing
) {
    auto isolation = sitl_network_isolation_from_environment();
    if (!isolation.verified) {
        const auto started = SteadyClock::now();
        record_duration(timing, "layer4_mission_upload", started, SteadyClock::now(),
                        "loopback_mission_upload", "REJECTED");
        ardupilot::MissionUploadResult rejected;
        rejected.upload_id = sequence.command_id + ":" + sequence.sequence_id;
        rejected.reason = "SITL network isolation was not verified: " + isolation.reason;
        return {
            {"status", "REJECTED"},
            {"network_isolation", isolation.to_json()},
            {"mission_upload", mission_upload_result_json(rejected)},
            {"flight_execution", {
                {"status", "NOT_STARTED"},
                {"execution_id", nullptr},
                {"transitions", json::array()},
                {"reason", "Network isolation preflight rejected before transport connection"}
            }}
        };
    }
    if (source_host != "127.0.0.1" || source_port < 1 || source_port > 65535) {
        throw std::invalid_argument("Canonical state does not contain a verified loopback SITL endpoint");
    }
    const auto target_host = required_loopback_target_host();
    const auto target_port = required_loopback_target_port();
    if (target_host != source_host || target_port != source_port) {
        throw std::invalid_argument(
            "Configured mission endpoint does not match the canonical snapshot's SITL peer");
    }

    auto config = ardupilot::ArduPilotAdapterConfig::deterministic_default();
    config.mavlink_port = required_loopback_listen_port();
    config.mission_target_host = target_host;
    config.mission_target_port = target_port;
    config.expected_vehicle_type = static_cast<std::uint8_t>(MAV_TYPE_QUADROTOR);
    config.before_mission_readback_check = [] {
        return sitl_network_isolation_from_environment();
    };
    auto transport = std::make_shared<ardupilot::MavlinkArduPilotTransport>(config);
    ardupilot::ArduPilotAdapter adapter(transport, config);

    const auto started = SteadyClock::now();
    const auto connected = adapter.connect();
    if (!connected.connected) {
        adapter.disconnect();
        const auto finished = SteadyClock::now();
        record_duration(timing, "layer4_mission_upload", started, finished,
                        "loopback_mission_upload", "FAILED");
        ardupilot::MissionUploadResult rejected;
        rejected.upload_id = sequence.command_id + ":" + sequence.sequence_id;
        rejected.endpoint = target_host + ":" + std::to_string(target_port);
        rejected.reason = connected.error
            ? connected.error->message
            : "Unable to connect to the configured SITL endpoint";
        return {
            {"status", "REJECTED"},
            {"network_isolation", isolation.to_json()},
            {"mission_upload", mission_upload_result_json(rejected)},
            {"flight_execution", {
                {"status", "NOT_STARTED"},
                {"execution_id", nullptr},
                {"transitions", json::array()},
                {"reason", "Mission upload does not execute the stored route"}
            }}
        };
    }

    isolation = sitl_network_isolation_from_environment();
    if (!isolation.verified) {
        adapter.disconnect();
        const auto finished = SteadyClock::now();
        record_duration(timing, "layer4_mission_upload", started, finished,
                        "loopback_mission_upload", "REJECTED");
        ardupilot::MissionUploadResult rejected;
        rejected.upload_id = sequence.command_id + ":" + sequence.sequence_id;
        rejected.endpoint = target_host + ":" + std::to_string(target_port);
        rejected.reason = "SITL network isolation changed before upload: " + isolation.reason;
        return {
            {"status", "REJECTED"},
            {"network_isolation", isolation.to_json()},
            {"mission_upload", mission_upload_result_json(rejected)},
            {"flight_execution", {
                {"status", "NOT_STARTED"},
                {"execution_id", nullptr},
                {"transitions", json::array()},
                {"reason", "Network isolation recheck rejected before mission transmission"}
            }}
        };
    }

    const auto result = adapter.upload_validated_mission(sequence, wall_time_ms());
    adapter.disconnect();
    const auto finished = SteadyClock::now();
    const bool verified = result.outcome == ardupilot::MissionUploadOutcome::VERIFIED;
    record_duration(timing, "layer4_mission_upload", started, finished,
                    "loopback_mission_upload", verified ? "VERIFIED" : "NOT_VERIFIED");
    std::string status = "REJECTED";
    if (result.outcome == ardupilot::MissionUploadOutcome::VERIFIED) status = "VERIFIED";
    if (result.outcome == ardupilot::MissionUploadOutcome::UNKNOWN) status = "UNKNOWN";
    return {
        {"status", status},
        {"network_isolation", isolation.to_json()},
        {"mission_upload", mission_upload_result_json(result)},
        {"flight_execution", {
            {"status", "NOT_STARTED"},
            {"execution_id", nullptr},
            {"transitions", json::array()},
            {"reason", "Mission upload does not execute the stored route"}
        }}
    };
}

json verify_sitl_stored_mission(
    const TrajectoryCommandSequence& sequence,
    const std::string& source_host,
    int source_port,
    const json& prior_upload_evidence,
    json& timing
) {
    auto isolation = sitl_network_isolation_from_environment();
    if (!isolation.verified) {
        const auto started = SteadyClock::now();
        record_duration(timing, "layer4_mission_verification", started, SteadyClock::now(),
                        "loopback_read_only_verification", "REJECTED");
        ardupilot::MissionVerificationResult rejected;
        rejected.verification_id = sequence.command_id + ":" + sequence.sequence_id;
        rejected.reason = "SITL network isolation was not verified: " + isolation.reason;
        return {
            {"status", "REJECTED"},
            {"network_isolation", isolation.to_json()},
            {"prior_upload", prior_upload_evidence.value("mission_upload", json::object())},
            {"mission_verification", mission_verification_result_json(rejected)},
            {"flight_execution", {
                {"status", "NOT_STARTED"},
                {"execution_id", nullptr},
                {"transitions", json::array()},
                {"reason", "Network isolation preflight rejected before transport connection"}
            }}
        };
    }
    if (source_host != "127.0.0.1" || source_port < 1 || source_port > 65535) {
        throw std::invalid_argument(
            "Canonical state does not contain a verified loopback SITL endpoint");
    }
    const auto target_host = required_loopback_target_host();
    const auto target_port = required_loopback_target_port();
    if (target_host != source_host || target_port != source_port) {
        throw std::invalid_argument(
            "Configured verification endpoint does not match the fresh canonical SITL peer");
    }

    auto config = ardupilot::ArduPilotAdapterConfig::deterministic_default();
    config.mavlink_port = required_loopback_listen_port();
    config.mission_target_host = target_host;
    config.mission_target_port = target_port;
    config.expected_vehicle_type = static_cast<std::uint8_t>(MAV_TYPE_QUADROTOR);
    auto transport = std::make_shared<ardupilot::MavlinkArduPilotTransport>(config);
    ardupilot::ArduPilotAdapter adapter(transport, config);
    const auto started = SteadyClock::now();
    const auto connected = adapter.connect();
    if (!connected.connected) {
        adapter.disconnect();
        const auto finished = SteadyClock::now();
        record_duration(timing, "layer4_mission_verification", started, finished,
                        "loopback_read_only_verification", "FAILED");
        ardupilot::MissionVerificationResult unknown;
        unknown.verification_id = sequence.command_id + ":" + sequence.sequence_id;
        unknown.endpoint = target_host + ":" + std::to_string(target_port);
        unknown.reason = connected.error
            ? connected.error->message
            : "Unable to reconnect to the configured SITL endpoint";
        unknown.outcome = ardupilot::MissionUploadOutcome::UNKNOWN;
        const auto prior_mission_upload =
            prior_upload_evidence.value("mission_upload", json::object());
        return {
            {"status", "UNKNOWN"},
            {"network_isolation", isolation.to_json()},
            {"prior_upload", prior_mission_upload},
            {"mission_verification", mission_verification_result_json(unknown)},
            {"flight_execution", {
                {"status", "NOT_STARTED"},
                {"execution_id", nullptr},
                {"transitions", json::array()},
                {"reason", "Read-back verification does not execute the stored route"}
            }}
        };
    }

    isolation = sitl_network_isolation_from_environment();
    if (!isolation.verified) {
        adapter.disconnect();
        const auto finished = SteadyClock::now();
        record_duration(timing, "layer4_mission_verification", started, finished,
                        "loopback_read_only_verification", "REJECTED");
        ardupilot::MissionVerificationResult rejected;
        rejected.verification_id = sequence.command_id + ":" + sequence.sequence_id;
        rejected.endpoint = target_host + ":" + std::to_string(target_port);
        rejected.reason =
            "SITL network isolation changed before read-only verification: " + isolation.reason;
        return {
            {"status", "REJECTED"},
            {"network_isolation", isolation.to_json()},
            {"prior_upload", prior_upload_evidence.value("mission_upload", json::object())},
            {"mission_verification", mission_verification_result_json(rejected)},
            {"flight_execution", {
                {"status", "NOT_STARTED"},
                {"execution_id", nullptr},
                {"transitions", json::array()},
                {"reason", "Network isolation recheck rejected before read-only request"}
            }}
        };
    }

    const auto result = adapter.verify_stored_mission(sequence, wall_time_ms());
    adapter.disconnect();
    const auto finished = SteadyClock::now();
    std::string timing_status = "NOT_VERIFIED";
    if (result.outcome == ardupilot::MissionUploadOutcome::VERIFIED) {
        timing_status = "VERIFIED";
    } else if (result.outcome == ardupilot::MissionUploadOutcome::UNKNOWN) {
        timing_status = "UNKNOWN";
    }
    record_duration(timing, "layer4_mission_verification", started, finished,
                    "loopback_read_only_verification", timing_status);
    std::string status = "REJECTED";
    if (result.outcome == ardupilot::MissionUploadOutcome::VERIFIED) status = "VERIFIED";
    if (result.outcome == ardupilot::MissionUploadOutcome::UNKNOWN) status = "UNKNOWN";
    return {
        {"status", status},
        {"network_isolation", isolation.to_json()},
        {"prior_upload", prior_upload_evidence.value("mission_upload", json::object())},
        {"mission_verification", mission_verification_result_json(result)},
        {"flight_execution", {
            {"status", "NOT_STARTED"},
            {"execution_id", nullptr},
            {"transitions", json::array()},
            {"reason", "Read-back verification does not execute the stored route"}
        }}
    };
}

json pending_stage() {
    return {{"status", "NOT_REACHED"}, {"timestamp_ms", nullptr}};
}

double elapsed_ms(SteadyClock::time_point start, SteadyClock::time_point end) {
    return std::chrono::duration<double, std::milli>(end - start).count();
}

void record_duration(json& timing, const std::string& name,
                     SteadyClock::time_point start, SteadyClock::time_point end,
                     const std::string& category, const std::string& status) {
    timing["stages"][name] = {
        {"duration_ms", elapsed_ms(start, end)},
        {"clock_domain", "std::chrono::steady_clock"},
        {"category", category},
        {"status", status}
    };
}

void mark_not_reached(json& timing, const std::string& name, const std::string& category) {
    timing["stages"][name] = {
        {"duration_ms", nullptr},
        {"clock_domain", "std::chrono::steady_clock"},
        {"category", category},
        {"status", "NOT_REACHED"}
    };
}

void set_stage(json& execution, const std::string& stage, const std::string& status,
               std::uint64_t timestamp_ms, const std::string& reason = {},
               const std::string& code = {}, const std::string& status_file = {}) {
    execution["stages"][stage] = {{"status", status}, {"timestamp_ms", timestamp_ms}};
    if (!reason.empty()) execution["stages"][stage]["reason"] = reason;
    if (!code.empty()) execution["stages"][stage]["code"] = code;
    json transition = {{"stage", stage}, {"status", status}, {"timestamp_ms", timestamp_ms}};
    if (!reason.empty()) transition["reason"] = reason;
    if (!code.empty()) transition["code"] = code;
    execution["transitions"].push_back(transition);
    if (!status_file.empty()) {
        std::ofstream output(status_file, std::ios::app);
        if (output) output << transition.dump() << '\n';
    }
}

void set_failure(json& execution, const std::string& code, const std::string& message,
                 const std::string& status_file) {
    set_stage(execution, "failed", "FAILED", wall_time_ms(), message, code, status_file);
    execution["rejection_reason"] = message;
    execution["status"] = "FAILED";
}

json execute_layer4(const TrajectoryCommandSequence& sequence, const std::string& adapter_mode,
                    const std::string& status_file, json& timing) {
    const auto layer4_started = SteadyClock::now();
    for (const auto* name : {"adapter_connect", "adapter_prepare", "adapter_submit",
                              "wait_for_acknowledgement", "wait_for_execution",
                              "wait_for_terminal", "submit_to_terminal", "adapter_status_polling"}) {
        std::string category = "adapter_computation";
        if (std::string(name) == "wait_for_acknowledgement") category = "bridge_ack_wait";
        else if (std::string(name) == "wait_for_execution") category = "bridge_state_wait";
        else if (std::string(name) == "wait_for_terminal") category = "simulator_terminal_wait";
        else if (std::string(name) == "submit_to_terminal") category = "adapter_and_simulator_wait";
        else if (std::string(name) == "adapter_status_polling") category = "status_polling_wait";
        mark_not_reached(timing, name, category);
    }
    json execution = {
        {"adapter_mode", adapter_mode},
        {"mode_label", mode_label(adapter_mode)},
        {"execution_id", nullptr},
        {"status", "IN_PROGRESS"},
        {"rejection_reason", nullptr},
        {"transitions", json::array()},
        {"stages", {
            {"generated", {{"status", "GENERATED"}, {"timestamp_ms", sequence.generated_at_ms}}},
            {"submitted", pending_stage()},
            {"acknowledged", pending_stage()},
            {"executing", pending_stage()},
            {"completed", pending_stage()},
            {"failed", pending_stage()},
            {"unknown", pending_stage()}
        }}
    };
    set_stage(execution, "generated", "GENERATED", sequence.generated_at_ms,
              {}, {}, status_file);

    const auto connect_started = SteadyClock::now();
    auto adapter = build_adapter(adapter_mode);
    auto* software_test_adapter =
        (adapter_mode == "software_pipeline_test" ||
         adapter_mode == "offline_software")
            ? dynamic_cast<layer4::MockFlightControllerAdapter*>(adapter.get())
            : nullptr;
    const auto connected = adapter->connect();
    const auto connected_at = SteadyClock::now();
    record_duration(timing, "adapter_connect", connect_started, connected_at,
                    "adapter_computation", connected.connected ? "SUCCEEDED" : "FAILED");
    if (!connected.connected) {
        const auto error = connected.error;
        set_failure(execution,
                    error ? adapter_error_code(error->code) : "CONNECTION_FAILED",
                    error ? error->message : "Layer 4 connection failed", status_file);
        adapter->disconnect();
        record_duration(timing, "layer4_total", layer4_started, SteadyClock::now(), "pipeline_stage", "FAILED");
        return execution;
    }

    const auto prepare_started = SteadyClock::now();
    const auto prepare = adapter->prepare(sequence, wall_time_ms());
    const auto prepared_at = SteadyClock::now();
    record_duration(timing, "adapter_prepare", prepare_started, prepared_at,
                    "adapter_computation", prepare.prepared ? "SUCCEEDED" : "FAILED");
    if (!prepare.prepared) {
        const auto error = prepare.error;
        set_failure(execution,
                    error ? adapter_error_code(error->code) : "PREPARE_REJECTED",
                    error ? error->message : "Layer 4 rejected preparation", status_file);
        adapter->disconnect();
        record_duration(timing, "layer4_total", layer4_started, SteadyClock::now(), "pipeline_stage", "FAILED");
        return execution;
    }

    const auto submit_started = SteadyClock::now();
    const auto submitted = adapter->execute(sequence, wall_time_ms());
    const auto submitted_at = SteadyClock::now();
    record_duration(timing, "adapter_submit", submit_started, submitted_at,
                    "adapter_computation", submitted.accepted ? "SUCCEEDED" : "FAILED");
    if (!submitted.accepted) {
        const auto error = submitted.error;
        set_failure(execution,
                    error ? adapter_error_code(error->code) : "EXECUTION_REJECTED",
                    error ? error->message : "Layer 4 rejected execution", status_file);
        adapter->disconnect();
        record_duration(timing, "layer4_total", layer4_started, SteadyClock::now(), "pipeline_stage", "FAILED");
        return execution;
    }
    execution["execution_id"] = submitted.execution_id;
    set_stage(execution, "submitted", "SUBMITTED", wall_time_ms(), {}, {}, status_file);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    const auto polling_started = SteadyClock::now();
    std::optional<SteadyClock::time_point> acknowledgement_observed;
    std::optional<SteadyClock::time_point> execution_observed;
    bool ack_wait_recorded = false;
    bool execution_wait_recorded = false;
    std::uint64_t status_poll_count = 0;
    const auto observe_acknowledgement = [&](SteadyClock::time_point observed) {
        if (ack_wait_recorded) return;
        acknowledgement_observed = observed;
        record_duration(timing, "wait_for_acknowledgement", submitted_at, observed,
                "bridge_ack_wait", "OBSERVED");
        ack_wait_recorded = true;
    };
    const auto observe_execution = [&](SteadyClock::time_point observed) {
        if (execution_wait_recorded) return;
        execution_observed = observed;
        if (!acknowledgement_observed) observe_acknowledgement(observed);
        record_duration(timing, "wait_for_execution", *acknowledgement_observed, observed,
                "bridge_state_wait", "OBSERVED");
        execution_wait_recorded = true;
    };
    while (std::chrono::steady_clock::now() < deadline) {
        ++status_poll_count;
        if (software_test_adapter != nullptr) {
            const auto event_time_ms = wall_time_ms();
            layer4::MockEventResult event;
            if (status_poll_count == 2) {
                event = software_test_adapter->acknowledge(submitted.execution_id, event_time_ms);
            } else if (status_poll_count == 3) {
                event = software_test_adapter->start_execution(submitted.execution_id, event_time_ms);
            } else if (status_poll_count == 4) {
                event = software_test_adapter->complete_execution(submitted.execution_id, event_time_ms);
            }
            if (status_poll_count >= 2 && status_poll_count <= 4 && !event.applied) {
                set_failure(execution, "SOFTWARE_TEST_ADAPTER_ERROR",
                            event.error ? event.error->message : "Mock lifecycle transition failed",
                            status_file);
                break;
            }
        }
        const auto status = adapter->get_execution_status(submitted.execution_id);
        if (!status.status) {
            const auto error = status.error;
            set_failure(execution,
                        error ? adapter_error_code(error->code) : "STATUS_UNAVAILABLE",
                        error ? error->message : "Execution status is unavailable", status_file);
            break;
        }

        const auto& current = *status.status;
        const auto observed_steady = SteadyClock::now();
        const auto observed_at = wall_time_ms();
        if (current.state == layer4::ExecutionState::ACKNOWLEDGED) {
            observe_acknowledgement(observed_steady);
            if (execution["stages"]["acknowledged"]["status"] == "NOT_REACHED") {
                set_stage(execution, "acknowledged", "ACKNOWLEDGED", observed_at, {}, {}, status_file);
            }
        } else if (current.state == layer4::ExecutionState::EXECUTING) {
            observe_acknowledgement(observed_steady);
            observe_execution(observed_steady);
            if (execution["stages"]["acknowledged"]["status"] == "NOT_REACHED") {
                set_stage(execution, "acknowledged", "ACKNOWLEDGED", observed_at, {}, {}, status_file);
            }
            if (execution["stages"]["executing"]["status"] == "NOT_REACHED") {
                set_stage(execution, "executing", "EXECUTING", observed_at, {}, {}, status_file);
            }
        } else if (current.state == layer4::ExecutionState::COMPLETED) {
            set_stage(execution, "completed", "COMPLETED", observed_at, {}, {}, status_file);
            if (execution_observed) {
                record_duration(timing, "wait_for_terminal", *execution_observed, observed_steady,
                                "simulator_terminal_wait", "OBSERVED");
            } else {
                timing["stages"]["wait_for_execution"]["status"] = "NOT_OBSERVED_BEFORE_COMPLETION";
                timing["stages"]["wait_for_terminal"]["status"] = "NOT_OBSERVED_BEFORE_COMPLETION";
            }
            if (!acknowledgement_observed) {
                timing["stages"]["wait_for_acknowledgement"]["status"] = "NOT_OBSERVED_BEFORE_COMPLETION";
            }
            record_duration(timing, "submit_to_terminal", submitted_at, observed_steady,
                            "adapter_and_simulator_wait", "COMPLETED");
            execution["status"] = "SUCCESS";
            break;
        } else if (current.state == layer4::ExecutionState::FAILED ||
                   current.state == layer4::ExecutionState::REJECTED) {
            const auto error_observed = observed_steady;
            if (!ack_wait_recorded) {
                timing["stages"]["wait_for_acknowledgement"]["status"] = "NOT_OBSERVED_BEFORE_TERMINAL";
                ack_wait_recorded = true;
            }
            if (execution_observed) {
                record_duration(timing, "wait_for_terminal", *execution_observed, error_observed,
                                "simulator_terminal_wait", "FAILED");
            }
            record_duration(timing, "submit_to_terminal", submitted_at, error_observed,
                            "adapter_and_simulator_wait", "FAILED");
            const auto error = current.error;
            set_failure(execution,
                        error ? adapter_error_code(error->code) : "EXECUTION_FAILED",
                        error ? error->message : "Layer 4 execution failed", status_file);
            break;
        } else if (current.state == layer4::ExecutionState::UNKNOWN) {
            const auto unknown_observed = observed_steady;
            if (!ack_wait_recorded) {
                record_duration(timing, "wait_for_acknowledgement", submitted_at, unknown_observed,
                                "bridge_ack_wait", "UNKNOWN_BEFORE_ACK");
                ack_wait_recorded = true;
            }
            if (acknowledgement_observed && !execution_wait_recorded) {
                record_duration(timing, "wait_for_execution", *acknowledgement_observed, unknown_observed,
                                "bridge_state_wait", "UNKNOWN_BEFORE_MOTION");
                execution_wait_recorded = true;
            }
            const auto error = current.error;
            set_stage(execution, "unknown", "UNKNOWN", observed_at,
                      error ? error->message : "Execution outcome is unknown",
                      error ? adapter_error_code(error->code) : "EXECUTION_UNKNOWN", status_file);
            execution["rejection_reason"] = execution["stages"]["unknown"]["reason"];
            execution["status"] = "UNKNOWN";
            if (execution_observed) {
                record_duration(timing, "wait_for_terminal", *execution_observed, unknown_observed,
                                "simulator_terminal_wait", "UNKNOWN");
            }
            record_duration(timing, "submit_to_terminal", submitted_at, unknown_observed,
                            "adapter_and_simulator_wait", "UNKNOWN");
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    const auto polling_finished = SteadyClock::now();
    record_duration(timing, "adapter_status_polling", polling_started, polling_finished,
                    "status_polling_wait",
                    execution["status"] == "IN_PROGRESS" ? "TIMEOUT" :
                        execution["status"] == "SUCCESS" ? "COMPLETED" : execution["status"].get<std::string>());
    timing["status_poll_count"] = status_poll_count;
    if (execution["status"] == "IN_PROGRESS") {
        const auto timeout_observed = SteadyClock::now();
        if (!ack_wait_recorded) {
            record_duration(timing, "wait_for_acknowledgement", submitted_at, timeout_observed,
                            "bridge_ack_wait", "TIMEOUT_BEFORE_ACK");
        } else if (acknowledgement_observed && !execution_wait_recorded) {
            record_duration(timing, "wait_for_execution", *acknowledgement_observed, timeout_observed,
                            "bridge_state_wait", "TIMEOUT_BEFORE_MOTION");
        }
        if (execution_observed) {
            record_duration(timing, "wait_for_terminal", *execution_observed, timeout_observed,
                            "simulator_terminal_wait", "TIMEOUT");
        }
        record_duration(timing, "submit_to_terminal", submitted_at, timeout_observed,
                        "adapter_and_simulator_wait", "TIMEOUT");
        set_stage(execution, "unknown", "UNKNOWN", wall_time_ms(),
                  "Execution status polling deadline elapsed", "EXECUTION_UNKNOWN", status_file);
        execution["rejection_reason"] = "Execution status polling deadline elapsed";
        execution["status"] = "UNKNOWN";
    }
    adapter->disconnect();
    record_duration(timing, "layer4_total", layer4_started, SteadyClock::now(), "pipeline_stage",
                    execution["status"].get<std::string>());
    return execution;
}

} // namespace

int main(int argc, char** argv) {
    const auto runner_started = SteadyClock::now();
    json runner_timing = {
        {"clock_domain", "std::chrono::steady_clock"},
        {"duration_unit", "ms"},
        {"stages", json::object()}
    };
    std::unique_ptr<layer5::RuntimeAdvisoryAdapter> layer5_adapter;
    json layer5_report{
        {"schema", "layer5_advisory_assessment.v1"},
        {"status", "NOT_ASSESSED"},
        {"reason", "Canonical Layer 4 state was not available for assessment"}
    };
    for (const auto* name : {"layer2_validation", "layer3_adaptation", "layer3_generation",
                             "adapter_connect", "adapter_prepare", "adapter_submit",
                             "wait_for_acknowledgement", "wait_for_execution", "wait_for_terminal",
                             "adapter_status_polling", "layer4_total",
                                                  "layer4_mission_upload", "layer4_mission_verification"}) {
        const bool wait_stage = std::string(name).rfind("wait_", 0) == 0 ||
                                std::string(name) == "adapter_status_polling";
        mark_not_reached(runner_timing, name, wait_stage ? "adapter_wait" : "pipeline_stage");
    }
    const auto emit_result = [&runner_started, &runner_timing, &layer5_report](json result) {
        record_duration(runner_timing, "runner_total", runner_started, SteadyClock::now(), "pipeline_stage");
        result["timings"] = runner_timing;
        result["layer5_advisory"] = layer5_report;
        std::cout << result.dump() << '\n';
    };
    try {
        const std::string adapter_mode = argc > 1 ? argv[1] : "webots_simple";
        if (adapter_mode != "webots_simple" && adapter_mode != "ardupilot_sitl" &&
                adapter_mode != "software_pipeline_test" &&
                adapter_mode != "offline_software") {
                throw std::invalid_argument(
                    "adapter_mode must be webots_simple, ardupilot_sitl, software_pipeline_test, or offline_software");
        }
        std::string status_file;
        std::string canonical_state_file;
        std::string prior_upload_evidence_file;
        bool demo_synthetic_state = false;
        bool test_canonical_state = false;
        bool test_layer5_throw = false;
        bool upload_sitl_mission_only = false;
        bool verify_sitl_mission_only = false;
        bool test_max_speed_violation = false;
        bool test_expired_tcs = false;
        std::string pre_upload_evidence_file;
        for (int index = 2; index < argc; ++index) {
            const std::string argument = argv[index];
            if (argument.rfind("--status-file=", 0) == 0) status_file = argument.substr(14);
            else if (argument.rfind("--canonical-state-file=", 0) == 0) {
                canonical_state_file = argument.substr(23);
            }
            else if (argument.rfind("--upload-evidence-file=", 0) == 0) {
                prior_upload_evidence_file = argument.substr(23);
            }
            else if (argument.rfind("--pre-upload-evidence-file=", 0) == 0) {
                pre_upload_evidence_file = argument.substr(27);
            }
            else if (argument == "--demo-synthetic-state") demo_synthetic_state = true;
            else if (argument == "--test-canonical-state") test_canonical_state = true;
            else if (argument == "--test-layer5-throw") test_layer5_throw = true;
            else if (argument == "--upload-sitl-mission-only") upload_sitl_mission_only = true;
            else if (argument == "--verify-sitl-mission-only") verify_sitl_mission_only = true;
            else if (argument == "--test-max-speed-violation") test_max_speed_violation = true;
            else if (argument == "--test-expired-tcs") test_expired_tcs = true;
            else throw std::invalid_argument("Unknown mission_runner option: " + argument);
        }
        const char* test_hooks_env = std::getenv("MISSION_CONSOLE_ENABLE_TEST_HOOKS");
        const bool test_hooks_enabled =
            test_hooks_env != nullptr && std::string(test_hooks_env) == "1";
        if (test_canonical_state &&
            (!test_hooks_enabled || adapter_mode != "software_pipeline_test" ||
             canonical_state_file.empty() || demo_synthetic_state)) {
            throw std::invalid_argument(
                "--test-canonical-state requires test hooks, software_pipeline_test, and a canonical state file");
        }
        if (test_layer5_throw &&
            (!test_hooks_enabled || adapter_mode != "software_pipeline_test" ||
             !test_canonical_state)) {
            throw std::invalid_argument(
                "--test-layer5-throw requires --test-canonical-state in software_pipeline_test mode");
        }
        if (adapter_mode == "software_pipeline_test" &&
            (!test_hooks_enabled ||
             (!demo_synthetic_state && !test_canonical_state))) {
            throw std::invalid_argument(
                "software_pipeline_test requires test hooks and explicit synthetic or test-only canonical state");
        }
        if ((test_max_speed_violation || test_expired_tcs) &&
            (test_hooks_env == nullptr || std::string(test_hooks_env) != "1")) {
            throw std::invalid_argument("Test-only TCS hooks are disabled");
        }
        if (canonical_state_file.empty() && !demo_synthetic_state) {
            throw std::invalid_argument(
                "Canonical aircraft state is required; synthetic state is demo-only");
        }
        if (!canonical_state_file.empty() && demo_synthetic_state) {
            throw std::invalid_argument(
                "Demo synthetic state cannot be combined with canonical aircraft state");
        }
        if (upload_sitl_mission_only &&
            (adapter_mode != "ardupilot_sitl" || canonical_state_file.empty() ||
             demo_synthetic_state || test_max_speed_violation || test_expired_tcs)) {
            throw std::invalid_argument(
                "upload-only mode requires real canonical state and ardupilot_sitl mode");
        }
        if (!pre_upload_evidence_file.empty() && !upload_sitl_mission_only) {
            throw std::invalid_argument(
                "Pre-upload evidence is supported only in upload-only mode");
        }
        if (verify_sitl_mission_only &&
            (adapter_mode != "ardupilot_sitl" || canonical_state_file.empty() ||
             prior_upload_evidence_file.empty() || demo_synthetic_state ||
             upload_sitl_mission_only || test_max_speed_violation || test_expired_tcs)) {
            throw std::invalid_argument(
                "read-only verification requires ArduPilot SITL, canonical state, prior upload evidence, and no test hooks");
        }
        json document;
        std::cin >> document;
        std::vector<GeographicNoFlyZone> geographic_zones;
        json target_overrides;
        json explicit_target_position;
        bool has_target_overrides = false;
        bool has_explicit_target_position = false;
        if (document.is_object() && document.contains("cfr")) {
            if (!has_only_keys(document, {
                    "cfr", "environment", "targets", "target_position"})) {
                throw std::invalid_argument("Mission input wrapper contains an unknown field");
            }
            if (document.contains("environment")) {
                const auto& environment_input = document["environment"];
                if (!has_only_keys(environment_input, {"geographic_no_fly_zones"}) ||
                    !environment_input.contains("geographic_no_fly_zones")) {
                    throw std::invalid_argument(
                        "environment must contain only geographic_no_fly_zones");
                }
                geographic_zones = parse_geographic_no_fly_zones(environment_input);
            }
            if (document.contains("targets")) {
                target_overrides = document["targets"];
                has_target_overrides = true;
            }
            if (document.contains("target_position")) {
                explicit_target_position = document["target_position"];
                has_explicit_target_position = true;
            }
            if (has_target_overrides && has_explicit_target_position) {
                throw std::invalid_argument(
                    "targets test override and normal target_position cannot be combined");
            }
            document = document["cfr"];
        }
        if (has_explicit_target_position &&
            ((adapter_mode != "webots_simple" && adapter_mode != "offline_software") ||
             upload_sitl_mission_only)) {
            throw std::invalid_argument(
                "target_position is supported only in the normal webots_simple or offline_software mission path");
        }
        if (has_target_overrides &&
            (!test_hooks_enabled || adapter_mode != "software_pipeline_test" ||
             !demo_synthetic_state)) {
            throw std::invalid_argument(
                "Target overrides require test hooks, software_pipeline_test, and synthetic state");
        }
        if (upload_sitl_mission_only &&
            document.value("intent", std::string{}) != "WAYPOINT_NAVIGATION") {
            throw std::invalid_argument(
                "upload-only mode accepts only a WAYPOINT_NAVIGATION mission");
        }
        const auto current_time_ms = wall_time_ms();
        AircraftState state;
        std::shared_ptr<AircraftModel> aircraft;
        std::string canonical_source_host;
        int canonical_source_port = 0;
        json canonical_document;
        if (canonical_state_file.empty()) {
            state = demo_state(current_time_ms);
            aircraft = demo_aircraft();
            layer5_report["reason"] =
                "Synthetic demo state is not canonical Layer 4 evidence";
        } else {
            std::ifstream canonical_source(canonical_state_file);
            if (!canonical_source) {
                throw std::invalid_argument("Canonical planning state file could not be opened");
            }
            canonical_source >> canonical_document;
            auto canonical = ardupilot::parse_canonical_state(canonical_document);
            state = std::move(canonical.state);
            canonical_source_host = std::move(canonical.source_host);
            canonical_source_port = canonical.source_port;
            aircraft = adapter_mode == "ardupilot_sitl"
                ? sitl_aircraft(canonical.vehicle_type)
                : demo_aircraft();
            layer5_report = layer5::run_advisory_safely([&] {
                if (test_layer5_throw) {
                    throw std::runtime_error("controlled Layer 5 exception-isolation test");
                }
                layer5_adapter = std::make_unique<layer5::RuntimeAdvisoryAdapter>();
                return layer5_adapter->assess(state, canonical_document, current_time_ms);
            });
        }
        if (verify_sitl_mission_only) {
            auto sequence = trajectory_from_json(document);
            sequence.validate(sequence.generated_at_ms);
            json prior_upload_evidence;
            std::ifstream evidence_source(prior_upload_evidence_file);
            if (!evidence_source) {
                throw std::invalid_argument("Prior upload evidence file could not be opened");
            }
            evidence_source >> prior_upload_evidence;
            const auto prior_tcs = prior_upload_evidence.at("tcs");
            if (prior_tcs != document) {
                throw std::invalid_argument(
                    "Verification TCS does not exactly match the original upload evidence");
            }
            const auto& prior_upload = prior_upload_evidence.at("mission_upload");
            if (!prior_upload.value("upload_acknowledged", false) ||
                prior_upload.value("item_count", std::size_t{0}) != sequence.points.size()) {
                throw std::invalid_argument(
                    "Prior evidence does not establish an acknowledged upload of this mission");
            }
            if (canonical_source_host != "127.0.0.1" ||
                sitl_upload_test_origin_matches(state) == false) {
                throw std::invalid_argument(
                    "Read-only verification requires the original loopback SITL test home");
            }
            const auto verification = verify_sitl_stored_mission(
                sequence, canonical_source_host, canonical_source_port,
                prior_upload_evidence, runner_timing);
            json lifecycle = json::array();
            const auto prior_submitted = prior_upload.value("submitted_at_ms", std::uint64_t{0});
            if (prior_submitted != 0) {
                lifecycle.push_back({
                    {"state", "SUBMITTED"},
                    {"timestamp_ms", prior_submitted},
                    {"evidence", "Prior upload result records mission transfer initiation"}
                });
            }
            const auto prior_acknowledged =
                prior_upload.value("acknowledged_at_ms", std::uint64_t{0});
            if (prior_upload.value("upload_acknowledged", false) &&
                prior_acknowledged != 0) {
                lifecycle.push_back({
                    {"state", "ACKNOWLEDGED"},
                    {"timestamp_ms", prior_acknowledged},
                    {"evidence", "Prior upload result records MAV_MISSION_ACCEPTED"}
                });
            }
            if (verification.at("mission_verification").at("outcome") == "VERIFIED") {
                lifecycle.push_back({
                    {"state", "VERIFIED"},
                    {"timestamp_ms", verification.at("mission_verification")
                                         .at("completed_at_ms")},
                    {"evidence", "Read-only mission count and item-by-item comparison matched"}
                });
            } else if (verification.at("mission_verification").at("outcome") == "UNKNOWN") {
                lifecycle.push_back({
                    {"state", "UNKNOWN"},
                    {"timestamp_ms", verification.at("mission_verification")
                                         .at("completed_at_ms")},
                    {"evidence", verification.at("mission_verification").at("reason")}
                });
            } else {
                lifecycle.push_back({
                    {"state", "FAILED"},
                    {"timestamp_ms", verification.at("mission_verification")
                                         .at("completed_at_ms")},
                    {"evidence", verification.at("mission_verification").at("reason")}
                });
            }
            const auto& planning_state = canonical_document.at("planning_state");
            emit_result({
                {"status", verification["status"]},
                {"adapter_mode", adapter_mode},
                {"mode_label", mode_label(adapter_mode)},
                {"cfr_input", prior_upload_evidence.at("vmp").at("original_cfr")},
                {"validation_result", prior_upload_evidence.at("vmp")},
                {"tcs", tcs_json(sequence)},
                {"network_isolation", verification.value("network_isolation", json::object())},
                {"canonical_state_provenance", {
                    {"contract", canonical_document.at("contract")},
                    {"planning_state", planning_state},
                    {"fields", canonical_document.at("fields")}
                }},
                {"endpoint_identity", {
                    {"configured_endpoint", required_loopback_target_host() + ":" +
                                                std::to_string(required_loopback_target_port())},
                    {"source", planning_state.at("source")},
                    {"verification", verification.at("mission_verification")}
                }},
                {"upload_transmission", prior_upload},
                {"mission_readback", verification.at("mission_verification")},
                {"item_comparisons", verification.at("mission_verification")
                                         .at("item_comparisons")},
                {"upload_lifecycle", lifecycle},
                {"flight_execution", verification.at("flight_execution")}
            });
            return 0;
        }
        if (upload_sitl_mission_only && !sitl_upload_test_origin_matches(state)) {
            throw std::invalid_argument(
                "Upload-only test requires the verified SITL home near 37.0,-122.0 at 100 m AMSL");
        }
        auto targets = upload_sitl_mission_only
            ? sitl_upload_test_targets()
            : demo_targets();
        if (has_target_overrides) targets = parse_test_targets(target_overrides, std::move(targets));
        if (has_explicit_target_position) {
            const auto position = parse_explicit_target_position(
                explicit_target_position, document);
            const auto& target = document["parameters"]["target"];
            const std::string name = target["name"].get<std::string>();
            targets.named_targets[name] = position;
            targets.named_targets["WAYPOINT:" + name] = position;
        }
        auto environment = demo_environment();
        environment->geographic_no_fly_zones = std::move(geographic_zones);
        const auto clock = make_test_clock(current_time_ms);
        const auto validation_started = SteadyClock::now();
        const auto validation = validate_canonical_cfr_json(
            document, state, demo_config(), aircraft, environment, clock);
        const auto validation_finished = SteadyClock::now();
        const bool validation_succeeded = std::holds_alternative<ValidatedMissionPlan>(validation);
        record_duration(runner_timing, "layer2_validation", validation_started, validation_finished,
                        "computation", validation_succeeded ? "SUCCEEDED" : "FAILED");

        if (std::holds_alternative<ValidationRejection>(validation)) {
            const auto& rejection = std::get<ValidationRejection>(validation);
            emit_result(json{
                {"status", "REJECTED"},
                {"stage", "LAYER_2"},
                {"adapter_mode", adapter_mode},
                {"mode_label", mode_label(adapter_mode)},
                {"failure", {
                    {"code", rejection.reason_code},
                    {"message", rejection.reason_text},
                    {"failed_stage", rejection.failed_stage},
                    {"command_id", rejection.command_id}
                }}
            });
            return 0;
        }

        const auto& vmp = std::get<ValidatedMissionPlan>(validation);
        const auto adaptation_started = SteadyClock::now();
        const auto adapted = L2ToL3Adapter::adapt(vmp, targets);
        const auto adaptation_finished = SteadyClock::now();
        const bool adaptation_succeeded = std::holds_alternative<L3Mission>(adapted);
        record_duration(runner_timing, "layer3_adaptation", adaptation_started, adaptation_finished,
                        "computation", adaptation_succeeded ? "SUCCEEDED" : "FAILED");
        if (std::holds_alternative<GenerationFailure>(adapted)) {
            const auto& failure = std::get<GenerationFailure>(adapted);
            emit_result(json{
                {"status", "REJECTED"},
                {"stage", "LAYER_3"},
                {"adapter_mode", adapter_mode},
                {"mode_label", mode_label(adapter_mode)},
                {"vmp", vmp_json(vmp)},
                {"failure", {
                    {"code", failure.reason_code},
                    {"message", failure.reason_text},
                    {"failed_stage", failure.failed_stage},
                    {"command_id", failure.command_id}
                }}
            });
            return 0;
        }

        const auto& mission = std::get<L3Mission>(adapted);
        const auto generation_started = SteadyClock::now();
        const auto generation = TrajectoryGenerator({}, environment, clock).generate(vmp, state, targets);
        const auto generation_finished = SteadyClock::now();
        const bool generation_succeeded = std::holds_alternative<TrajectoryCommandSequence>(generation);
        record_duration(runner_timing, "layer3_generation", generation_started, generation_finished,
                        "computation", generation_succeeded ? "SUCCEEDED" : "FAILED");
        if (std::holds_alternative<GenerationFailure>(generation)) {
            const auto& failure = std::get<GenerationFailure>(generation);
            emit_result(json{
                {"status", "REJECTED"},
                {"stage", "LAYER_3"},
                {"adapter_mode", adapter_mode},
                {"mode_label", mode_label(adapter_mode)},
                {"vmp", vmp_json(vmp)},
                {"mission", l3_mission_json(mission)},
                {"geographic_safety", {
                    {"status", failure.failed_stage == "geographic_validation"
                                   ? "REJECTED" : "NOT_CLEARED"},
                    {"zones_configured", environment->geographic_no_fly_zones.size()},
                    {"failure_stage", failure.failed_stage}
                }},
                {"failure", {
                    {"code", failure.reason_code},
                    {"message", failure.reason_text},
                    {"failed_stage", failure.failed_stage},
                    {"command_id", failure.command_id}
                }}
            });
            return 0;
        }

        auto sequence = std::get<TrajectoryCommandSequence>(generation);
        if (test_max_speed_violation) {
            sequence.constraints.push_back({
                "test-only-speed-cap", "Test-only hard MAX_SPEED below Webots cap",
                ConstraintType::HARD,
                json{{"kind", "MAX_SPEED"}, {"operator", "LE"},
                     {"operand", {{"value", 1.0}, {"unit", "MPS"}}}}
            });
        }
        if (test_expired_tcs) sequence.valid_until_ms = sequence.generated_at_ms;
        if (upload_sitl_mission_only) {
            write_pre_upload_evidence(
                pre_upload_evidence_file, document, vmp, mission, sequence);
            const auto upload = upload_sitl_mission(
                sequence, canonical_source_host, canonical_source_port, runner_timing);
            emit_result({
                {"status", upload["status"]},
                {"adapter_mode", adapter_mode},
                {"mode_label", mode_label(adapter_mode)},
                {"vmp", vmp_json(vmp)},
                {"mission", l3_mission_json(mission)},
                {"tcs", tcs_json(sequence)},
                {"network_isolation", upload.value("network_isolation", json::object())},
                {"mission_upload", upload["mission_upload"]},
                {"flight_execution", upload["flight_execution"]}
            });
            return 0;
        }
        const auto execution = execute_layer4(sequence, adapter_mode, status_file, runner_timing);
        emit_result(json{
            {"status", execution["status"]},
            {"adapter_mode", adapter_mode},
            {"mode_label", mode_label(adapter_mode)},
            {"vmp", vmp_json(vmp)},
            {"mission", l3_mission_json(mission)},
            {"tcs", tcs_json(sequence)},
            {"geographic_safety", {
                {"status", environment->geographic_no_fly_zones.empty()
                               ? "NOT_CONFIGURED" : "PASSED"},
                {"zones_configured", environment->geographic_no_fly_zones.size()},
                {"altitude_reference", "AMSL"}
            }},
            {"flight_execution", execution}
        });
        return 0;
    } catch (const std::exception& exception) {
        emit_result(json{
            {"status", "ERROR"},
            {"stage", "LAYER_2"},
            {"failure", {{"code", "PIPELINE_RUNTIME_ERROR"}, {"message", exception.what()}}}
        });
        return 2;
    }
}
