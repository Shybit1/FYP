#include "cfr_validator/layer5/fault_recovery.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace cfr_validator::layer5 {
namespace {

constexpr double kEffectivenessTolerance = 1e-9;
constexpr std::size_t kMaxRecoveryEvents = 256;

const std::vector<SignalDefinition>& registered_signals() {
    static const std::vector<SignalDefinition> definitions{
        {"latitude_deg", true, SignalCriticality::CRITICAL,
         SignalCriticality::CRITICAL, MappingApprovalStatus::APPROVED,
         "Finite WGS84 latitude in [-90, 90] with source timestamp and provenance.",
         "Report incomplete evidence; do not infer a value.",
         "Do not use stale data as current evidence.",
         "Owner-approved critical signal: required WGS84 position coordinate defining aircraft location."},
        {"longitude_deg", true, SignalCriticality::CRITICAL,
         SignalCriticality::CRITICAL, MappingApprovalStatus::APPROVED,
         "Finite WGS84 longitude in [-180, 180] with source timestamp and provenance.",
         "Report incomplete evidence; do not infer a value.",
         "Do not use stale data as current evidence.",
         "Owner-approved critical signal: required WGS84 position coordinate defining aircraft location."},
        {"altitude_amsl_m", true, SignalCriticality::CRITICAL,
         SignalCriticality::CRITICAL, MappingApprovalStatus::APPROVED,
         "Finite AMSL altitude with source timestamp and provenance.",
         "Report incomplete evidence; do not infer a value.",
         "Do not use stale data as current evidence.",
         "Owner-approved critical signal: required vertical-position coordinate preserving vertical context."},
        {"velocity_north_mps", true, SignalCriticality::CRITICAL,
         SignalCriticality::CRITICAL, MappingApprovalStatus::APPROVED,
         "Finite north velocity in m/s with source timestamp and provenance.",
         "Report incomplete evidence; do not infer a value.",
         "Do not use stale data as current evidence.",
         "Owner-approved critical signal: required navigation velocity component preserving motion context."},
        {"velocity_east_mps", true, SignalCriticality::CRITICAL,
         SignalCriticality::CRITICAL, MappingApprovalStatus::APPROVED,
         "Finite east velocity in m/s with source timestamp and provenance.",
         "Report incomplete evidence; do not infer a value.",
         "Do not use stale data as current evidence.",
         "Owner-approved critical signal: required navigation velocity component preserving motion context."},
        {"velocity_down_mps", true, SignalCriticality::CRITICAL,
         SignalCriticality::CRITICAL, MappingApprovalStatus::APPROVED,
         "Finite down velocity in m/s with source timestamp and provenance.",
         "Report incomplete evidence; do not infer a value.",
         "Do not use stale data as current evidence.",
         "Owner-approved critical signal: required vertical velocity component preserving vertical motion context."},
        {"heading_deg_true_north", true, SignalCriticality::CRITICAL,
         SignalCriticality::CRITICAL, MappingApprovalStatus::APPROVED,
         "Finite true-north heading with source/reference provenance.",
         "Report incomplete evidence; do not infer a value.",
         "Do not use stale data as current evidence.",
         "Owner-approved critical signal: required true-north orientation used as a navigation reference."},
        {"heading_deg", false, SignalCriticality::WARNING,
         SignalCriticality::WARNING, MappingApprovalStatus::APPROVED,
         "Finite legacy heading; reference must be supplied by its source.",
         "Report incomplete evidence; do not infer a value.",
         "Do not use stale data as current evidence.",
         "Owner-approved warning signal: legacy heading can lack an explicit reference."},
        {"pitch_deg", false, SignalCriticality::WARNING,
         SignalCriticality::WARNING, MappingApprovalStatus::APPROVED,
         "Finite body pitch in degrees with source timestamp and provenance.",
         "Preserve unavailable status.",
         "Do not use stale data as current evidence.",
         "Optional attitude evidence provides diagnostic context but is not a canonical required planning field."},
        {"roll_deg", false, SignalCriticality::WARNING,
         SignalCriticality::WARNING, MappingApprovalStatus::APPROVED,
         "Finite body roll in degrees with source timestamp and provenance.",
         "Preserve unavailable status.",
         "Do not use stale data as current evidence.",
         "Optional attitude evidence provides diagnostic context but is not a canonical required planning field."},
        {"altitude_agl_m", false, SignalCriticality::WARNING,
         SignalCriticality::WARNING, MappingApprovalStatus::APPROVED,
         "Finite AGL altitude with explicit reference, source timestamp and provenance.",
         "Preserve unavailable status.",
         "Do not use stale data as current evidence.",
         "Optional AGL value is useful context but canonical required altitude is AMSL."},
        {"airspeed_mps", false, SignalCriticality::WARNING,
         SignalCriticality::WARNING, MappingApprovalStatus::APPROVED,
         "Finite airspeed in m/s; groundspeed is not a substitute.",
         "Preserve unavailable status.",
         "Do not use stale data as current evidence.",
         "Optional airspeed adds diagnostic context; unavailable airspeed is not replaced by groundspeed."},
        {"fuel_remaining_percent", false, SignalCriticality::WARNING,
         SignalCriticality::WARNING, MappingApprovalStatus::APPROVED,
         "Finite fuel-specific percentage in [0, 100].",
         "Preserve unavailable status.",
         "Do not use stale data as current evidence.",
         "Optional fuel-specific status supports resource awareness but is not a required canonical navigation field."},
        {"energy_state", false, SignalCriticality::WARNING,
         SignalCriticality::WARNING, MappingApprovalStatus::APPROVED,
         "Finite independent energy ratio in [0, 1].",
         "Preserve unavailable status.",
         "Do not use stale data as current evidence.",
         "Optional energy context supports resource awareness but is not a required canonical navigation field."}
    };
    return definitions;
}

bool fresh(std::uint64_t observed_at_ms, std::uint64_t freshness_limit_ms, std::uint64_t now_ms) {
    return observed_at_ms != 0 && observed_at_ms <= now_ms &&
           now_ms - observed_at_ms <= freshness_limit_ms;
}

std::string fault_key(FaultCategory category, const std::string& component) {
    return std::string(to_string(category)) + ":" + component;
}

std::string fault_event_detail(const Fault& fault) {
    return fault.fault_id + " " + to_string(fault.category) + " " + fault.component +
        " " + to_string(fault.severity) + " " + fault.description;
}

bool in_range(double value, const SignalObservation& signal) {
    return (!signal.minimum || value >= *signal.minimum) &&
           (!signal.maximum || value <= *signal.maximum);
}

AllocationResult allocate(
    const std::string& control_function,
    double requested_effort,
    const std::vector<ActuatorObservation>& actuators,
    std::uint64_t now_ms
) {
    AllocationResult result;
    result.control_function = control_function;
    result.requested_effort = requested_effort;
    result.objective_achievable = false;

    std::vector<const ActuatorObservation*> available;
    for (const auto& actuator : actuators) {
        if (actuator.control_function != control_function) continue;
        result.commands.push_back({actuator.actuator_id, 0.0});
        if (actuator.health_availability != SignalAvailability::AVAILABLE ||
            !actuator.effectiveness ||
            !fresh(actuator.observed_at_ms, actuator.freshness_limit_ms, now_ms) ||
            *actuator.effectiveness <= 0.0) {
            continue;
        }
        available.push_back(&actuator);
        const double directional_limit = requested_effort > 0.0
            ? std::max(0.0, actuator.maximum_command)
            : requested_effort < 0.0
                ? std::max(0.0, -actuator.minimum_command)
                : std::max(std::abs(actuator.minimum_command), std::abs(actuator.maximum_command));
        result.remaining_effectiveness += *actuator.effectiveness * directional_limit;
    }

    if (available.empty()) {
        result.explanation = "No fresh, available actuator effectiveness supports this control function";
        return result;
    }

    std::vector<double> commands(available.size(), 0.0);
    std::vector<bool> free(available.size(), true);
    double residual = requested_effort;
    for (std::size_t iteration = 0; iteration <= available.size(); ++iteration) {
        double denominator = 0.0;
        for (std::size_t i = 0; i < available.size(); ++i) {
            if (free[i]) denominator += *available[i]->effectiveness * *available[i]->effectiveness;
        }
        if (denominator <= kEffectivenessTolerance) break;

        std::vector<std::pair<std::size_t, double>> clamped_commands;
        for (std::size_t i = 0; i < available.size(); ++i) {
            if (!free[i]) continue;
            const auto& actuator = *available[i];
            const double proposed = residual * *actuator.effectiveness / denominator;
            if (proposed < actuator.minimum_command) {
                clamped_commands.emplace_back(i, actuator.minimum_command);
            } else if (proposed > actuator.maximum_command) {
                clamped_commands.emplace_back(i, actuator.maximum_command);
            }
        }
        for (const auto& [i, command] : clamped_commands) {
            commands[i] = command;
            residual -= *available[i]->effectiveness * commands[i];
            free[i] = false;
        }
        if (clamped_commands.empty()) {
            for (std::size_t i = 0; i < available.size(); ++i) {
                if (free[i]) {
                    commands[i] = residual * *available[i]->effectiveness / denominator;
                }
            }
            break;
        }
    }

    result.achieved_effort = 0.0;
    for (std::size_t i = 0; i < available.size(); ++i) {
        const auto& actuator = *available[i];
        result.achieved_effort += *actuator.effectiveness * commands[i];
        const auto command = std::find_if(
            result.commands.begin(), result.commands.end(),
            [&](const ActuatorCommand& candidate) { return candidate.actuator_id == actuator.actuator_id; });
        command->command = commands[i];
    }
    result.objective_achievable =
        std::abs(result.achieved_effort - requested_effort) <= kEffectivenessTolerance;
    result.explanation = result.objective_achievable
        ? "Requested effort allocated within healthy actuator limits"
        : "Requested effort exceeds the available effective actuator authority";
    return result;
}

} // namespace

