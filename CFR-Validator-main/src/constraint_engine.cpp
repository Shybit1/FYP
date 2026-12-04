#include "cfr_validator/validator.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace cfr_validator {

inline std::string normalize_constraint_kind(const std::string& raw) {
    std::string value = raw;
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
    });
    std::replace(value.begin(), value.end(), '-', '_');
    std::replace(value.begin(), value.end(), ' ', '_');
    while (value.find("__") != std::string::npos) {
        value.replace(value.find("__"), 2, "_");
    }
    if (value == "MAX_ALT") value = "MAX_ALTITUDE";
    if (value == "MIN_ALT") value = "MIN_ALTITUDE";
    if (value == "NO_FLY") value = "NO_FLY_ZONE";
    return value;
}

inline double canonical_speed_value(double value, const std::string& unit) {
    const std::string normalized = unit == "m/s" ? "MPS" : unit;
    if (normalized == "MPS") return value;
    if (normalized == "KMH") return value / 3.6;
    if (normalized == "MPH") return value * 0.44704;
    if (normalized == "KNOTS") return value * 0.514444;
    throw std::invalid_argument("Unsupported speed unit: " + unit);
}

inline double canonical_altitude_value(double value, const std::string& unit) {
    if (unit == "METERS" || unit == "m") return value;
    if (unit == "FEET" || unit == "ft") return value * 0.3048;
    throw std::invalid_argument("Unsupported altitude unit: " + unit);
}

inline std::string extract_constraint_parameter_string(const json& params, const std::string& fallback_key, const std::string& specific_key) {
    if (params.is_object()) {
        const std::string key = params.contains(specific_key) ? specific_key : fallback_key;
        if (params.contains(key) && params[key].is_string()) {
            return params[key].get<std::string>();
        }
    }
    return {};
}

inline double extract_constraint_parameter_number(const json& params, const std::string& specific_key, const std::string& fallback_key) {
    if (params.is_object()) {
        const std::string key = params.contains(specific_key) ? specific_key : fallback_key;
        if (params.contains(key) && params[key].is_number()) {
            return params[key].get<double>();
        }
        if (params.contains(key) && params[key].is_object() && params[key].contains("value") && params[key]["value"].is_number()) {
            return params[key]["value"].get<double>();
        }
    }
    return std::numeric_limits<double>::quiet_NaN();
}

