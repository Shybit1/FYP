#include <gtest/gtest.h>

#include "cfr_validator/json_boundary.hpp"
#include "cfr_validator/geographic_no_fly.hpp"
#include "cfr_validator/trajectory_generator.hpp"
#include "cfr_validator/validator.hpp"

#include <cmath>
#include <limits>

using namespace cfr_validator;

namespace {

AircraftState runtime_state() {
    AircraftState value{};
    value.position = {37.0, -122.0, 100.0};
    value.velocity = {3.0, 4.0, 0.0};
    value.heading = 90.0;
    value.pitch = 0.0;
    value.roll = 0.0;
    value.airspeed = 10.0;
    value.altitude_agl = 50.0;
    value.altitude_amsl = 150.0;
    value.vertical_velocity = 0.0;
    value.fuel_remaining_percent = 80.0;
    value.energy_state = 0.9;
    value.is_valid = true;
    value.position_valid = true;
    value.velocity_valid = true;
    value.airspeed_valid = true;
    value.timestamp_ms = 1000;
    return value;
}

ConstraintSpec constraint(const std::string& kind, double limit, const std::string& unit = "MPS") {
    json parameters;
    if (kind == "NO_FLY_ZONE") {
        parameters = json{{"kind", kind}, {"operator", "EXCLUDES"}, {"operand", json{{"kind", "ZONE"}, {"name", "ALPHA"}}}};
    } else if (kind == "MAX_SPEED" || kind == "MIN_SPEED") {
        parameters = json{{"kind", kind}, {"operator", kind == "MAX_SPEED" ? "LE" : "GE"}, {"operand", json{{"value", limit}, {"unit", unit}}}};
    } else {
        parameters = json{{"kind", kind}, {"operator", kind == "MAX_ALTITUDE" ? "LE" : "GE"}, {"operand", json{{"value", limit}, {"unit", unit}, {"reference_frame", "AGL"}}}};
    }
    return ConstraintSpec{kind, kind + " constraint", ConstraintType::HARD, parameters};
}

CommandFlightRepresentation cfr_for(const std::string& intent) {
    CommandFlightRepresentation cfr;
    cfr.schema_version = "1.0";
    cfr.command_id = "cmd-" + intent;
    cfr.intent = intent;
    cfr.parameters = json::object();
    cfr.confidence = 0.95;
    cfr.clarification_needed = false;
    if (intent == "ALTITUDE_CHANGE") cfr.parameters = {{"direction", "UP"}, {"target_altitude", {{"value", 80.0}, {"unit", "METERS"}, {"reference_frame", "AGL"}}}};
    if (intent == "WAYPOINT_NAVIGATION") cfr.parameters = {{"target", {{"kind", "WAYPOINT"}, {"name", "ALPHA"}}}};
    if (intent == "FORMATION_CHANGE") cfr.parameters = {{"formation", {{"type", "VEE"}}}};
    if (intent == "HOLD_LOITER") cfr.parameters = {{"mode", "LOITER"}, {"hold_position", true}, {"duration", {{"value", 5.0}, {"unit", "SECONDS"}}}};
    if (intent == "ABORT_RTL") cfr.parameters = {{"action", "RTL"}};
    cfr.constraints = {constraint("MAX_SPEED", 20.0), constraint("MIN_ALTITUDE", 10.0, "METERS")};
    return cfr;
}

ValidatedMissionPlan vmp_for(const std::string& intent) {
    const auto cfr = cfr_for(intent);
    ValidatedMissionPlan vmp;
    vmp.status = "VALIDATED";
    vmp.command_id = cfr.command_id;
    vmp.schema_version = "1.0";
    vmp.validated_cfr = cfr;
    vmp.original_cfr = cfr;
    vmp.vmp_created_at_ms = 1000;
    vmp.vmp_expires_at_ms = 10000;
    return vmp;
}

std::shared_ptr<EnvironmentModel> environment() {
    auto value = std::make_shared<EnvironmentModel>();
    value->allow_simulation = true;
    return value;
}

Layer2Config layer2_config() {
    Layer2Config value{};
    value.confidence_threshold = 0.75;
    value.max_state_age_ms = 5000;
    value.simulation_horizon_s = 10;
    value.simulation_step_s = 1;
    value.max_refinement_iterations = 3;
    value.vmp_ttl_s = 30;
    value.stall_speed_margin_factor = 1.15;
    value.minimum_safe_altitude_ft_agl = 500.0;
    value.max_positive_load_factor_g = 4.0;
    return value;
}

std::shared_ptr<AircraftModel> aircraft() {
    auto value = std::make_shared<AircraftModel>();
    value->model_id = "layer3-test-aircraft";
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

TargetResolutionContext targets() {
    TargetResolutionContext value;
    value.home = ReferencedPosition{37.001, -122.001, 100.0, AltitudeReferenceFrame::AGL};
    value.base = ReferencedPosition{37.002, -122.002, 100.0, AltitudeReferenceFrame::AGL};
    value.rally = ReferencedPosition{37.003, -122.003, 100.0, AltitudeReferenceFrame::AGL};
    value.landing = ReferencedPosition{37.004, -122.004, 100.0, AltitudeReferenceFrame::AGL};
    value.named_targets["ALPHA"] = ReferencedPosition{37.0002, -121.9998, 60.0, AltitudeReferenceFrame::AGL};
    value.named_targets["WAYPOINT:ALPHA"] = ReferencedPosition{37.0002, -121.9998, 60.0, AltitudeReferenceFrame::AGL};
    return value;
}

TrajectoryGenerator generator(std::shared_ptr<const EnvironmentModel> env = environment(), Layer3Config config = {}) {
    return TrajectoryGenerator(config, std::move(env), make_test_clock(2000));
}

GenerationFailure failure_of(const GenerationResult& result) {
    EXPECT_TRUE(std::holds_alternative<GenerationFailure>(result));
    return std::get<GenerationFailure>(result);
}

TrajectoryCommandSequence sequence_of(const GenerationResult& result) {
    EXPECT_TRUE(std::holds_alternative<TrajectoryCommandSequence>(result))
        << (std::holds_alternative<GenerationFailure>(result)
                ? std::get<GenerationFailure>(result).reason_code + ": " + std::get<GenerationFailure>(result).reason_text
                : "");
    return std::get<TrajectoryCommandSequence>(result);
}

} // namespace

TEST(Layer3Acceptance, VmpGateAcceptsOnlyFreshValidatedVmp) {
    auto current_vmp = vmp_for("ALTITUDE_CHANGE");
    const auto sequence = sequence_of(generator().generate(current_vmp, runtime_state()));
    EXPECT_EQ(sequence.command_id, current_vmp.command_id);
    EXPECT_EQ(sequence.valid_until_ms, current_vmp.vmp_expires_at_ms);

    current_vmp.status = "REJECTED";
    EXPECT_EQ(failure_of(generator().generate(current_vmp, runtime_state())).reason_code, "INVALID_VMP");
    current_vmp = vmp_for("ALTITUDE_CHANGE");
    current_vmp.vmp_expires_at_ms = 2000;
    EXPECT_EQ(failure_of(generator().generate(current_vmp, runtime_state())).reason_code, "EXPIRED_VMP");
    current_vmp = vmp_for("ALTITUDE_CHANGE");
    current_vmp.command_id.clear();
    EXPECT_EQ(failure_of(generator().generate(current_vmp, runtime_state())).reason_code, "INVALID_VMP");
}

TEST(Layer3Acceptance, AllFiveIntentsHaveExplicitGenerationPaths) {
    for (const auto& intent : {"ALTITUDE_CHANGE", "WAYPOINT_NAVIGATION", "HOLD_LOITER"}) {
        const auto sequence = sequence_of(generator().generate(vmp_for(intent), runtime_state(), targets()));
        EXPECT_EQ(sequence.intent, intent);
        EXPECT_FALSE(sequence.points.empty());
    }
    const auto formation_failure = failure_of(generator().generate(vmp_for("FORMATION_CHANGE"), runtime_state(), targets()));
    EXPECT_EQ(formation_failure.reason_code, "UNSUPPORTED_EXECUTION_CAPABILITY");
    const auto rtl = sequence_of(generator().generate(vmp_for("ABORT_RTL"), runtime_state(), targets()));
    EXPECT_EQ(rtl.intent, "ABORT_RTL");
}

TEST(Layer3Acceptance, CanonicalJsonTraversesLayer2AdapterAndTcsForAllFiveIntents) {
    for (const auto& intent : {"ALTITUDE_CHANGE", "WAYPOINT_NAVIGATION", "FORMATION_CHANGE", "HOLD_LOITER", "ABORT_RTL"}) {
        auto canonical_cfr = cfr_for(intent);
        canonical_cfr.constraints.clear();
        const auto canonical = serialize_canonical_cfr(canonical_cfr);
        const auto validated = validate_canonical_cfr_json(
            canonical, runtime_state(), layer2_config(), aircraft(), environment(), make_test_clock(1000));
        ASSERT_TRUE(std::holds_alternative<ValidatedMissionPlan>(validated))
            << intent << ": " << std::get<ValidationRejection>(validated).reason_code
            << " / " << std::get<ValidationRejection>(validated).reason_text;
        const auto& vmp = std::get<ValidatedMissionPlan>(validated);
        const auto adapted = TrajectoryGenerator::adapt_vmp_to_l3(vmp, targets());
        ASSERT_TRUE(std::holds_alternative<L3Mission>(adapted)) << intent;
        const auto& mission = std::get<L3Mission>(adapted);
        EXPECT_EQ(mission.command_id, canonical["command_id"].get<std::string>());
        const auto result = generator().generate(vmp, runtime_state(), targets());
        if (intent == std::string("FORMATION_CHANGE")) {
            EXPECT_EQ(failure_of(result).reason_code, "UNSUPPORTED_EXECUTION_CAPABILITY");
        } else {
            const auto sequence = sequence_of(result);
            EXPECT_EQ(sequence.command_id, canonical["command_id"].get<std::string>());
            EXPECT_EQ(sequence.intent, intent);
            EXPECT_FALSE(sequence.points.empty());
            EXPECT_LE(sequence.valid_until_ms, vmp.vmp_expires_at_ms);
        }
    }
}

TEST(Layer3Acceptance, AllFiveCanonicalConstraintsTraverseTheBoundary) {
    const std::vector<json> constraints = {
        json{{"constraint_id", "max-speed"}, {"kind", "MAX_SPEED"}, {"operator", "LE"}, {"operand", {{"value", 20.0}, {"unit", "MPS"}}}},
        json{{"constraint_id", "min-speed"}, {"kind", "MIN_SPEED"}, {"operator", "GE"}, {"operand", {{"value", 1.0}, {"unit", "MPS"}}}},
        json{{"constraint_id", "max-altitude"}, {"kind", "MAX_ALTITUDE"}, {"operator", "LE"}, {"operand", {{"value", 200.0}, {"unit", "METERS"}, {"reference_frame", "AGL"}}}},
        json{{"constraint_id", "min-altitude"}, {"kind", "MIN_ALTITUDE"}, {"operator", "GE"}, {"operand", {{"value", 10.0}, {"unit", "METERS"}, {"reference_frame", "AGL"}}}},
        json{{"constraint_id", "no-fly"}, {"kind", "NO_FLY_ZONE"}, {"operator", "EXCLUDES"}, {"operand", {{"kind", "ZONE"}, {"name", "ALPHA"}}}}
    };

    for (const auto& canonical_constraint : constraints) {
        auto document = serialize_canonical_cfr(cfr_for("WAYPOINT_NAVIGATION"));
        document["constraints"] = {canonical_constraint};
        const auto validated = validate_canonical_cfr_json(
            document, runtime_state(), layer2_config(), aircraft(), environment(), make_test_clock(1000));
        ASSERT_TRUE(std::holds_alternative<ValidatedMissionPlan>(validated)) << canonical_constraint.dump();
        const auto& vmp = std::get<ValidatedMissionPlan>(validated);
        const auto adapted = TrajectoryGenerator::adapt_vmp_to_l3(vmp, targets());
        ASSERT_TRUE(std::holds_alternative<L3Mission>(adapted));
        const auto& mission = std::get<L3Mission>(adapted);
        ASSERT_EQ(mission.constraints.size(), 1U);
        EXPECT_EQ(mission.constraints.front().constraint_id, canonical_constraint["constraint_id"].get<std::string>());
        EXPECT_EQ(mission.constraints.front().kind, canonical_constraint["kind"].get<std::string>());
        EXPECT_EQ(mission.constraints.front().op, canonical_constraint["operator"].get<std::string>());
        EXPECT_EQ(mission.constraints.front().operand, canonical_constraint["operand"]);
        const auto sequence = sequence_of(generator().generate(vmp, runtime_state(), targets()));
        ASSERT_EQ(sequence.constraints.size(), 1U);
        EXPECT_EQ(sequence.constraints.front().constraint_id, canonical_constraint["constraint_id"].get<std::string>());
        EXPECT_EQ(sequence.constraints.front().parameters["kind"], canonical_constraint["kind"].get<std::string>());
        EXPECT_EQ(sequence.constraints.front().parameters["operator"], canonical_constraint["operator"].get<std::string>());
        EXPECT_EQ(sequence.constraints.front().parameters["operand"], canonical_constraint["operand"]);
        if (canonical_constraint["kind"] == "NO_FLY_ZONE") {
            auto conflict_environment = environment();
            conflict_environment->no_fly_zones = {"ALPHA"};
            const auto failure = failure_of(TrajectoryGenerator({}, conflict_environment, make_test_clock(2000)).generate(vmp, runtime_state(), targets()));
            EXPECT_EQ(failure.reason_code, "TRAJECTORY_CONSTRAINT_VIOLATION");
        }
    }
}

TEST(Layer3Acceptance, AltitudeChangePreservesFrameAndInterpolatesClimb) {
    auto vmp = vmp_for("ALTITUDE_CHANGE");
    const auto sequence = sequence_of(generator().generate(vmp, runtime_state()));
    EXPECT_EQ(sequence.points.front().altitude_reference, AltitudeReferenceFrame::AGL);
    EXPECT_DOUBLE_EQ(sequence.points.front().altitude, 50.0);
    EXPECT_DOUBLE_EQ(sequence.points.back().altitude, 80.0);
    EXPECT_LT(sequence.points.front().velocity.down, 0.0);
    EXPECT_GT(sequence.points.size(), 2U);
    EXPECT_EQ(sequence.parameters, vmp.validated_cfr.parameters);
}

TEST(Layer3Acceptance, AltitudeDirectionIsPreservedAndEnforced) {
    auto vmp = vmp_for("ALTITUDE_CHANGE");
    vmp.validated_cfr.parameters["direction"] = "DOWN";
    vmp.validated_cfr.parameters["target_altitude"]["value"] = 20.0;
    const auto sequence = sequence_of(generator().generate(vmp, runtime_state()));
    EXPECT_EQ(sequence.parameters["direction"], "DOWN");
    EXPECT_DOUBLE_EQ(sequence.points.back().altitude, 20.0);
    EXPECT_GT(sequence.points.front().velocity.down, 0.0);

    vmp.validated_cfr.parameters["target_altitude"]["value"] = 180.0;
    EXPECT_EQ(failure_of(generator().generate(vmp, runtime_state())).reason_code, "INVALID_L3_MAPPING");
}

TEST(Layer3Acceptance, AmslAltitudeReferenceIsNotReinterpreted) {
    auto vmp = vmp_for("ALTITUDE_CHANGE");
    vmp.validated_cfr.parameters["target_altitude"]["value"] = 180.0;
    vmp.validated_cfr.parameters["target_altitude"]["reference_frame"] = "AMSL";
    vmp.validated_cfr.constraints.back().parameters["operand"]["reference_frame"] = "AMSL";
    const auto result = generator().generate(vmp, runtime_state());
    ASSERT_TRUE(std::holds_alternative<TrajectoryCommandSequence>(result))
        << std::get<GenerationFailure>(result).reason_text;
    const auto sequence = std::get<TrajectoryCommandSequence>(result);
    EXPECT_EQ(sequence.points.front().altitude_reference, AltitudeReferenceFrame::AMSL);
    EXPECT_DOUBLE_EQ(sequence.points.front().altitude, 150.0);
    EXPECT_DOUBLE_EQ(sequence.points.back().altitude, 180.0);
    EXPECT_LT(sequence.points.front().velocity.down, 0.0);
}

TEST(Layer3Acceptance, HeadingIsAbsoluteVehicleYawAndHeldAcrossTheTrajectory) {
    auto state = runtime_state();
    state.heading = 0.0;
    auto sequence = sequence_of(generator().generate(vmp_for("WAYPOINT_NAVIGATION"), state, targets()));
    for (const auto& point : sequence.points) EXPECT_DOUBLE_EQ(point.heading, 0.0);

    state.heading = 359.999;
    sequence = sequence_of(generator().generate(vmp_for("WAYPOINT_NAVIGATION"), state, targets()));
    for (const auto& point : sequence.points) EXPECT_DOUBLE_EQ(point.heading, 359.999);

    for (const auto invalid_heading : {-0.001, 360.0}) {
        state.heading = invalid_heading;
        EXPECT_EQ(failure_of(generator().generate(vmp_for("WAYPOINT_NAVIGATION"), state, targets())).reason_code,
                  "INVALID_RUNTIME_CONTEXT");
    }
}

TEST(Layer3Acceptance, FixedWgs84VelocityFrameIsAnchoredAtFirstPoint) {
    const auto sequence = sequence_of(generator().generate(vmp_for("WAYPOINT_NAVIGATION"), runtime_state(), targets()));
    EXPECT_EQ(sequence.velocity_frame.identifier, "WGS84_LOCAL_NED_FIXED");
    EXPECT_DOUBLE_EQ(sequence.velocity_frame.origin_latitude, sequence.points.front().position.latitude);
    EXPECT_DOUBLE_EQ(sequence.velocity_frame.origin_longitude, sequence.points.front().position.longitude);
    EXPECT_GT(sequence.points.front().velocity.east, 0.0);
    EXPECT_GT(sequence.points.front().velocity.north, 0.0);
    EXPECT_LT(sequence.points.front().velocity.down, 0.0);

    auto malformed = sequence;
    malformed.velocity_frame.identifier = "BODY_NED";
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
    malformed = sequence;
    malformed.velocity_frame.origin_longitude += 0.01;
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);