const std::vector<SignalDefinition>& signal_registry() noexcept {
    return registered_signals();
}

const SignalDefinition* find_signal_definition(const std::string& signal_id) noexcept {
    const auto& definitions = registered_signals();
    const auto found = std::find_if(definitions.begin(), definitions.end(),
        [&](const SignalDefinition& definition) { return definition.signal_id == signal_id; });
    return found == definitions.end() ? nullptr : &*found;
}

HealthInput HealthInput::from_aircraft_state(
    const AircraftState& state,
    std::uint64_t maximum_state_age_ms
) {
    if (maximum_state_age_ms == 0) {
        throw std::invalid_argument("maximum_state_age_ms must be positive");
    }
    state.validate();

    HealthInput input;
    if (state.canonical_v2) {
        for (const auto& [name, evidence] : state.field_evidence) {
            SignalObservation signal;
            signal.signal_id = name;
            switch (evidence.availability) {
            case FieldAvailability::AVAILABLE:
                signal.availability = SignalAvailability::AVAILABLE;
                signal.validity = SignalValidity::VALID;
                break;
            case FieldAvailability::UNAVAILABLE:
                signal.availability = SignalAvailability::UNAVAILABLE;
                signal.validity = SignalValidity::UNKNOWN;
                break;
            case FieldAvailability::NOT_APPLICABLE:
                signal.availability = SignalAvailability::NOT_APPLICABLE;
                signal.validity = SignalValidity::UNKNOWN;
                break;
            }
            signal.value = evidence.value;
            signal.observed_at_ms = evidence.observed_at_ms;
            signal.freshness_limit_ms = evidence.freshness_limit_ms;
            signal.provenance = evidence.source_id + " " + evidence.provenance.dump();
            signal.unavailable_reason = evidence.reason;
            if (name == "latitude_deg") { signal.minimum = -90.0; signal.maximum = 90.0; }
            else if (name == "longitude_deg") { signal.minimum = -180.0; signal.maximum = 180.0; }
            else if (name == "heading_deg_true_north") { signal.minimum = 0.0; signal.maximum = 359.999999999; }
            else if (name == "altitude_agl_m" || name == "airspeed_mps") signal.minimum = 0.0;
            else if (name == "fuel_remaining_percent") { signal.minimum = 0.0; signal.maximum = 100.0; }
            else if (name == "energy_state") { signal.minimum = 0.0; signal.maximum = 1.0; }
            input.signals.push_back(std::move(signal));
        }
        return input;
    }

    const auto add = [&](std::string name, double value, std::optional<double> minimum,
                         std::optional<double> maximum) {
        SignalObservation signal;
        signal.signal_id = std::move(name);
        signal.availability = SignalAvailability::AVAILABLE;
        signal.validity = SignalValidity::VALID;
        signal.value = value;
        signal.observed_at_ms = state.timestamp_ms;
        signal.freshness_limit_ms = maximum_state_age_ms;
        signal.provenance = "validated AircraftState";
        signal.minimum = minimum;
        signal.maximum = maximum;
        input.signals.push_back(std::move(signal));
    };

    add("latitude_deg", state.position.latitude, -90.0, 90.0);
    add("longitude_deg", state.position.longitude, -180.0, 180.0);
    add("altitude_amsl_m", state.altitude_amsl, std::nullopt, std::nullopt);
    add("velocity_north_mps", state.velocity.north, std::nullopt, std::nullopt);
    add("velocity_east_mps", state.velocity.east, std::nullopt, std::nullopt);
    add("velocity_down_mps", state.velocity.down, std::nullopt, std::nullopt);
    add("heading_deg", state.heading, 0.0, 359.999999999);
    const auto add_optional = [&](const std::string& name, const std::optional<double>& value,
                                  std::optional<double> minimum, std::optional<double> maximum) {
        if (value) {
            add(name, *value, minimum, maximum);
            return;
        }
        SignalObservation signal;
        signal.signal_id = name;
        signal.availability = SignalAvailability::UNAVAILABLE;
        signal.validity = SignalValidity::UNKNOWN;
        signal.freshness_limit_ms = maximum_state_age_ms;
        signal.provenance = "validated AircraftState: optional value unavailable";
        input.signals.push_back(std::move(signal));
    };
    add_optional("pitch_deg", state.pitch, std::nullopt, std::nullopt);
    add_optional("roll_deg", state.roll, std::nullopt, std::nullopt);
    add_optional("altitude_agl_m", state.altitude_agl, 0.0, std::nullopt);
    add_optional("airspeed_mps", state.airspeed, 0.0, std::nullopt);
    add_optional("fuel_remaining_percent", state.fuel_remaining_percent, 0.0, 100.0);
    add_optional("energy_state", state.energy_state, 0.0, 1.0);
    return input;
}

