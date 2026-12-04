#include <gtest/gtest.h>

#include "cfr_validator/validator.hpp"

using namespace cfr_validator;

namespace {

Layer2Config config(std::uint32_t max_refinement_iterations = 3) {
    Layer2Config value{};
    value.confidence_threshold = 0.75;
    value.max_state_age_ms = 5000;
    value.simulation_horizon_s = 10;
    value.simulation_step_s = 1;
    value.max_refinement_iterations = max_refinement_iterations;
    value.vmp_ttl_s = 30;
    value.stall_speed_margin_factor = 1.15;
    value.minimum_safe_altitude_ft_agl = 500.0;
    value.max_positive_load_factor_g = 4.0;
    return value;
}

std::shared_ptr<AircraftModel> aircraft() {
    auto value = std::make_shared<AircraftModel>();
    value->model_id = "acceptance-aircraft";
    value->model_version = "1.0";
    value->stall_speed_ms = 8.0;
    value->max_airspeed_ms = 60.0;
    value->cruise_speed_ms = 25.0;
    value->service_ceiling_ft = 20000.0;
    value->min_safe_altitude_ft_agl = 50.0;
    value->max_positive_load_factor_g = 4.0;
    value->has_control_model = true;
    value->is_complete = true;
    return value;
}

std::shared_ptr<EnvironmentModel> environment() {
    auto value = std::make_shared<EnvironmentModel>();
    value->allow_simulation = true;
    value->has_geographic_context = false;
    return value;
}

AircraftState state() {
    AircraftState value{};
    value.position = {37.0, -122.0, 100.0};
    value.velocity = {5.0, 3.0, -1.0};
    value.heading = 45.0;
    value.pitch = 5.0;
    value.roll = 0.0;
    value.airspeed = 12.0;
    value.altitude_agl = 25.0;
    value.altitude_amsl = 120.0;
    value.vertical_velocity = -1.0;
    value.fuel_remaining_percent = 85.0;
    value.energy_state = 0.9;
    value.is_valid = true;
    value.position_valid = true;
    value.velocity_valid = true;
    value.airspeed_valid = true;
    value.timestamp_ms = 1000000;
    return value;
}

ConstraintSpec constraint(const std::string& kind, double limit = 25.0, const std::string& unit = "MPS") {
    json parameters{{"kind", kind}, {"limit", limit}, {"unit", unit}};
    if (kind == "MIN_ALTITUDE" || kind == "MAX_ALTITUDE") parameters["reference_frame"] = "AGL";
    if (kind == "NO_FLY_ZONE") parameters = json{{"kind", kind}, {"name", "ALPHA"}};
    return ConstraintSpec{kind, kind + " acceptance constraint", ConstraintType::HARD, parameters};
}

CommandFlightRepresentation cfr_for(const std::string& intent) {
    CommandFlightRepresentation value;
    value.schema_version = "1.0";
    value.command_id = "accept-" + intent;
    value.intent = intent;
    value.parameters = json::object();
    value.confidence = 0.95;
    value.clarification_needed = false;
    if (intent == "ALTITUDE_CHANGE") value.parameters["target_altitude"] = {{"value", 60.0}, {"unit", "METERS"}, {"reference_frame", "AGL"}};
    if (intent == "WAYPOINT_NAVIGATION") value.parameters["waypoint"] = {{"latitude", 37.1}, {"longitude", -122.1}, {"altitude", 60.0}, {"unit", "METERS"}, {"reference_frame", "AGL"}};
    if (intent == "FORMATION_CHANGE") value.parameters["formation"] = {{"type", "VEE"}, {"spacing_m", 30.0}};
    if (intent == "HOLD_LOITER") value.parameters = {{"hold_position", true}, {"duration_s", 30}};
    if (intent == "ABORT_RTL") value.parameters = {{"action", "RTL"}};
    value.constraints = {constraint("MAX_SPEED"), constraint("MIN_ALTITUDE", 10.0, "METERS")};
    return value;
}

std::variant<ValidatedMissionPlan, ValidationRejection> validate(
    const CommandFlightRepresentation& cfr,
    const AircraftState& current_state,
    const Layer2Config& current_config = config(),
    const std::shared_ptr<AircraftModel>& current_aircraft = aircraft(),
    const std::shared_ptr<EnvironmentModel>& current_environment = environment(),
    std::uint64_t now_ms = 1000000) {
    return CFRValidator(current_config, current_aircraft, current_environment, make_test_clock(now_ms)).validate(cfr, current_state);
}

ValidationRejection rejection_of(const std::variant<ValidatedMissionPlan, ValidationRejection>& result) {
    EXPECT_TRUE(std::holds_alternative<ValidationRejection>(result));
    return std::get<ValidationRejection>(result);
}

ValidatedMissionPlan vmp_of(const std::variant<ValidatedMissionPlan, ValidationRejection>& result) {
    EXPECT_TRUE(std::holds_alternative<ValidatedMissionPlan>(result));
    return std::get<ValidatedMissionPlan>(result);
}

} // namespace