    MockFlightControllerAdapter unsupported_frame({{"WAYPOINT_NAVIGATION"}, {AltitudeReferenceFrame::AGL}, {"BODY_NED"}});
    const auto rejected = unsupported_frame.submit(sequence, 2000);
    EXPECT_EQ(rejected.error, ContractErrorCategory::UNSUPPORTED_CAPABILITY);
}

TEST(Layer3Acceptance, ResolvedTargetAltitudeReferenceIsMandatory) {
    auto target_context = targets();
    target_context.home->altitude_reference = AltitudeReferenceFrame::INVALID;
    const auto failure = failure_of(generator().generate(vmp_for("ABORT_RTL"), runtime_state(), target_context));
    EXPECT_EQ(failure.reason_code, "TARGET_RESOLUTION_FAILURE");
}

TEST(Layer3Acceptance, WaypointContainsIntermediateRoutePointsAndPreservesTarget) {
    const auto vmp = vmp_for("WAYPOINT_NAVIGATION");
    const auto sequence = sequence_of(generator().generate(vmp, runtime_state(), targets()));
    EXPECT_GT(sequence.points.size(), 2U);
    EXPECT_DOUBLE_EQ(sequence.points.back().position.latitude, 37.0002);
    EXPECT_DOUBLE_EQ(sequence.points.back().position.longitude, -121.9998);
    EXPECT_EQ(sequence.parameters["target"], vmp.validated_cfr.parameters["target"]);
}