void FaultRecoveryMonitor::append_history(RecoveryEvent event) {
    if (history_.size() == kMaxRecoveryEvents) {
        history_.erase(history_.begin());
        ++dropped_history_records_;
        history_truncated_ = true;
    }
    history_.push_back(std::move(event));
}

void FaultRecoveryMonitor::update_fault(
    FaultCategory category,
    const std::string& component,
    std::uint64_t now_ms,
    Severity severity,
    std::string description
) {
    const std::string key = fault_key(category, component);
    auto found = faults_.find(key);
    if (found == faults_.end()) {
        std::ostringstream id;
        id << "L5F-" << std::setw(6) << std::setfill('0') << next_fault_number_++;
        Fault fault{id.str(), category, component, now_ms, severity, std::move(description), FaultStatus::ACTIVE};
        append_history({EventType::FAULT_DETECTED, now_ms, fault_event_detail(fault)});
        faults_.emplace(key, std::move(fault));
        return;
    }
    if (found->second.status == FaultStatus::RESOLVED) {
        found->second.status = FaultStatus::ACTIVE;
        found->second.detected_at_ms = now_ms;
        found->second.severity = severity;
        found->second.description = std::move(description);
        append_history({EventType::FAULT_DETECTED, now_ms, fault_event_detail(found->second)});
        return;
    }
    if (found->second.severity != severity || found->second.description != description) {
        found->second.severity = severity;
        found->second.description = std::move(description);
        append_history({EventType::FAULT_UPDATED, now_ms, fault_event_detail(found->second)});
        return;
    }
}

