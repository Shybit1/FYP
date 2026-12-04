#include "cfr_validator/mock_flight_controller_adapter.hpp"

#include <algorithm>
#include <utility>

namespace cfr_validator::layer4 {
namespace {

constexpr const char* coordinate_frame = "WGS84_GEOGRAPHIC_LATLON";
constexpr const char* heading_semantics = "ABSOLUTE_VEHICLE_YAW_TRUE_NORTH_CLOCKWISE_DEGREES_0_360";

bool is_active(ExecutionState state) {
    return state == ExecutionState::SUBMITTED || state == ExecutionState::ACKNOWLEDGED ||
           state == ExecutionState::EXECUTING;
}

} // namespace

MockAdapterConfiguration MockAdapterConfiguration::deterministic_default() {
    MockAdapterConfiguration configuration;
    configuration.vehicle_state = {
        VehicleAvailability::AVAILABLE,
        VehicleReadiness::ACCEPTABLE,
        0,
        "Deterministic mock vehicle is ready"
    };
    configuration.capabilities.declarations = {
        {CapabilityKind::TRAJECTORY_OPERATION, "ALTITUDE_CHANGE", CapabilitySupport::SUPPORTED, {}},
        {CapabilityKind::TRAJECTORY_OPERATION, "WAYPOINT_NAVIGATION", CapabilitySupport::SUPPORTED, {}},
        {CapabilityKind::TRAJECTORY_OPERATION, "HOLD_LOITER", CapabilitySupport::SUPPORTED, {}},
        {CapabilityKind::TRAJECTORY_OPERATION, "ABORT_RTL", CapabilitySupport::SUPPORTED, {}},
        {CapabilityKind::TRAJECTORY_OPERATION, "FORMATION_CHANGE", CapabilitySupport::UNSUPPORTED, {}},
        {CapabilityKind::COORDINATE_FRAME, coordinate_frame, CapabilitySupport::SUPPORTED, {}},
        {CapabilityKind::VELOCITY_FRAME, "WGS84_LOCAL_NED_FIXED", CapabilitySupport::SUPPORTED, {}},
        {CapabilityKind::HEADING_SEMANTICS, heading_semantics, CapabilitySupport::SUPPORTED, {}},
        {CapabilityKind::ALTITUDE_REFERENCE, "AGL", CapabilitySupport::SUPPORTED, {}},
        {CapabilityKind::ALTITUDE_REFERENCE, "AMSL", CapabilitySupport::SUPPORTED, {}},
        {CapabilityKind::VEHICLE_STATE, "AVAILABLE_ACCEPTABLE", CapabilitySupport::SUPPORTED, {}},
        {CapabilityKind::EXECUTION_STATUS, "QUERYABLE", CapabilitySupport::SUPPORTED, {}},
        {CapabilityKind::CANCELLATION, "CANCEL_ACTIVE_EXECUTION", CapabilitySupport::SUPPORTED, {}}
    };
    return configuration;
}

MockFlightControllerAdapter::MockFlightControllerAdapter(MockAdapterConfiguration configuration)
    : configuration_(std::move(configuration)) {}

AdapterError MockFlightControllerAdapter::make_error(
    AdapterErrorCode code,
    std::string message,
    const std::string& command_id,
    const ExecutionId& execution_id,
    std::optional<ExecutionState> state
) {
    return AdapterError{code, std::move(message), command_id, execution_id, state, json::object()};
}

ConnectionResult MockFlightControllerAdapter::connect() {
    if (!configuration_.connection_succeeds) {
        connected_ = false;
        return {false, make_error(AdapterErrorCode::CONNECTION_FAILED, "Mock connection failure was configured")};
    }
    connected_ = true;
    return {true, std::nullopt};
}

CapabilityReport MockFlightControllerAdapter::get_capabilities() const {
    return configuration_.capabilities;
}

VehicleState MockFlightControllerAdapter::get_vehicle_state() const {
    if (!connected_) {
        return {VehicleAvailability::UNAVAILABLE, VehicleReadiness::UNKNOWN, logical_time_ms_, "Adapter is disconnected"};
    }
    return configuration_.vehicle_state;
}

std::optional<AdapterError> MockFlightControllerAdapter::require_capability(
    CapabilityKind kind,
    const std::string& value,
    const std::string& command_id
) const {
    const auto support = configuration_.capabilities.support_for(kind, value);
    if (support == CapabilitySupport::UNSUPPORTED) {
        return make_error(AdapterErrorCode::UNSUPPORTED_CAPABILITY,
                          "Required capability is unsupported: " + value, command_id);
    }
    if (support == CapabilitySupport::UNKNOWN) {
        return make_error(AdapterErrorCode::CAPABILITY_UNKNOWN,
                          "Required capability is unknown: " + value, command_id);
    }
    if (support == CapabilitySupport::CONDITIONAL) {
        const auto declaration = std::find_if(
            configuration_.capabilities.declarations.begin(),
            configuration_.capabilities.declarations.end(),
            [kind, &value](const CapabilityDeclaration& item) {
                return item.kind == kind && item.value == value;
            });
        const bool conditions_met = declaration != configuration_.capabilities.declarations.end() &&
            !declaration->conditions.empty() &&
            std::all_of(declaration->conditions.begin(), declaration->conditions.end(), [this](const std::string& condition) {
                return configuration_.satisfied_conditions.count(condition) > 0;
            });
        if (!conditions_met) {
            return make_error(AdapterErrorCode::CAPABILITY_UNKNOWN,
                              "Conditional capability requirements are not established: " + value, command_id);
        }
    }
    return std::nullopt;
}

std::optional<AdapterError> MockFlightControllerAdapter::validate_for_preparation(
    const TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms
) const {
    if (!connected_) {
        return make_error(AdapterErrorCode::CONNECTION_FAILED, "Adapter is not connected", trajectory.command_id);
    }
    try {
        trajectory.validate(current_time_ms);
    } catch (const std::exception& exception) {
        AdapterErrorCode code = AdapterErrorCode::INVALID_TCS;
        if (trajectory.contract_version != "2.0") {
            code = AdapterErrorCode::UNSUPPORTED_VERSION;
        } else if (trajectory.velocity_frame.identifier != "WGS84_LOCAL_NED_FIXED" ||
                   (!trajectory.points.empty() &&
                    (trajectory.velocity_frame.origin_latitude != trajectory.points.front().position.latitude ||
                     trajectory.velocity_frame.origin_longitude != trajectory.points.front().position.longitude))) {
            code = AdapterErrorCode::FRAME_MISMATCH;
        } else if (std::any_of(trajectory.points.begin(), trajectory.points.end(), [](const auto& point) {
                       return point.altitude_reference != AltitudeReferenceFrame::AGL &&
                              point.altitude_reference != AltitudeReferenceFrame::AMSL;
                   })) {
            code = AdapterErrorCode::ALTITUDE_REFERENCE_ERROR;
        }
        return make_error(code, exception.what(), trajectory.command_id);
    }

    if (configuration_.require_vehicle_state) {
        const auto state = get_vehicle_state();
        if (state.availability != VehicleAvailability::AVAILABLE || state.readiness == VehicleReadiness::UNKNOWN) {
            return make_error(AdapterErrorCode::PRECONDITION_FAILED,
                              "Required vehicle state is unavailable or unknown", trajectory.command_id);
        }
        if (state.readiness != VehicleReadiness::ACCEPTABLE) {
            return make_error(AdapterErrorCode::PRECONDITION_FAILED,
                              "Vehicle state is not acceptable for execution", trajectory.command_id);
        }
    }

    for (const auto& capability : {
             std::pair{CapabilityKind::TRAJECTORY_OPERATION, trajectory.intent},
             std::pair{CapabilityKind::COORDINATE_FRAME, std::string(coordinate_frame)},
             std::pair{CapabilityKind::VELOCITY_FRAME, trajectory.velocity_frame.identifier},
             std::pair{CapabilityKind::HEADING_SEMANTICS, std::string(heading_semantics)},
             std::pair{CapabilityKind::EXECUTION_STATUS, std::string("QUERYABLE")}}) {
        if (auto error = require_capability(capability.first, capability.second, trajectory.command_id)) return error;
    }
    if (configuration_.require_vehicle_state) {
        if (auto error = require_capability(CapabilityKind::VEHICLE_STATE, "AVAILABLE_ACCEPTABLE", trajectory.command_id)) {
            return error;
        }
    }
    for (const auto& point : trajectory.points) {
        const auto reference = point.altitude_reference == AltitudeReferenceFrame::AGL ? "AGL" : "AMSL";
        if (auto error = require_capability(CapabilityKind::ALTITUDE_REFERENCE, reference, trajectory.command_id)) return error;
    }
    return std::nullopt;
}

json MockFlightControllerAdapter::canonical_payload(const TrajectoryCommandSequence& trajectory) {
    json points = json::array();
    for (const auto& point : trajectory.points) {
        points.push_back({
            {"position", {{"latitude", point.position.latitude}, {"longitude", point.position.longitude}}},
            {"altitude", point.altitude},
            {"altitude_reference_frame", point.altitude_reference == AltitudeReferenceFrame::AGL ? "AGL" : "AMSL"},
            {"velocity", {{"east", point.velocity.east}, {"north", point.velocity.north}, {"down", point.velocity.down}}},
            {"heading", point.heading},
            {"time_from_start_s", point.time_from_start_s}
        });
    }
    json constraints = json::array();
    for (const auto& constraint : trajectory.constraints) {
        constraints.push_back({
            {"constraint_id", constraint.constraint_id},
            {"description", constraint.description},
            {"type", constraint.type == ConstraintType::HARD ? "HARD" : "SOFT"},
            {"parameters", constraint.parameters}
        });
    }
    return {
        {"contract_version", trajectory.contract_version},
        {"command_id", trajectory.command_id},
        {"sequence_id", trajectory.sequence_id},
        {"generated_at_ms", trajectory.generated_at_ms},
        {"valid_until_ms", trajectory.valid_until_ms},
        {"intent", trajectory.intent},
        {"parameters", trajectory.parameters},
        {"velocity_frame", {
            {"identifier", trajectory.velocity_frame.identifier},
            {"origin", {{"latitude", trajectory.velocity_frame.origin_latitude},
                        {"longitude", trajectory.velocity_frame.origin_longitude}}}
        }},
        {"constraints", constraints},
        {"generation_status", trajectory.generation_status == GenerationStatus::GENERATED ? "GENERATED" : "GENERATION_FAILED"},
        {"points", points}
    };
}

PrepareResult MockFlightControllerAdapter::prepare(
    const TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms
) {
    logical_time_ms_ = std::max(logical_time_ms_, current_time_ms);
    if (!connected_) {
        return {false, trajectory.command_id, trajectory.sequence_id,
                make_error(AdapterErrorCode::CONNECTION_FAILED, "Adapter is not connected", trajectory.command_id)};
    }
    const IdentityKey key{trajectory.command_id, trajectory.sequence_id};
    const json payload = canonical_payload(trajectory);
    if (auto error = validate_for_preparation(trajectory, current_time_ms)) {
        return {false, trajectory.command_id, trajectory.sequence_id, std::move(error)};
    }
    if (auto existing = prepared_payloads_.find(key); existing != prepared_payloads_.end()) {
        if (existing->second != payload) {
            return {false, trajectory.command_id, trajectory.sequence_id,
                    make_error(AdapterErrorCode::IDENTITY_CONFLICT,
                               "Command and sequence identity already belongs to a different TCS", trajectory.command_id)};
        }
        return {true, trajectory.command_id, trajectory.sequence_id, std::nullopt};
    }
    prepared_payloads_.emplace(key, payload);
    return {true, trajectory.command_id, trajectory.sequence_id, std::nullopt};
}

ExecutionResult MockFlightControllerAdapter::execute(
    const TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms
) {
    logical_time_ms_ = std::max(logical_time_ms_, current_time_ms);
    const IdentityKey key{trajectory.command_id, trajectory.sequence_id};
    const json payload = canonical_payload(trajectory);
    if (auto existing = identities_.find(key); existing != identities_.end()) {
        const auto& record = executions_.at(existing->second);
        if (record.payload != payload) {
            auto error = make_error(AdapterErrorCode::IDENTITY_CONFLICT,
                                    "Command and sequence identity already belongs to a different execution payload",
                                    trajectory.command_id, existing->second, record.status.state);
            return {false, existing->second, trajectory.command_id, trajectory.sequence_id,
                    record.status.state, std::move(error)};
        }
        return {record.status.state != ExecutionState::FAILED && record.status.state != ExecutionState::REJECTED,
                existing->second, trajectory.command_id, trajectory.sequence_id, record.status.state, record.status.error};
    }

    const auto prepared = prepared_payloads_.find(key);
    if (prepared == prepared_payloads_.end() || prepared->second != payload) {
        auto error = make_error(AdapterErrorCode::PRECONDITION_FAILED,
                                "Trajectory must be prepared with the same payload before execution",
                                trajectory.command_id);
        return {false, {}, trajectory.command_id, trajectory.sequence_id, ExecutionState::REJECTED, std::move(error)};
    }
    if (!connected_) {
        auto error = make_error(AdapterErrorCode::CONNECTION_FAILED, "Adapter is not connected", trajectory.command_id);
        return {false, {}, trajectory.command_id, trajectory.sequence_id, ExecutionState::REJECTED, std::move(error)};
    }
    if (auto error = validate_for_preparation(trajectory, current_time_ms)) {
        return {false, {}, trajectory.command_id, trajectory.sequence_id, ExecutionState::REJECTED, std::move(error)};
    }

    const ExecutionId execution_id = configuration_.execution_id_prefix + "-" + std::to_string(next_execution_number_++);
    ExecutionStatus status{execution_id, trajectory.command_id, trajectory.sequence_id,
                           ExecutionState::SUBMITTED, logical_time_ms_, std::nullopt};
    if (!configuration_.execution_submission_succeeds) {
        status.state = ExecutionState::FAILED;
        status.error = make_error(AdapterErrorCode::COMMAND_REJECTED,
                                  "Mock submission rejection was configured", trajectory.command_id,
                                  execution_id, status.state);
    }
    executions_.emplace(execution_id, ExecutionRecord{payload, status});
    identities_.emplace(key, execution_id);
    return {configuration_.execution_submission_succeeds, execution_id, trajectory.command_id,
            trajectory.sequence_id, status.state, status.error};
}

const MockFlightControllerAdapter::ExecutionRecord* MockFlightControllerAdapter::find_record(
    const ExecutionId& execution_id
) const {
    const auto found = executions_.find(execution_id);
    return found == executions_.end() ? nullptr : &found->second;
}

MockFlightControllerAdapter::ExecutionRecord* MockFlightControllerAdapter::find_record(
    const ExecutionId& execution_id
) {
    const auto found = executions_.find(execution_id);
    return found == executions_.end() ? nullptr : &found->second;
}

ExecutionStatusResult MockFlightControllerAdapter::get_execution_status(const ExecutionId& execution_id) const {
    const auto* record = find_record(execution_id);
    if (!record) {
        return {std::nullopt, make_error(AdapterErrorCode::EXECUTION_NOT_FOUND,
                                         "Execution identifier was not found", {}, execution_id)};
    }
    return {record->status, std::nullopt};
}

MockEventResult MockFlightControllerAdapter::transition(
    const ExecutionId& execution_id,
    ExecutionState next_state,
    std::uint64_t event_time_ms,
    std::optional<AdapterError> terminal_error
) {
    logical_time_ms_ = std::max(logical_time_ms_, event_time_ms);
    auto* record = find_record(execution_id);
    if (!record) {
        return {false, make_error(AdapterErrorCode::EXECUTION_NOT_FOUND,
                                  "Execution identifier was not found", {}, execution_id)};
    }
    const auto current = record->status.state;
    bool allowed = false;
    switch (next_state) {
        case ExecutionState::ACKNOWLEDGED:
            allowed = current == ExecutionState::SUBMITTED;
            break;
        case ExecutionState::EXECUTING:
            allowed = current == ExecutionState::ACKNOWLEDGED;
            break;
        case ExecutionState::COMPLETED:
        case ExecutionState::FAILED:
        case ExecutionState::UNKNOWN:
            allowed = is_active(current);
            break;
        case ExecutionState::CANCELLED:
            allowed = is_active(current);
            break;
        default:
            break;
    }
    if (!allowed) {
        return {false, make_error(AdapterErrorCode::INVALID_STATE_TRANSITION,
                                  "Requested mock lifecycle transition is invalid", record->status.command_id,
                                  execution_id, current)};
    }
    record->status.state = next_state;
    record->status.updated_at_ms = logical_time_ms_;
    record->status.error = std::move(terminal_error);
    return {true, std::nullopt};
}

MockEventResult MockFlightControllerAdapter::acknowledge(const ExecutionId& id, std::uint64_t time_ms) {
    return transition(id, ExecutionState::ACKNOWLEDGED, time_ms);
}

MockEventResult MockFlightControllerAdapter::start_execution(const ExecutionId& id, std::uint64_t time_ms) {
    return transition(id, ExecutionState::EXECUTING, time_ms);
}

MockEventResult MockFlightControllerAdapter::complete_execution(const ExecutionId& id, std::uint64_t time_ms) {
    return transition(id, ExecutionState::COMPLETED, time_ms);
}

MockEventResult MockFlightControllerAdapter::reject_execution(const ExecutionId& id, std::string reason, std::uint64_t time_ms) {
    auto* record = find_record(id);
    if (!record) return {false, make_error(AdapterErrorCode::EXECUTION_NOT_FOUND, "Execution identifier was not found", {}, id)};
    return transition(id, ExecutionState::FAILED, time_ms,
                      make_error(AdapterErrorCode::COMMAND_REJECTED, std::move(reason), record->status.command_id,
                                 id, ExecutionState::FAILED));
}

MockEventResult MockFlightControllerAdapter::fail_execution(const ExecutionId& id, std::string reason, std::uint64_t time_ms) {
    auto* record = find_record(id);
    if (!record) return {false, make_error(AdapterErrorCode::EXECUTION_NOT_FOUND, "Execution identifier was not found", {}, id)};
    return transition(id, ExecutionState::FAILED, time_ms,
                      make_error(AdapterErrorCode::EXECUTION_FAILED, std::move(reason), record->status.command_id,
                                 id, ExecutionState::FAILED));
}

MockEventResult MockFlightControllerAdapter::simulate_ack_timeout(const ExecutionId& id, std::uint64_t time_ms) {
    auto* record = find_record(id);
    if (!record) return {false, make_error(AdapterErrorCode::EXECUTION_NOT_FOUND, "Execution identifier was not found", {}, id)};
    const auto code = record->status.state == ExecutionState::SUBMITTED
        ? AdapterErrorCode::ACK_TIMEOUT : AdapterErrorCode::INVALID_STATE_TRANSITION;
    if (code != AdapterErrorCode::ACK_TIMEOUT) {
        return {false, make_error(code, "Acknowledgement timeout applies only to a submitted execution",
                                  record->status.command_id, id, record->status.state)};
    }
    return transition(id, ExecutionState::UNKNOWN, time_ms,
                      make_error(AdapterErrorCode::ACK_TIMEOUT, "Mock acknowledgement timeout was configured",
                                 record->status.command_id, id, ExecutionState::UNKNOWN));
}

MockEventResult MockFlightControllerAdapter::simulate_communication_loss(const ExecutionId& id, std::uint64_t time_ms) {
    auto* record = find_record(id);
    if (!record) return {false, make_error(AdapterErrorCode::EXECUTION_NOT_FOUND, "Execution identifier was not found", {}, id)};
    return transition(id, ExecutionState::UNKNOWN, time_ms,
                      make_error(AdapterErrorCode::EXECUTION_UNKNOWN, "Mock communication loss made the outcome uncertain",
                                 record->status.command_id, id, ExecutionState::UNKNOWN));
}

MockEventResult MockFlightControllerAdapter::simulate_malformed_status(const ExecutionId& id, std::uint64_t) {
    const auto* record = find_record(id);
    if (!record) return {false, make_error(AdapterErrorCode::EXECUTION_NOT_FOUND, "Execution identifier was not found", {}, id)};
    return {false, make_error(AdapterErrorCode::INTERNAL_ERROR,
                              "Malformed mock status event was rejected without changing execution state",
                              record->status.command_id, id, record->status.state)};
}

CancelResult MockFlightControllerAdapter::cancel(const ExecutionId& execution_id) {
    auto* record = find_record(execution_id);
    if (!record) {
        return {false, execution_id, ExecutionState::UNKNOWN,
                make_error(AdapterErrorCode::EXECUTION_NOT_FOUND, "Execution identifier was not found", {}, execution_id)};
    }
    const auto current = record->status.state;
    if (current == ExecutionState::COMPLETED || current == ExecutionState::FAILED ||
        current == ExecutionState::CANCELLED || current == ExecutionState::UNKNOWN) {
        return {false, execution_id, current, record->status.error};
    }
    if (!configuration_.cancellation_supported) {
        return {false, execution_id, current,
                make_error(AdapterErrorCode::CANCELLATION_FAILED, "Mock cancellation is unsupported",
                           record->status.command_id, execution_id, current)};
    }
    if (auto error = require_capability(CapabilityKind::CANCELLATION, "CANCEL_ACTIVE_EXECUTION", record->status.command_id)) {
        return {false, execution_id, current, std::move(error)};
    }
    if (!configuration_.cancellation_confirmed) {
        return {false, execution_id, current,
                make_error(AdapterErrorCode::CANCELLATION_FAILED, "Mock cancellation was not confirmed",
                           record->status.command_id, execution_id, current)};
    }
    const auto event = transition(execution_id, ExecutionState::CANCELLED, logical_time_ms_);
    if (!event.applied) return {false, execution_id, current, event.error};
    return {true, execution_id, ExecutionState::CANCELLED, std::nullopt};
}

DisconnectResult MockFlightControllerAdapter::disconnect() {
    connected_ = false;
    for (auto& [id, record] : executions_) {
        if (is_active(record.status.state)) {
            transition(id, ExecutionState::UNKNOWN, logical_time_ms_,
                       make_error(AdapterErrorCode::EXECUTION_UNKNOWN,
                                  "Adapter disconnected while execution outcome was active",
                                  record.status.command_id, id, ExecutionState::UNKNOWN));
        }
    }
    return {true, std::nullopt};
}

} // namespace cfr_validator::layer4
