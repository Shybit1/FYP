#include "cfr_validator/types.hpp"

#include <array>

namespace cfr_validator {

void Position::validate() const {
    validate_finite(latitude, "latitude");
    validate_finite(longitude, "longitude");
    validate_finite(altitude, "altitude");
    
    if (latitude < -90.0 || latitude > 90.0) {
        throw std::invalid_argument("Latitude out of range");
    }
    if (longitude < -180.0 || longitude > 180.0) {
        throw std::invalid_argument("Longitude out of range");
    }
}

void Velocity::validate() const {
    validate_finite(east, "velocity.east");
    validate_finite(north, "velocity.north");
    validate_finite(down, "velocity.down");
}

void AircraftState::validate() const {
    if (!is_valid) {
        throw std::invalid_argument("Aircraft state marked invalid");
    }
    if (!position_valid || !velocity_valid || (!canonical_v2 && !airspeed_valid)) {
        throw std::invalid_argument("Required aircraft state validity indicators are false");
    }
    position.validate();
    velocity.validate();

    validate_finite(heading, "heading");
    if (canonical_v2 && (heading < 0.0 || heading >= 360.0)) {
        throw std::invalid_argument("True-north heading must be in [0, 360)");
    }
    validate_finite(altitude_amsl, "altitude_amsl");
    validate_finite(vertical_velocity, "vertical_velocity");

    const auto validate_optional_number = [](const std::optional<Float>& value, const std::string& name) {
        if (value) validate_finite(*value, name);
    };
    validate_optional_number(pitch, "pitch");
    validate_optional_number(roll, "roll");
    validate_optional_number(airspeed, "airspeed");
    validate_optional_number(altitude_agl, "altitude_agl");
    validate_optional_number(fuel_remaining_percent, "fuel_remaining_percent");
    validate_optional_number(energy_state, "energy_state");
    if (airspeed && *airspeed < 0.0) {
        throw std::invalid_argument("Airspeed cannot be negative");
    }
    if (fuel_remaining_percent && (*fuel_remaining_percent < 0.0 || *fuel_remaining_percent > 100.0)) {
        throw std::invalid_argument("Fuel percentage out of range");
    }
    if (energy_state && (*energy_state < 0.0 || *energy_state > 1.0)) {
        throw std::invalid_argument("Energy state must be in [0, 1]");
    }

    if (!canonical_v2) {
        if (!pitch || !roll || !airspeed || !altitude_agl ||
            !fuel_remaining_percent || !energy_state) {
            throw std::invalid_argument("Legacy canonical state requires complete scalar fields");
        }
        return;
    }

    const auto expected = [](const std::string& name) -> std::pair<std::string, std::string> {
        if (name == "latitude_deg" || name == "longitude_deg") return {"deg", "WGS84"};
        if (name == "altitude_amsl_m") return {"m", "AMSL"};
        if (name == "altitude_agl_m") return {"m", "AGL"};
        if (name == "velocity_north_mps" || name == "velocity_east_mps" ||
            name == "velocity_down_mps") return {"m/s", "NED"};
        if (name == "heading_deg_true_north") return {"deg", "TRUE_NORTH"};
        if (name == "pitch_deg" || name == "roll_deg") return {"deg", "BODY_ATTITUDE"};
        if (name == "airspeed_mps") return {"m/s", "AIRSPEED"};
        if (name == "fuel_remaining_percent") return {"%", "FUEL"};
        if (name == "energy_state") return {"ratio", "BATTERY_ENERGY"};
        throw std::invalid_argument("Unknown canonical field evidence: " + name);
    };
    const auto validate_evidence = [&](const std::string& name, bool required) -> const CanonicalFieldEvidence& {
        const auto found = field_evidence.find(name);
        if (found == field_evidence.end()) {
            throw std::invalid_argument("Canonical field evidence is missing: " + name);
        }
        const auto& evidence = found->second;
        const auto [unit, reference] = expected(name);
        if (evidence.unit != unit || evidence.reference != reference ||
            evidence.source_id.empty() || !evidence.provenance.is_object() ||
            evidence.provenance.empty() || evidence.freshness_limit_ms == 0) {
            throw std::invalid_argument("Canonical field metadata is invalid: " + name);
        }
        if (evidence.availability == FieldAvailability::AVAILABLE) {
            if (!evidence.value || evidence.observed_at_ms == 0 ||
                evidence.observed_at_ms > timestamp_ms) {
                throw std::invalid_argument("Available canonical field lacks value or timestamp: " + name);
            }
            validate_finite(*evidence.value, name);
            if (timestamp_ms - evidence.observed_at_ms > evidence.freshness_limit_ms) {
                throw std::invalid_argument("Canonical field exceeds snapshot freshness: " + name);
            }
        } else {
            if (evidence.value || evidence.reason.empty()) {
                throw std::invalid_argument("Unavailable canonical field metadata is invalid: " + name);
            }
            if (evidence.observed_at_ms > timestamp_ms) {
                throw std::invalid_argument("Unavailable canonical field timestamp is in the future: " + name);
            }
            if (required) {
                throw std::invalid_argument("Required canonical field is unavailable: " + name);
            }
        }
        return evidence;
    };

    const std::vector<std::string> required_fields = {
        "latitude_deg", "longitude_deg", "altitude_amsl_m",
        "velocity_north_mps", "velocity_east_mps", "velocity_down_mps",
        "heading_deg_true_north",
    };
    for (const auto& name : required_fields) {
        static_cast<void>(validate_evidence(name, true));
    }
    const auto& latitude = *field_evidence.at("latitude_deg").value;
    const auto& longitude = *field_evidence.at("longitude_deg").value;
    const auto& amsl = *field_evidence.at("altitude_amsl_m").value;
    const auto& north = *field_evidence.at("velocity_north_mps").value;
    const auto& east = *field_evidence.at("velocity_east_mps").value;
    const auto& down = *field_evidence.at("velocity_down_mps").value;
    const auto& true_heading = *field_evidence.at("heading_deg_true_north").value;
    if (position.latitude != latitude || position.longitude != longitude ||
        position.altitude != amsl || velocity.north != north ||
        velocity.east != east || velocity.down != down || heading != true_heading) {
        throw std::invalid_argument("Canonical state values disagree with field evidence");
    }

    const std::array<std::pair<std::string, bool>, 6> optional_fields = {{
        {"altitude_agl_m", altitude_agl.has_value()},
        {"pitch_deg", pitch.has_value()},
        {"roll_deg", roll.has_value()},
        {"airspeed_mps", airspeed.has_value()},
        {"fuel_remaining_percent", fuel_remaining_percent.has_value()},
        {"energy_state", energy_state.has_value()},
    }};
    for (const auto& [name, value_available] : optional_fields) {
        const auto& evidence = validate_evidence(name, false);
        if (value_available != (evidence.availability == FieldAvailability::AVAILABLE)) {
            throw std::invalid_argument("Canonical field value disagrees with evidence: " + name);
        }
        const std::optional<Float>* state_value = nullptr;
        if (name == "altitude_agl_m") state_value = &altitude_agl;
        else if (name == "pitch_deg") state_value = &pitch;
        else if (name == "roll_deg") state_value = &roll;
        else if (name == "airspeed_mps") state_value = &airspeed;
        else if (name == "fuel_remaining_percent") state_value = &fuel_remaining_percent;
        else if (name == "energy_state") state_value = &energy_state;
        if (value_available && *state_value != evidence.value) {
            throw std::invalid_argument("Canonical state value disagrees with field evidence: " + name);
        }
    }
    const auto source_id = field_evidence.at("latitude_deg").source_id;
    for (const auto& [name, evidence] : field_evidence) {
        static_cast<void>(expected(name));
        if (evidence.source_id != source_id) {
            throw std::invalid_argument("Canonical fields have inconsistent source identity");
        }
    }
    if (position.altitude != altitude_amsl || vertical_velocity != velocity.down) {
        throw std::invalid_argument("Canonical derived fields disagree with authoritative telemetry");
    }
    if (airspeed_valid != airspeed.has_value()) {
        throw std::invalid_argument("Airspeed validity disagrees with field evidence");
    }
}

void ConstraintSpec::validate() const {
    if (constraint_id.empty()) {
        throw std::invalid_argument("Constraint ID cannot be empty");
    }
    if (description.empty()) {
        throw std::invalid_argument("Constraint description cannot be empty");
    }
}

void CommandFlightRepresentation::validate() const {
    if (schema_version.empty()) {
        throw std::invalid_argument("CFR schema version cannot be empty");
    }
    if (command_id.empty()) {
        throw std::invalid_argument("CFR command ID cannot be empty");
    }
    if (intent.empty()) {
        throw std::invalid_argument("CFR intent cannot be empty");
    }
    validate_finite(confidence, "confidence");
    if (confidence < 0.0 || confidence > 1.0) {
        throw std::invalid_argument("Confidence must be in [0, 1]");
    }
    if (clarification_needed) {
        throw std::invalid_argument("Layer 1 requests clarification; cannot proceed");
    }
    for (const auto& constraint : constraints) {
        constraint.validate();
    }
}

void AircraftModel::validate_for_constraints(const std::vector<ConstraintSpec>& active_constraints) const {
    // Check which constraints are active and validate corresponding model fields
    for (const auto& constraint : active_constraints) {
        if (constraint.type == ConstraintType::HARD) {
            // Hard constraints require specific model data
            if (constraint.constraint_id.find("stall") != std::string::npos) {
                validate_finite(stall_speed_ms, "stall_speed_ms");
            }
            if (constraint.constraint_id.find("max_airspeed") != std::string::npos) {
                validate_finite(max_airspeed_ms, "max_airspeed_ms");
            }
            if (constraint.constraint_id.find("load_factor") != std::string::npos) {
                validate_finite(max_positive_load_factor_g, "max_positive_load_factor_g");
            }
        }
    }
}

bool EnvironmentModel::contains_no_fly_zone(const std::string& name) const {
    for (const auto& zone : no_fly_zones) {
        if (zone == name) {
            return true;
        }
    }
    return false;
}

void EnvironmentModel::validate() const {
    if (!allow_simulation && has_geographic_context) {
        throw std::invalid_argument("Geographic context cannot be active when simulation is disabled");
    }
}

void Layer2Config::validate() const {
    if (confidence_threshold < 0.0 || confidence_threshold > 1.0) {
        throw std::invalid_argument("confidence_threshold must be in [0, 1]");
    }
    if (simulation_horizon_s < 1) {
        throw std::invalid_argument("simulation_horizon_s must be >= 1");
    }
    if (simulation_step_s < 1) {
        throw std::invalid_argument("simulation_step_s must be >= 1");
    }
    if (simulation_step_s > simulation_horizon_s) {
        throw std::invalid_argument("simulation_step_s must be <= simulation_horizon_s");
    }
    if (stall_speed_margin_factor <= 1.0) {
        throw std::invalid_argument("stall_speed_margin_factor must be > 1.0");
    }
}

} // namespace cfr_validator