TEST(Layer3Acceptance, SymbolicTargetsResolveOnlyFromRuntimeContext) {
    auto vmp = vmp_for("WAYPOINT_NAVIGATION");
    vmp.validated_cfr.parameters = {{"target", {{"kind", "HOME"}, {"name", "HOME"}}}};
    const auto sequence = sequence_of(generator().generate(vmp, runtime_state(), targets()));
    EXPECT_DOUBLE_EQ(sequence.points.back().position.latitude, targets().home->latitude);
    vmp.validated_cfr.parameters = {{"target", {{"kind", "HOME"}, {"name", "HOME"}}}};
    EXPECT_EQ(failure_of(generator().generate(vmp, runtime_state())).reason_code, "TARGET_RESOLUTION_FAILURE");
}

TEST(Layer3Acceptance, AllEstablishedSymbolicTargetNamesResolveDeterministically) {
    for (const auto& name : {"HOME", "BASE", "RALLY", "LANDING"}) {
        auto vmp = vmp_for("WAYPOINT_NAVIGATION");
        vmp.validated_cfr.parameters = {{"target", {{"kind", name}, {"name", name}}}};
        const auto sequence = sequence_of(generator().generate(vmp, runtime_state(), targets()));
        EXPECT_EQ(sequence.parameters["target"]["name"], name);
        EXPECT_GT(sequence.points.size(), 1U);
    }
}

TEST(Layer3Acceptance, HoldFormationAndRtlPreserveSemantics) {
    const auto hold = sequence_of(generator().generate(vmp_for("HOLD_LOITER"), runtime_state()));
    EXPECT_EQ(hold.parameters["hold_position"], true);
    EXPECT_EQ(hold.points.back().time_from_start_s, 5U);
    const auto formation = failure_of(generator().generate(vmp_for("FORMATION_CHANGE"), runtime_state()));
    EXPECT_EQ(formation.reason_code, "UNSUPPORTED_EXECUTION_CAPABILITY");
    auto rtl_vmp = vmp_for("ABORT_RTL");
    const auto rtl = sequence_of(generator().generate(rtl_vmp, runtime_state(), targets()));
    EXPECT_EQ(rtl.parameters["action"], "RTL");
    EXPECT_DOUBLE_EQ(rtl.points.back().position.latitude, targets().home->latitude);
    EXPECT_DOUBLE_EQ(rtl.points.back().position.longitude, targets().home->longitude);
}

TEST(Layer3Acceptance, HoldDurationIsRequiredPositiveAndBoundedByConfiguredHorizon) {
    auto vmp = vmp_for("HOLD_LOITER");
    vmp.validated_cfr.parameters.erase("duration");
    auto failure = failure_of(generator().generate(vmp, runtime_state()));
    EXPECT_EQ(failure.reason_code, "INVALID_L3_MAPPING");
    EXPECT_NE(failure.reason_text.find("missing required duration"), std::string::npos);

    vmp = vmp_for("HOLD_LOITER");
    vmp.validated_cfr.parameters["duration"] = {{"value", 0.0}, {"unit", "SECONDS"}};
    failure = failure_of(generator().generate(vmp, runtime_state()));
    EXPECT_EQ(failure.reason_code, "INVALID_L3_MAPPING");
    EXPECT_NE(failure.reason_text.find("positive"), std::string::npos);

    Layer3Config config;
    const auto maximum_duration = config.max_trajectory_horizon_s;
    vmp = vmp_for("HOLD_LOITER");
    vmp.validated_cfr.parameters["duration"] = {{"value", 1}, {"unit", "SECONDS"}};
    const auto one_second_hold = sequence_of(generator(environment(), config).generate(vmp, runtime_state()));
    EXPECT_EQ(one_second_hold.points.back().time_from_start_s, 1U);

    vmp = vmp_for("HOLD_LOITER");
    vmp.validated_cfr.parameters["duration"] = {
        {"value", maximum_duration}, {"unit", "SECONDS"}
    };
    const auto maximum_hold = sequence_of(generator(environment(), config).generate(vmp, runtime_state()));
    EXPECT_EQ(maximum_hold.points.back().time_from_start_s, maximum_duration);

    vmp.validated_cfr.parameters["duration"] = {
        {"value", maximum_duration + 1U}, {"unit", "SECONDS"}
    };
    failure = failure_of(generator(environment(), config).generate(vmp, runtime_state()));
    EXPECT_EQ(failure.reason_code, "TRAJECTORY_GENERATION_FAILURE");
    EXPECT_NE(failure.reason_text.find("exceeds configured horizon"), std::string::npos);
}

