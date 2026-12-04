#include "cfr_validator/validator.hpp"
#include "cfr_validator/json_boundary.hpp"
#include <cmath>
#include <sstream>
#include <utility>

namespace cfr_validator {
namespace {

inline std::string build_vmp_id(std::uint64_t now_ms) {
    std::ostringstream oss;
    oss << "vmp-" << now_ms;
    return oss.str();
}

inline std::string trim(std::string s) {
    const auto is_ws = [](unsigned char ch) { return std::isspace(ch) != 0; };
    while (!s.empty() && is_ws(static_cast<unsigned char>(s.front()))) {
        s.erase(s.begin());
    }
    while (!s.empty() && is_ws(static_cast<unsigned char>(s.back()))) {
        s.pop_back();
    }
    return s;
}

inline double convert_to_mps(double value, const std::string& unit) {
    if (unit == "MPS") return value;
    if (unit == "KMH") return value / 3.6;
    if (unit == "MPH") return value * 0.44704;
    if (unit == "KNOTS") return value * 0.514444;
    throw std::invalid_argument("Unsupported speed unit: " + unit);
}

inline double convert_to_meters(double value, const std::string& unit) {
    if (unit == "METERS") return value;
    if (unit == "FEET") return value * 0.3048;
    throw std::invalid_argument("Unsupported altitude unit: " + unit);
}

inline double convert_to_seconds(double value, const std::string& unit) {
    if (unit == "SECONDS") return value;
    if (unit == "MINUTES") return value * 60.0;
    if (unit == "HOURS") return value * 3600.0;
    throw std::invalid_argument("Unsupported time unit: " + unit);
}

inline std::string canonical_unit(const std::string& unit) {
    if (unit.empty()) return unit;
    std::string u = trim(unit);
    if (u == "m/s" || u == "MPS") return "MPS";
    if (u == "km/h" || u == "KMH") return "KMH";
    if (u == "mph" || u == "MPH") return "MPH";
    if (u == "kts" || u == "KNOTS") return "KNOTS";
    if (u == "m" || u == "METERS") return "METERS";
    if (u == "ft" || u == "FEET") return "FEET";
    if (u == "s" || u == "SECONDS") return "SECONDS";
    if (u == "min" || u == "MINUTES") return "MINUTES";
    if (u == "h" || u == "HOURS") return "HOURS";
    return u;
}

inline bool is_valid_intent(const std::string& intent) {
    static const std::vector<std::string> valid = {
        "ALTITUDE_CHANGE", "WAYPOINT_NAVIGATION", "FORMATION_CHANGE", "HOLD_LOITER", "ABORT_RTL"
    };
    return std::find(valid.begin(), valid.end(), intent) != valid.end();
}

inline bool has_only_keys(const json& object, const std::vector<std::string>& allowed) {
    if (!object.is_object()) return false;
    for (const auto& item : object.items()) {
        if (std::find(allowed.begin(), allowed.end(), item.key()) == allowed.end()) return false;
    }
    return true;
}

inline bool json_has_key(const json& obj, const std::string& key) {
    return obj.is_object() && obj.contains(key);
}

} // namespace

CFRValidator::CFRValidator(
    const Layer2Config& config,
    std::shared_ptr<const AircraftModel> aircraft_model,
    std::shared_ptr<const EnvironmentModel> env_model,
    std::shared_ptr<Clock> clock,
    std::shared_ptr<AuditLogger> logger
) : config_(config),
    aircraft_model_(aircraft_model),
    env_model_(env_model),
    clock_(clock ? clock : make_system_clock()),
    logger_(logger) {
    config_.validate();
    if (!aircraft_model_) {
        throw std::invalid_argument("aircraft_model cannot be null");
    }
}

CFRValidator::~CFRValidator() = default;

std::variant<ValidatedMissionPlan, ValidationRejection> CFRValidator::validate_json(
    const json& document,
    const AircraftState& state
) {
    auto parsed = deserialize_canonical_cfr(document);
    if (std::holds_alternative<ValidationRejection>(parsed)) return std::get<ValidationRejection>(parsed);
    return validate(std::get<CommandFlightRepresentation>(parsed), state);
}

std::variant<ValidatedMissionPlan, ValidationRejection> CFRValidator::validate(
    const CommandFlightRepresentation& cfr,
    const AircraftState& state
) {
    ValidationContext context;
    context.cfr = cfr;
    context.refined_cfr = cfr;
    context.state = state;
    context.validation_start_time_ms = clock_->now_ms();

    log_validation_start(cfr);

    const auto return_rejection = [&](std::optional<ValidationRejection> rejection) -> std::variant<ValidatedMissionPlan, ValidationRejection> {
        if (!rejection) return ValidatedMissionPlan{};
        if (rejection->command_id.empty()) rejection->command_id = cfr.command_id;
        log_validation_decision(context, nullptr, &rejection.value());
        return rejection.value();
    };

    if (auto rejection = validate_cfr_schema(cfr)) return return_rejection(std::move(rejection));
    if (auto rejection = validate_confidence_gate(cfr)) return return_rejection(std::move(rejection));
    if (auto rejection = validate_semantic_completeness(cfr)) return return_rejection(std::move(rejection));

    if (auto rejection = validate_state_freshness(state)) return return_rejection(std::move(rejection));

    if (auto rejection = validate_aircraft_state(state)) return return_rejection(std::move(rejection));

    if (auto rejection = validate_aircraft_model(cfr)) return return_rejection(std::move(rejection));

    if (auto rejection = validate_environment(cfr)) return return_rejection(std::move(rejection));

    if (auto rejection = run_simulation_and_constraints(context)) return return_rejection(std::move(rejection));

    if (auto rejection = run_refinement_loop(context)) return return_rejection(std::move(rejection));

    if (auto rejection = final_validation(context)) return return_rejection(std::move(rejection));

    const std::uint64_t created_at_ms = clock_->now_ms();
    ValidatedMissionPlan vmp = VMPBuilder::build(
        cfr, context.refined_cfr, state, context.constraint_results,
        created_at_ms, static_cast<std::uint64_t>(config_.vmp_ttl_s) * 1000ULL);
    vmp.predicted_trajectory = context.predicted_trajectory;
    vmp.refinement_history = context.refinement_history;
    vmp.aircraft_model_version = aircraft_model_->model_version;
    vmp.environment_version = env_model_ ? "environment-v1" : "unknown";
    vmp.config_version = "layer2-config-v1";

    log_validation_decision(context, &vmp, nullptr);
    return vmp;
}

std::optional<ValidationRejection> CFRValidator::validate_cfr_schema(const CommandFlightRepresentation& cfr) {
    try {
        cfr.validate();
        if (!is_valid_intent(cfr.intent)) {
            throw std::invalid_argument("Unsupported CFR intent: " + cfr.intent);
        }
        if (cfr.schema_version != "1.0") {
            throw std::invalid_argument("Unsupported CFR schema version: " + cfr.schema_version);
        }
        if (cfr.command_id.empty()) {
            throw std::invalid_argument("CFR command_id is empty");
        }
        if (cfr.parameters.is_null() || (!cfr.parameters.is_object() && !cfr.parameters.is_array())) {
            throw std::invalid_argument("CFR parameters must be an object or array");
        }

        if (cfr.intent == "ALTITUDE_CHANGE") {
            if (!has_only_keys(cfr.parameters, {"direction", "target_altitude"})) {
                throw std::invalid_argument("ALTITUDE_CHANGE contains unknown parameter fields");
            }
            if (cfr.parameters.contains("direction") && cfr.parameters["direction"] != "UP" && cfr.parameters["direction"] != "DOWN") {
                throw std::invalid_argument("ALTITUDE_CHANGE requires direction UP or DOWN");
            }
            if (!cfr.parameters.contains("target_altitude") || !cfr.parameters["target_altitude"].is_object()) {
                throw std::invalid_argument("ALTITUDE_CHANGE requires target_altitude");
            }
            const auto& alt = cfr.parameters["target_altitude"];
            if (!alt.contains("value") || !alt.contains("unit") || !alt.contains("reference_frame")) {
                throw std::invalid_argument("ALTITUDE_CHANGE target_altitude requires value, unit, and reference_frame");
            }
            const std::string ref = alt["reference_frame"].get<std::string>();
            if (ref != "AGL" && ref != "AMSL") {
                throw std::invalid_argument("ALTITUDE_CHANGE requires explicit AGL or AMSL reference frame");
            }
            if (!has_only_keys(alt, {"value", "unit", "reference_frame"})) {
                throw std::invalid_argument("ALTITUDE_CHANGE target_altitude contains unknown fields");
            }
        }

        if (cfr.intent == "WAYPOINT_NAVIGATION") {
            if (cfr.parameters.contains("target")) {
                if (!cfr.parameters["target"].is_object() || !has_only_keys(cfr.parameters["target"], {"kind", "name"}) || !cfr.parameters["target"].contains("kind") || !cfr.parameters["target"].contains("name")) {
                    throw std::invalid_argument("WAYPOINT_NAVIGATION target is invalid");
                }
            } else {
            if (!cfr.parameters.contains("waypoint") || !cfr.parameters["waypoint"].is_object()) {
                throw std::invalid_argument("WAYPOINT_NAVIGATION requires waypoint");
            }
            if (!has_only_keys(cfr.parameters, {"waypoint", "target_name"}) || !has_only_keys(cfr.parameters["waypoint"], {"latitude", "longitude", "altitude", "unit", "reference_frame"})) {
                throw std::invalid_argument("WAYPOINT_NAVIGATION contains unknown fields");
            }
            }
        }

        if (cfr.intent == "FORMATION_CHANGE") {
            if (!cfr.parameters.contains("formation") || !cfr.parameters["formation"].is_object()) {
                throw std::invalid_argument("FORMATION_CHANGE requires formation data");
            }
            if (!has_only_keys(cfr.parameters, {"formation"}) || !has_only_keys(cfr.parameters["formation"], {"type", "spacing_m"})) {
                throw std::invalid_argument("FORMATION_CHANGE contains unknown fields");
            }
        }

        if (cfr.intent == "HOLD_LOITER") {
            if (cfr.parameters.contains("mode")) {
                if (!has_only_keys(cfr.parameters, {"mode", "hold_position", "duration", "altitude"}) || (cfr.parameters["mode"] != "HOLD" && cfr.parameters["mode"] != "LOITER")) throw std::invalid_argument("HOLD_LOITER has invalid canonical parameters");
                if (!cfr.parameters.contains("hold_position") || !cfr.parameters["hold_position"].get<bool>()) throw std::invalid_argument("HOLD_LOITER requires hold_position = true");
                if (!cfr.parameters.contains("duration") || !cfr.parameters["duration"].is_object()) {
                    throw std::invalid_argument("HOLD_LOITER requires a duration");
                }
                const auto& duration = cfr.parameters["duration"];
                if (!has_only_keys(duration, {"value", "unit"}) || !duration.contains("value") ||
                    !duration["value"].is_number() || !std::isfinite(duration["value"].get<double>()) ||
                    duration["value"].get<double>() <= 0.0 || !duration.contains("unit") ||
                    !duration["unit"].is_string() ||
                    (duration["unit"] != "SECONDS" && duration["unit"] != "MINUTES" && duration["unit"] != "HOURS")) {
                    throw std::invalid_argument("HOLD_LOITER duration must be a positive finite quantity in seconds, minutes, or hours");
                }
            } else if (!cfr.parameters.contains("hold_position") || !cfr.parameters["hold_position"].get<bool>()) {
                throw std::invalid_argument("HOLD_LOITER requires hold_position = true");
            } else {
                if (!has_only_keys(cfr.parameters, {"hold_position", "duration_s"}) ||
                    !cfr.parameters.contains("duration_s") || !cfr.parameters["duration_s"].is_number_integer() ||
                    cfr.parameters["duration_s"].get<std::int64_t>() <= 0) {
                    throw std::invalid_argument("HOLD_LOITER requires a positive duration");
                }
            }
        }

        if (cfr.intent == "ABORT_RTL") {
            if (!has_only_keys(cfr.parameters, {"action"})) {
                throw std::invalid_argument("ABORT_RTL contains unknown fields");
            }
            if (!cfr.parameters.contains("action")) {
                throw std::invalid_argument("ABORT_RTL requires action");
            }
            if (cfr.parameters["action"] != "RTL") throw std::invalid_argument("ABORT_RTL action must be RTL");
        }

        for (const auto& active_constraint : cfr.constraints) {
            if (!active_constraint.parameters.is_object() || !active_constraint.parameters.contains("kind")) {
                throw std::invalid_argument("Constraint parameters require kind");
            }
            const std::string kind = active_constraint.parameters["kind"].get<std::string>();
            if (active_constraint.parameters.contains("operator") || active_constraint.parameters.contains("operand")) {
                if (!has_only_keys(active_constraint.parameters, {"kind", "operator", "operand"}) ||
                    !active_constraint.parameters.contains("operator") ||
                    !active_constraint.parameters.contains("operand")) {
                    throw std::invalid_argument("Canonical constraint contains unknown or missing fields");
                }
                const std::string operator_name = active_constraint.parameters["operator"].get<std::string>();
                const std::string expected = kind == "MAX_SPEED" || kind == "MAX_ALTITUDE" ? "LE" :
                    kind == "MIN_SPEED" || kind == "MIN_ALTITUDE" ? "GE" : "EXCLUDES";
                if (operator_name != expected || !active_constraint.parameters["operand"].is_object()) {
                    throw std::invalid_argument("Canonical constraint operator or operand is invalid");
                }
            } else {
                if ((kind == "MAX_SPEED" || kind == "MIN_SPEED") &&
                    !has_only_keys(active_constraint.parameters, {"kind", "limit", "unit"})) {
                    throw std::invalid_argument("Speed constraint contains unknown fields");
                }
                if ((kind == "MAX_ALTITUDE" || kind == "MIN_ALTITUDE") &&
                    !has_only_keys(active_constraint.parameters, {"kind", "limit", "unit", "reference_frame"})) {
                    throw std::invalid_argument("Altitude constraint contains unknown fields");
                }
                if (kind == "NO_FLY_ZONE" &&
                    !has_only_keys(active_constraint.parameters, {"kind", "name"})) {
                    throw std::invalid_argument("No-fly constraint contains unknown fields");
                }
            }
        }

        return std::nullopt;
    } catch (const std::exception& e) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = cfr.command_id;
        rejection.reason_code = "SCHEMA_FAILURE";
        rejection.reason_text = e.what();
        rejection.failed_stage = "schema_validation";
        rejection.rejected_at_ms = clock_->now_ms();
        return rejection;
    }
}

