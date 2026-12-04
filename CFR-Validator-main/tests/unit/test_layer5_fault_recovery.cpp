#include "cfr_validator/layer5/fault_recovery.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <utility>

using namespace cfr_validator;
using namespace cfr_validator::layer5;

namespace {

template <typename T>
concept HasCallerCriticalityOverride = requires(T value) {
    value.criticality;
};

static_assert(!HasCallerCriticalityOverride<SignalObservation>);

SignalObservation valid_signal(
    std::string id,
    double value,
    std::uint64_t observed_at_ms = 1000
) {
    SignalObservation signal;
    signal.signal_id = std::move(id);
    signal.availability = SignalAvailability::AVAILABLE;
    signal.validity = SignalValidity::VALID;
    signal.value = value;
    signal.observed_at_ms = observed_at_ms;
    signal.freshness_limit_ms = 100;
    signal.provenance = "synthetic-test";
    if (signal.signal_id == "latitude_deg") {
        signal.minimum = -90.0;
        signal.maximum = 90.0;
    } else if (signal.signal_id == "longitude_deg") {
        signal.minimum = -180.0;
        signal.maximum = 180.0;
    } else if (signal.signal_id == "heading_deg_true_north") {
        signal.minimum = 0.0;
        signal.maximum = 359.999999999;
    }
    return signal;
}

ActuatorObservation actuator(
    std::string id,
    double effectiveness = 1.0,
    std::uint64_t observed_at_ms = 1000
) {
    ActuatorObservation value;
    value.actuator_id = std::move(id);
    value.control_function = "roll";
    value.health_availability = SignalAvailability::AVAILABLE;
    value.effectiveness = effectiveness;
    value.observed_at_ms = observed_at_ms;
    value.freshness_limit_ms = 100;
    value.provenance = "simulated-actuator";
    return value;
}

HealthInput complete_input() {
    HealthInput input;
    for (const auto& definition : signal_registry()) {
        double value = 0.0;
        if (definition.signal_id == "latitude_deg") value = 37.0;
        if (definition.signal_id == "longitude_deg") value = -122.0;
        if (definition.signal_id == "altitude_amsl_m") value = 100.0;
        if (definition.signal_id == "heading_deg_true_north" ||
            definition.signal_id == "heading_deg") value = 90.0;
        if (definition.signal_id == "altitude_agl_m") value = 60.0;
        if (definition.signal_id == "airspeed_mps") value = 20.0;
        if (definition.signal_id == "fuel_remaining_percent") value = 80.0;
        if (definition.signal_id == "energy_state") value = 0.9;
        input.signals.push_back(valid_signal(definition.signal_id, value));
    }
    input.actuators = {actuator("left"), actuator("right")};
    return input;
}

const SignalHealthStatus* find_signal_health(
    const HealthAssessment& assessment,
    const std::string& signal_id
) {
    const auto found = std::find_if(assessment.sensor_health.begin(), assessment.sensor_health.end(),
        [&](const SignalHealthStatus& status) { return status.signal_id == signal_id; });
    return found == assessment.sensor_health.end() ? nullptr : &*found;
}

const Fault* find_fault(const HealthAssessment& assessment, FaultCategory category) {
    const auto found = std::find_if(
        assessment.faults.begin(), assessment.faults.end(),
        [category](const Fault& fault) { return fault.category == category; });
    return found == assessment.faults.end() ? nullptr : &*found;
}

} // namespace

TEST(Layer5FaultRecovery, EmptyInputCannotAppearHealthy) {
    FaultRecoveryMonitor monitor;
    const auto result = monitor.assess({}, 1000);

    EXPECT_NE(result.state, OperatingState::NORMAL);
    EXPECT_FALSE(result.recovery_established);
    EXPECT_FALSE(result.evidence_complete);
    EXPECT_NE(find_fault(result, FaultCategory::SENSOR_MISSING), nullptr);
}

