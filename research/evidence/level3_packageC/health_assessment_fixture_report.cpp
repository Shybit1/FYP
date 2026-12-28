#include "cfr_validator/layer5/fault_recovery.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

using nlohmann::json;
using namespace cfr_validator::layer5;

namespace {

const char* availability_name(SignalAvailability value) {
    switch (value) {
    case SignalAvailability::AVAILABLE: return "AVAILABLE";
    case SignalAvailability::UNAVAILABLE: return "UNAVAILABLE";
    case SignalAvailability::NOT_APPLICABLE: return "NOT_APPLICABLE";
    case SignalAvailability::UNKNOWN: return "UNKNOWN";
    }
    return "UNKNOWN";
}

const char* validity_name(SignalValidity value) {
    switch (value) {
    case SignalValidity::VALID: return "VALID";
    case SignalValidity::INVALID: return "INVALID";
    case SignalValidity::UNKNOWN: return "UNKNOWN";
    }
    return "UNKNOWN";
}

const char* health_status_name(HealthStatus value) {
    switch (value) {
    case HealthStatus::HEALTHY: return "HEALTHY";
    case HealthStatus::OBSERVED: return "OBSERVED";
    case HealthStatus::MISSING: return "MISSING";
    case HealthStatus::UNAVAILABLE: return "UNAVAILABLE";
    case HealthStatus::NOT_APPLICABLE: return "NOT_APPLICABLE";
    case HealthStatus::UNKNOWN: return "UNKNOWN";
    case HealthStatus::INVALID: return "INVALID";
    case HealthStatus::STALE: return "STALE";
    case HealthStatus::OUT_OF_RANGE: return "OUT_OF_RANGE";
    case HealthStatus::DEGRADED: return "DEGRADED";
    case HealthStatus::FAILED: return "FAILED";
    case HealthStatus::UNCLASSIFIED: return "UNCLASSIFIED";
    }
    return "UNKNOWN";
}

SignalObservation fixture_signal(const SignalDefinition& definition) {
    SignalObservation signal;
    signal.signal_id = definition.signal_id;
    signal.availability = SignalAvailability::AVAILABLE;
    signal.validity = SignalValidity::VALID;
    signal.observed_at_ms = 1000;
    signal.freshness_limit_ms = 100;
    signal.provenance = "offline_deterministic_fixture_only";
    if (signal.signal_id == "latitude_deg") {
        signal.value = 37.0;
        signal.minimum = -90.0;
        signal.maximum = 90.0;
    } else if (signal.signal_id == "longitude_deg") {
        signal.value = -122.0;
        signal.minimum = -180.0;
        signal.maximum = 180.0;
    } else if (signal.signal_id == "altitude_amsl_m") {
        signal.value = 100.0;
    } else if (signal.signal_id == "heading_deg_true_north" ||
               signal.signal_id == "heading_deg") {
        signal.value = 90.0;
        signal.minimum = 0.0;
        signal.maximum = 359.999999999;
    } else if (signal.signal_id == "altitude_agl_m") {
        signal.value = 60.0;
    } else if (signal.signal_id == "airspeed_mps") {
        signal.value = 20.0;
    } else if (signal.signal_id == "fuel_remaining_percent") {
        signal.value = 80.0;
    } else if (signal.signal_id == "energy_state") {
        signal.value = 0.9;
    } else {
        signal.value = 0.0;
    }
    return signal;
}

HealthInput complete_fixture() {
    HealthInput input;
    for (const auto& definition : signal_registry()) {
        input.signals.push_back(fixture_signal(definition));
    }
    return input;
}

json serialize_assessment(const HealthAssessment& assessment,
                          const FaultRecoveryMonitor& monitor) {
    json signals = json::array();
    for (const auto& signal : assessment.sensor_health) {
        signals.push_back({
            {"signal_id", signal.signal_id},
            {"status", health_status_name(signal.status)},
            {"availability", availability_name(signal.availability)},
            {"validity", validity_name(signal.validity)},
            {"value", signal.value ? json(*signal.value) : json(nullptr)},
            {"observed_at_ms", signal.observed_at_ms},
            {"freshness_limit_ms", signal.freshness_limit_ms},
            {"provenance", signal.provenance},
            {"reason", signal.reason}
        });
    }
    json faults = json::array();
    for (const auto& fault : assessment.faults) {
        faults.push_back({
            {"fault_id", fault.fault_id},
            {"category", to_string(fault.category)},
            {"component", fault.component},
            {"detected_at_ms", fault.detected_at_ms},
            {"severity", to_string(fault.severity)},
            {"description", fault.description},
            {"status", to_string(fault.status)}
        });
    }
    json history = json::array();
    for (const auto& event : monitor.history()) {
        history.push_back({
            {"type", to_string(event.type)},
            {"timestamp_ms", event.timestamp_ms},
            {"detail", event.detail}
        });
    }
    return {
        {"simulation_only", assessment.simulation_only},
        {"state", to_string(assessment.state)},
        {"recovery_established", assessment.recovery_established},
        {"evidence_complete", assessment.evidence_complete},
        {"evidence_classified", assessment.evidence_classified},
        {"all_objectives_achievable", assessment.all_objectives_achievable},
        {"unavailable_signals", assessment.unavailable_signals},
        {"unresolved_conditions", assessment.unresolved_conditions},
        {"signals", std::move(signals)},
        {"faults", std::move(faults)},
        {"allocation_count", assessment.allocations.size()},
        {"execution_commands_emitted", false},
        {"history", std::move(history)},
        {"history_truncated", monitor.history_truncated()},
        {"dropped_history_records", monitor.dropped_history_records()}
    };
}

json assess_case(const std::string& name, HealthInput input, std::uint64_t now_ms) {
    FaultRecoveryMonitor monitor;
    try {
        auto assessment = monitor.assess(input, now_ms);
        return {
            {"case", name},
            {"input_provenance", "offline_deterministic_fixture_only"},
            {"status", "ASSESSED"},
            {"assessment", serialize_assessment(assessment, monitor)}
        };
    } catch (const std::exception& error) {
        return {
            {"case", name},
            {"input_provenance", "offline_deterministic_fixture_only"},
            {"status", "REJECTED"},
            {"reason", error.what()},
            {"execution_commands_emitted", false}
        };
    }
}

} // namespace