std::optional<ValidationRejection> CFRValidator::validate_confidence_gate(const CommandFlightRepresentation& cfr) {
    if (cfr.confidence >= config_.confidence_threshold) return std::nullopt;
    return ValidationRejection{"REJECTED", cfr.command_id, "SCHEMA_FAILURE", "CFR confidence is below the configured threshold", "schema_validation", "", 0, {}, {}, 0, {}, {}};
}

std::optional<ValidationRejection> CFRValidator::validate_semantic_completeness(const CommandFlightRepresentation& cfr) {
    const auto reject = [&](const std::string& text) {
        return std::optional<ValidationRejection>(ValidationRejection{"REJECTED", cfr.command_id, "SCHEMA_FAILURE", text, "schema_validation", "", 0, {}, {}, 0, {}, {}});
    };
    if (cfr.intent == "WAYPOINT_NAVIGATION") {
        if (cfr.parameters.contains("target")) {
            const auto& target = cfr.parameters["target"];
            if (!target.is_object() || !target.contains("kind") || !target.contains("name") || !target["kind"].is_string() || !target["name"].is_string() || target["name"].get<std::string>().empty()) return reject("WAYPOINT_NAVIGATION target is incomplete");
        } else {
            const auto& waypoint = cfr.parameters["waypoint"];
            for (const auto& key : {"latitude", "longitude", "altitude", "unit", "reference_frame"}) {
                if (!waypoint.contains(key)) return reject("WAYPOINT_NAVIGATION waypoint is incomplete");
            }
        }
    }
    if (cfr.intent == "FORMATION_CHANGE" && !cfr.parameters["formation"].contains("type")) return reject("FORMATION_CHANGE requires formation type");
    if (cfr.intent == "HOLD_LOITER") {
        if (cfr.parameters.contains("duration_s")) {
            if (!cfr.parameters["duration_s"].is_number() || cfr.parameters["duration_s"].get<double>() <= 0.0) return reject("HOLD_LOITER requires a positive duration_s");
        } else if (cfr.parameters.contains("duration")) {
            const auto& duration = cfr.parameters["duration"];
            if (!duration.is_object() || !duration.contains("value") || !duration.contains("unit") || !duration["value"].is_number() || duration["value"].get<double>() <= 0.0) return reject("HOLD_LOITER duration is invalid");
            if (duration["unit"] != "SECONDS" && duration["unit"] != "MINUTES" && duration["unit"] != "HOURS") return reject("HOLD_LOITER duration unit is invalid");
        }
    }
    if (cfr.intent == "ABORT_RTL" && (!cfr.parameters["action"].is_string() || cfr.parameters["action"].get<std::string>() != "RTL")) return reject("ABORT_RTL requires action RTL");
    return std::nullopt;
}