TEST(Layer5FaultRecovery, RegistryActivatesAllApprovedCriticalityMappings) {
    const std::map<std::string, std::pair<bool, SignalCriticality>> approved{
        {"latitude_deg", {true, SignalCriticality::CRITICAL}},
        {"longitude_deg", {true, SignalCriticality::CRITICAL}},
        {"altitude_amsl_m", {true, SignalCriticality::CRITICAL}},
        {"velocity_north_mps", {true, SignalCriticality::CRITICAL}},
        {"velocity_east_mps", {true, SignalCriticality::CRITICAL}},
        {"velocity_down_mps", {true, SignalCriticality::CRITICAL}},
        {"heading_deg_true_north", {true, SignalCriticality::CRITICAL}},
        {"heading_deg", {false, SignalCriticality::WARNING}},
        {"pitch_deg", {false, SignalCriticality::WARNING}},
        {"roll_deg", {false, SignalCriticality::WARNING}},
        {"altitude_agl_m", {false, SignalCriticality::WARNING}},
        {"airspeed_mps", {false, SignalCriticality::WARNING}},
        {"fuel_remaining_percent", {false, SignalCriticality::WARNING}},
        {"energy_state", {false, SignalCriticality::WARNING}}
    };
    ASSERT_FALSE(signal_registry().empty());
    std::set<std::string> registered_ids;
    std::size_t critical_count = 0;
    std::size_t warning_count = 0;
    for (const auto& definition : signal_registry()) {
        EXPECT_FALSE(definition.signal_id.empty());
        EXPECT_TRUE(registered_ids.insert(definition.signal_id).second);
        EXPECT_FALSE(definition.validity_semantics.empty());
        EXPECT_FALSE(definition.missing_behavior.empty());
        EXPECT_FALSE(definition.stale_behavior.empty());
        EXPECT_FALSE(definition.rationale.empty());
        ASSERT_TRUE(approved.contains(definition.signal_id)) << definition.signal_id;
        EXPECT_EQ(definition.required, approved.at(definition.signal_id).first);
        EXPECT_EQ(definition.criticality, approved.at(definition.signal_id).second);
        EXPECT_EQ(definition.proposed_criticality, definition.criticality);
        EXPECT_EQ(definition.mapping_approval, MappingApprovalStatus::APPROVED);
        if (definition.required) {
            EXPECT_EQ(definition.criticality, SignalCriticality::CRITICAL);
        } else {
            EXPECT_EQ(definition.criticality, SignalCriticality::WARNING);
        }
        critical_count += definition.criticality == SignalCriticality::CRITICAL;
        warning_count += definition.criticality == SignalCriticality::WARNING;
    }
    EXPECT_EQ(registered_ids.size(), 14U);
    EXPECT_EQ(critical_count, 7U);
    EXPECT_EQ(warning_count, 7U);

    const auto result = FaultRecoveryMonitor{}.assess(complete_input(), 1000);
    EXPECT_EQ(result.state, OperatingState::NORMAL);
    EXPECT_TRUE(result.recovery_established);
    EXPECT_TRUE(result.evidence_classified);
    EXPECT_EQ(result.sensor_health.front().status, HealthStatus::HEALTHY);
    const auto* fuel_status = find_signal_health(result, "fuel_remaining_percent");
    ASSERT_NE(fuel_status, nullptr);
    EXPECT_EQ(fuel_status->status, HealthStatus::OBSERVED);
    ASSERT_TRUE(fuel_status->value.has_value());
    EXPECT_DOUBLE_EQ(*fuel_status->value, 80.0);
}

TEST(Layer5FaultRecovery, ScalarAllocationRemainsDeterministicAndSimulationOnly) {
    auto input = complete_input();
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000, {{"roll", 0.8}});
    const auto repeated = FaultRecoveryMonitor{}.assess(input, 1000, {{"roll", 0.8}});

    EXPECT_TRUE(result.simulation_only);
    ASSERT_EQ(result.allocations.size(), 1U);
    ASSERT_EQ(repeated.allocations.size(), 1U);
    EXPECT_TRUE(result.all_objectives_achievable);
    EXPECT_DOUBLE_EQ(result.allocations[0].commands[0].command, 0.4);
    EXPECT_DOUBLE_EQ(result.allocations[0].commands[1].command, 0.4);
    EXPECT_DOUBLE_EQ(repeated.allocations[0].achieved_effort,
                     result.allocations[0].achieved_effort);
}