HealthAssessment FaultRecoveryMonitor::assess(
    const HealthInput& input,
    std::uint64_t now_ms,
    const std::vector<ControlRequest>& requests
) {
    std::set<std::string> observed_ids;
    std::set<std::string> actuator_ids;
    std::set<std::string> request_functions;
    std::set<std::string> current_fault_keys;
    HealthAssessment result;

    for (const auto& signal : input.signals) {
        if (signal.signal_id.empty() || !observed_ids.insert(signal.signal_id).second) {
            throw std::invalid_argument("Signal identifiers must be unique and non-empty");
        }
        if (signal.minimum && !std::isfinite(*signal.minimum)) {
            throw std::invalid_argument("Signal minimum must be finite");
        }
        if (signal.maximum && !std::isfinite(*signal.maximum)) {
            throw std::invalid_argument("Signal maximum must be finite");
        }
        if (signal.minimum && signal.maximum && *signal.minimum > *signal.maximum) {
            throw std::invalid_argument("Signal minimum cannot exceed maximum");
        }
    }
    for (const auto& actuator : input.actuators) {
        if (actuator.actuator_id.empty() || actuator.control_function.empty() ||
            !actuator_ids.insert(actuator.actuator_id).second) {
            throw std::invalid_argument("Actuator identifiers and control functions must be unique and non-empty");
        }
        if (!std::isfinite(actuator.minimum_command) || !std::isfinite(actuator.maximum_command) ||
            actuator.minimum_command < -1.0 || actuator.maximum_command > 1.0 ||
            actuator.minimum_command > actuator.maximum_command) {
            throw std::invalid_argument("Actuator command limits must be finite, ordered, and within [-1, 1]");
        }
        if (actuator.effectiveness &&
            (!std::isfinite(*actuator.effectiveness) ||
             *actuator.effectiveness < 0.0 || *actuator.effectiveness > 1.0)) {
            throw std::invalid_argument("Actuator effectiveness must be in [0, 1]");
        }
    }
    for (const auto& request : requests) {
        if (request.control_function.empty() || !request_functions.insert(request.control_function).second) {
            throw std::invalid_argument("Control requests must have unique, non-empty functions");
        }
        if (!std::isfinite(request.requested_effort)) {
            throw std::invalid_argument("Requested control effort must be finite");
        }
    }

    result.evidence_complete = !input.signals.empty();
    result.evidence_classified = !input.signals.empty();
    result.recovery_established = !input.signals.empty();
    if (input.signals.empty()) {
        result.unresolved_conditions.push_back("No health evidence was supplied");
    }

    const auto mark_fault = [&](FaultCategory category, const std::string& component,
                                Severity severity, std::string description) {
        const auto key = fault_key(category, component);
        current_fault_keys.insert(key);
        update_fault(category, component, now_ms, severity, std::move(description));
    };

    for (const auto& definition : signal_registry()) {
        if (!observed_ids.contains(definition.signal_id)) {
            result.sensor_health.push_back({
                definition.signal_id, HealthStatus::MISSING, SignalAvailability::UNAVAILABLE,
                SignalValidity::UNKNOWN, std::nullopt, 0, 0, {},
                definition.required ? "Required signal is missing" : "Optional warning signal is missing"
            });
            if (definition.required) {
                result.evidence_complete = false;
                result.recovery_established = false;
                result.unresolved_conditions.push_back(
                    definition.signal_id + ": required signal is missing");
            } else {
                result.unresolved_conditions.push_back(
                    definition.signal_id + ": optional warning signal is missing");
            }
            result.evidence_classified =
                result.evidence_classified &&
                definition.criticality != SignalCriticality::UNCLASSIFIED;
            if (definition.criticality == SignalCriticality::CRITICAL ||
                definition.criticality == SignalCriticality::UNCLASSIFIED) {
                result.recovery_established = false;
            }
            const auto severity = definition.criticality == SignalCriticality::UNCLASSIFIED
                ? Severity::UNCLASSIFIED
                : definition.criticality == SignalCriticality::CRITICAL
                    ? Severity::CRITICAL : Severity::WARNING;
            mark_fault(FaultCategory::SENSOR_MISSING, definition.signal_id, severity,
                       definition.required
                           ? "Required sensor signal is missing"
                           : "Optional warning sensor signal is missing");
        }
    }
    for (const auto& signal : input.signals) {
        const auto* definition = find_signal_definition(signal.signal_id);
        const auto criticality = definition
            ? definition->criticality : SignalCriticality::UNCLASSIFIED;
        const auto severity = criticality == SignalCriticality::CRITICAL
            ? Severity::CRITICAL
            : criticality == SignalCriticality::WARNING
                ? Severity::WARNING : Severity::UNCLASSIFIED;
        SignalHealthStatus health{
            signal.signal_id,
            HealthStatus::UNKNOWN,
            signal.availability,
            signal.validity,
            signal.value,
            signal.observed_at_ms,
            signal.freshness_limit_ms,
            signal.provenance,
            signal.unavailable_reason
        };
        if (signal.availability == SignalAvailability::UNKNOWN) {
            health.status = HealthStatus::UNKNOWN;
            result.sensor_health.push_back(std::move(health));
            result.evidence_complete = false;
            result.recovery_established = false;
            result.unresolved_conditions.push_back(signal.signal_id + ": availability is unknown");
            mark_fault(FaultCategory::SENSOR_MISSING, signal.signal_id, severity,
                       "Signal availability is unknown");
            continue;
        }
        if (signal.availability == SignalAvailability::NOT_APPLICABLE) {
            health.status = HealthStatus::NOT_APPLICABLE;
            result.sensor_health.push_back(std::move(health));
            result.unavailable_signals.push_back(signal.signal_id);
            if (definition && definition->required) {
                result.evidence_complete = false;
                result.recovery_established = false;
                result.unresolved_conditions.push_back(
                    signal.signal_id + ": required signal is not applicable");
                mark_fault(FaultCategory::SENSOR_MISSING, signal.signal_id, severity,
                           "Required sensor signal is not applicable");
            }
            continue;
        }
        if (signal.availability == SignalAvailability::UNAVAILABLE) {
            health.status = HealthStatus::UNAVAILABLE;
            result.sensor_health.push_back(std::move(health));
            result.unavailable_signals.push_back(signal.signal_id);
            if (!signal.unavailable_reason.empty()) {
                result.unresolved_conditions.push_back(
                    signal.signal_id + ": " + signal.unavailable_reason);
            }
            if (definition && definition->required) {
                result.evidence_complete = false;
                result.recovery_established = false;
                result.unresolved_conditions.push_back(
                    signal.signal_id + ": required signal is unavailable");
                mark_fault(FaultCategory::SENSOR_MISSING, signal.signal_id, severity,
                           signal.unavailable_reason.empty()
                               ? "Required sensor signal is explicitly unavailable"
                               : signal.unavailable_reason);
            } else if (definition && definition->criticality == SignalCriticality::WARNING) {
                result.unresolved_conditions.push_back(
                    signal.signal_id + ": optional warning signal is unavailable");
                mark_fault(FaultCategory::SENSOR_MISSING, signal.signal_id, Severity::WARNING,
                           signal.unavailable_reason.empty()
                               ? "Optional warning sensor signal is unavailable"
                               : signal.unavailable_reason);
            }
            continue;
        }
        if (signal.validity == SignalValidity::INVALID) {
            health.status = HealthStatus::INVALID;
            result.sensor_health.push_back(std::move(health));
            result.recovery_established = false;
            result.evidence_complete = false;
            result.unresolved_conditions.push_back(
                signal.signal_id + ": invalid or non-finite measurement");
            mark_fault(FaultCategory::SENSOR_INVALID, signal.signal_id, severity,
                       "Sensor measurement is marked invalid");
            continue;
        }
        if (signal.validity == SignalValidity::UNKNOWN) {
            health.status = HealthStatus::UNKNOWN;
            result.sensor_health.push_back(std::move(health));
            result.recovery_established = false;
            result.evidence_complete = false;
            result.unresolved_conditions.push_back(signal.signal_id + ": validity is unknown");
            mark_fault(FaultCategory::SENSOR_INVALID, signal.signal_id, severity,
                       "Sensor validity is unknown");
            continue;
        }
        if (!signal.value || !std::isfinite(*signal.value)) {
            health.status = HealthStatus::INVALID;
            result.sensor_health.push_back(std::move(health));
            result.recovery_established = false;
            result.evidence_complete = false;
            result.unresolved_conditions.push_back(
                signal.signal_id + ": valid measurement is missing or non-finite");
            mark_fault(FaultCategory::SENSOR_INVALID, signal.signal_id, severity,
                       "Valid sensor measurement is missing or non-finite");
            continue;
        }
        if (!fresh(signal.observed_at_ms, signal.freshness_limit_ms, now_ms)) {
            health.status = HealthStatus::STALE;
            result.sensor_health.push_back(std::move(health));
            result.recovery_established = false;
            result.evidence_complete = false;
            result.unresolved_conditions.push_back(signal.signal_id + ": telemetry is stale");
            mark_fault(FaultCategory::TELEMETRY_STALE, signal.signal_id, severity,
                       "Sensor telemetry is missing a timestamp, future-dated, or stale");
            continue;
        }
        if (!in_range(*signal.value, signal)) {
            health.status = HealthStatus::OUT_OF_RANGE;
            result.sensor_health.push_back(std::move(health));
            result.recovery_established = false;
            result.evidence_complete = false;
            result.unresolved_conditions.push_back(signal.signal_id + ": measurement is out of range");
            mark_fault(FaultCategory::SENSOR_OUT_OF_RANGE, signal.signal_id, severity,
                       "Sensor measurement is outside its configured range");
            continue;
        }
        if (criticality == SignalCriticality::UNCLASSIFIED) {
            health.status = HealthStatus::UNCLASSIFIED;
            result.evidence_classified = false;
            result.recovery_established = false;
            result.unresolved_conditions.push_back(
                signal.signal_id + ": criticality is UNCLASSIFIED; signal is not approved for assessment");
            result.sensor_health.push_back(std::move(health));
            mark_fault(FaultCategory::SIGNAL_UNCLASSIFIED, signal.signal_id,
                       Severity::UNCLASSIFIED,
                       "Signal has no approved registry criticality");
            continue;
        }
        health.status = criticality == SignalCriticality::WARNING
            ? HealthStatus::OBSERVED : HealthStatus::HEALTHY;
        result.sensor_health.push_back(std::move(health));
    }

    std::set<std::string> requested_functions;
    for (const auto& request : requests) requested_functions.insert(request.control_function);
    for (const auto& actuator : input.actuators) {
        ActuatorHealthStatus health{
            actuator.actuator_id,
            actuator.control_function,
            HealthStatus::HEALTHY,
            actuator.health_availability,
            actuator.effectiveness,
            actuator.observed_at_ms,
            actuator.freshness_limit_ms,
            actuator.provenance
        };
        if (actuator.health_availability != SignalAvailability::AVAILABLE) {
            health.status = HealthStatus::UNAVAILABLE;
            result.actuator_health.push_back(std::move(health));
            result.unavailable_signals.push_back("actuator:" + actuator.actuator_id);
            result.recovery_established = false;
            result.evidence_complete = false;
            mark_fault(FaultCategory::ACTUATOR_FEEDBACK_UNAVAILABLE, actuator.actuator_id,
                       Severity::WARNING,
                       "Trustworthy actuator health feedback is unavailable");
            continue;
        }
        const bool required = requested_functions.contains(actuator.control_function);
        const auto severity = required ? Severity::CRITICAL : Severity::WARNING;
        if (!fresh(actuator.observed_at_ms, actuator.freshness_limit_ms, now_ms)) {
            health.status = HealthStatus::STALE;
            result.actuator_health.push_back(std::move(health));
            result.recovery_established = false;
            result.evidence_complete = false;
            mark_fault(FaultCategory::ACTUATOR_FEEDBACK_STALE, actuator.actuator_id, severity,
                       "Actuator health observation is missing a timestamp, future-dated, or stale");
            continue;
        }
        if (!actuator.effectiveness) {
            health.status = HealthStatus::UNAVAILABLE;
            result.actuator_health.push_back(std::move(health));
            result.unavailable_signals.push_back("actuator:" + actuator.actuator_id);
            result.recovery_established = false;
            result.evidence_complete = false;
            mark_fault(FaultCategory::ACTUATOR_FEEDBACK_UNAVAILABLE, actuator.actuator_id,
                       Severity::WARNING,
                       "Trustworthy measured actuator effectiveness is unavailable");
            continue;
        }
        if (*actuator.effectiveness == 0.0) {
            health.status = HealthStatus::FAILED;
            result.actuator_health.push_back(std::move(health));
            mark_fault(FaultCategory::ACTUATOR_FAILURE, actuator.actuator_id, Severity::CRITICAL,
                       "Simulated actuator has zero control effectiveness");
        } else if (*actuator.effectiveness < 1.0) {
            health.status = HealthStatus::DEGRADED;
            result.actuator_health.push_back(std::move(health));
            mark_fault(FaultCategory::ACTUATOR_DEGRADATION, actuator.actuator_id,
                       Severity::WARNING,
                       "Simulated actuator control effectiveness is degraded");
        } else {
            result.actuator_health.push_back(std::move(health));
        }
    }

    for (const auto& request : requests) {
        auto allocation = allocate(request.control_function, request.requested_effort,
                                   input.actuators, now_ms);
        if (!allocation.objective_achievable) {
            result.all_objectives_achievable = false;
            result.recovery_established = false;
            result.unresolved_conditions.push_back(
                request.control_function + ": " + allocation.explanation);
            mark_fault(FaultCategory::CONTROL_EFFECTIVENESS_LOSS, request.control_function,
                       Severity::CRITICAL,
                       "Requested control objective cannot be achieved with fresh healthy actuators");
        }
        result.allocations.push_back(std::move(allocation));
    }

    for (auto& [key, fault] : faults_) {
        if (fault.status == FaultStatus::ACTIVE && !current_fault_keys.contains(key)) {
            fault.status = FaultStatus::RESOLVED;
            append_history({EventType::FAULT_RESOLVED, now_ms, fault_event_detail(fault)});
        }
        if (fault.status == FaultStatus::ACTIVE) result.faults.push_back(fault);
    }

    const bool has_critical = std::any_of(result.faults.begin(), result.faults.end(),
        [](const Fault& fault) { return fault.severity == Severity::CRITICAL; });
    const bool has_warning = std::any_of(result.faults.begin(), result.faults.end(),
        [](const Fault& fault) { return fault.severity == Severity::WARNING; });
    const bool has_unclassified = std::any_of(result.faults.begin(), result.faults.end(),
        [](const Fault& fault) { return fault.severity == Severity::UNCLASSIFIED; });
    if (!result.all_objectives_achievable) {
        result.state = OperatingState::RECOVERY_UNAVAILABLE;
        result.recovery_established = false;
        result.recovery_decision =
            "Recovery unavailable: at least one requested control objective is infeasible";
    } else if (has_critical) {
        result.recovery_established = false;
        result.state = OperatingState::CRITICAL;
        result.recovery_decision =
            "Critical fault remains active; safe recovery is not established";
    } else if (!result.evidence_complete || !result.evidence_classified ||
               !result.recovery_established || has_unclassified) {
        result.recovery_established = false;
        result.state = OperatingState::DEGRADED;
        result.recovery_decision =
            "Current recovery is not established because evidence is incomplete, unreliable, or unclassified";
    } else if (has_warning) {
        result.state = OperatingState::DEGRADED;
        result.recovery_decision = "Operating degraded; requested control objectives remain feasible";
    } else {
        result.state = OperatingState::NORMAL;
        result.recovery_decision = "Normal operation; no active faults detected";
    }

    for (const auto& allocation : result.allocations) {
        for (const auto& command : allocation.commands) {
            const std::string key = allocation.control_function + ":" + command.actuator_id;
            const auto previous = previous_commands_.find(key);
            if (previous == previous_commands_.end() ||
                std::abs(previous->second - command.command) > kEffectivenessTolerance) {
                append_history({EventType::ALLOCATION_CHANGED, now_ms,
                    key + " command=" + std::to_string(command.command)});
                previous_commands_[key] = command.command;
            }
        }
    }
    append_history({EventType::ASSESSMENT, now_ms,
                        std::string(to_string(result.state)) + ": " + result.recovery_decision});
    append_history({EventType::RECOVERY_DECISION, now_ms, result.recovery_decision});
    if (has_assessed_ && result.state != previous_state_) {
        append_history({EventType::STATE_TRANSITION, now_ms,
            std::string(to_string(previous_state_)) + " -> " + to_string(result.state)});
    }
    previous_state_ = result.state;
    has_assessed_ = true;
    return result;
}