std::optional<ValidationRejection> CFRValidator::validate_aircraft_state(const AircraftState& state) {
    try {
        state.validate();
        return std::nullopt;
    } catch (const std::exception& e) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = "unknown";
        rejection.reason_code = "INVALID_AIRCRAFT_STATE";
        rejection.reason_text = e.what();
        rejection.failed_stage = "context_validation";
        rejection.rejected_at_ms = clock_->now_ms();
        return rejection;
    }
}

std::optional<ValidationRejection> CFRValidator::validate_state_freshness(const AircraftState& state) {
    if (state.timestamp_ms == 0) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = "unknown";
        rejection.reason_code = "STALE_CONTEXT";
        rejection.reason_text = "Aircraft state timestamp is missing or zero";
        rejection.failed_stage = "context_validation";
        rejection.rejected_at_ms = clock_->now_ms();
        return rejection;
    }
    const std::uint64_t now_ms = clock_->now_ms();
    if (state.timestamp_ms > now_ms) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = "unknown";
        rejection.reason_code = "FUTURE_TIMESTAMP";
        rejection.reason_text = "Aircraft state timestamp is later than the validator clock";
        rejection.failed_stage = "context_validation";
        rejection.rejected_at_ms = now_ms;
        return rejection;
    }
    const std::uint64_t age_ms = now_ms - state.timestamp_ms;
    if (age_ms > config_.max_state_age_ms) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = "unknown";
        rejection.reason_code = "STALE_CONTEXT";
        rejection.reason_text = "State age exceeds max_state_age_ms";
        rejection.failed_stage = "context_validation";
        rejection.rejected_at_ms = clock_->now_ms();
        return rejection;
    }
    return std::nullopt;
}