TEST(Layer3Acceptance, ConfiguredAndGeneratedHorizonsNeverExceedThreeHundredSeconds) {
    Layer3Config below_maximum;
    below_maximum.max_trajectory_horizon_s = MAX_TRAJECTORY_HORIZON_S - 1;
    EXPECT_NO_THROW(below_maximum.validate());
    auto hold = vmp_for("HOLD_LOITER");
    hold.validated_cfr.parameters["duration"] = {
        {"value", MAX_TRAJECTORY_HORIZON_S - 1}, {"unit", "SECONDS"}
    };
    const auto below_limit = sequence_of(generator(environment(), below_maximum).generate(hold, runtime_state()));
    EXPECT_EQ(below_limit.points.back().time_from_start_s, MAX_TRAJECTORY_HORIZON_S - 1);

    Layer3Config maximum;
    maximum.max_trajectory_horizon_s = MAX_TRAJECTORY_HORIZON_S;
    EXPECT_NO_THROW(maximum.validate());

    Layer3Config above_maximum;
    above_maximum.max_trajectory_horizon_s = MAX_TRAJECTORY_HORIZON_S + 1;
    EXPECT_THROW(above_maximum.validate(), std::invalid_argument);

    Layer3Config zero_horizon;
    zero_horizon.max_trajectory_horizon_s = 0;
    EXPECT_THROW(zero_horizon.validate(), std::invalid_argument);

    hold.validated_cfr.parameters["duration"] = {
        {"value", MAX_TRAJECTORY_HORIZON_S}, {"unit", "SECONDS"}
    };
    const auto at_limit = sequence_of(generator(environment(), maximum).generate(hold, runtime_state()));
    EXPECT_EQ(at_limit.points.back().time_from_start_s, MAX_TRAJECTORY_HORIZON_S);

    hold.validated_cfr.parameters["duration"] = {
        {"value", MAX_TRAJECTORY_HORIZON_S + 1}, {"unit", "SECONDS"}
    };
    EXPECT_EQ(failure_of(generator(environment(), maximum).generate(hold, runtime_state())).reason_code,
              "TRAJECTORY_GENERATION_FAILURE");

    hold.validated_cfr.parameters["duration"] = {{"value", 1800}, {"unit", "SECONDS"}};
    EXPECT_EQ(failure_of(generator(environment(), maximum).generate(hold, runtime_state())).reason_code,
              "TRAJECTORY_GENERATION_FAILURE");

    Layer3Config invalid_long_configuration;
    invalid_long_configuration.max_trajectory_horizon_s = 3600;
    EXPECT_THROW(generator(environment(), invalid_long_configuration), std::invalid_argument);

    auto overlong_sequence = at_limit;
    overlong_sequence.points.back().time_from_start_s = MAX_TRAJECTORY_HORIZON_S + 1;
    EXPECT_THROW(overlong_sequence.validate(overlong_sequence.generated_at_ms), std::invalid_argument);

    auto overlong_duration = at_limit;
    overlong_duration.parameters["duration_seconds"] = MAX_TRAJECTORY_HORIZON_S + 1;
    overlong_duration.parameters["duration"]["value"] = MAX_TRAJECTORY_HORIZON_S + 1;
    EXPECT_THROW(overlong_duration.validate(overlong_duration.generated_at_ms), std::invalid_argument);
}

TEST(Layer3Acceptance, InheritedConstraintsAreCopiedExactly) {
    const auto vmp = vmp_for("ALTITUDE_CHANGE");
    const auto sequence = sequence_of(generator().generate(vmp, runtime_state()));
    ASSERT_EQ(sequence.constraints.size(), vmp.validated_cfr.constraints.size());
    for (std::size_t index = 0; index < sequence.constraints.size(); ++index) {
        EXPECT_EQ(sequence.constraints[index].constraint_id, vmp.validated_cfr.constraints[index].constraint_id);
        EXPECT_EQ(sequence.constraints[index].parameters, vmp.validated_cfr.constraints[index].parameters);
    }
}

TEST(Layer3Acceptance, VmpIdentityMismatchAndAltitudeFrameMismatchAreRejected) {
    auto vmp = vmp_for("ALTITUDE_CHANGE");
    vmp.original_cfr.command_id = "different-command";
    EXPECT_EQ(failure_of(generator().generate(vmp, runtime_state())).reason_code, "INVALID_VMP");
    vmp = vmp_for("ALTITUDE_CHANGE");
    vmp.validated_cfr.constraints = {constraint("MAX_ALTITUDE", 100.0, "METERS")};
    vmp.validated_cfr.constraints.front().parameters["operand"]["reference_frame"] = "AMSL";
    EXPECT_EQ(failure_of(generator().generate(vmp, runtime_state())).reason_code, "TRAJECTORY_CONSTRAINT_VIOLATION");
}

TEST(Layer3Acceptance, GenerationIsAudited) {
    auto logger = std::make_shared<AuditLogger>();
    TrajectoryGenerator current_generator({}, environment(), make_test_clock(2000), logger);
    const auto sequence = sequence_of(current_generator.generate(vmp_for("HOLD_LOITER"), runtime_state()));
    EXPECT_EQ(sequence.command_id, "cmd-HOLD_LOITER");
    ASSERT_EQ(logger->entries().size(), 1U);
    EXPECT_EQ(logger->entries().front().result, "GENERATED");
    EXPECT_EQ(logger->entries().front().command_id, sequence.command_id);
}

TEST(Layer3Acceptance, ConstraintMatrixRejectsGeneratedViolations) {
    auto vmp = vmp_for("WAYPOINT_NAVIGATION");
    vmp.validated_cfr.constraints = {constraint("MAX_SPEED", 1.0)};
    auto failure = failure_of(generator().generate(vmp, runtime_state(), targets()));
    EXPECT_EQ(failure.reason_code, "TRAJECTORY_CONSTRAINT_VIOLATION");
    EXPECT_EQ(failure.failed_stage, "constraint_validation");

    vmp = vmp_for("ALTITUDE_CHANGE");
    vmp.validated_cfr.constraints = {constraint("MAX_ALTITUDE", 20.0, "METERS")};
    failure = failure_of(generator().generate(vmp, runtime_state()));
    EXPECT_EQ(failure.reason_code, "TRAJECTORY_CONSTRAINT_VIOLATION");
    vmp.validated_cfr.constraints = {constraint("MIN_ALTITUDE", 100.0, "METERS")};
    failure = failure_of(generator().generate(vmp, runtime_state()));
    EXPECT_EQ(failure.reason_code, "TRAJECTORY_CONSTRAINT_VIOLATION");

    vmp = vmp_for("ALTITUDE_CHANGE");
    vmp.validated_cfr.constraints = {constraint("MIN_SPEED", 20.0)};
    failure = failure_of(generator().generate(vmp, runtime_state()));
    EXPECT_EQ(failure.reason_code, "TRAJECTORY_CONSTRAINT_VIOLATION");
}

TEST(Layer3Acceptance, NoFlyConflictFailsAndNeutralCasePasses) {
    auto env = environment();
    env->no_fly_zones = {"ALPHA"};
    auto vmp = vmp_for("WAYPOINT_NAVIGATION");
    vmp.validated_cfr.parameters = {{"target", {{"kind", "WAYPOINT"}, {"name", "ALPHA"}}}};
    vmp.validated_cfr.constraints = {constraint("NO_FLY_ZONE", 0.0)};
    auto failure = failure_of(generator(env).generate(vmp, runtime_state(), targets()));
    EXPECT_EQ(failure.reason_code, "TRAJECTORY_CONSTRAINT_VIOLATION");
    EXPECT_TRUE(std::holds_alternative<TrajectoryCommandSequence>(generator(env).generate(vmp_for("WAYPOINT_NAVIGATION"), runtime_state(), targets())));
}