const std::vector<RecoveryEvent>& FaultRecoveryMonitor::history() const noexcept {
    return history_;
}

std::uint64_t FaultRecoveryMonitor::dropped_history_records() const noexcept {
    return dropped_history_records_;
}

bool FaultRecoveryMonitor::history_truncated() const noexcept {
    return history_truncated_;
}

const char* to_string(FaultCategory value) noexcept {
    switch (value) {
    case FaultCategory::SENSOR_MISSING: return "SENSOR_MISSING";
    case FaultCategory::TELEMETRY_STALE: return "TELEMETRY_STALE";
    case FaultCategory::SENSOR_INVALID: return "SENSOR_INVALID";
    case FaultCategory::SENSOR_OUT_OF_RANGE: return "SENSOR_OUT_OF_RANGE";
    case FaultCategory::SIGNAL_UNCLASSIFIED: return "SIGNAL_UNCLASSIFIED";
    case FaultCategory::ACTUATOR_FEEDBACK_UNAVAILABLE: return "ACTUATOR_FEEDBACK_UNAVAILABLE";
    case FaultCategory::ACTUATOR_FEEDBACK_STALE: return "ACTUATOR_FEEDBACK_STALE";
    case FaultCategory::ACTUATOR_DEGRADATION: return "ACTUATOR_DEGRADATION";
    case FaultCategory::ACTUATOR_FAILURE: return "ACTUATOR_FAILURE";
    case FaultCategory::CONTROL_EFFECTIVENESS_LOSS: return "CONTROL_EFFECTIVENESS_LOSS";
    }
    return "UNKNOWN";
}