std::optional<ValidationRejection> CFRValidator::validate_aircraft_model(const CommandFlightRepresentation& cfr) {
    try {
        if (!aircraft_model_->is_complete || !aircraft_model_->has_control_model) {
            throw std::invalid_argument("Aircraft model lacks a complete control capability");
        }
        validate_finite(aircraft_model_->service_ceiling_ft, "service_ceiling_ft");
        validate_finite(aircraft_model_->max_airspeed_ms, "max_airspeed_ms");
        validate_finite(aircraft_model_->min_safe_altitude_ft_agl, "min_safe_altitude_ft_agl");
        aircraft_model_->validate_for_constraints(cfr.constraints);
    } catch (const std::exception& e) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = cfr.command_id;
        rejection.reason_code = "INVALID_AIRCRAFT_STATE";
        rejection.reason_text = e.what();
        rejection.failed_stage = "aircraft_compatibility";
        rejection.rejected_at_ms = clock_->now_ms();
        return rejection;
    }

    const json& params = cfr.parameters;
    if (cfr.intent == "ALTITUDE_CHANGE") {
        double target_alt = 0.0;
        const auto target_alt_key = params.contains("target_altitude") ? "target_altitude" : "altitude";
        if (json_has_key(params, target_alt_key) && params[target_alt_key].contains("value")) {
            target_alt = params[target_alt_key]["value"].get<double>();
            const std::string unit = params[target_alt_key].contains("unit") ? params[target_alt_key]["unit"].get<std::string>() : "METERS";
            const double alt_meters = convert_to_meters(target_alt, canonical_unit(unit));
            const double service_ceiling_m = aircraft_model_->service_ceiling_ft * 0.3048;
            if (alt_meters > service_ceiling_m) {
                ValidationRejection rejection;
                rejection.status = "REJECTED";
                rejection.command_id = cfr.command_id;
                rejection.reason_code = "INFEASIBLE_REQUEST";
                rejection.reason_text = "Requested altitude exceeds aircraft capability";
                rejection.failed_stage = "aircraft_compatibility";
                rejection.rejected_at_ms = clock_->now_ms();
                return rejection;
            }
            const auto& target = params[target_alt_key];
            if (target["reference_frame"].get<std::string>() == "AGL" &&
                alt_meters < aircraft_model_->min_safe_altitude_ft_agl * 0.3048) {
                ValidationRejection rejection;
                rejection.status = "REJECTED";
                rejection.command_id = cfr.command_id;
                rejection.reason_code = "SAFETY_POLICY_REJECTION";
                rejection.reason_text = "Requested altitude is below aircraft safe altitude capability";
                rejection.failed_stage = "aircraft_compatibility";
                rejection.rejected_at_ms = clock_->now_ms();
                return rejection;
            }
        }
    }

    return std::nullopt;
}