TEST(Layer5FaultRecovery, MissingRegisteredRequiredSignalIsReported) {
    auto input = complete_input();
    input.signals.erase(input.signals.begin());
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000);

    ASSERT_NE(find_fault(result, FaultCategory::SENSOR_MISSING), nullptr);
    EXPECT_EQ(find_fault(result, FaultCategory::SENSOR_MISSING)->component, "latitude_deg");
    EXPECT_EQ(find_fault(result, FaultCategory::SENSOR_MISSING)->severity, Severity::CRITICAL);
    EXPECT_EQ(result.state, OperatingState::CRITICAL);
    EXPECT_FALSE(result.evidence_complete);
    EXPECT_FALSE(result.recovery_established);
}

TEST(Layer5FaultRecovery, EveryCriticalSignalMustBePresent) {
    for (const auto& definition : signal_registry()) {
        if (definition.criticality != SignalCriticality::CRITICAL) continue;

        auto input = complete_input();
        input.signals.erase(std::remove_if(input.signals.begin(), input.signals.end(),
            [&](const SignalObservation& signal) {
                return signal.signal_id == definition.signal_id;
            }), input.signals.end());
        const auto result = FaultRecoveryMonitor{}.assess(input, 1000);
        const auto* status = find_signal_health(result, definition.signal_id);
        const auto* fault = find_fault(result, FaultCategory::SENSOR_MISSING);

        ASSERT_NE(status, nullptr) << definition.signal_id;
        EXPECT_EQ(status->status, HealthStatus::MISSING) << definition.signal_id;
        ASSERT_NE(fault, nullptr) << definition.signal_id;
        EXPECT_EQ(fault->component, definition.signal_id);
        EXPECT_EQ(fault->severity, Severity::CRITICAL);
        EXPECT_EQ(result.state, OperatingState::CRITICAL);
        EXPECT_FALSE(result.recovery_established);
    }
}

TEST(Layer5FaultRecovery, EveryCriticalSignalMustBeFresh) {
    for (const auto& definition : signal_registry()) {
        if (definition.criticality != SignalCriticality::CRITICAL) continue;

        auto input = complete_input();
        auto signal = std::find_if(input.signals.begin(), input.signals.end(),
            [&](const SignalObservation& observed) {
                return observed.signal_id == definition.signal_id;
            });
        ASSERT_NE(signal, input.signals.end());
        signal->observed_at_ms = 800;
        const auto result = FaultRecoveryMonitor{}.assess(input, 1000);
        const auto* status = find_signal_health(result, definition.signal_id);
        const auto* fault = find_fault(result, FaultCategory::TELEMETRY_STALE);

        ASSERT_NE(status, nullptr) << definition.signal_id;
        EXPECT_EQ(status->status, HealthStatus::STALE) << definition.signal_id;
        ASSERT_NE(fault, nullptr) << definition.signal_id;
        EXPECT_EQ(fault->component, definition.signal_id);
        EXPECT_EQ(fault->severity, Severity::CRITICAL);
        EXPECT_EQ(result.state, OperatingState::CRITICAL);
        EXPECT_FALSE(result.recovery_established);
    }
}

TEST(Layer5FaultRecovery, EveryCriticalSignalMustBeValid) {
    for (const auto& definition : signal_registry()) {
        if (definition.criticality != SignalCriticality::CRITICAL) continue;

        auto input = complete_input();
        auto signal = std::find_if(input.signals.begin(), input.signals.end(),
            [&](const SignalObservation& observed) {
                return observed.signal_id == definition.signal_id;
            });
        ASSERT_NE(signal, input.signals.end());
        signal->validity = SignalValidity::INVALID;
        const auto result = FaultRecoveryMonitor{}.assess(input, 1000);
        const auto* status = find_signal_health(result, definition.signal_id);
        const auto* fault = find_fault(result, FaultCategory::SENSOR_INVALID);

        ASSERT_NE(status, nullptr) << definition.signal_id;
        EXPECT_EQ(status->status, HealthStatus::INVALID) << definition.signal_id;
        ASSERT_NE(fault, nullptr) << definition.signal_id;
        EXPECT_EQ(fault->component, definition.signal_id);
        EXPECT_EQ(fault->severity, Severity::CRITICAL);
        EXPECT_EQ(result.state, OperatingState::CRITICAL);
        EXPECT_FALSE(result.recovery_established);
    }
}