const char* to_string(Severity value) noexcept {
    switch (value) {
    case Severity::INFO: return "INFO";
    case Severity::WARNING: return "WARNING";
    case Severity::CRITICAL: return "CRITICAL";
    case Severity::UNCLASSIFIED: return "UNCLASSIFIED";
    }
    return "UNKNOWN";
}

const char* to_string(SignalCriticality value) noexcept {
    switch (value) {
    case SignalCriticality::WARNING: return "WARNING";
    case SignalCriticality::CRITICAL: return "CRITICAL";
    case SignalCriticality::UNCLASSIFIED: return "UNCLASSIFIED";
    }
    return "UNKNOWN";
}

const char* to_string(FaultStatus value) noexcept {
    switch (value) {
    case FaultStatus::ACTIVE: return "ACTIVE";
    case FaultStatus::RESOLVED: return "RESOLVED";
    }
    return "UNKNOWN";
}

const char* to_string(OperatingState value) noexcept {
    switch (value) {
    case OperatingState::NORMAL: return "NORMAL";
    case OperatingState::DEGRADED: return "DEGRADED";
    case OperatingState::CRITICAL: return "CRITICAL";
    case OperatingState::RECOVERY_UNAVAILABLE: return "RECOVERY_UNAVAILABLE";
    }
    return "UNKNOWN";
}

const char* to_string(EventType value) noexcept {
    switch (value) {
    case EventType::FAULT_DETECTED: return "FAULT_DETECTED";
    case EventType::FAULT_UPDATED: return "FAULT_UPDATED";
    case EventType::FAULT_RESOLVED: return "FAULT_RESOLVED";
    case EventType::ASSESSMENT: return "ASSESSMENT";
    case EventType::ALLOCATION_CHANGED: return "ALLOCATION_CHANGED";
    case EventType::RECOVERY_DECISION: return "RECOVERY_DECISION";
    case EventType::STATE_TRANSITION: return "STATE_TRANSITION";
    }
    return "UNKNOWN";
}

const char* to_string(MappingApprovalStatus value) noexcept {
    switch (value) {
    case MappingApprovalStatus::APPROVED: return "APPROVED";
    case MappingApprovalStatus::PENDING_OWNER_REVIEW: return "PENDING_OWNER_REVIEW";
    }
    return "UNKNOWN";
}

} // namespace cfr_validator::layer5