TEST(Layer2Acceptance, EachIntentProducesSemanticallyPreservedVmp) {
    for (const auto& intent : {"ALTITUDE_CHANGE", "WAYPOINT_NAVIGATION", "FORMATION_CHANGE", "HOLD_LOITER", "ABORT_RTL"}) {
        const auto cfr = cfr_for(intent);
        const auto result = validate(cfr, state());
        const auto& vmp = vmp_of(result);
        EXPECT_EQ(vmp.status, "VALIDATED");
        EXPECT_EQ(vmp.command_id, cfr.command_id);
        EXPECT_EQ(vmp.original_cfr.intent, cfr.intent);
        EXPECT_EQ(vmp.validated_cfr.intent, cfr.intent);
        EXPECT_EQ(vmp.validated_cfr.parameters, cfr.parameters);
        EXPECT_EQ(vmp.validated_cfr.constraints.size(), cfr.constraints.size());
    }
}

TEST(Layer2Acceptance, IntentMissingRequiredFieldsAreRejected) {
    for (const auto& intent : {"ALTITUDE_CHANGE", "WAYPOINT_NAVIGATION", "FORMATION_CHANGE", "HOLD_LOITER", "ABORT_RTL"}) {
        auto cfr = cfr_for(intent);
        cfr.parameters = json::object();
        const auto& rejection = rejection_of(validate(cfr, state()));
        EXPECT_EQ(rejection.reason_code, "SCHEMA_FAILURE");
        EXPECT_EQ(rejection.failed_stage, "schema_validation");
        EXPECT_EQ(rejection.command_id, cfr.command_id);
    }
}

TEST(Layer2Acceptance, HoldDurationIsRequiredAndMustBePositive) {
    auto cfr = cfr_for("HOLD_LOITER");
    cfr.parameters = {
        {"mode", "LOITER"},
        {"hold_position", true},
        {"duration", {{"value", 30.0}, {"unit", "SECONDS"}}}
    };
    EXPECT_TRUE(std::holds_alternative<ValidatedMissionPlan>(validate(cfr, state())));

    cfr.parameters.erase("duration");
    auto rejection = rejection_of(validate(cfr, state()));
    EXPECT_NE(rejection.reason_text.find("duration"), std::string::npos);

    for (const auto& duration : {
        json{{"value", 0.0}, {"unit", "SECONDS"}},
        json{{"value", -5.0}, {"unit", "SECONDS"}},
        json{{"value", 5.0}, {"unit", "DAYS"}},
        json{{"value", "30"}, {"unit", "SECONDS"}}
    }) {
        cfr.parameters["duration"] = duration;
        EXPECT_EQ(rejection_of(validate(cfr, state())).failed_stage, "schema_validation");
    }

    cfr.parameters = {{"hold_position", true}, {"duration_s", 0}};
    EXPECT_EQ(rejection_of(validate(cfr, state())).failed_stage, "schema_validation");
    cfr.parameters["duration_s"] = -5;
    EXPECT_EQ(rejection_of(validate(cfr, state())).failed_stage, "schema_validation");
}