TEST(Layer5FaultRecovery, EveryCriticalSignalPreservesUnavailableStatus) {
    for (const auto& definition : signal_registry()) {
        if (definition.criticality != SignalCriticality::CRITICAL) continue;

        auto input = complete_input();
        auto signal = std::find_if(input.signals.begin(), input.signals.end(),
            [&](const SignalObservation& observed) {
                return observed.signal_id == definition.signal_id;
            });
        ASSERT_NE(signal, input.signals.end());
        signal->availability = SignalAvailability::UNAVAILABLE;
        signal->validity = SignalValidity::UNKNOWN;
        signal->value.reset();
        const auto result = FaultRecoveryMonitor{}.assess(input, 1000);
        const auto* status = find_signal_health(result, definition.signal_id);
        const auto* fault = find_fault(result, FaultCategory::SENSOR_MISSING);

        ASSERT_NE(status, nullptr) << definition.signal_id;
        EXPECT_EQ(status->status, HealthStatus::UNAVAILABLE) << definition.signal_id;
        ASSERT_NE(fault, nullptr) << definition.signal_id;
        EXPECT_EQ(fault->component, definition.signal_id);
        EXPECT_EQ(fault->severity, Severity::CRITICAL);
        EXPECT_EQ(result.state, OperatingState::CRITICAL);
        EXPECT_FALSE(result.recovery_established);
    }
}

TEST(Layer5FaultRecovery, MissingOptionalWarningSignalsRemainWarnings) {
    for (const auto& definition : signal_registry()) {
        if (definition.criticality != SignalCriticality::WARNING) continue;

        auto input = complete_input();
        input.signals.erase(std::remove_if(input.signals.begin(), input.signals.end(),
            [&](const SignalObservation& signal) {
                return signal.signal_id == definition.signal_id;
            }), input.signals.end());
        const auto result = FaultRecoveryMonitor{}.assess(input, 1000);
        const auto* status = find_signal_health(result, definition.signal_id);
        const auto* fault = find_fault(result, FaultCategory::SENSOR_MISSING);

        ASSERT_NE(status, nullptr) << definition.signal_id;
        EXPECT_EQ(status->status, HealthStatus::MISSING) << definition.signal_id;
        ASSERT_NE(fault, nullptr) << definition.signal_id;
        EXPECT_EQ(fault->component, definition.signal_id);
        EXPECT_EQ(fault->severity, Severity::WARNING);
        EXPECT_EQ(result.state, OperatingState::DEGRADED);
        EXPECT_TRUE(result.evidence_complete);
    }
}

TEST(Layer5FaultRecovery, OptionalWarningEvidenceQualityRemainsWarningLevel) {
    for (const auto& definition : signal_registry()) {
        if (definition.criticality != SignalCriticality::WARNING) continue;

        for (const auto [condition, expected_status] : {
                 std::pair{SignalValidity::VALID, HealthStatus::STALE},
                 std::pair{SignalValidity::INVALID, HealthStatus::INVALID}}) {
            auto input = complete_input();
            auto signal = std::find_if(input.signals.begin(), input.signals.end(),
                [&](const SignalObservation& observed) {
                    return observed.signal_id == definition.signal_id;
                });
            ASSERT_NE(signal, input.signals.end());
            signal->validity = condition;
            if (expected_status == HealthStatus::STALE) signal->observed_at_ms = 800;
            const auto result = FaultRecoveryMonitor{}.assess(input, 1000);
            const auto* status = find_signal_health(result, definition.signal_id);
            const auto category = expected_status == HealthStatus::STALE
                ? FaultCategory::TELEMETRY_STALE : FaultCategory::SENSOR_INVALID;
            const auto* fault = find_fault(result, category);

            ASSERT_NE(status, nullptr) << definition.signal_id;
            EXPECT_EQ(status->status, expected_status) << definition.signal_id;
            ASSERT_NE(fault, nullptr) << definition.signal_id;
            EXPECT_EQ(fault->component, definition.signal_id);
            EXPECT_EQ(fault->severity, Severity::WARNING);
            EXPECT_EQ(result.state, OperatingState::DEGRADED);
        }

        auto unavailable_input = complete_input();
        auto unavailable = std::find_if(unavailable_input.signals.begin(),
            unavailable_input.signals.end(), [&](const SignalObservation& observed) {
                return observed.signal_id == definition.signal_id;
            });
        ASSERT_NE(unavailable, unavailable_input.signals.end());
        unavailable->availability = SignalAvailability::UNAVAILABLE;
        unavailable->validity = SignalValidity::UNKNOWN;
        unavailable->value.reset();
        const auto unavailable_result = FaultRecoveryMonitor{}.assess(unavailable_input, 1000);
        const auto* unavailable_status = find_signal_health(
            unavailable_result, definition.signal_id);
        const auto* unavailable_fault = find_fault(
            unavailable_result, FaultCategory::SENSOR_MISSING);
        ASSERT_NE(unavailable_status, nullptr) << definition.signal_id;
        EXPECT_EQ(unavailable_status->status, HealthStatus::UNAVAILABLE);
        ASSERT_NE(unavailable_fault, nullptr) << definition.signal_id;
        EXPECT_EQ(unavailable_fault->component, definition.signal_id);
        EXPECT_EQ(unavailable_fault->severity, Severity::WARNING);
        EXPECT_EQ(unavailable_result.state, OperatingState::DEGRADED);
    }
}