TEST(Layer3Acceptance, GeographicNoFlyCircleChecksRouteAndAltitudeBand) {
    auto target_context = targets();
    const ReferencedPosition waypoint{37.0002, -121.9998, 160.0, AltitudeReferenceFrame::AMSL};
    target_context.named_targets["ALPHA"] = waypoint;
    target_context.named_targets["WAYPOINT:ALPHA"] = waypoint;
    auto vmp = vmp_for("WAYPOINT_NAVIGATION");
    vmp.validated_cfr.constraints.clear();

    auto env = environment();
    GeographicNoFlyZone zone;
    zone.name = "route-circle";
    zone.shape = GeographicNoFlyZone::Shape::CIRCLE;
    zone.center_latitude = 37.0001;
    zone.center_longitude = -121.9999;
    zone.radius_m = 2.0;
    zone.min_altitude_amsl_m = 100.0;
    zone.max_altitude_amsl_m = 200.0;
    env->geographic_no_fly_zones = {zone};
    auto result = generator(env).generate(vmp, runtime_state(), target_context);
    ASSERT_TRUE(std::holds_alternative<GenerationFailure>(result));
    EXPECT_EQ(std::get<GenerationFailure>(result).failed_stage, "geographic_validation");
    EXPECT_NE(std::get<GenerationFailure>(result).reason_text.find("route-circle"), std::string::npos);

    env->geographic_no_fly_zones.front().center_latitude = 37.001;
    EXPECT_TRUE(std::holds_alternative<TrajectoryCommandSequence>(
        generator(env).generate(vmp, runtime_state(), target_context)));

    env->geographic_no_fly_zones.front().center_latitude = 37.0001;
    env->geographic_no_fly_zones.front().radius_m = 100001.0;
    const auto unsupported_radius = generator(env).generate(vmp, runtime_state(), target_context);
    ASSERT_TRUE(std::holds_alternative<GenerationFailure>(unsupported_radius));
    EXPECT_NE(std::get<GenerationFailure>(unsupported_radius).reason_text.find("cannot be established"), std::string::npos);
    env->geographic_no_fly_zones.front().radius_m = 2.0;

    env->geographic_no_fly_zones.front().center_latitude = 37.0001;
    env->geographic_no_fly_zones.front().min_altitude_amsl_m = 200.0;
    env->geographic_no_fly_zones.front().max_altitude_amsl_m = 300.0;
    EXPECT_TRUE(std::holds_alternative<TrajectoryCommandSequence>(
        generator(env).generate(vmp, runtime_state(), target_context)));

    auto agl_context = targets();
    const auto unknown = generator(env).generate(vmp, runtime_state(), agl_context);
    ASSERT_TRUE(std::holds_alternative<GenerationFailure>(unknown));
    EXPECT_NE(std::get<GenerationFailure>(unknown).reason_text.find("cannot be established"), std::string::npos);
}

TEST(Layer3Acceptance, GeographicNoFlyPolygonDetectsRouteIntersection) {
    auto target_context = targets();
    const ReferencedPosition waypoint{37.0002, -121.9998, 160.0, AltitudeReferenceFrame::AMSL};
    target_context.named_targets["ALPHA"] = waypoint;
    target_context.named_targets["WAYPOINT:ALPHA"] = waypoint;
    auto vmp = vmp_for("WAYPOINT_NAVIGATION");
    vmp.validated_cfr.constraints.clear();

    auto env = environment();
    GeographicNoFlyZone zone;
    zone.name = "route-polygon";
    zone.shape = GeographicNoFlyZone::Shape::POLYGON;
    zone.vertices_lat_lon = {
        {37.00009, -121.99991},
        {37.00009, -121.99989},
        {37.00011, -121.99989},
        {37.00011, -121.99991}
    };
    zone.min_altitude_amsl_m = 100.0;
    zone.max_altitude_amsl_m = 200.0;
    env->geographic_no_fly_zones = {zone};

    const auto result = generator(env).generate(vmp, runtime_state(), target_context);
    ASSERT_TRUE(std::holds_alternative<GenerationFailure>(result));
    EXPECT_EQ(std::get<GenerationFailure>(result).failed_stage, "geographic_validation");
    EXPECT_NE(std::get<GenerationFailure>(result).reason_text.find("route-polygon"), std::string::npos);

    env->geographic_no_fly_zones.front().vertices_lat_lon[1].first = 38.0;
    const auto unsupported_extent = generator(env).generate(vmp, runtime_state(), target_context);
    ASSERT_TRUE(std::holds_alternative<GenerationFailure>(unsupported_extent));
    EXPECT_NE(std::get<GenerationFailure>(unsupported_extent).reason_text.find("cannot be established"), std::string::npos);
}

TEST(GeographicNoFlyGeometry, AltitudeAndHorizontalOccupancyMustOverlapInTime) {
    GeographicNoFlyZone zone;
    zone.name = "timed-circle";
    zone.shape = GeographicNoFlyZone::Shape::CIRCLE;
    zone.center_latitude = 37.0;
    zone.center_longitude = -122.0;
    zone.radius_m = 2.0;
    zone.min_altitude_amsl_m = 130.0;
    zone.max_altitude_amsl_m = 140.0;
    const auto point = [](double longitude, double altitude) {
        TrajectoryPointCommand value;
        value.position = {37.0, longitude};
        value.altitude = altitude;
        value.altitude_reference = AltitudeReferenceFrame::AMSL;
        return value;
    };

    EXPECT_EQ(geographic_safety::check(zone, {
        point(-122.00012, 130.0), point(-121.99988, 170.0)}),
        geographic_safety::Result::CLEAR);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(-122.00012, 150.0), point(-121.99988, 110.0)}),
        geographic_safety::Result::CONFLICT);

    zone.min_altitude_amsl_m = 100.0;
    zone.max_altitude_amsl_m = 200.0;
    EXPECT_EQ(geographic_safety::check(zone, {
        point(-122.00012, 150.0), point(-121.99988, 150.0)}),
        geographic_safety::Result::CONFLICT);
    const auto tangent = [](double longitude, double latitude) {
        TrajectoryPointCommand value;
        value.position = {latitude, longitude};
        value.altitude = 150.0;
        value.altitude_reference = AltitudeReferenceFrame::AMSL;
        return value;
    };
    EXPECT_EQ(geographic_safety::check(zone, {
        tangent(-122.00012, 37.0000179864), tangent(-121.99988, 37.0000179864)}),
        geographic_safety::Result::CONFLICT);
}

TEST(GeographicNoFlyGeometry, CircleBoundariesMarginsAndDegenerateSegments) {
    GeographicNoFlyZone zone;
    zone.name = "circle-boundaries";
    zone.shape = GeographicNoFlyZone::Shape::CIRCLE;
    zone.center_latitude = 37.0;
    zone.center_longitude = -122.0;
    zone.radius_m = 2.0;
    zone.min_altitude_amsl_m = -10.0;
    zone.max_altitude_amsl_m = 10.0;
    const auto point = [](double latitude, double longitude) {
        TrajectoryPointCommand value;
        value.position = {latitude, longitude};
        value.altitude = 0.0;
        value.altitude_reference = AltitudeReferenceFrame::AMSL;
        return value;
    };
    const double two_m_degrees = 2.0 / (6371008.8 * 3.14159265358979323846 / 180.0);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0001, -122.0001), point(37.0001, -121.9999)}),
        geographic_safety::Result::CLEAR);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0, -122.0001), point(37.0, -121.9999)}),
        geographic_safety::Result::CONFLICT);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0 + two_m_degrees, -122.0001),
        point(37.0 + two_m_degrees, -121.9999)}),
        geographic_safety::Result::CONFLICT);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0, -122.0), point(37.0, -121.9999)}),
        geographic_safety::Result::CONFLICT);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0, -122.0001), point(37.0, -122.0)}),
        geographic_safety::Result::CONFLICT);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0, -122.0001), point(37.0, -122.0),
        point(37.0, -121.9999)}),
        geographic_safety::Result::CONFLICT);

    zone.margin_m = 2.0;
    const double four_m_degrees = 4.0 / (6371008.8 * 3.14159265358979323846 / 180.0);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0 + four_m_degrees, -122.0001),
        point(37.0 + four_m_degrees, -121.9999)}),
        geographic_safety::Result::CONFLICT);
    const double outside_margin_degrees = 4.01 / (6371008.8 * 3.14159265358979323846 / 180.0);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0 + outside_margin_degrees, -122.0001),
        point(37.0 + outside_margin_degrees, -121.9999)}),
        geographic_safety::Result::CLEAR);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0, -122.0), point(37.0, -122.0)}),
        geographic_safety::Result::CONFLICT);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0001, -122.0), point(37.0001, -122.0)}),
        geographic_safety::Result::CLEAR);
}