TEST(Layer2Acceptance, CanonicalJsonBoundaryRequiresHoldDuration) {
    json document{
        {"schema_version", "1.0"},
        {"command_id", "cmd-hold-json"},
        {"intent", "HOLD_LOITER"},
        {"parameters", {
            {"mode", "LOITER"},
            {"hold_position", true},
            {"duration", {{"value", 30.0}, {"unit", "SECONDS"}}}
        }},
        {"constraints", json::array()}
    };
    const auto validate_document = [](const json& value) {
        CFRValidator validator(config(), aircraft(), environment(), make_test_clock(1000000));
        return validator.validate_json(value, state());
    };
    EXPECT_TRUE(std::holds_alternative<ValidatedMissionPlan>(validate_document(document)));

    document["parameters"].erase("duration");
    auto rejection = rejection_of(validate_document(document));
    EXPECT_NE(rejection.reason_text.find("duration"), std::string::npos);

    document["parameters"]["duration"] = {{"value", 0.0}, {"unit", "SECONDS"}};
    rejection = rejection_of(validate_document(document));
    EXPECT_NE(rejection.reason_text.find("positive"), std::string::npos);
}

TEST(Layer2Acceptance, SchemaRejectsMalformedRootValues) {
    auto cfr = cfr_for("ALTITUDE_CHANGE");
    cfr.schema_version.clear();
    EXPECT_EQ(rejection_of(validate(cfr, state())).reason_code, "SCHEMA_FAILURE");
    cfr = cfr_for("ALTITUDE_CHANGE");
    cfr.schema_version = "9.0";
    EXPECT_EQ(rejection_of(validate(cfr, state())).reason_code, "SCHEMA_FAILURE");
    cfr = cfr_for("ALTITUDE_CHANGE");
    cfr.command_id.clear();
    EXPECT_EQ(rejection_of(validate(cfr, state())).reason_code, "SCHEMA_FAILURE");
    cfr = cfr_for("ALTITUDE_CHANGE");
    cfr.intent = "UNSUPPORTED";
    EXPECT_EQ(rejection_of(validate(cfr, state())).reason_code, "SCHEMA_FAILURE");
    cfr = cfr_for("ALTITUDE_CHANGE");
    cfr.confidence = 0.1;
    EXPECT_EQ(rejection_of(validate(cfr, state())).reason_code, "SCHEMA_FAILURE");
}

TEST(Layer2Acceptance, SchemaRejectsUnknownAndMalformedParameterFields) {
    auto cfr = cfr_for("ALTITUDE_CHANGE");
    cfr.parameters["unexpected"] = true;
    EXPECT_EQ(rejection_of(validate(cfr, state())).failed_stage, "schema_validation");
    cfr = cfr_for("ALTITUDE_CHANGE");
    cfr.parameters["target_altitude"].erase("reference_frame");
    EXPECT_EQ(rejection_of(validate(cfr, state())).failed_stage, "schema_validation");
    cfr = cfr_for("FORMATION_CHANGE");
    cfr.parameters["formation"]["unexpected"] = true;
    EXPECT_EQ(rejection_of(validate(cfr, state())).failed_stage, "schema_validation");
}

TEST(Layer2Acceptance, EveryConstraintPassesWithCorrectUnits) {
    auto current_state = state();
    const auto current_cfr = cfr_for("ALTITUDE_CHANGE");
    EXPECT_EQ(ConstraintEngine::evaluate(constraint("MAX_SPEED", 30.0, "KMH"), current_state, current_cfr, nullptr).status, ConstraintStatus::PASS);
    EXPECT_EQ(ConstraintEngine::evaluate(constraint("MIN_SPEED", 10.0, "MPS"), current_state, current_cfr, nullptr).status, ConstraintStatus::PASS);
    EXPECT_EQ(ConstraintEngine::evaluate(constraint("MAX_ALTITUDE", 100.0, "METERS"), current_state, current_cfr, nullptr).status, ConstraintStatus::PASS);
    EXPECT_EQ(ConstraintEngine::evaluate(constraint("MIN_ALTITUDE", 10.0, "METERS"), current_state, current_cfr, nullptr).status, ConstraintStatus::PASS);
    EXPECT_EQ(ConstraintEngine::evaluate(constraint("NO_FLY_ZONE"), current_state, current_cfr, environment().get()).status, ConstraintStatus::PASS);
}