TEST(Layer5FaultRecovery, CriticalRecoveryRequiresNewCurrentEvidence) {
    FaultRecoveryMonitor monitor;
    auto stale = complete_input();
    stale.signals.front().observed_at_ms = 800;
    const auto degraded = monitor.assess(stale, 1000);
    const auto recovered = monitor.assess(complete_input(), 1010);

    EXPECT_EQ(degraded.state, OperatingState::CRITICAL);
    EXPECT_FALSE(degraded.recovery_established);
    EXPECT_EQ(recovered.state, OperatingState::NORMAL);
    EXPECT_TRUE(recovered.recovery_established);
    EXPECT_TRUE(std::any_of(monitor.history().begin(), monitor.history().end(),
        [](const RecoveryEvent& event) {
            return event.type == EventType::STATE_TRANSITION &&
                event.detail.find("CRITICAL -> NORMAL") != std::string::npos;
        }));
    EXPECT_TRUE(std::any_of(monitor.history().begin(), monitor.history().end(),
        [](const RecoveryEvent& event) { return event.type == EventType::FAULT_RESOLVED; }));
}

TEST(Layer5FaultRecovery, NewCriticalEvidenceOverridesPreviouslyNormalAssessment) {
    FaultRecoveryMonitor monitor;
    const auto healthy = monitor.assess(complete_input(), 1000);
    auto invalid = complete_input();
    invalid.signals.front().validity = SignalValidity::INVALID;
    const auto faulted = monitor.assess(invalid, 1010);

    EXPECT_EQ(healthy.state, OperatingState::NORMAL);
    EXPECT_TRUE(healthy.recovery_established);
    EXPECT_EQ(faulted.state, OperatingState::CRITICAL);
    EXPECT_FALSE(faulted.recovery_established);
    EXPECT_NE(find_fault(faulted, FaultCategory::SENSOR_INVALID), nullptr);
}

TEST(Layer5FaultRecovery, StaleEvidenceCannotEstablishCurrentRecovery) {
    auto input = complete_input();
    input.signals.front().observed_at_ms = 800;
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000);

    EXPECT_EQ(result.state, OperatingState::CRITICAL);
    EXPECT_NE(find_fault(result, FaultCategory::TELEMETRY_STALE), nullptr);
    EXPECT_EQ(find_fault(result, FaultCategory::TELEMETRY_STALE)->severity, Severity::CRITICAL);
    EXPECT_EQ(result.sensor_health.front().status, HealthStatus::STALE);
    EXPECT_FALSE(result.recovery_established);
}

TEST(Layer5FaultRecovery, InvalidEvidenceIsRecordedWithReason) {
    auto input = complete_input();
    input.signals.front().validity = SignalValidity::INVALID;
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000);

    EXPECT_NE(find_fault(result, FaultCategory::SENSOR_INVALID), nullptr);
    EXPECT_EQ(result.sensor_health.front().status, HealthStatus::INVALID);
    EXPECT_FALSE(result.recovery_established);
    EXPECT_FALSE(result.unresolved_conditions.empty());
}