int main() {
    json report{
        {"schema", "level3_health_assessment_fixture_metrics.v1"},
        {"source", "existing deterministic Layer 5 FaultRecoveryMonitor"},
        {"recorded_canonical_observation_assessed", false},
        {"recorded_canonical_observation_reason", "Package B replay cannot produce canonical state because GPS_RAW_INT yaw is zero and true-north heading is unavailable."},
        {"control_requests_supplied", false},
        {"cases", json::array()}
    };

    report["cases"].push_back(assess_case("complete_fixture", complete_fixture(), 1000));

    auto missing = complete_fixture();
    missing.signals.erase(std::remove_if(missing.signals.begin(), missing.signals.end(),
        [](const SignalObservation& signal) { return signal.signal_id == "latitude_deg"; }),
        missing.signals.end());
    report["cases"].push_back(assess_case("missing_required_signal", std::move(missing), 1000));

    auto stale = complete_fixture();
    const auto stale_signal = std::find_if(stale.signals.begin(), stale.signals.end(),
        [](const SignalObservation& signal) { return signal.signal_id == "altitude_amsl_m"; });
    stale_signal->observed_at_ms = 800;
    report["cases"].push_back(assess_case("stale_required_signal", std::move(stale), 1000));

    auto malformed = complete_fixture();
    malformed.signals.push_back(malformed.signals.front());
    report["cases"].push_back(assess_case("malformed_duplicate_signal_id", std::move(malformed), 1000));

    auto incompatible = complete_fixture();
    auto unknown = fixture_signal(SignalDefinition{});
    unknown.signal_id = "vendor_private_signal";
    unknown.value = 1.0;
    incompatible.signals.push_back(std::move(unknown));
    report["cases"].push_back(assess_case("incompatible_unregistered_signal", std::move(incompatible), 1000));

    std::cout << report.dump(2) << '\n';
    return 0;
}