TEST(Layer2Acceptance, ConstraintViolationsProduceTheRequiredRejection) {
    for (const auto& kind : {"MAX_SPEED", "MIN_SPEED", "MAX_ALTITUDE", "MIN_ALTITUDE"}) {
        auto cfr = cfr_for("ALTITUDE_CHANGE");
        cfr.constraints = {constraint(kind, kind == std::string("MIN_SPEED") ? 100.0 : (kind == std::string("MAX_SPEED") ? 1.0 : (kind == std::string("MAX_ALTITUDE") ? 1.0 : 100.0)), kind == std::string("MIN_SPEED") || kind == std::string("MAX_SPEED") ? "MPS" : "METERS")};
        const auto& rejection = rejection_of(validate(cfr, state()));
        EXPECT_EQ(rejection.reason_code, "CONSTRAINT_VIOLATION");
        EXPECT_EQ(rejection.failed_stage, "constraint_validation");
        EXPECT_FALSE(rejection.reason_text.empty());
    }
}

TEST(Layer2Acceptance, NoFlyConflictFailsAndNeutralCasePasses) {
    auto cfr = cfr_for("WAYPOINT_NAVIGATION");
    cfr.parameters["target_name"] = "ALPHA";
    auto env = environment();
    env->no_fly_zones = {"ALPHA"};
    cfr.constraints = {constraint("NO_FLY_ZONE")};
    const auto& rejection = rejection_of(validate(cfr, state(), config(), aircraft(), env));
    EXPECT_EQ(rejection.reason_code, "CONSTRAINT_VIOLATION");
    EXPECT_EQ(rejection.failed_stage, "constraint_validation");
    cfr.parameters.erase("target_name");
    env->no_fly_zones.clear();
    EXPECT_TRUE(std::holds_alternative<ValidatedMissionPlan>(validate(cfr, state(), config(), aircraft(), env)));
}

TEST(Layer2Acceptance, AltitudeConstraintsRequireReferenceFrame) {
    auto spec = constraint("MIN_ALTITUDE", 10.0, "METERS");
    spec.parameters.erase("reference_frame");
    const auto result = ConstraintEngine::evaluate(spec, state(), cfr_for("ALTITUDE_CHANGE"), nullptr);
    EXPECT_EQ(result.status, ConstraintStatus::UNKNOWN);
    auto cfr = cfr_for("ALTITUDE_CHANGE");
    cfr.constraints = {spec};
    const auto& rejection = rejection_of(validate(cfr, state()));
    EXPECT_EQ(rejection.reason_code, "SAFETY_POLICY_REJECTION");
}

TEST(Layer2Acceptance, UnknownConstraintFieldsRejectAndUnrelatedPassingConstraintsDoNot) {
    auto malformed = cfr_for("ALTITUDE_CHANGE");
    malformed.constraints.front().parameters["unexpected"] = true;
    const auto& malformed_rejection = rejection_of(validate(malformed, state()));
    EXPECT_EQ(malformed_rejection.reason_code, "SCHEMA_FAILURE");
    EXPECT_EQ(malformed_rejection.failed_stage, "schema_validation");

    auto unrelated = cfr_for("ALTITUDE_CHANGE");
    unrelated.constraints = {constraint("MIN_SPEED", 1.0, "MPS"), constraint("MAX_ALTITUDE", 1000.0, "METERS")};
    const auto result = validate(unrelated, state());
    ASSERT_TRUE(std::holds_alternative<ValidatedMissionPlan>(result));
    EXPECT_EQ(std::get<ValidatedMissionPlan>(result).constraint_results.size(), 2U);
}