TEST(Layer5FaultRecovery, UnknownValidityRemainsDistinctFromInvalidMeasurement) {
    auto input = complete_input();
    input.signals.front().validity = SignalValidity::UNKNOWN;
    input.signals.front().value.reset();
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000);

    EXPECT_EQ(result.sensor_health.front().status, HealthStatus::UNKNOWN);
    EXPECT_EQ(result.sensor_health.front().validity, SignalValidity::UNKNOWN);
    EXPECT_FALSE(result.recovery_established);
}

TEST(Layer5FaultRecovery, OutOfRangeEvidenceIsRejected) {
    auto input = complete_input();
    input.signals.front().value = 91.0;
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000);

    EXPECT_NE(find_fault(result, FaultCategory::SENSOR_OUT_OF_RANGE), nullptr);
    EXPECT_EQ(result.sensor_health.front().status, HealthStatus::OUT_OF_RANGE);
    EXPECT_FALSE(result.recovery_established);
}

TEST(Layer5FaultRecovery, MixedQualityEvidenceRetainsPerSignalStatuses) {
    auto input = complete_input();
    input.signals[0].availability = SignalAvailability::UNAVAILABLE;
    input.signals[0].validity = SignalValidity::UNKNOWN;
    input.signals[1].observed_at_ms = 800;
    input.signals[2].validity = SignalValidity::INVALID;
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000);

    EXPECT_EQ(result.sensor_health[0].status, HealthStatus::UNAVAILABLE);
    EXPECT_EQ(result.sensor_health[1].status, HealthStatus::STALE);
    EXPECT_EQ(result.sensor_health[2].status, HealthStatus::INVALID);
    EXPECT_EQ(result.sensor_health[3].status, HealthStatus::HEALTHY);
    const auto* warning_status = find_signal_health(result, "heading_deg");
    ASSERT_NE(warning_status, nullptr);
    EXPECT_EQ(warning_status->status, HealthStatus::OBSERVED);
    EXPECT_FALSE(result.recovery_established);
}

TEST(Layer5FaultRecovery, UnregisteredSignalIsNotSilentlyHealthy) {
    HealthInput input;
    input.signals = {valid_signal("vendor_private_signal", 1.0)};
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000);

    const auto found = std::find_if(result.sensor_health.begin(), result.sensor_health.end(),
        [](const SignalHealthStatus& status) {
            return status.signal_id == "vendor_private_signal";
        });
    ASSERT_NE(found, result.sensor_health.end());
    EXPECT_EQ(found->status, HealthStatus::UNCLASSIFIED);
    EXPECT_NE(find_fault(result, FaultCategory::SIGNAL_UNCLASSIFIED), nullptr);
    EXPECT_FALSE(result.recovery_established);
}

TEST(Layer5FaultRecovery, SingleActuatorDegradationIsReportedAsWarning) {
    auto input = complete_input();
    input.actuators[0].effectiveness = 0.5;
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000, {{"roll", 0.8}});

    const auto* fault = find_fault(result, FaultCategory::ACTUATOR_DEGRADATION);
    ASSERT_NE(fault, nullptr);
    EXPECT_EQ(fault->severity, Severity::WARNING);
    EXPECT_TRUE(result.all_objectives_achievable);
}

TEST(Layer5FaultRecovery, CompleteActuatorFailureIsCriticalAndNotUsed) {
    auto input = complete_input();
    input.actuators[0].effectiveness = 0.0;
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000, {{"roll", 0.5}});

    EXPECT_EQ(result.state, OperatingState::CRITICAL);
    EXPECT_NE(find_fault(result, FaultCategory::ACTUATOR_FAILURE), nullptr);
    ASSERT_EQ(result.allocations.size(), 1U);
    EXPECT_DOUBLE_EQ(result.allocations[0].commands[0].command, 0.0);
    EXPECT_DOUBLE_EQ(result.allocations[0].commands[1].command, 0.5);
    EXPECT_FALSE(result.recovery_established);
}

