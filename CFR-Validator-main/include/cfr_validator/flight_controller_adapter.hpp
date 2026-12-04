#pragma once

#include "cfr_validator/trajectory_generator.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cfr_validator::layer4 {

using ExecutionId = std::string;

enum class CapabilitySupport {
    SUPPORTED,
    UNSUPPORTED,
    UNKNOWN,
    CONDITIONAL
};

enum class CapabilityKind {
    TRAJECTORY_OPERATION,
    COORDINATE_FRAME,
    VELOCITY_FRAME,
    ALTITUDE_REFERENCE,
    HEADING_SEMANTICS,
    OPERATIONAL_MODE,
    VEHICLE_STATE,
    EXECUTION_STATUS,
    CANCELLATION
};

struct CapabilityDeclaration {
    CapabilityKind kind = CapabilityKind::TRAJECTORY_OPERATION;
    std::string value;
    CapabilitySupport support = CapabilitySupport::UNKNOWN;
    std::vector<std::string> conditions;
};

struct CapabilityReport {
    std::vector<CapabilityDeclaration> declarations;

    CapabilitySupport support_for(CapabilityKind kind, const std::string& value) const noexcept;
};

enum class VehicleAvailability {
    AVAILABLE,
    UNAVAILABLE,
    UNKNOWN
};

enum class VehicleReadiness {
    ACCEPTABLE,
    UNACCEPTABLE,
    UNKNOWN
};

struct VehicleState {
    VehicleAvailability availability = VehicleAvailability::UNKNOWN;
    VehicleReadiness readiness = VehicleReadiness::UNKNOWN;
    std::uint64_t observed_at_ms = 0;
    std::string reason;
};

enum class ExecutionState {
    RECEIVED,
    VALIDATING,
    CHECKING_CAPABILITIES,
    READY,
    REJECTED,
    SUBMITTED,
    ACKNOWLEDGED,
    EXECUTING,
    COMPLETED,
    FAILED,
    CANCELLED,
    UNKNOWN
};

enum class AdapterErrorCode {
    NONE,
    INVALID_TCS,
    UNSUPPORTED_VERSION,
    UNSUPPORTED_CAPABILITY,
    CAPABILITY_UNKNOWN,
    FRAME_MISMATCH,
    ALTITUDE_REFERENCE_ERROR,
    CONNECTION_FAILED,
    PRECONDITION_FAILED,
    IDENTITY_CONFLICT,
    COMMAND_REJECTED,
    ACK_TIMEOUT,
    EXECUTION_FAILED,
    EXECUTION_UNKNOWN,
    CANCELLATION_FAILED,
    INVALID_STATE_TRANSITION,
    EXECUTION_NOT_FOUND,
    INTERNAL_ERROR
};

struct AdapterError {
    AdapterErrorCode code = AdapterErrorCode::NONE;
    std::string message;
    std::string command_id;
    ExecutionId execution_id;
    std::optional<ExecutionState> state;
    json diagnostic_context = json::object();
};

struct ConnectionResult {
    bool connected = false;
    std::optional<AdapterError> error;
};

struct PrepareResult {
    bool prepared = false;
    std::string command_id;
    std::string sequence_id;
    std::optional<AdapterError> error;
};

struct ExecutionResult {
    bool accepted = false;
    ExecutionId execution_id;
    std::string command_id;
    std::string sequence_id;
    ExecutionState state = ExecutionState::UNKNOWN;
    std::optional<AdapterError> error;
};

struct ExecutionStatus {
    ExecutionId execution_id;
    std::string command_id;
    std::string sequence_id;
    ExecutionState state = ExecutionState::UNKNOWN;
    std::uint64_t updated_at_ms = 0;
    std::optional<AdapterError> error;
};

struct ExecutionStatusResult {
    std::optional<ExecutionStatus> status;
    std::optional<AdapterError> error;
};

struct CancelResult {
    bool confirmed = false;
    ExecutionId execution_id;
    ExecutionState state = ExecutionState::UNKNOWN;
    std::optional<AdapterError> error;
};

struct DisconnectResult {
    bool disconnected = false;
    std::optional<AdapterError> error;
};

class IFlightControllerAdapter {
public:
    virtual ~IFlightControllerAdapter() = default;

    virtual ConnectionResult connect() = 0;
    virtual CapabilityReport get_capabilities() const = 0;
    virtual VehicleState get_vehicle_state() const = 0;
    virtual PrepareResult prepare(const TrajectoryCommandSequence& trajectory, std::uint64_t current_time_ms) = 0;
    virtual ExecutionResult execute(const TrajectoryCommandSequence& trajectory, std::uint64_t current_time_ms) = 0;
    virtual ExecutionStatusResult get_execution_status(const ExecutionId& execution_id) const = 0;
    virtual CancelResult cancel(const ExecutionId& execution_id) = 0;
    virtual DisconnectResult disconnect() = 0;
};

} // namespace cfr_validator::layer4
