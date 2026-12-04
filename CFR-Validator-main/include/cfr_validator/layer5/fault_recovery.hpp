#pragma once

#include "cfr_validator/types.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace cfr_validator::layer5 {

enum class SignalAvailability {
    AVAILABLE,
    UNAVAILABLE,
    NOT_APPLICABLE,
    UNKNOWN
};

enum class SignalValidity {
    VALID,
    INVALID,
    UNKNOWN
};

enum class FaultCategory {
    SENSOR_MISSING,
    TELEMETRY_STALE,
    SENSOR_INVALID,
    SENSOR_OUT_OF_RANGE,
    SIGNAL_UNCLASSIFIED,
    ACTUATOR_FEEDBACK_UNAVAILABLE,
    ACTUATOR_FEEDBACK_STALE,
    ACTUATOR_DEGRADATION,
    ACTUATOR_FAILURE,
    CONTROL_EFFECTIVENESS_LOSS
};

enum class Severity {
    INFO,
    WARNING,
    CRITICAL,
    UNCLASSIFIED
};

enum class FaultStatus {
    ACTIVE,
    RESOLVED
};

enum class OperatingState {
    NORMAL,
    DEGRADED,
    CRITICAL,
    RECOVERY_UNAVAILABLE
};

enum class EventType {
    FAULT_DETECTED,
    FAULT_UPDATED,
    FAULT_RESOLVED,
    ASSESSMENT,
    ALLOCATION_CHANGED,
    RECOVERY_DECISION,
    STATE_TRANSITION
};

enum class HealthStatus {
    HEALTHY,
    OBSERVED,
    MISSING,
    UNAVAILABLE,
    NOT_APPLICABLE,
    UNKNOWN,
    INVALID,
    STALE,
    OUT_OF_RANGE,
    DEGRADED,
    FAILED,
    UNCLASSIFIED
};

enum class SignalCriticality {
    WARNING,
    CRITICAL,
    UNCLASSIFIED
};

enum class MappingApprovalStatus {
    APPROVED,
    PENDING_OWNER_REVIEW
};

struct SignalDefinition {
    std::string signal_id;
    bool required = false;
    SignalCriticality criticality = SignalCriticality::UNCLASSIFIED;
    SignalCriticality proposed_criticality = SignalCriticality::UNCLASSIFIED;
    MappingApprovalStatus mapping_approval = MappingApprovalStatus::PENDING_OWNER_REVIEW;
    std::string validity_semantics;
    std::string missing_behavior;
    std::string stale_behavior;
    std::string rationale;
};

const std::vector<SignalDefinition>& signal_registry() noexcept;
const SignalDefinition* find_signal_definition(const std::string& signal_id) noexcept;

struct SignalObservation {
    std::string signal_id;
    SignalAvailability availability = SignalAvailability::UNAVAILABLE;
    SignalValidity validity = SignalValidity::INVALID;
    std::optional<double> value;
    std::uint64_t observed_at_ms = 0;
    std::uint64_t freshness_limit_ms = 0;
    std::optional<double> minimum;
    std::optional<double> maximum;
    std::string provenance;
    std::string unavailable_reason;
};

struct ActuatorObservation {
    std::string actuator_id;
    std::string control_function;
    SignalAvailability health_availability = SignalAvailability::UNAVAILABLE;
    std::optional<double> effectiveness;
    double minimum_command = -1.0;
    double maximum_command = 1.0;
    std::uint64_t observed_at_ms = 0;
    std::uint64_t freshness_limit_ms = 0;
    std::string provenance;
};

struct HealthInput {
    std::vector<SignalObservation> signals;
    std::vector<ActuatorObservation> actuators;

    static HealthInput from_aircraft_state(
        const AircraftState& state,
        std::uint64_t maximum_state_age_ms
    );
};

struct ControlRequest {
    std::string control_function;
    double requested_effort = 0.0;
};

struct Fault {
    std::string fault_id;
    FaultCategory category = FaultCategory::SENSOR_INVALID;
    std::string component;
    std::uint64_t detected_at_ms = 0;
    Severity severity = Severity::WARNING;
    std::string description;
    FaultStatus status = FaultStatus::ACTIVE;
};

struct ActuatorCommand {
    std::string actuator_id;
    // Normalized simulated command suggestion; never sent to a controller.
    double command = 0.0;
};

struct SignalHealthStatus {
    std::string signal_id;
    HealthStatus status = HealthStatus::UNAVAILABLE;
    SignalAvailability availability = SignalAvailability::UNAVAILABLE;
    SignalValidity validity = SignalValidity::INVALID;
    std::optional<double> value;
    std::uint64_t observed_at_ms = 0;
    std::uint64_t freshness_limit_ms = 0;
    std::string provenance;
    std::string reason;
};

struct ActuatorHealthStatus {
    std::string actuator_id;
    std::string control_function;
    HealthStatus status = HealthStatus::UNAVAILABLE;
    SignalAvailability availability = SignalAvailability::UNAVAILABLE;
    std::optional<double> effectiveness;
    std::uint64_t observed_at_ms = 0;
    std::uint64_t freshness_limit_ms = 0;
    std::string provenance;
};

struct AllocationResult {
    std::string control_function;
    double requested_effort = 0.0;
    double achieved_effort = 0.0;
    double remaining_effectiveness = 0.0;
    bool objective_achievable = false;
    std::vector<ActuatorCommand> commands;
    std::string explanation;
};

struct RecoveryEvent {
    EventType type = EventType::ASSESSMENT;
    std::uint64_t timestamp_ms = 0;
    std::string detail;
};

struct HealthAssessment {
    bool simulation_only = true;
    OperatingState state = OperatingState::NORMAL;
    std::vector<Fault> faults;
    std::vector<SignalHealthStatus> sensor_health;
    std::vector<ActuatorHealthStatus> actuator_health;
    std::vector<std::string> unavailable_signals;
    std::vector<AllocationResult> allocations;
    bool all_objectives_achievable = true;
    bool recovery_established = true;
    std::vector<std::string> unresolved_conditions;
    std::string recovery_decision;
    bool evidence_complete = false;
    bool evidence_classified = false;
};

class FaultRecoveryMonitor {
public:
    HealthAssessment assess(
        const HealthInput& input,
        std::uint64_t now_ms,
        const std::vector<ControlRequest>& requests = {}
    );

    const std::vector<RecoveryEvent>& history() const noexcept;
    std::uint64_t dropped_history_records() const noexcept;
    bool history_truncated() const noexcept;

private:
    void append_history(RecoveryEvent event);
    void update_fault(
        FaultCategory category,
        const std::string& component,
        std::uint64_t now_ms,
        Severity severity,
        std::string description
    );

    std::map<std::string, Fault> faults_;
    std::vector<RecoveryEvent> history_;
    std::map<std::string, double> previous_commands_;
    std::uint64_t next_fault_number_ = 1;
    OperatingState previous_state_ = OperatingState::NORMAL;
    bool has_assessed_ = false;
    std::uint64_t dropped_history_records_ = 0;
    bool history_truncated_ = false;
};

const char* to_string(FaultCategory value) noexcept;
const char* to_string(Severity value) noexcept;
const char* to_string(SignalCriticality value) noexcept;
const char* to_string(FaultStatus value) noexcept;
const char* to_string(OperatingState value) noexcept;
const char* to_string(EventType value) noexcept;
const char* to_string(MappingApprovalStatus value) noexcept;

} // namespace cfr_validator::layer5