TEST(GeographicNoFlyGeometry, ProjectionLimitsInvalidCoordinatesAndLongitudeWrap) {
    GeographicNoFlyZone zone;
    zone.name = "projection-circle";
    zone.shape = GeographicNoFlyZone::Shape::CIRCLE;
    zone.center_latitude = 0.0;
    zone.center_longitude = 179.9999;
    zone.radius_m = 30.0;
    zone.min_altitude_amsl_m = 90.0;
    zone.max_altitude_amsl_m = 110.0;
    const auto point = [](double latitude, double longitude) {
        TrajectoryPointCommand value;
        value.position = {latitude, longitude};
        value.altitude = 100.0;
        value.altitude_reference = AltitudeReferenceFrame::AMSL;
        return value;
    };
    EXPECT_EQ(geographic_safety::check(zone, {
        point(0.0, 179.9998), point(0.0, -179.9999)}),
        geographic_safety::Result::CONFLICT);

    zone.center_latitude = 86.0;
    zone.center_longitude = 0.0;
    EXPECT_EQ(geographic_safety::check(zone, {
        point(86.0, 0.0), point(86.0, 0.001)}),
        geographic_safety::Result::UNKNOWN);
    zone.center_latitude = 37.0;
    zone.center_longitude = -122.0;
    EXPECT_EQ(geographic_safety::check(zone, {
        point(91.0, -122.0), point(37.0, -122.0)}),
        geographic_safety::Result::UNKNOWN);

    const auto longitude_at_east = [](double east_m) {
        return -122.0 + east_m /
            (6371008.8 * std::cos(37.0 * 3.14159265358979323846 / 180.0) *
             3.14159265358979323846 / 180.0);
    };
    zone.radius_m = 10.0;
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0, longitude_at_east(-49000.0)),
        point(37.0, longitude_at_east(49000.0))}),
        geographic_safety::Result::CONFLICT);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(37.0, longitude_at_east(-51000.0)),
        point(37.0, longitude_at_east(51000.0))}),
        geographic_safety::Result::UNKNOWN);
}

TEST(GeographicNoFlyGeometry, PolygonMarginAndMalformedGeometryFailSafely) {
    GeographicNoFlyZone zone;
    zone.name = "timed-polygon";
    zone.shape = GeographicNoFlyZone::Shape::POLYGON;
    zone.vertices_lat_lon = {
        {37.00001, -122.00001}, {37.00001, -121.99999},
        {37.00003, -121.99999}, {37.00003, -122.00001}};
    zone.min_altitude_amsl_m = 100.0;
    zone.max_altitude_amsl_m = 200.0;
    const auto point = [](double longitude, double altitude) {
        TrajectoryPointCommand value;
        value.position = {37.00002, longitude};
        value.altitude = altitude;
        value.altitude_reference = AltitudeReferenceFrame::AMSL;
        return value;
    };
    EXPECT_EQ(geographic_safety::check(zone, {
        point(-122.00012, 100.0), point(-121.99988, 300.0)}),
        geographic_safety::Result::CONFLICT);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(-121.99999, 150.0), point(-121.99988, 150.0)}),
        geographic_safety::Result::CONFLICT);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(-122.000005, 150.0), point(-121.999995, 150.0)}),
        geographic_safety::Result::CONFLICT);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(-122.00012, 150.0), point(-121.99999, 150.0)}),
        geographic_safety::Result::CONFLICT);
    EXPECT_EQ(geographic_safety::check(zone, {
        point(-122.0, 150.0), point(-122.0, 150.0)}),
        geographic_safety::Result::CONFLICT);

    auto outside_polygon_route = std::vector<TrajectoryPointCommand>{
        point(-122.0, 150.0), point(-122.0, 150.0)};
    outside_polygon_route[0].position.latitude = 37.00005;
    outside_polygon_route[1].position.latitude = 37.00005;
    EXPECT_EQ(geographic_safety::check(zone, outside_polygon_route),
        geographic_safety::Result::CLEAR);
    zone.min_altitude_amsl_m = 100.0;
    zone.max_altitude_amsl_m = 120.0;
    EXPECT_EQ(geographic_safety::check(zone, {
        point(-122.00012, 130.0), point(-121.99988, 300.0)}),
        geographic_safety::Result::CLEAR);

    zone.margin_m = 1.0;
    zone.min_altitude_amsl_m = 100.0;
    zone.max_altitude_amsl_m = 200.0;
    EXPECT_EQ(geographic_safety::check(zone, {
        point(-122.00012, 150.0), point(-121.99988, 150.0)}),
        geographic_safety::Result::CONFLICT);
    zone.vertices_lat_lon = {
        {37.0, -122.0}, {37.00002, -121.99998},
        {37.0, -121.99998}, {37.00002, -122.0}};
    EXPECT_EQ(geographic_safety::check(zone, {
        point(-122.00012, 150.0), point(-121.99988, 150.0)}),
        geographic_safety::Result::UNKNOWN);
    zone.vertices_lat_lon = {
        {37.00001, -122.00001}, {37.00001, -121.99999},
        {37.00003, -121.99999}, {37.00003, -122.00001}};
    zone.margin_m = 100000.0;
    EXPECT_EQ(geographic_safety::check(zone, {
        point(-122.00012, 150.0), point(-121.99988, 150.0)}),
        geographic_safety::Result::UNKNOWN);
}

TEST(GeographicNoFlyParser, RequiresStrictFiniteWgs84Schema) {
    const auto circle = json{
        {"name", "circle"},
        {"shape", "CIRCLE"},
        {"coordinate_reference", "WGS84"},
        {"center_latitude_deg", 37.0},
        {"center_longitude_deg", -122.0},
        {"radius_m", 25.0},
        {"min_altitude_amsl_m", 100.0},
        {"max_altitude_amsl_m", 200.0},
        {"margin_m", 3.0}};
    const auto parsed = parse_geographic_no_fly_zones(
        json{{"geographic_no_fly_zones", json::array({circle})}});
    ASSERT_EQ(parsed.size(), 1U);
    EXPECT_DOUBLE_EQ(parsed.front().radius_m, 25.0);
    EXPECT_THROW(parse_geographic_no_fly_zones(json{
        {"geographic_no_fly_zones", json::array({{
            {"name", "bad"}, {"shape", "CIRCLE"},
            {"coordinate_reference", "LOCAL"},
            {"center_latitude_deg", 37.0}, {"center_longitude_deg", -122.0},
            {"radius_m", 25.0}, {"min_altitude_amsl_m", 100.0},
            {"max_altitude_amsl_m", 200.0}, {"margin_m", 0.0}}})}}),
        std::invalid_argument);
    auto invalid = circle;
    invalid["margin_m"] = -1.0;
    EXPECT_THROW(parse_geographic_no_fly_zones(
        json{{"geographic_no_fly_zones", json::array({invalid})}}),
        std::invalid_argument);
    invalid = circle;
    invalid["unexpected"] = true;
    EXPECT_THROW(parse_geographic_no_fly_zones(
        json{{"geographic_no_fly_zones", json::array({invalid})}}),
        std::invalid_argument);
}

TEST(Layer3Acceptance, TrajectoryIntegrityAndDeterminismAreChecked) {
    const auto vmp = vmp_for("WAYPOINT_NAVIGATION");
    const auto first = sequence_of(generator().generate(vmp, runtime_state(), targets()));
    const auto second = sequence_of(generator().generate(vmp, runtime_state(), targets()));
    EXPECT_EQ(first.sequence_id, second.sequence_id);
    EXPECT_EQ(first.points.size(), second.points.size());
    std::uint32_t previous = 0;
    bool first_point = true;
    for (const auto& point : first.points) {
        EXPECT_TRUE(std::isfinite(point.position.latitude));
        EXPECT_TRUE(std::isfinite(point.position.longitude));
        EXPECT_TRUE(std::isfinite(point.altitude));
        EXPECT_TRUE(std::isfinite(point.velocity.total_speed()));
        if (!first_point) {
            EXPECT_GT(point.time_from_start_s, previous);
        }
        previous = point.time_from_start_s;
        first_point = false;
    }
    EXPECT_NO_THROW(first.validate(2000));
}

TEST(Layer3Acceptance, TcsVersionFreshnessAndExpiryBoundaryAreEnforced) {
    auto sequence = sequence_of(generator().generate(vmp_for("WAYPOINT_NAVIGATION"), runtime_state(), targets()));
    EXPECT_EQ(sequence.contract_version, "2.0");
    EXPECT_NO_THROW(sequence.validate(9999));
    EXPECT_THROW(sequence.validate(10000), std::invalid_argument);
    EXPECT_THROW(sequence.validate(10001), std::invalid_argument);

    sequence.contract_version = "3.0";
    EXPECT_THROW(sequence.validate(9999), std::invalid_argument);
}