ConstraintResult ConstraintEngine::evaluate(
    const ConstraintSpec& spec,
    const AircraftState& state,
    const CommandFlightRepresentation& cfr,
    const EnvironmentModel* environment
) {
    ConstraintResult result;
    result.constraint_id = spec.constraint_id;
    result.status = ConstraintStatus::UNKNOWN;
    result.actual_value = 0.0;
    result.limit_value = 0.0;
    result.margin = 0.0;
    result.message = "Constraint not evaluated";

const std::string kind = normalize_constraint_kind(
            spec.parameters.is_object() && spec.parameters.contains("kind") && spec.parameters["kind"].is_string()
                ? spec.parameters["kind"].get<std::string>()
                : spec.constraint_id
        );

    if (kind == "MAX_SPEED") {
        if (!state.airspeed) {
            result.status = ConstraintStatus::UNKNOWN;
            result.message = "Airspeed is unavailable for speed constraint";
            return result;
        }
        auto params = spec.parameters.is_object() ? spec.parameters : json::object();
        if (params.contains("operand")) params = params["operand"];
        const double limit = extract_constraint_parameter_number(params, "limit", "value");
        const std::string unit = extract_constraint_parameter_string(params, "unit", "unit");
        const double actual = canonical_speed_value(*state.airspeed, unit.empty() ? "MPS" : unit);
        const double limit_mps = canonical_speed_value(limit, unit.empty() ? "MPS" : unit);
        result.actual_value = actual;
        result.limit_value = limit_mps;
        result.margin = limit_mps - actual;
        result.status = actual <= limit_mps ? ConstraintStatus::PASS : ConstraintStatus::FAIL;
        result.message = actual <= limit_mps ? "Speed within limit" : "Speed exceeds limit";
        return result;
    }

    if (kind == "MIN_SPEED") {
        if (!state.airspeed) {
            result.status = ConstraintStatus::UNKNOWN;
            result.message = "Airspeed is unavailable for speed constraint";
            return result;
        }
        auto params = spec.parameters.is_object() ? spec.parameters : json::object();
        if (params.contains("operand")) params = params["operand"];
        const double limit = extract_constraint_parameter_number(params, "limit", "value");
        const std::string unit = extract_constraint_parameter_string(params, "unit", "unit");
        const double actual = canonical_speed_value(*state.airspeed, unit.empty() ? "MPS" : unit);
        const double limit_mps = canonical_speed_value(limit, unit.empty() ? "MPS" : unit);
        result.actual_value = actual;
        result.limit_value = limit_mps;
        result.margin = actual - limit_mps;
        result.status = actual >= limit_mps ? ConstraintStatus::PASS : ConstraintStatus::FAIL;
        result.message = actual >= limit_mps ? "Speed above minimum" : "Speed below minimum";
        return result;
    }

    if (kind == "MAX_ALTITUDE") {
        auto params = spec.parameters.is_object() ? spec.parameters : json::object();
        if (params.contains("operand")) params = params["operand"];
        const std::string ref = extract_constraint_parameter_string(params, "reference_frame", "reference_frame");
        if (ref != "AGL" && ref != "AMSL") {
            result.status = ConstraintStatus::UNKNOWN;
            result.message = "Altitude constraint missing valid reference frame";
            return result;
        }
        if (ref == "AGL" && !state.altitude_agl) {
            result.status = ConstraintStatus::UNKNOWN;
            result.message = "AGL altitude is unavailable for altitude constraint";
            return result;
        }
        const double limit = extract_constraint_parameter_number(params, "limit", "value");
        const std::string unit = extract_constraint_parameter_string(params, "unit", "unit");
        const double actual = ref == "AGL" ? *state.altitude_agl : state.altitude_amsl;
        const double actual_m = canonical_altitude_value(actual, unit.empty() ? "METERS" : unit);
        const double limit_m = canonical_altitude_value(limit, unit.empty() ? "METERS" : unit);
        result.actual_value = actual_m;
        result.limit_value = limit_m;
        result.margin = limit_m - actual_m;
        result.status = actual_m <= limit_m ? ConstraintStatus::PASS : ConstraintStatus::FAIL;
        result.message = actual_m <= limit_m ? "Altitude within limit" : "Altitude exceeds limit";
        return result;
    }

    if (kind == "MIN_ALTITUDE") {
        auto params = spec.parameters.is_object() ? spec.parameters : json::object();
        if (params.contains("operand")) params = params["operand"];
        const std::string ref = extract_constraint_parameter_string(params, "reference_frame", "reference_frame");
        if (ref != "AGL" && ref != "AMSL") {
            result.status = ConstraintStatus::UNKNOWN;
            result.message = "Altitude constraint missing valid reference frame";
            return result;
        }
        if (ref == "AGL" && !state.altitude_agl) {
            result.status = ConstraintStatus::UNKNOWN;
            result.message = "AGL altitude is unavailable for altitude constraint";
            return result;
        }
        const double limit = extract_constraint_parameter_number(params, "limit", "value");
        const std::string unit = extract_constraint_parameter_string(params, "unit", "unit");
        const double actual = ref == "AGL" ? *state.altitude_agl : state.altitude_amsl;
        const double actual_m = canonical_altitude_value(actual, unit.empty() ? "METERS" : unit);
        const double limit_m = canonical_altitude_value(limit, unit.empty() ? "METERS" : unit);
        result.actual_value = actual_m;
        result.limit_value = limit_m;
        result.margin = actual_m - limit_m;
        result.status = actual_m >= limit_m ? ConstraintStatus::PASS : ConstraintStatus::FAIL;
        result.message = actual_m >= limit_m ? "Altitude above minimum" : "Altitude below minimum";
        return result;
    }

    if (kind == "NO_FLY_ZONE") {
        std::string target_name;
        const json zone_parameters = spec.parameters.is_object() && spec.parameters.contains("operand") ? spec.parameters["operand"] : spec.parameters;
        if (zone_parameters.is_object() && zone_parameters.contains("name") && zone_parameters["name"].is_string()) {
            target_name = zone_parameters["name"].get<std::string>();
        }
        if (target_name.empty() && cfr.parameters.is_object()) {
            if (cfr.parameters.contains("target_name") && cfr.parameters["target_name"].is_string()) {
                target_name = cfr.parameters["target_name"].get<std::string>();
            }
            if (target_name.empty() && cfr.parameters.contains("target") && cfr.parameters["target"].is_object() && cfr.parameters["target"].contains("name") && cfr.parameters["target"]["name"].is_string()) {
                target_name = cfr.parameters["target"]["name"].get<std::string>();
            }
        }

        if (environment == nullptr || environment->no_fly_zones.empty()) {
            result.status = ConstraintStatus::PASS;
            result.message = "No active no-fly restrictions are configured";
            return result;
        }

        if (target_name.empty()) {
            result.status = ConstraintStatus::UNKNOWN;
            result.message = "Active no-fly restrictions exist but no target was identified; geometric route clearance is unverified";
            return result;
        }

        if (environment->contains_no_fly_zone(target_name)) {
            result.status = ConstraintStatus::FAIL;
            result.message = "Target intersects a no-fly zone";
            return result;
        }

        result.status = ConstraintStatus::PASS;
        result.message = "Target name does not match a restricted name; geometric route clearance is not established";
        return result;
    }

    result.status = ConstraintStatus::UNKNOWN;
    result.message = "Unsupported constraint type";
    return result;
}

} // namespace cfr_validator