TEST(Layer5FaultRecovery, DegradedActuatorEffortIsRedistributed) {
    auto input = complete_input();
    input.actuators[0].effectiveness = 0.5;
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000, {{"roll", 0.75}});

    ASSERT_EQ(result.allocations.size(), 1U);
    const auto& allocation = result.allocations[0];
    ASSERT_TRUE(allocation.objective_achievable);
    EXPECT_NEAR(allocation.achieved_effort, 0.75, 1e-9);
    EXPECT_DOUBLE_EQ(allocation.commands[0].command, 0.3);
    EXPECT_DOUBLE_EQ(allocation.commands[1].command, 0.6);
}

TEST(Layer5FaultRecovery, AllocationLimitsReportInfeasibility) {
    auto input = complete_input();
    input.actuators.resize(1);
    input.actuators[0].maximum_command = 0.25;
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000, {{"roll", 0.5}});

    ASSERT_EQ(result.state, OperatingState::RECOVERY_UNAVAILABLE);
    ASSERT_EQ(result.allocations.size(), 1U);
    EXPECT_DOUBLE_EQ(result.allocations[0].commands[0].command, 0.25);
    EXPECT_FALSE(result.allocations[0].objective_achievable);
    EXPECT_FALSE(result.recovery_established);
    EXPECT_NE(find_fault(result, FaultCategory::CONTROL_EFFECTIVENESS_LOSS), nullptr);
}

TEST(Layer5FaultRecovery, UnavailableActuatorFeedbackIsNotInvented) {
    auto input = complete_input();
    input.actuators[0].health_availability = SignalAvailability::UNAVAILABLE;
    input.actuators[0].effectiveness.reset();
    const auto result = FaultRecoveryMonitor{}.assess(input, 1000, {{"roll", 0.5}});

    EXPECT_NE(std::find(result.unavailable_signals.begin(), result.unavailable_signals.end(),
                        "actuator:left"), result.unavailable_signals.end());
    EXPECT_EQ(result.actuator_health[0].status, HealthStatus::UNAVAILABLE);
    EXPECT_DOUBLE_EQ(result.allocations[0].commands[0].command, 0.0);
    EXPECT_FALSE(result.recovery_established);
}

TEST(Layer5FaultRecovery, FaultResolutionAndRecoveryTransitionAreRecorded) {
    FaultRecoveryMonitor monitor;
    auto failed = complete_input();
    failed.actuators.front().effectiveness = 0.0;
    const auto critical = monitor.assess(failed, 1000, {{"roll", 0.5}});
    const auto degraded = monitor.assess(complete_input(), 1010, {{"roll", 0.5}});
    EXPECT_EQ(critical.state, OperatingState::CRITICAL);
    EXPECT_EQ(degraded.state, OperatingState::NORMAL);

    EXPECT_TRUE(std::any_of(monitor.history().begin(), monitor.history().end(),
        [](const RecoveryEvent& event) { return event.type == EventType::FAULT_RESOLVED; }));
    EXPECT_TRUE(std::any_of(monitor.history().begin(), monitor.history().end(),
        [](const RecoveryEvent& event) { return event.type == EventType::RECOVERY_DECISION; }));
    EXPECT_TRUE(std::any_of(monitor.history().begin(), monitor.history().end(),
        [](const RecoveryEvent& event) {
            return event.type == EventType::STATE_TRANSITION &&
                event.detail.find("CRITICAL -> NORMAL") != std::string::npos;
        }));
    EXPECT_TRUE(std::any_of(monitor.history().begin(), monitor.history().end(),
        [](const RecoveryEvent& event) { return event.type == EventType::ALLOCATION_CHANGED; }));
    EXPECT_FALSE(monitor.history_truncated());
}

TEST(Layer5FaultRecovery, MonitorHistoryIsBoundedAndReportsLoss) {
    FaultRecoveryMonitor monitor;
    for (std::uint64_t timestamp = 1000; timestamp < 1200; ++timestamp) {
        monitor.assess({}, timestamp);
    }
    EXPECT_LE(monitor.history().size(), 256U);
    EXPECT_TRUE(monitor.history_truncated());
    EXPECT_GT(monitor.dropped_history_records(), 0U);
}