TEST(Layer3Acceptance, TcsRejectsInvalidCoordinatesNumbersAltitudeAndOrdering) {
    const auto valid = sequence_of(generator().generate(vmp_for("WAYPOINT_NAVIGATION"), runtime_state(), targets()));

    for (const auto invalid : {std::numeric_limits<double>::quiet_NaN(),
                               std::numeric_limits<double>::infinity(),
                               -std::numeric_limits<double>::infinity()}) {
        auto malformed = valid;
        malformed.points.front().velocity.east = invalid;
        EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
        malformed = valid;
        malformed.points.front().position.latitude = invalid;
        EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
        malformed = valid;
        malformed.points.front().altitude = invalid;
        EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
        malformed = valid;
        malformed.points.front().heading = invalid;
        EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
        malformed = valid;
        malformed.parameters["nested"] = invalid;
        EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
    }

    auto malformed = valid;
    malformed.parameters.erase("target");
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
    malformed = valid;
    malformed.points.front().position.latitude = 91.0;
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
    malformed = valid;
    malformed.points.front().position.longitude = -181.0;
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
    malformed = valid;
    malformed.points.front().altitude_reference = static_cast<AltitudeReferenceFrame>(99);
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
    malformed = valid;
    malformed.points.front().heading = 360.0;
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
    malformed = valid;
    malformed.points.front().heading = -0.001;
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
    malformed = valid;
    malformed.points.front().time_from_start_s = -1;
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
    malformed = valid;
    malformed.points[1].time_from_start_s = malformed.points[0].time_from_start_s;
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);

    malformed = valid;
    malformed.constraints.push_back(ConstraintSpec{
        "non-finite", "MAX_SPEED", ConstraintType::HARD,
        json{{"kind", "MAX_SPEED"}, {"operator", "LE"}, {"operand", {{"value", std::numeric_limits<double>::quiet_NaN()}, {"unit", "MPS"}}}}
    });
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);

    malformed = valid;
    malformed.constraints.push_back(ConstraintSpec{
        "invalid-op", "MAX_SPEED", ConstraintType::HARD,
        json{{"kind", "MAX_SPEED"}, {"operator", "GE"}, {"operand", {{"value", 10.0}, {"unit", "MPS"}}}}
    });
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);

    malformed = valid;
    malformed.constraints.push_back(ConstraintSpec{
        "invalid-operand", "MAX_SPEED", ConstraintType::HARD,
        json{{"kind", "MAX_SPEED"}, {"operator", "LE"}, {"operand", {{"value", 10.0}, {"unit", "METERS"}}}}
    });
    EXPECT_THROW(malformed.validate(2000), std::invalid_argument);
}

TEST(Layer3Acceptance, MockAdapterPreservesIdentityAndRejectsUnsupportedCapabilities) {
    auto sequence = sequence_of(generator().generate(vmp_for("WAYPOINT_NAVIGATION"), runtime_state(), targets()));
    MockFlightControllerAdapter supported({{"WAYPOINT_NAVIGATION"}, {AltitudeReferenceFrame::AGL}, {"WGS84_LOCAL_NED_FIXED"}});
    const auto result = supported.submit(sequence, 2000);
    EXPECT_EQ(result.command_id, sequence.command_id);
    EXPECT_EQ(result.sequence_id, sequence.sequence_id);
    EXPECT_EQ(result.state, ExecutionState::COMPLETED);
    EXPECT_EQ(result.error, ContractErrorCategory::NONE);
    EXPECT_EQ(result.state_history, (std::vector<ExecutionState>{
        ExecutionState::RECEIVED,
        ExecutionState::VALIDATED,
        ExecutionState::DISPATCHED,
        ExecutionState::EXECUTING,
        ExecutionState::COMPLETED
    }));
    EXPECT_GT(sequence.points.front().velocity.east, 0.0);
    EXPECT_GT(sequence.points.front().velocity.north, 0.0);
    EXPECT_LT(sequence.points.front().velocity.down, 0.0);

    sequence.intent = "FORMATION_CHANGE";
    sequence.parameters = {{"formation", {{"type", "VEE"}}}};
    const auto rejected = supported.submit(sequence, 2000);
    EXPECT_EQ(rejected.state, ExecutionState::REJECTED);
    EXPECT_EQ(rejected.error, ContractErrorCategory::UNSUPPORTED_CAPABILITY);

    sequence.intent = "WAYPOINT_NAVIGATION";
    const auto expired = supported.submit(sequence, 10000);
    EXPECT_EQ(expired.error, ContractErrorCategory::EXPIRED_COMMAND);

    sequence.contract_version = "1.0";
    const auto unsupported_version = supported.submit(sequence, 2000);
    EXPECT_EQ(unsupported_version.state, ExecutionState::REJECTED);
    EXPECT_EQ(unsupported_version.error, ContractErrorCategory::UNSUPPORTED_VERSION);
}

TEST(Layer3Acceptance, FailureCategoriesNeverExposePartialTcs) {
    auto vmp = vmp_for("WAYPOINT_NAVIGATION");
    vmp.validated_cfr.parameters = json::object();
    EXPECT_TRUE(std::holds_alternative<GenerationFailure>(generator().generate(vmp, runtime_state())));
    vmp = vmp_for("ABORT_RTL");
    EXPECT_TRUE(std::holds_alternative<GenerationFailure>(generator().generate(vmp, runtime_state())));
    vmp = vmp_for("UNSUPPORTED_INTENT");
    EXPECT_EQ(failure_of(generator().generate(vmp, runtime_state())).reason_code, "UNSUPPORTED_INTENT");
    auto invalid_state = runtime_state();
    invalid_state.position_valid = false;
    EXPECT_EQ(failure_of(generator().generate(vmp_for("ALTITUDE_CHANGE"), invalid_state)).reason_code, "INVALID_RUNTIME_CONTEXT");
}

TEST(Layer3Acceptance, HorizonAndMalformedTrajectoryAreRejected) {
    Layer3Config short_config;
    short_config.max_trajectory_horizon_s = 1;
    short_config.trajectory_step_s = 1;
    short_config.max_climb_rate_ms = 1.0;
    short_config.max_descent_rate_ms = 1.0;
    short_config.default_cruise_speed_ms = 10.0;
    EXPECT_EQ(failure_of(generator(environment(), short_config).generate(vmp_for("ALTITUDE_CHANGE"), runtime_state())).reason_code, "TRAJECTORY_GENERATION_FAILURE");
    auto malformed = vmp_for("ALTITUDE_CHANGE");
    malformed.validated_cfr.parameters["target_altitude"].erase("reference_frame");
    EXPECT_EQ(failure_of(generator().generate(malformed, runtime_state())).reason_code, "INVALID_L3_MAPPING");
}

TEST(Layer3Acceptance, CanonicalBoundaryPreservesCommandIdAndConstraintSemantics) {
    auto vmp = vmp_for("ALTITUDE_CHANGE");
    vmp.validated_cfr.parameters = {{"direction", "UP"}, {"target_altitude", {{"value", 80.0}, {"unit", "METERS"}, {"reference_frame", "AGL"}}}};
    vmp.validated_cfr.constraints = {
        ConstraintSpec{"c1", "MAX_SPEED", ConstraintType::HARD, json{{"kind", "MAX_SPEED"}, {"operator", "LE"}, {"operand", json{{"value", 20.0}, {"unit", "MPS"}}}}},
        ConstraintSpec{"c2", "MIN_ALTITUDE", ConstraintType::HARD, json{{"kind", "MIN_ALTITUDE"}, {"operator", "GE"}, {"operand", json{{"value", 10.0}, {"unit", "METERS"}, {"reference_frame", "AGL"}}}}}
    };

    const auto adapted = TrajectoryGenerator::adapt_vmp_to_l3(vmp, targets());
    ASSERT_TRUE(std::holds_alternative<L3Mission>(adapted));
    const auto& mission = std::get<L3Mission>(adapted);
    EXPECT_EQ(mission.command_id, vmp.command_id);
    EXPECT_EQ(mission.intent, vmp.validated_cfr.intent);
    EXPECT_EQ(mission.constraints[0].kind, "MAX_SPEED");
    EXPECT_EQ(mission.constraints[0].op, "LE");
    EXPECT_EQ(mission.constraints[1].kind, "MIN_ALTITUDE");
    EXPECT_EQ(mission.constraints[1].op, "GE");
    EXPECT_EQ(mission.mission_parameters["target_altitude"]["reference_frame"], "AGL");
}

