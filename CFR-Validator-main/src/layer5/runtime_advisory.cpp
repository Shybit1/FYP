#include "cfr_validator/layer5/runtime_advisory.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace cfr_validator::layer5 {
namespace {

constexpr std::uint64_t kCanonicalFieldFreshnessLimitMs = 3000;
constexpr std::uint64_t kCanonicalRequiredFieldSkewLimitMs = 1000;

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

const char* signal_field_status(FieldAvailability value) {
    switch (value) {
    case FieldAvailability::AVAILABLE: return "AVAILABLE";
    case FieldAvailability::UNAVAILABLE: return "UNAVAILABLE";
    case FieldAvailability::NOT_APPLICABLE: return "NOT_APPLICABLE";
    }
    return "UNKNOWN";
}

SignalAvailability signal_availability(FieldAvailability value) {
    switch (value) {
    case FieldAvailability::AVAILABLE: return SignalAvailability::AVAILABLE;
    case FieldAvailability::UNAVAILABLE: return SignalAvailability::UNAVAILABLE;
    case FieldAvailability::NOT_APPLICABLE: return SignalAvailability::NOT_APPLICABLE;
    }
    return SignalAvailability::UNKNOWN;
}

nlohmann::json state_identity(const nlohmann::json& document) {
    if (!document.is_object() || document.value("contract", std::string{}) !=
            "canonical_aircraft_state.v2") {
        throw std::invalid_argument(
            "Layer 5 requires a validated canonical_aircraft_state.v2 envelope");
    }
    const auto& planning = document.at("planning_state");
    const auto& source = planning.at("source");
    for (const auto* key : {"autopilot_id", "system_id", "component_id", "vehicle_type",
                            "source_host", "source_port"}) {
        if (!source.contains(key) || source.at(key).is_null()) {
            throw std::invalid_argument(
                std::string("Canonical source identity is missing ") + key);
        }
    }
    if (!source.at("autopilot_id").is_number_integer() ||
        !source.at("system_id").is_number_integer() ||
        !source.at("component_id").is_number_integer() ||
        !source.at("vehicle_type").is_number_integer() ||
        !source.at("source_port").is_number_integer() ||
        !source.at("source_host").is_string()) {
        throw std::invalid_argument("Canonical source identity has invalid field types");
    }
    const auto& fields = document.at("fields");
    if (!fields.is_object()) {
        throw std::invalid_argument("Canonical field evidence must be an object");
    }
    return source;
}

void validate_envelope_matches_state(
    const AircraftState& state,
    const nlohmann::json& document,
    const nlohmann::json& identity
) {
    if (!state.canonical_v2) {
        throw std::invalid_argument("Layer 5 received non-v2 aircraft state");
    }
    if (!state.is_valid || !state.position_valid || !state.velocity_valid) {
        throw std::invalid_argument(
            "Canonical aircraft-state validity indicators are not valid");
    }
    state.position.validate();
    state.velocity.validate();
    if (!std::isfinite(state.heading) || !std::isfinite(state.altitude_amsl) ||
        !std::isfinite(state.vertical_velocity) ||
        state.heading < 0.0 || state.heading >= 360.0) {
        throw std::invalid_argument(
            "Canonical aircraft-state scalar snapshot is invalid or non-finite");
    }
    const auto validate_optional = [](const std::optional<double>& value,
                                      const std::string& field) {
        if (value && !std::isfinite(*value)) {
            throw std::invalid_argument(
                "Canonical aircraft-state optional field is non-finite: " + field);
        }
    };
    validate_optional(state.pitch, "pitch");
    validate_optional(state.roll, "roll");
    validate_optional(state.airspeed, "airspeed");
    validate_optional(state.altitude_agl, "altitude_agl");
    validate_optional(state.fuel_remaining_percent, "fuel_remaining_percent");
    validate_optional(state.energy_state, "energy_state");
    if ((state.airspeed && *state.airspeed < 0.0) ||
        (state.fuel_remaining_percent &&
         (*state.fuel_remaining_percent < 0.0 || *state.fuel_remaining_percent > 100.0)) ||
        (state.energy_state &&
         (*state.energy_state < 0.0 || *state.energy_state > 1.0))) {
        throw std::invalid_argument(
            "Canonical aircraft-state optional field is outside its valid range");
    }
    if (!document.contains("planning_state") ||
        !document.at("planning_state").is_object()) {
        throw std::invalid_argument("Canonical planning-state envelope is missing");
    }
    const auto& planning = document.at("planning_state");
    if (!planning.contains("contract") ||
        !planning.at("contract").is_string() ||
        planning.at("contract") != "planning_aircraft_state.v2" ||
        !planning.contains("sampled_at_epoch_ms") ||
        (!planning.at("sampled_at_epoch_ms").is_number_integer() &&
         !planning.at("sampled_at_epoch_ms").is_number_unsigned()) ||
        !planning.contains("max_snapshot_skew_ms") ||
        (!planning.at("max_snapshot_skew_ms").is_number_integer() &&
         !planning.at("max_snapshot_skew_ms").is_number_unsigned()) ||
        planning.at("max_snapshot_skew_ms").get<std::uint64_t>() !=
            kCanonicalRequiredFieldSkewLimitMs) {
        throw std::invalid_argument("Canonical planning-state metadata is invalid");
    }
    const auto& sampled_at = planning.at("sampled_at_epoch_ms");
    if ((sampled_at.is_number_integer() && sampled_at.get<std::int64_t>() < 0) ||
        sampled_at.get<std::uint64_t>() != state.timestamp_ms) {
        throw std::invalid_argument("Canonical planning timestamp does not match aircraft state");
    }
    if (!document.contains("state") || !document.at("state").is_object()) {
        throw std::invalid_argument("Canonical aircraft-state snapshot is missing");
    }
    const auto& snapshot = document.at("state");
    if (!snapshot.contains("position") || !snapshot.at("position").is_object() ||
        !snapshot.contains("velocity") || !snapshot.at("velocity").is_object()) {
        throw std::invalid_argument("Canonical position or velocity snapshot is missing");
    }
    const auto matches_number = [](const nlohmann::json& object,
                                   const char* key, double expected) {
        return object.contains(key) && object.at(key).is_number() &&
               object.at(key).get<double>() == expected;
    };
    const auto matches_optional = [](const nlohmann::json& object,
                                     const char* key,
                                     const std::optional<double>& expected) {
        if (!object.contains(key)) return false;
        const auto& value = object.at(key);
        return expected
            ? value.is_number() && value.get<double>() == *expected
            : value.is_null();
    };
    const auto& position = snapshot.at("position");
    const auto& velocity = snapshot.at("velocity");
    if (!matches_number(position, "latitude", state.position.latitude) ||
        !matches_number(position, "longitude", state.position.longitude) ||
        !matches_number(position, "altitude", state.position.altitude) ||
        !matches_number(velocity, "north", state.velocity.north) ||
        !matches_number(velocity, "east", state.velocity.east) ||
        !matches_number(velocity, "down", state.velocity.down) ||
        !matches_number(snapshot, "heading", state.heading) ||
        !matches_number(snapshot, "altitude_amsl", state.altitude_amsl) ||
        !matches_number(snapshot, "vertical_velocity", state.vertical_velocity) ||
        !matches_optional(snapshot, "pitch", state.pitch) ||
        !matches_optional(snapshot, "roll", state.roll) ||
        !matches_optional(snapshot, "airspeed", state.airspeed) ||
        !matches_optional(snapshot, "altitude_agl", state.altitude_agl) ||
        !matches_optional(snapshot, "fuel_remaining_percent", state.fuel_remaining_percent) ||
        !matches_optional(snapshot, "energy_state", state.energy_state) ||
        !snapshot.contains("timestamp_ms") ||
        (!snapshot.at("timestamp_ms").is_number_integer() &&
         !snapshot.at("timestamp_ms").is_number_unsigned()) ||
        snapshot.at("timestamp_ms").get<std::uint64_t>() != state.timestamp_ms ||
        !snapshot.contains("is_valid") || !snapshot.at("is_valid").is_boolean() ||
        snapshot.at("is_valid").get<bool>() != state.is_valid ||
        !snapshot.contains("position_valid") || !snapshot.at("position_valid").is_boolean() ||
        snapshot.at("position_valid").get<bool>() != state.position_valid ||
        !snapshot.contains("velocity_valid") || !snapshot.at("velocity_valid").is_boolean() ||
        snapshot.at("velocity_valid").get<bool>() != state.velocity_valid ||
        !snapshot.contains("airspeed_valid") || !snapshot.at("airspeed_valid").is_boolean() ||
        snapshot.at("airspeed_valid").get<bool>() != state.airspeed_valid) {
        throw std::invalid_argument(
            "Canonical aircraft-state snapshot does not match validated Layer 4 state");
    }
    const auto& fields = document.at("fields");
    if (fields.size() != state.field_evidence.size()) {
        throw std::invalid_argument(
            "Canonical envelope field set does not match parsed aircraft state");
    }
    const auto expected_source_id =
        std::to_string(identity.at("system_id").get<int>()) + ":" +
        std::to_string(identity.at("component_id").get<int>());
    constexpr std::array<const char*, 7> required_fields = {
        "latitude_deg", "longitude_deg", "altitude_amsl_m",
        "velocity_north_mps", "velocity_east_mps", "velocity_down_mps",
        "heading_deg_true_north"
    };
    std::uint64_t earliest_required_field_ms = 0;
    std::uint64_t latest_required_field_ms = 0;
    for (const auto& [name, evidence] : state.field_evidence) {
        if (!fields.contains(name)) {
            throw std::invalid_argument("Canonical envelope is missing field " + name);
        }
        const auto& record = fields.at(name);
        const auto& provenance = evidence.provenance;
        if (!record.is_object() ||
            record.value("status", std::string{}) != signal_field_status(evidence.availability) ||
            record.value("source_id", std::string{}) != evidence.source_id ||
            evidence.source_id != expected_source_id ||
            record.value("unit", std::string{}) != evidence.unit ||
            record.value("reference", std::string{}) != evidence.reference ||
            record.value("freshness_limit_ms", std::uint64_t{0}) !=
                evidence.freshness_limit_ms ||
            evidence.freshness_limit_ms != kCanonicalFieldFreshnessLimitMs ||
            record.value("reason", std::string{}) != evidence.reason ||
            !provenance.is_object() || provenance.empty() ||
            provenance.value("protocol", std::string{}) != "MAVLink" ||
            !provenance.contains("message") || !provenance.at("message").is_string() ||
            provenance.at("message").get<std::string>().empty() ||
            !provenance.contains("field") || !provenance.at("field").is_string() ||
            provenance.at("field").get<std::string>().empty() ||
            record.value("provenance", nlohmann::json::object()) != evidence.provenance) {
            throw std::invalid_argument("Canonical envelope evidence mismatch for " + name);
        }
        if (name == "heading_deg_true_north" &&
            (evidence.reference != "TRUE_NORTH" ||
             (provenance.value("message", std::string{}) != "GPS_RAW_INT" &&
              provenance.value("message", std::string{}) != "GPS2_RAW") ||
             provenance.value("field", std::string{}) != "yaw")) {
            throw std::invalid_argument(
                "Canonical true-north heading provenance is invalid");
        }
        if (evidence.availability == FieldAvailability::AVAILABLE) {
            if (!evidence.value || !std::isfinite(*evidence.value) ||
                !record.contains("value") || !record.at("value").is_number() ||
                record.at("value").get<double>() != *evidence.value) {
                throw std::invalid_argument("Canonical available value mismatch for " + name);
            }
        } else if (!record.contains("value") || !record.at("value").is_null() ||
                   evidence.value) {
            throw std::invalid_argument("Canonical unavailable field carries a value: " + name);
        }
        const auto observed = record.value("observed_at_epoch_ms", nlohmann::json(nullptr));
        if ((observed.is_null() && evidence.observed_at_ms != 0) ||
            (!observed.is_null() &&
             (!observed.is_number_unsigned() && !observed.is_number_integer())) ||
            (!observed.is_null() &&
             observed.get<std::uint64_t>() != evidence.observed_at_ms)) {
            throw std::invalid_argument("Canonical timestamp mismatch for " + name);
        }
    }
    for (const auto* name : required_fields) {
        const auto found = state.field_evidence.find(name);
        if (found == state.field_evidence.end() ||
            found->second.availability != FieldAvailability::AVAILABLE ||
            found->second.observed_at_ms == 0) {
            continue;
        }
        const auto observed_at = found->second.observed_at_ms;
        if (earliest_required_field_ms == 0 || observed_at < earliest_required_field_ms) {
            earliest_required_field_ms = observed_at;
        }
        latest_required_field_ms = std::max(latest_required_field_ms, observed_at);
    }
    if (earliest_required_field_ms != 0 &&
        latest_required_field_ms - earliest_required_field_ms >
        kCanonicalRequiredFieldSkewLimitMs) {
        throw std::invalid_argument(
            "Canonical required-field timestamps exceed the 1000 ms snapshot-skew limit");
    }
}

void apply_known_range(SignalObservation& signal) {
    if (signal.signal_id == "latitude_deg") {
        signal.minimum = -90.0;
        signal.maximum = 90.0;
    } else if (signal.signal_id == "longitude_deg") {
        signal.minimum = -180.0;
        signal.maximum = 180.0;
    } else if (signal.signal_id == "heading_deg_true_north") {
        signal.minimum = 0.0;
        signal.maximum = 359.999999999;
    } else if (signal.signal_id == "altitude_agl_m" ||
               signal.signal_id == "airspeed_mps") {
        signal.minimum = 0.0;
    } else if (signal.signal_id == "fuel_remaining_percent") {
        signal.minimum = 0.0;
        signal.maximum = 100.0;
    } else if (signal.signal_id == "energy_state") {
        signal.minimum = 0.0;
        signal.maximum = 1.0;
    }
}

nlohmann::json serialize_assessment(const HealthAssessment& assessment) {
    nlohmann::json signals = nlohmann::json::array();
    for (const auto& signal : assessment.sensor_health) {
        const auto* definition = find_signal_definition(signal.signal_id);
        signals.push_back({
            {"signal_id", signal.signal_id},
            {"status", health_status_name(signal.status)},
            {"availability", availability_name(signal.availability)},
            {"validity", validity_name(signal.validity)},
            {"criticality", definition ? to_string(definition->criticality) : "UNCLASSIFIED"},
            {"proposed_criticality", definition
                ? to_string(definition->proposed_criticality) : "UNCLASSIFIED"},
            {"mapping_approval", definition
                ? to_string(definition->mapping_approval) : "NOT_REGISTERED"},
            {"required", definition ? definition->required : false},
            {"value", signal.value ? nlohmann::json(*signal.value) : nlohmann::json(nullptr)},
            {"observed_at_ms", signal.observed_at_ms},
            {"freshness_limit_ms", signal.freshness_limit_ms},
            {"provenance", signal.provenance},
            {"reason", signal.reason}
        });
    }
    nlohmann::json faults = nlohmann::json::array();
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
    return {
        {"state", to_string(assessment.state)},
        {"recovery_established", assessment.recovery_established},
        {"evidence_complete", assessment.evidence_complete},
        {"evidence_classified", assessment.evidence_classified},
        {"recovery_decision", assessment.recovery_decision},
        {"unresolved_conditions", assessment.unresolved_conditions},
        {"signals", std::move(signals)},
        {"faults", std::move(faults)}
    };
}

nlohmann::json serialize_monitor_history(const FaultRecoveryMonitor& monitor) {
    nlohmann::json events = nlohmann::json::array();
    for (const auto& event : monitor.history()) {
        events.push_back({
            {"type", to_string(event.type)},
            {"timestamp_ms", event.timestamp_ms},
            {"detail", event.detail}
        });
    }
    return {
        {"retained_records", monitor.history().size()},
        {"dropped_records", monitor.dropped_history_records()},
        {"truncated", monitor.history_truncated()},
        {"events", std::move(events)}
    };
}

} // namespace