std::optional<ValidationRejection> CFRValidator::validate_environment(const CommandFlightRepresentation& cfr) {
    if (env_model_ && !env_model_->allow_simulation) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = cfr.command_id;
        rejection.reason_code = "SAFETY_POLICY_REJECTION";
        rejection.reason_text = "Environment model rejects command execution";
        rejection.failed_stage = "context_validation";
        rejection.rejected_at_ms = clock_->now_ms();
        return rejection;
    }
    if (env_model_ && env_model_->has_geographic_context) {
        for (const auto& zone : env_model_->no_fly_zones) {
            (void)zone;
        }
    }
    return std::nullopt;
}

std::optional<ValidationRejection> CFRValidator::run_simulation_and_constraints(ValidationContext& context) {
    context.constraint_results.clear();
    const auto& cfr = context.cfr;

    const auto feasibility = Simulator::check_feasibility(cfr, context.state, *aircraft_model_);
    if (!feasibility.first) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = cfr.command_id;
        rejection.reason_code = "INFEASIBLE_REQUEST";
        rejection.reason_text = feasibility.second;
        rejection.failed_stage = "feasibility_check";
        rejection.rejected_at_ms = clock_->now_ms();
        return rejection;
    }

    context.predicted_trajectory = Simulator::simulate(
        cfr, context.state, *aircraft_model_, config_.simulation_horizon_s, config_.simulation_step_s);

    for (const auto& constraint : cfr.constraints) {
        ConstraintResult result;
        try {
            result = ConstraintEngine::evaluate(constraint, context.state, cfr, env_model_.get());
        } catch (const std::exception& exception) {
            ValidationRejection rejection;
            rejection.status = "REJECTED";
            rejection.command_id = cfr.command_id;
            rejection.reason_code = "SAFETY_POLICY_REJECTION";
            rejection.reason_text = exception.what();
            rejection.failed_stage = "constraint_validation";
            rejection.rejected_at_ms = clock_->now_ms();
            return rejection;
        }
        context.constraint_results.push_back(result);

        if (result.status == ConstraintStatus::FAIL || result.status == ConstraintStatus::UNKNOWN) {
            ValidationRejection rejection;
            rejection.status = "REJECTED";
            rejection.command_id = cfr.command_id;
            rejection.reason_code = result.status == ConstraintStatus::FAIL ? "CONSTRAINT_VIOLATION" : "SAFETY_POLICY_REJECTION";
            rejection.reason_text = result.message;
            rejection.failed_stage = "constraint_validation";
            rejection.rejected_at_ms = clock_->now_ms();
            rejection.violated_constraints.push_back(result);
            return rejection;
        }
    }

    const json& params = cfr.parameters;
    if (cfr.intent == "ALTITUDE_CHANGE") {
        if (json_has_key(params, "target_altitude")) {
            const auto& alt = params["target_altitude"];
            if (alt.contains("unit") && alt.contains("value")) {
                const std::string unit = canonical_unit(alt["unit"].get<std::string>());
                const double altitude_m = convert_to_meters(alt["value"].get<double>(), unit);
                const double aircraft_ceiling = aircraft_model_->service_ceiling_ft * 0.3048;
                if (altitude_m > aircraft_ceiling) {
                    ValidationRejection rejection;
                    rejection.status = "REJECTED";
                    rejection.command_id = cfr.command_id;
                    rejection.reason_code = "INFEASIBLE_REQUEST";
                    rejection.reason_text = "Target altitude exceeds aircraft service ceiling";
                    rejection.failed_stage = "feasibility_check";
                    rejection.rejected_at_ms = clock_->now_ms();
                    return rejection;
                }
            }
        }
    }

    context.refined_cfr = cfr;
    return std::nullopt;
}