TEST(Layer3Acceptance, CanonicalBoundaryPreservesTargetAndDurationSemantics) {
    auto vmp = vmp_for("WAYPOINT_NAVIGATION");
    vmp.validated_cfr.parameters = {{"target", {{"kind", "WAYPOINT"}, {"name", "ALPHA"}}}};
    const auto adapted = TrajectoryGenerator::adapt_vmp_to_l3(vmp, targets());
    ASSERT_TRUE(std::holds_alternative<L3Mission>(adapted));
    const auto& mission = std::get<L3Mission>(adapted);
    ASSERT_EQ(mission.resolved_targets.size(), 1U);
    EXPECT_EQ(mission.resolved_targets[0].kind, "WAYPOINT");
    EXPECT_EQ(mission.resolved_targets[0].name, "ALPHA");
    EXPECT_TRUE(mission.resolved_targets[0].geometry.has_value());

    auto hold_vmp = vmp_for("HOLD_LOITER");
    hold_vmp.validated_cfr.parameters = {{"mode", "LOITER"}, {"hold_position", true}, {"duration", {{"value", 2.5}, {"unit", "MINUTES"}}}};
    const auto hold_adapted = TrajectoryGenerator::adapt_vmp_to_l3(hold_vmp, targets());
    ASSERT_TRUE(std::holds_alternative<L3Mission>(hold_adapted));
    const auto& hold_mission = std::get<L3Mission>(hold_adapted);
    EXPECT_TRUE(hold_mission.mission_parameters.contains("duration"));
    EXPECT_TRUE(hold_mission.mission_parameters.contains("duration_seconds"));
    EXPECT_EQ(hold_mission.mission_parameters["duration_seconds"], 150U);
}

TEST(Layer3Acceptance, EquivalentSupportedDurationUnitsProduceEquivalentSeconds) {
    const std::vector<json> equivalent_durations = {
        json{{"value", 60.0}, {"unit", "SECONDS"}},
        json{{"value", 1.0}, {"unit", "MINUTES"}},
        json{{"value", 1.0 / 60.0}, {"unit", "HOURS"}}
    };
    for (const auto& duration : equivalent_durations) {
        auto vmp = vmp_for("HOLD_LOITER");
        vmp.validated_cfr.parameters["duration"] = duration;
        const auto sequence = sequence_of(generator().generate(vmp, runtime_state()));
        EXPECT_EQ(sequence.parameters["duration_seconds"], 60U);
        EXPECT_EQ(sequence.points.back().time_from_start_s, 60U);
    }
}

TEST(Layer3Acceptance, HoldAltitudePreservesFrameAndConvertedValue) {
    for (const auto& mode : {"HOLD", "LOITER"}) {
        for (const auto& frame : {"AGL", "AMSL"}) {
            auto vmp = vmp_for("HOLD_LOITER");
            vmp.validated_cfr.parameters["mode"] = mode;
            vmp.validated_cfr.parameters["altitude"] = {
                {"value", frame == std::string("AGL") ? 75.0 : 175.0},
                {"unit", "METERS"},
                {"reference_frame", frame}
            };
            vmp.validated_cfr.constraints.back().parameters["operand"]["reference_frame"] = frame;
            const auto sequence = sequence_of(generator().generate(vmp, runtime_state()));
            const auto expected_frame = frame == std::string("AGL") ? AltitudeReferenceFrame::AGL : AltitudeReferenceFrame::AMSL;
            const double expected_altitude = frame == std::string("AGL") ? 75.0 : 175.0;
            EXPECT_EQ(sequence.points.front().altitude_reference, expected_frame);
            EXPECT_DOUBLE_EQ(sequence.points.back().altitude, expected_altitude);
            EXPECT_EQ(sequence.parameters["mode"], mode);
            EXPECT_EQ(sequence.parameters["altitude"]["reference_frame"], frame);
        }
    }
}

TEST(Layer3Acceptance, HoldAltitudeRejectsVerticalRateViolation) {
    for (const auto& frame : {"AGL", "AMSL"}) {
        auto vmp = vmp_for("HOLD_LOITER");
        vmp.validated_cfr.parameters["altitude"] = {
            {"value", frame == std::string("AGL") ? 80.0 : 180.0},
            {"unit", "METERS"},
            {"reference_frame", frame}
        };
        vmp.validated_cfr.constraints.back().parameters["operand"]["reference_frame"] = frame;
        const auto result = generator().generate(vmp, runtime_state());
        ASSERT_TRUE(std::holds_alternative<GenerationFailure>(result));
        EXPECT_EQ(std::get<GenerationFailure>(result).reason_code, "TRAJECTORY_CONSTRAINT_VIOLATION");
    }
}

TEST(Layer3Acceptance, NonRepresentableDurationsAreRejectedWithoutRounding) {
    for (const auto& duration : {
        json{{"value", 0.1}, {"unit", "SECONDS"}},
        json{{"value", 1.5}, {"unit", "SECONDS"}},
        json{{"value", 1.25}, {"unit", "MINUTES"}},
        json{{"value", 0.5}, {"unit", "HOURS"}}
    }) {
        auto vmp = vmp_for("HOLD_LOITER");
        vmp.validated_cfr.parameters["duration"] = duration;
        const auto result = generator().generate(vmp, runtime_state());
        if (duration["value"] == 1.25 && duration["unit"] == "MINUTES") {
            const auto sequence = sequence_of(result);
            EXPECT_EQ(sequence.points.back().time_from_start_s, 75U);
        } else if (duration["value"] == 0.5 && duration["unit"] == "HOURS") {
            EXPECT_EQ(failure_of(result).reason_code, "TRAJECTORY_GENERATION_FAILURE");
        } else {
            EXPECT_EQ(failure_of(result).reason_code, "INVALID_L3_MAPPING");
        }
    }
}

TEST(Layer3Acceptance, CanonicalBoundaryRejectsUnresolvedTargetAndExpiredVmp) {
    auto vmp = vmp_for("ABORT_RTL");
    vmp.validated_cfr.parameters = {{"action", "RTL"}};
    EXPECT_TRUE(std::holds_alternative<GenerationFailure>(TrajectoryGenerator::adapt_vmp_to_l3(vmp, TargetResolutionContext{})));

    auto expired = vmp_for("ALTITUDE_CHANGE");
    expired.vmp_expires_at_ms = 2000;
    EXPECT_EQ(failure_of(generator().generate(expired, runtime_state())).reason_code, "EXPIRED_VMP");
}

TEST(Layer3Acceptance, AdapterRejectsUnsupportedTargetAndMalformedConstraint) {
    auto unsupported = vmp_for("WAYPOINT_NAVIGATION");
    unsupported.validated_cfr.parameters = {{"target", {{"kind", "UNSUPPORTED"}, {"name", "X"}}}};
    EXPECT_EQ(failure_of(generator().generate(unsupported, runtime_state(), targets())).reason_code, "UNSUPPORTED_TARGET");

    auto malformed = vmp_for("ALTITUDE_CHANGE");
    malformed.validated_cfr.constraints.front().parameters.erase("operand");
    EXPECT_EQ(failure_of(generator().generate(malformed, runtime_state())).reason_code, "CONSTRAINT_MAPPING_FAILURE");
}

TEST(Layer3Acceptance, AdapterRejectsInvalidCanonicalDuration) {
    const std::vector<json> invalid_durations = {
        json{{"value", 0.0}, {"unit", "SECONDS"}},
        json{{"value", -5.0}, {"unit", "SECONDS"}},
        json{{"value", 1.0}, {"unit", "DAYS"}},
        json{{"value", 1.0e20}, {"unit", "SECONDS"}},
        json{{"unit", "SECONDS"}},
        json{{"value", 1.0}},
        json{{"value", "5"}, {"unit", "SECONDS"}},
        json{{"value", std::numeric_limits<double>::infinity()}, {"unit", "SECONDS"}}
    };
    for (const auto& duration : invalid_durations) {
        auto vmp = vmp_for("HOLD_LOITER");
        vmp.validated_cfr.parameters["duration"] = duration;
        EXPECT_EQ(failure_of(generator().generate(vmp, runtime_state())).reason_code, "INVALID_L3_MAPPING");
    }
}

TEST(Layer3Acceptance, TcsValidityNeverOutlivesVmp) {
    const auto vmp = vmp_for("HOLD_LOITER");
    const auto sequence = sequence_of(generator().generate(vmp, runtime_state()));
    EXPECT_LE(sequence.valid_until_ms, vmp.vmp_expires_at_ms);
    EXPECT_EQ(sequence.generated_at_ms, 2000U);
}