TEST(Layer2Acceptance, StaleInvalidFutureAndBoundaryStatesAreRejectedOrAccepted) {
    auto stale = state();
    EXPECT_EQ(rejection_of(validate(cfr_for("ALTITUDE_CHANGE"), stale, config(), aircraft(), environment(), 1005001)).reason_code, "STALE_CONTEXT");
    auto future = state();
    future.timestamp_ms = 1000001;
    EXPECT_EQ(rejection_of(validate(cfr_for("ALTITUDE_CHANGE"), future)).reason_code, "FUTURE_TIMESTAMP");
    auto equal = state();
    equal.timestamp_ms = 1000000;
    EXPECT_TRUE(std::holds_alternative<ValidatedMissionPlan>(validate(cfr_for("ALTITUDE_CHANGE"), equal)));
    auto invalid = state();
    invalid.is_valid = false;
    EXPECT_EQ(rejection_of(validate(cfr_for("ALTITUDE_CHANGE"), invalid)).reason_code, "INVALID_AIRCRAFT_STATE");
    auto boundary = state();
    boundary.timestamp_ms = 995000;
    EXPECT_TRUE(std::holds_alternative<ValidatedMissionPlan>(validate(cfr_for("ALTITUDE_CHANGE"), boundary)));
}

TEST(Layer2Acceptance, AircraftCompatibilityRejectsIncompleteCeilingAndUnsafeAltitude) {
    auto incomplete = aircraft();
    incomplete->has_control_model = false;
    auto rejection = rejection_of(validate(cfr_for("ALTITUDE_CHANGE"), state(), config(), incomplete));
    EXPECT_EQ(rejection.failed_stage, "aircraft_compatibility");
    EXPECT_EQ(rejection.reason_code, "INVALID_AIRCRAFT_STATE");
    auto low_ceiling = aircraft();
    low_ceiling->service_ceiling_ft = 100.0;
    rejection = rejection_of(validate(cfr_for("ALTITUDE_CHANGE"), state(), config(), low_ceiling));
    EXPECT_EQ(rejection.failed_stage, "aircraft_compatibility");
    EXPECT_EQ(rejection.reason_code, "INFEASIBLE_REQUEST");
    auto cfr = cfr_for("ALTITUDE_CHANGE");
    cfr.parameters["target_altitude"]["value"] = 1.0;
    rejection = rejection_of(validate(cfr, state()));
    EXPECT_EQ(rejection.failed_stage, "aircraft_compatibility");
    EXPECT_EQ(rejection.reason_code, "SAFETY_POLICY_REJECTION");
}

TEST(Layer2Acceptance, SimulatorChecksFeasibilityAndGeneratesTrajectory) {
    auto current_cfr = cfr_for("ALTITUDE_CHANGE");
    auto current_state = state();
    auto current_aircraft = aircraft();
    auto feasible = Simulator::check_feasibility(current_cfr, current_state, *current_aircraft);
    EXPECT_TRUE(feasible.first);
    const auto trajectory = Simulator::simulate(current_cfr, current_state, *current_aircraft, 10, 1);
    EXPECT_EQ(trajectory.size(), 11U);
    EXPECT_EQ(trajectory.back().time_s, 10U);
    current_state.airspeed = 100.0;
    feasible = Simulator::check_feasibility(current_cfr, current_state, *current_aircraft);
    EXPECT_FALSE(feasible.first);
    const auto& rejection = rejection_of(validate(current_cfr, current_state));
    EXPECT_EQ(rejection.reason_code, "INFEASIBLE_REQUEST");
    EXPECT_EQ(rejection.failed_stage, "feasibility_check");
}

TEST(Layer2Acceptance, SafetyPolicyProducesNoVmp) {
    auto env = environment();
    env->allow_simulation = false;
    const auto& rejection = rejection_of(validate(cfr_for("ALTITUDE_CHANGE"), state(), config(), aircraft(), env));
    EXPECT_EQ(rejection.reason_code, "SAFETY_POLICY_REJECTION");
    EXPECT_EQ(rejection.failed_stage, "context_validation");
}