void BoundedInProcessFaultHistory::append(nlohmann::json record) {
    if (records_.size() == capacity) {
        records_.pop_front();
        ++dropped_records_;
    }
    records_.push_back(std::move(record));
}

nlohmann::json BoundedInProcessFaultHistory::snapshot() const {
    return {
        {"storage", "bounded_in_process"},
        {"durable_persistence", false},
        {"history_available", true},
        {"empty_history_is_healthy_evidence", false},
        {"capacity", capacity},
        {"retained_records", records_.size()},
        {"dropped_records", dropped_records_},
        {"truncated", dropped_records_ != 0},
        {"history_loss_reported", dropped_records_ != 0},
        {"records", records_}
    };
}

RuntimeAdvisoryAdapter::RuntimeAdvisoryAdapter(
    std::unique_ptr<FaultHistoryStorage> history_storage
) : history_(std::move(history_storage)) {
    if (!history_) {
        history_ = std::make_unique<BoundedInProcessFaultHistory>();
    }
}

nlohmann::json RuntimeAdvisoryAdapter::assess(
    const AircraftState& state,
    const nlohmann::json& canonical_document,
    std::uint64_t now_ms
) {
    if (last_assessment_timestamp_ms_ &&
        now_ms < *last_assessment_timestamp_ms_) {
        throw std::invalid_argument(
            "Layer 5 assessment timestamps must be nondecreasing for ordered history");
    }
    nlohmann::json result;
    nlohmann::json source = nlohmann::json::object();
    nlohmann::json fields = nlohmann::json::object();
    std::string failure_reason;
    try {
        source = state_identity(canonical_document);
        fields = canonical_document.at("fields");
        validate_envelope_matches_state(state, canonical_document, source);
        HealthInput input;
        for (const auto& [name, evidence] : state.field_evidence) {
            SignalObservation signal;
            signal.signal_id = name;
            signal.availability = signal_availability(evidence.availability);
            signal.validity = evidence.availability == FieldAvailability::AVAILABLE
                ? SignalValidity::VALID : SignalValidity::UNKNOWN;
            signal.value = evidence.value;
            signal.observed_at_ms = evidence.observed_at_ms;
            signal.freshness_limit_ms = evidence.freshness_limit_ms;
            signal.provenance = evidence.source_id + " " + evidence.provenance.dump();
            signal.unavailable_reason = evidence.reason;
            apply_known_range(signal);
            input.signals.push_back(std::move(signal));
        }
        auto assessment = monitor_.assess(input, now_ms);
        result = {
            {"schema", "layer5_advisory_assessment.v1"},
            {"status", "ASSESSED"},
            {"observed_source", {
                {"canonical_contract", canonical_document.at("contract")},
                {"identity", source},
                {"fields", fields}
            }},
            {"assessment", serialize_assessment(assessment)},
            {"allocation_recommendation", {
                {"kind", "SCALAR_ADVISORY_ONLY"},
                {"status", "UNAVAILABLE"},
                {"value", nullptr},
                {"reason", "No approved control request or trustworthy measured actuator feedback is available."},
                {"evidence_limitations", {
                    "No measured actuator-feedback acquisition interface is established.",
                    "No actuator health or effectiveness is inferred from commanded or requested effort.",
                    "No executable actuator-command fields are exposed."
                }}
            }}
        };
    } catch (const std::invalid_argument& error) {
        failure_reason = error.what();
        result = {
            {"schema", "layer5_advisory_assessment.v1"},
            {"status", "INVALID_INPUT"},
            {"reason", failure_reason},
            {"assessment", {
                {"state", "DEGRADED"},
                {"recovery_established", false},
                {"evidence_complete", false},
                {"evidence_classified", false},
                {"recovery_decision", "Assessment rejected because canonical input is invalid"},
                {"unresolved_conditions", {failure_reason}},
                {"signals", nlohmann::json::array()},
                {"faults", nlohmann::json::array()}
            }},
            {"allocation_recommendation", {
                {"kind", "SCALAR_ADVISORY_ONLY"},
                {"status", "UNAVAILABLE"},
                {"value", nullptr},
                {"reason", "Invalid canonical evidence cannot support allocation."},
                {"evidence_limitations", {failure_reason}}
            }}
        };
    } catch (const nlohmann::json::exception& error) {
        failure_reason = std::string("Canonical envelope could not be read: ") + error.what();
        result = {
            {"schema", "layer5_advisory_assessment.v1"},
            {"status", "INVALID_INPUT"},
            {"reason", failure_reason},
            {"assessment", {
                {"state", "DEGRADED"},
                {"recovery_established", false},
                {"evidence_complete", false},
                {"evidence_classified", false},
                {"recovery_decision", "Assessment rejected because canonical input is invalid"},
                {"unresolved_conditions", {failure_reason}},
                {"signals", nlohmann::json::array()},
                {"faults", nlohmann::json::array()}
            }},
            {"allocation_recommendation", {
                {"kind", "SCALAR_ADVISORY_ONLY"},
                {"status", "UNAVAILABLE"},
                {"value", nullptr},
                {"reason", "Invalid canonical evidence cannot support allocation."},
                {"evidence_limitations", {failure_reason}}
            }}
        };
    }

    result["monitor_history"] = serialize_monitor_history(monitor_);
    nlohmann::json record = {
        {"sequence", next_record_sequence_},
        {"timestamp_ms", now_ms},
        {"source_identity", source},
        {"canonical_fields", fields},
        {"result", result}
    };
    history_->append(record);
    ++next_record_sequence_;
    last_assessment_timestamp_ms_ = now_ms;
    const auto history_snapshot = history_->snapshot();
    result["history"] = {
        {"storage", history_snapshot.at("storage")},
        {"capacity", history_snapshot.at("capacity")},
        {"retained_records", history_snapshot.at("retained_records")},
        {"dropped_records", history_snapshot.at("dropped_records")},
        {"truncated", history_snapshot.at("truncated")},
        {"history_available", history_snapshot.value("history_available", true)},
        {"empty_history_is_healthy_evidence",
            history_snapshot.value("empty_history_is_healthy_evidence", false)},
        {"history_loss_reported",
            history_snapshot.value("history_loss_reported",
                                   history_snapshot.value("truncated", false))},
        {"timestamp_ordering", "NONDECREASING"},
        {"durable_persistence", false},
        {"latest_sequence", record.at("sequence")}
    };
    return result;
}

nlohmann::json RuntimeAdvisoryAdapter::history() const {
    return history_->snapshot();
}

} // namespace cfr_validator::layer5