std::optional<ValidationRejection> CFRValidator::run_refinement_loop(ValidationContext& context) {
    if (config_.max_refinement_iterations == 0) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = context.cfr.command_id;
        rejection.reason_code = "REFINEMENT_FAILURE";
        rejection.reason_text = "Refinement requires at least one permitted iteration";
        rejection.failed_stage = "refinement";
        rejection.rejected_at_ms = clock_->now_ms();
        rejection.refinement_iterations_attempted = 0;
        return rejection;
    }

    const auto refined = RefinementEngine::refine(
        context.cfr, context.state, config_.max_refinement_iterations);
    if (!refined || !RefinementEngine::semantically_equivalent(context.cfr, *refined)) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = context.cfr.command_id;
        rejection.reason_code = "REFINEMENT_FAILURE";
        rejection.reason_text = "No semantically equivalent refined candidate was produced";
        rejection.failed_stage = "refinement";
        rejection.rejected_at_ms = clock_->now_ms();
        rejection.refinement_iterations_attempted = config_.max_refinement_iterations;
        return rejection;
    }
    context.refined_cfr = *refined;
    return std::nullopt;
}

std::optional<ValidationRejection> CFRValidator::final_validation(const ValidationContext& context) {
    const auto& cfr = context.cfr;
    const auto& refined = context.refined_cfr;
    if (cfr.command_id != refined.command_id || cfr.intent != refined.intent) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = cfr.command_id;
        rejection.reason_code = "REFINEMENT_FAILURE";
        rejection.reason_text = "Refinement changed immutable CFR semantics";
        rejection.failed_stage = "refinement";
        rejection.rejected_at_ms = clock_->now_ms();
        return rejection;
    }
    if (cfr.parameters != refined.parameters) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = cfr.command_id;
        rejection.reason_code = "REFINEMENT_FAILURE";
        rejection.reason_text = "Refinement changed CFR parameters";
        rejection.failed_stage = "refinement";
        rejection.rejected_at_ms = clock_->now_ms();
        return rejection;
    }
    if (!RefinementEngine::semantically_equivalent(cfr, refined)) {
        ValidationRejection rejection;
        rejection.status = "REJECTED";
        rejection.command_id = cfr.command_id;
        rejection.reason_code = "REFINEMENT_FAILURE";
        rejection.reason_text = "Refinement changed active constraints";
        rejection.failed_stage = "refinement";
        rejection.rejected_at_ms = clock_->now_ms();
        return rejection;
    }
    for (const auto& result : context.constraint_results) {
        if (result.status != ConstraintStatus::PASS) {
            ValidationRejection rejection;
            rejection.status = "REJECTED";
            rejection.command_id = cfr.command_id;
            rejection.reason_code = "CONSTRAINT_VIOLATION";
            rejection.reason_text = "Final validation contains a non-passing constraint";
            rejection.failed_stage = "constraint_validation";
            rejection.rejected_at_ms = clock_->now_ms();
            rejection.violated_constraints.push_back(result);
            return rejection;
        }
    }
    return std::nullopt;
}

void CFRValidator::log_validation_start(const CommandFlightRepresentation& cfr) {
    if (logger_) {
        (void)cfr;
    }
}

void CFRValidator::log_validation_decision(
    const ValidationContext& context,
    const ValidatedMissionPlan* vmp,
    const ValidationRejection* rejection
) {
    if (logger_) {
        (void)context;
        (void)vmp;
        (void)rejection;
    }
}

std::shared_ptr<Clock> make_system_clock();

} // namespace cfr_validator