TEST(Layer2Acceptance, MissingRequiredValidityIndicatorsProduceNoVmp) {
    auto current_state = state();
    current_state.position_valid = false;
    const auto& rejection = rejection_of(validate(cfr_for("ALTITUDE_CHANGE"), current_state));
    EXPECT_EQ(rejection.reason_code, "INVALID_AIRCRAFT_STATE");
    EXPECT_EQ(rejection.failed_stage, "context_validation");
}

TEST(Layer2Acceptance, RefinementPreservesImmutableSemantics) {
    const auto original = cfr_for("WAYPOINT_NAVIGATION");
    auto candidate = original;
    EXPECT_TRUE(RefinementEngine::semantically_equivalent(original, candidate));
    candidate.intent = "ABORT_RTL";
    EXPECT_FALSE(RefinementEngine::semantically_equivalent(original, candidate));
    candidate = original;
    candidate.parameters["waypoint"]["latitude"] = 99.0;
    EXPECT_FALSE(RefinementEngine::semantically_equivalent(original, candidate));
    candidate = original;
    candidate.constraints.pop_back();
    EXPECT_FALSE(RefinementEngine::semantically_equivalent(original, candidate));
    EXPECT_FALSE(RefinementEngine::refine(original, state(), 0).has_value());
}

TEST(Layer2Acceptance, RefinementBoundAndNoVmpInvariant) {
    const auto& rejection = rejection_of(validate(cfr_for("ALTITUDE_CHANGE"), state(), config(0)));
    EXPECT_EQ(rejection.reason_code, "REFINEMENT_FAILURE");
    EXPECT_EQ(rejection.failed_stage, "refinement");
}

TEST(Layer2Acceptance, VmpBuilderPreservesCfrAndExpiry) {
    const auto cfr = cfr_for("ABORT_RTL");
    const auto vmp = VMPBuilder::build(cfr, cfr, state(), {}, 1000, 30000);
    EXPECT_EQ(vmp.status, "VALIDATED");
    EXPECT_EQ(vmp.command_id, cfr.command_id);
    EXPECT_EQ(vmp.original_cfr.intent, cfr.intent);
    EXPECT_EQ(vmp.validated_cfr.parameters, cfr.parameters);
    EXPECT_EQ(vmp.vmp_created_at_ms, 1000U);
    EXPECT_EQ(vmp.vmp_expires_at_ms, 31000U);
    EXPECT_FALSE(vmp.is_expired(30999));
    EXPECT_TRUE(vmp.is_expired(31000));
    EXPECT_TRUE(vmp.is_expired(31001));
}

TEST(Layer2Acceptance, RejectionMatrixPreservesCommandAndNeverReturnsVmp) {
    auto cfr = cfr_for("ALTITUDE_CHANGE");
    auto current_state = state();
    cfr.schema_version = "bad";
    auto result = validate(cfr, current_state);
    auto rejection = rejection_of(result);
    EXPECT_EQ(rejection.reason_code, "SCHEMA_FAILURE");
    EXPECT_EQ(rejection.command_id, cfr.command_id);
    EXPECT_FALSE(std::holds_alternative<ValidatedMissionPlan>(result));

    current_state.timestamp_ms = 1;
    rejection = rejection_of(validate(cfr_for("ALTITUDE_CHANGE"), current_state));
    EXPECT_EQ(rejection.reason_code, "STALE_CONTEXT");
    EXPECT_FALSE(rejection.reason_text.empty());

    auto violating = cfr_for("ALTITUDE_CHANGE");
    violating.constraints = {constraint("MAX_SPEED", 1.0)};
    rejection = rejection_of(validate(violating, state()));
    EXPECT_EQ(rejection.reason_code, "CONSTRAINT_VIOLATION");
    EXPECT_FALSE(std::holds_alternative<ValidatedMissionPlan>(validate(violating, state())));
}
