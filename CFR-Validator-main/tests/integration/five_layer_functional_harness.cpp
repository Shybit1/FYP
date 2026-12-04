#include "cfr_validator/ardupilot/ardupilot_adapter.hpp"
#include "cfr_validator/ardupilot/canonical_state_handoff.hpp"
#include "cfr_validator/json_boundary.hpp"
#include "cfr_validator/layer5/runtime_advisory.hpp"
#include "cfr_validator/trajectory_generator.hpp"

#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

using namespace cfr_validator;
using namespace cfr_validator::ardupilot;
using namespace cfr_validator::layer5;

namespace {

std::uint64_t wall_time_ms() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

std::uint64_t monotonic_time_ms() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

double elapsed_ms(std::chrono::steady_clock::time_point started) {
    return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started).count();
}

const char* constraint_status_name(ConstraintStatus status) {
    switch (status) {
    case ConstraintStatus::PASS: return "PASS";
    case ConstraintStatus::FAIL: return "FAIL";
    case ConstraintStatus::UNKNOWN: return "UNKNOWN";
    }
    return "UNKNOWN";
}

class InMemoryArduPilotTransport final : public IArduPilotTransport {
public:
    explicit InMemoryArduPilotTransport(TelemetrySnapshot telemetry)
        : telemetry_(std::move(telemetry)) {}

    bool connect() override {
        connected_ = true;
        telemetry_.connected = true;
        return true;
    }

    void disconnect() override { connected_ = false; }
    bool is_connected() const override { return connected_; }
    TelemetrySnapshot get_telemetry() const override { return telemetry_; }
    bool supports_intent(const std::string&) const override { return true; }
    bool supports_cancellation() const override { return true; }
    bool is_telemetry_fresh(std::uint64_t) const override {
        return connected_ && telemetry_.vehicle_identified && telemetry_.heartbeat_fresh &&
            telemetry_.position_fresh && telemetry_.altitude_fresh &&
            telemetry_.heading_fresh && telemetry_.mode_fresh &&
            telemetry_.mode_valid && telemetry_.armed_valid;
    }
    bool send_command(const TrajectoryCommandSequence&, const std::string& execution_id,
                      std::uint64_t) override {
        execution_id_ = execution_id;
        state_ = layer4::ExecutionState::SUBMITTED;
        return connected_;
    }
    bool acknowledge_command(const std::string& execution_id, std::uint64_t) override {
        if (!connected_ || execution_id != execution_id_) return false;
        state_ = layer4::ExecutionState::ACKNOWLEDGED;
        return true;
    }
    bool complete_command(const std::string& execution_id, std::uint64_t) override {
        if (!connected_ || execution_id != execution_id_) return false;
        state_ = layer4::ExecutionState::COMPLETED;
        return true;
    }
    bool cancel_command(const std::string& execution_id) override {
        if (!connected_ || execution_id != execution_id_) return false;
        state_ = layer4::ExecutionState::CANCELLED;
        return true;
    }
    std::optional<layer4::AdapterError> status_for(
        const std::string& execution_id
    ) const override {
        if (execution_id != execution_id_) {
            return layer4::AdapterError{
                layer4::AdapterErrorCode::EXECUTION_NOT_FOUND,
                "Unknown in-memory execution",
                {},
                execution_id,
                std::nullopt
            };
        }
        return std::nullopt;
    }

private:
    TelemetrySnapshot telemetry_;
    bool connected_ = false;
    std::string execution_id_;
    layer4::ExecutionState state_ = layer4::ExecutionState::UNKNOWN;
};

TelemetrySnapshot healthy_telemetry() {
    const auto now = monotonic_time_ms();
    TelemetrySnapshot telemetry;
    telemetry.connected = true;
    telemetry.vehicle_identified = true;
    telemetry.heartbeat_fresh = true;
    telemetry.position_fresh = true;
    telemetry.altitude_fresh = true;
    telemetry.heading_fresh = true;
    telemetry.heading_deg = 90.0;
    telemetry.heading_received_at_ms = now;
    telemetry.heading_reference = MavlinkHeadingReference::COMPASS;
    telemetry.true_heading_fresh = true;
    telemetry.mode_fresh = true;
    telemetry.mode_valid = true;
    telemetry.armed_valid = true;
    telemetry.armed = false;
    telemetry.mode = ArduPilotMode::GUIDED;
    telemetry.mode_name = "GUIDED";
    telemetry.vehicle_type = 2;
    telemetry.autopilot_id = 3;
    telemetry.system_id = 1;
    telemetry.component_id = 1;
    telemetry.source_host = "127.0.0.1";
    telemetry.source_port = 14550;
    telemetry.observed_at_ms = now;
    telemetry.position_received_at_ms = now;
    telemetry.altitude_received_at_ms = now;
    telemetry.true_heading_received_at_ms = now;
    telemetry.gps1_true_heading_received_at_ms = now;
    telemetry.gps1_heading_eligible = true;
    telemetry.true_heading_message = "GPS_RAW_INT";
    telemetry.true_heading_reference = MavlinkHeadingReference::TRUE_NORTH;
    telemetry.latitude_deg = 37.0;
    telemetry.longitude_deg = -122.0;
    telemetry.altitude_amsl_m = 300.0;
    telemetry.velocity_north_mps = 0.0;
    telemetry.velocity_east_mps = 0.0;
    telemetry.velocity_down_mps = 0.0;
    telemetry.true_heading_deg = 90.0;
    telemetry.attitude_received_at_ms = now;
    telemetry.pitch_deg = 0.0;
    telemetry.roll_deg = 0.0;
    telemetry.airspeed_received_at_ms = now;
    telemetry.airspeed_mps = 20.0;
    telemetry.altitude_agl_received_at_ms = now;
    telemetry.altitude_agl_m = 200.0;
    telemetry.fuel_remaining_received_at_ms = now;
    telemetry.fuel_remaining_percent = 80.0;
    telemetry.energy_state_received_at_ms = now;
    telemetry.energy_state = 0.9;
    return telemetry;
}

bool is_layer4_telemetry_scenario(const std::string& scenario) {
    return scenario == "layer4_critical_missing" ||
        scenario == "layer4_critical_stale" ||
        scenario == "layer4_critical_invalid_value" ||
        scenario == "layer4_warning_missing" ||
        scenario == "layer4_warning_stale" ||
        scenario == "layer4_warning_invalid_value";
}

json inject_layer4_telemetry_quality(
    TelemetrySnapshot& telemetry,
    const std::string& scenario,
    const std::string& signal_id
) {
    constexpr const char* critical_signals[] = {
        "latitude_deg", "longitude_deg", "altitude_amsl_m",
        "velocity_north_mps", "velocity_east_mps", "velocity_down_mps",
        "heading_deg_true_north"
    };
    constexpr const char* warning_signals[] = {
        "heading_deg", "pitch_deg", "roll_deg", "altitude_agl_m",
        "airspeed_mps", "fuel_remaining_percent", "energy_state"
    };
    const bool is_critical = std::find(
        std::begin(critical_signals), std::end(critical_signals), signal_id) !=
        std::end(critical_signals);
    const bool is_warning = std::find(
        std::begin(warning_signals), std::end(warning_signals), signal_id) !=
        std::end(warning_signals);
    if (!is_critical && !is_warning) {
        throw std::invalid_argument(
            "Layer 4 telemetry scenario requires a registered signal");
    }

    std::optional<double>* value = nullptr;
    std::uint64_t* received_at_ms = nullptr;
    if (signal_id == "latitude_deg") {
        value = &telemetry.latitude_deg;
        received_at_ms = &telemetry.position_received_at_ms;
    } else if (signal_id == "longitude_deg") {
        value = &telemetry.longitude_deg;
        received_at_ms = &telemetry.position_received_at_ms;
    } else if (signal_id == "altitude_amsl_m") {
        value = &telemetry.altitude_amsl_m;
        received_at_ms = &telemetry.altitude_received_at_ms;
    } else if (signal_id == "velocity_north_mps") {
        value = &telemetry.velocity_north_mps;
        received_at_ms = &telemetry.position_received_at_ms;
    } else if (signal_id == "velocity_east_mps") {
        value = &telemetry.velocity_east_mps;
        received_at_ms = &telemetry.position_received_at_ms;
    } else if (signal_id == "velocity_down_mps") {
        value = &telemetry.velocity_down_mps;
        received_at_ms = &telemetry.position_received_at_ms;
    } else if (signal_id == "heading_deg_true_north") {
        value = &telemetry.true_heading_deg;
        received_at_ms = &telemetry.true_heading_received_at_ms;
    } else if (signal_id == "heading_deg") {
        value = &telemetry.heading_deg;
        received_at_ms = &telemetry.heading_received_at_ms;
    } else if (signal_id == "pitch_deg") {
        value = &telemetry.pitch_deg;
        received_at_ms = &telemetry.attitude_received_at_ms;
    } else if (signal_id == "roll_deg") {
        value = &telemetry.roll_deg;
        received_at_ms = &telemetry.attitude_received_at_ms;
    } else if (signal_id == "altitude_agl_m") {
        value = &telemetry.altitude_agl_m;
        received_at_ms = &telemetry.altitude_agl_received_at_ms;
    } else if (signal_id == "airspeed_mps") {
        value = &telemetry.airspeed_mps;
        received_at_ms = &telemetry.airspeed_received_at_ms;
    } else if (signal_id == "fuel_remaining_percent") {
        value = &telemetry.fuel_remaining_percent;
        received_at_ms = &telemetry.fuel_remaining_received_at_ms;
    } else {
        value = &telemetry.energy_state;
        received_at_ms = &telemetry.energy_state_received_at_ms;
    }

    std::string quality;
    if (scenario == "layer4_critical_missing" ||
        scenario == "layer4_warning_missing") {
        value->reset();
        quality = "MISSING";
    } else if (scenario == "layer4_critical_stale" ||
               scenario == "layer4_warning_stale") {
        const auto now = monotonic_time_ms();
        *received_at_ms = now > 4001 ? now - 4001 : 1;
        if (is_critical && (signal_id == "latitude_deg" || signal_id == "longitude_deg" ||
            signal_id == "velocity_north_mps" || signal_id == "velocity_east_mps" ||
            signal_id == "velocity_down_mps")) {
            telemetry.position_fresh = false;
        } else if (is_critical && signal_id == "altitude_amsl_m") {
            telemetry.altitude_fresh = false;
        } else if (is_critical) {
            telemetry.true_heading_fresh = false;
        }
        quality = "STALE";
    } else if (scenario == "layer4_critical_invalid_value" ||
               scenario == "layer4_warning_invalid_value") {
        *value = std::numeric_limits<double>::quiet_NaN();
        quality = "INVALID";
    } else {
        throw std::invalid_argument("Unknown Layer 4 telemetry quality scenario");
    }
    return {
        {"boundary", "layer4_in_memory_transport_input"},
        {"signal_id", signal_id},
        {"quality", quality},
        {"canonical_state_produced", false}
    };
}

json layer4_input_rejection(
    const json& layer1_cfr,
    const std::string& run_id,
    const std::string& scenario_id,
    const std::string& scenario,
    const json& input_quality,
    const std::string& status,
    const std::string& rejection_stage,
    const std::string& reason,
    double layer4_connect_duration_ms,
    std::optional<double> canonical_duration_ms
) {
    auto evidence = input_quality;
    evidence["rejection_stage"] = rejection_stage;
    return {
        {"schema", "five_layer_functional_integration.v1"},
        {"status", "EXPECTED_REJECTION"},
        {"run_id", run_id},
        {"scenario_id", scenario_id},
        {"integration_scenario", scenario},
        {"layer4_input_quality", evidence},
        {"transport", "in-memory fake; no sockets"},
        {"layer1", {{"status", "SUCCESS"}, {"cfr", layer1_cfr}}},
        {"layer2", {
            {"status", "NOT_EXECUTED"},
            {"reason", "Layer 4 rejected telemetry before canonical state was available"}
        }},
        {"layer3", {{"status", "NOT_EXECUTED"}}},
        {"layer4", {
            {"status", status},
            {"adapter", "ArduPilotAdapter"},
            {"transport", "in-memory fake; no sockets"},
            {"telemetry_input", evidence},
            {"canonical_state", {
                {"status", "UNAVAILABLE"},
                {"reason", reason}
            }},
            {"rejection_reason", reason},
            {"mission_submission_occurred", false}
        }},
        {"layer5", {
            {"status", "NOT_ASSESSED"},
            {"reason", "Layer 4 rejected the telemetry before emitting canonical state"}
        }},
        {"no_actuator_commands_or_flight_control_outputs", true},
        {"timings", {
            {"layer4_connect_ms", layer4_connect_duration_ms},
            {"canonical_handoff_ms", canonical_duration_ms
                ? json(*canonical_duration_ms) : json(nullptr)},
            {"layer2_validation_ms", nullptr},
            {"layer3_total_ms", nullptr},
            {"layer4_execution_ms", nullptr},
            {"layer5_assessment_ms", nullptr}
        }},
        {"no_actuator_commands_or_flight_control_outputs", true}
    };
}

Layer2Config layer2_config() {
    Layer2Config config{};
    config.confidence_threshold = 0.75;
    config.max_state_age_ms = 5000;
    config.simulation_horizon_s = 10;
    config.simulation_step_s = 1;
    config.max_refinement_iterations = 3;
    config.vmp_ttl_s = 30;
    config.stall_speed_margin_factor = 1.15;
    config.minimum_safe_altitude_ft_agl = 500.0;
    config.max_positive_load_factor_g = 4.0;
    return config;
}

std::shared_ptr<AircraftModel> aircraft_model() {
    auto model = std::make_shared<AircraftModel>();
    model->model_id = "mission-console-aircraft";
    model->model_version = "1.0";
    model->stall_speed_ms = 8.0;
    model->max_airspeed_ms = 60.0;
    model->cruise_speed_ms = 25.0;
    model->service_ceiling_ft = 20000.0;
    model->min_safe_altitude_ft_agl = 50.0;
    model->max_positive_load_factor_g = 4.0;
    model->has_control_model = true;
    model->is_complete = true;
    return model;
}

std::shared_ptr<EnvironmentModel> environment_model() {
    auto environment = std::make_shared<EnvironmentModel>();
    environment->allow_simulation = true;
    return environment;
}

TargetResolutionContext target_context() {
    TargetResolutionContext targets;
    targets.home = ReferencedPosition{37.001, -122.001, 100.0, AltitudeReferenceFrame::AGL};
    targets.base = ReferencedPosition{37.002, -122.002, 100.0, AltitudeReferenceFrame::AGL};
    targets.rally = ReferencedPosition{37.003, -122.003, 100.0, AltitudeReferenceFrame::AGL};
    targets.landing = ReferencedPosition{37.004, -122.004, 100.0, AltitudeReferenceFrame::AGL};
    targets.named_targets["ALPHA"] =
        ReferencedPosition{37.0001, -121.9999, 56.0, AltitudeReferenceFrame::AGL};
    targets.named_targets["WAYPOINT:ALPHA"] =
        ReferencedPosition{37.0001, -121.9999, 56.0, AltitudeReferenceFrame::AGL};
    return targets;
}

json assess_variant(const json& canonical, std::uint64_t now_ms, bool throw_error, bool disabled) {
    if (disabled) {
        return {
            {"schema", "layer5_advisory_assessment.v1"},
            {"status", "NOT_ASSESSED"},
            {"reason", "Layer 5 disabled for controlled non-interference comparison"}
        };
    }
    return run_advisory_safely([&]() -> json {
        if (throw_error) throw std::runtime_error("controlled five-layer integration failure");
        const auto parsed = parse_canonical_state(canonical);
        RuntimeAdvisoryAdapter adapter;
        return adapter.assess(parsed.state, canonical, now_ms);
    });
}

AircraftState state_with_evidence(const AircraftState& base, const json& canonical) {
    auto state = base;
    const auto& snapshot = canonical.at("state");
    const auto& position = snapshot.at("position");
    const auto& velocity = snapshot.at("velocity");
    state.position = {
        position.at("latitude").get<double>(),
        position.at("longitude").get<double>(),
        position.at("altitude").get<double>()
    };
    state.velocity = {
        velocity.at("east").get<double>(),
        velocity.at("north").get<double>(),
        velocity.at("down").get<double>()
    };
    state.heading = snapshot.at("heading").get<double>();
    state.altitude_amsl = snapshot.at("altitude_amsl").get<double>();
    state.vertical_velocity = snapshot.at("vertical_velocity").get<double>();
    state.timestamp_ms = snapshot.at("timestamp_ms").get<std::uint64_t>();
    state.field_evidence.clear();
    const auto& fields = canonical.at("fields");
    const auto source_id = std::to_string(
        canonical.at("planning_state").at("source").at("system_id").get<int>()) + ":" +
        std::to_string(
        canonical.at("planning_state").at("source").at("component_id").get<int>());
    for (auto it = fields.begin(); it != fields.end(); ++it) {
        const auto& record = it.value();
        CanonicalFieldEvidence evidence;
        const auto status = record.at("status").get<std::string>();
        if (status == "AVAILABLE") {
            evidence.availability = FieldAvailability::AVAILABLE;
            evidence.value = record.at("value").get<double>();
        } else if (status == "UNAVAILABLE") {
            evidence.availability = FieldAvailability::UNAVAILABLE;
        } else if (status == "NOT_APPLICABLE") {
            evidence.availability = FieldAvailability::NOT_APPLICABLE;
        } else {
            throw std::invalid_argument("Unknown test canonical field status");
        }
        evidence.unit = record.at("unit").get<std::string>();
        evidence.reference = record.at("reference").get<std::string>();
        evidence.source_id = record.value("source_id", source_id);
        evidence.observed_at_ms = record.value(
            "observed_at_epoch_ms", json(nullptr)).is_null()
                ? 0
                : record.at("observed_at_epoch_ms").get<std::uint64_t>();
        evidence.freshness_limit_ms =
            record.at("freshness_limit_ms").get<std::uint64_t>();
        evidence.reason = record.value("reason", "");
        evidence.provenance = record.at("provenance");
        state.field_evidence.emplace(it.key(), std::move(evidence));
    }
    return state;
}

json assess_document(const AircraftState& base, const json& canonical, std::uint64_t now_ms) {
    const auto state = state_with_evidence(base, canonical);
    RuntimeAdvisoryAdapter adapter;
    return adapter.assess(state, canonical, now_ms);
}

void add_legacy_heading_evidence(json& canonical) {
    const auto sampled = canonical.at("planning_state")
                             .at("sampled_at_epoch_ms").get<std::uint64_t>();
    canonical["fields"]["heading_deg"] = {
        {"status", "AVAILABLE"},
        {"value", 90.0},
        {"unit", "deg"},
        {"reference", "COMPASS"},
        {"source_id", "1:1"},
        {"observed_at_epoch_ms", sampled},
        {"freshness_limit_ms", 3000},
        {"provenance", {{"protocol", "MAVLink"},
                        {"message", "GLOBAL_POSITION_INT"}, {"field", "hdg"}}}
    };
}

json run_quality_scenario(
    const AircraftState& base_state,
    const json& healthy_document,
    const std::string& scenario,
    const std::string& signal_id
) {
    constexpr const char* critical_signals[] = {
        "latitude_deg", "longitude_deg", "altitude_amsl_m",
        "velocity_north_mps", "velocity_east_mps", "velocity_down_mps",
        "heading_deg_true_north"
    };
    constexpr const char* warning_signals[] = {
        "heading_deg", "pitch_deg", "roll_deg", "altitude_agl_m",
        "airspeed_mps", "fuel_remaining_percent", "energy_state"
    };
    const auto sampled = healthy_document.at("planning_state")
                             .at("sampled_at_epoch_ms").get<std::uint64_t>();
    auto mutated = healthy_document;
    const auto is_critical = std::find(std::begin(critical_signals),
        std::end(critical_signals), signal_id) != std::end(critical_signals);
    const auto is_warning = std::find(std::begin(warning_signals),
        std::end(warning_signals), signal_id) != std::end(warning_signals);

    if (scenario == "healthy" || scenario == "non_interference" ||
        scenario == "trajectory_adaptation") {
        return assess_document(base_state, mutated, sampled);
    }
    if (scenario == "mixed") {
        mutated["fields"].erase("latitude_deg");
        for (const auto* required : critical_signals) {
            if (mutated["fields"].contains(required)) {
                mutated["fields"][required]["observed_at_epoch_ms"] = sampled - 4001;
            }
        }
        mutated["fields"]["velocity_east_mps"]["status"] = "UNAVAILABLE";
        mutated["fields"]["velocity_east_mps"]["value"] = nullptr;
        mutated["fields"]["velocity_east_mps"]["reason"] = "TEST_INPUT_UNAVAILABLE";
        mutated["fields"]["altitude_agl_m"]["value"] = -10.0;
        return assess_document(base_state, mutated, sampled);
    }
    if (scenario == "recovery") {
        const auto parsed = parse_canonical_state(mutated);
        RuntimeAdvisoryAdapter adapter;
        const auto healthy = adapter.assess(parsed.state, mutated, sampled);
        auto degraded = mutated;
        degraded["fields"].erase("latitude_deg");
        auto degraded_state = state_with_evidence(parsed.state, degraded);
        const auto fault = adapter.assess(degraded_state, degraded, sampled + 1);
        const auto continued = adapter.assess(degraded_state, degraded, sampled + 2);
        const auto restored = adapter.assess(parsed.state, mutated, sampled + 3);
        return {
            {"healthy", healthy},
            {"degraded", fault},
            {"continued_degraded", continued},
            {"restored", restored},
            {"history", adapter.history()}
        };
    }
    if (scenario.rfind("critical_", 0) == 0 && !is_critical) {
        throw std::invalid_argument("Critical scenario requires a CRITICAL registry signal");
    }
    if (scenario.rfind("layer4_warning_", 0) == 0) {
        return assess_document(base_state, mutated, sampled);
    }
    if (scenario.rfind("warning_", 0) == 0 && !is_warning) {
        throw std::invalid_argument("Warning scenario requires a WARNING registry signal");
    }
    if (!is_critical && !is_warning) {
        throw std::invalid_argument("Scenario signal is not registered: " + signal_id);
    }
    if (signal_id == "heading_deg") add_legacy_heading_evidence(mutated);
    if (!mutated["fields"].contains(signal_id)) {
        throw std::invalid_argument(
            "Layer 4 did not publish this optional signal in its canonical output");
    }

    auto& field = mutated["fields"][signal_id];
    if (scenario == "warning_valid") {
        return assess_document(base_state, mutated, sampled);
    }
    if (scenario == "critical_missing" || scenario == "warning_missing") {
        mutated["fields"].erase(signal_id);
    } else if (scenario == "critical_unavailable" || scenario == "warning_unavailable") {
        field["status"] = "UNAVAILABLE";
        field["value"] = nullptr;
        field["observed_at_epoch_ms"] = nullptr;
        field["reason"] = "TEST_INPUT_UNAVAILABLE";
    } else if (scenario == "critical_stale" || scenario == "warning_stale") {
        if (is_critical) {
            for (const auto* required : critical_signals) {
                if (!mutated["fields"].contains(required)) continue;
                mutated["fields"][required]["observed_at_epoch_ms"] =
                    sampled - (std::string(required) == signal_id ? 3001U : 2001U);
            }
        } else {
            field["observed_at_epoch_ms"] = sampled - 4001U;
        }
    } else if (scenario == "critical_invalid" || scenario == "warning_invalid") {
        field["provenance"] = json::object();
    } else if (scenario == "critical_invalid_value") {
        if (signal_id == "latitude_deg") {
            field["value"] = 91.0;
            mutated["state"]["position"]["latitude"] = 91.0;
        } else if (signal_id == "longitude_deg") {
            field["value"] = 181.0;
            mutated["state"]["position"]["longitude"] = 181.0;
        } else if (signal_id == "heading_deg_true_north") {
            field["value"] = 361.0;
            mutated["state"]["heading"] = 361.0;
        }
        else throw std::invalid_argument(
            "No registry range exists for this critical signal; invalid metadata is tested separately");
    } else {
        throw std::invalid_argument("Unknown integration scenario: " + scenario);
    }
    return assess_document(base_state, mutated, sampled);
}

} // namespace

int main() {
    try {
        json input;
        std::cin >> input;
        if (input.value("transport", std::string{}) != "in_memory") {
            throw std::invalid_argument(
                "Offline integration requires explicit transport=in_memory");
        }
        const auto layer1_cfr = input.at("cfr");
        auto cfr_document = layer1_cfr;
        const auto scenario = input.value("scenario", std::string{"healthy"});
        const auto run_id = input.value("run_id", std::string{});
        const auto scenario_id = input.value("scenario_id", scenario);
        const auto signal_id = input.value("signal_id", std::string{});
        if (scenario == "invalid_input" || scenario == "constraint_violation") {
            cfr_document["constraints"].push_back({
                {"constraint_id", "offline-demo-impossible-min-speed"},
                {"kind", "MIN_SPEED"},
                {"operator", "GE"},
                {"operand", {{"value", 1000.0}, {"unit", "MPS"}}}
            });
        }
        auto telemetry = healthy_telemetry();
        json layer4_input_quality = nullptr;
        if (is_layer4_telemetry_scenario(scenario)) {
            layer4_input_quality =
                inject_layer4_telemetry_quality(telemetry, scenario, signal_id);
        }

        auto transport = std::make_shared<InMemoryArduPilotTransport>(telemetry);
        auto adapter_config = ArduPilotAdapterConfig::deterministic_default();
        adapter_config.vehicle_state = {
            layer4::VehicleAvailability::AVAILABLE,
            layer4::VehicleReadiness::ACCEPTABLE,
            wall_time_ms(),
            "Deterministic in-memory telemetry"
        };
        ArduPilotAdapter adapter(transport, adapter_config);
        const auto layer4_connect_started = std::chrono::steady_clock::now();
        const auto connection = adapter.connect();
        const auto layer4_connect_duration_ms = elapsed_ms(layer4_connect_started);
        if (!connection.connected) throw std::runtime_error("Layer 4 in-memory adapter did not connect");
        const auto vehicle_state = adapter.get_vehicle_state();
        if (vehicle_state.availability != layer4::VehicleAvailability::AVAILABLE ||
            vehicle_state.readiness != layer4::VehicleReadiness::ACCEPTABLE) {
            if (scenario == "layer4_critical_stale" &&
                layer4_input_quality.is_object()) {
                auto result = layer4_input_rejection(
                    layer1_cfr,
                    run_id,
                    scenario_id,
                    scenario,
                    layer4_input_quality,
                    "TELEMETRY_REJECTED",
                    "ArduPilotAdapter::get_vehicle_state",
                    vehicle_state.reason,
                    layer4_connect_duration_ms,
                    std::nullopt);
                adapter.disconnect();
                std::cout << result.dump() << '\n';
                return 0;
            }
            throw std::runtime_error("Layer 4 rejected the in-memory telemetry fixture");
        }

        const auto canonical_started = std::chrono::steady_clock::now();
        json canonical_document;
        CanonicalAircraftStateInput canonical;
        try {
            canonical_document = canonical_state_from_telemetry(transport->get_telemetry());
            canonical = parse_canonical_state(canonical_document);
        } catch (const std::exception& error) {
            const auto canonical_duration_ms = elapsed_ms(canonical_started);
            if (!layer4_input_quality.is_object()) throw;
            const auto result = layer4_input_rejection(
                layer1_cfr,
                run_id,
                scenario_id,
                scenario,
                layer4_input_quality,
                "CANONICAL_REJECTED",
                "canonical_state_from_telemetry",
                error.what(),
                layer4_connect_duration_ms,
                canonical_duration_ms);
            adapter.disconnect();
            std::cout << result.dump() << '\n';
            return 0;
        }
        const auto canonical_duration_ms = elapsed_ms(canonical_started);
        if (layer4_input_quality.is_object()) {
            layer4_input_quality["canonical_state_produced"] = true;
            layer4_input_quality["canonical_field_emitted"] =
                canonical_document.at("fields").contains(signal_id);
        }
        const auto current_time_ms = wall_time_ms();
        const auto clock = make_test_clock(current_time_ms);
        const auto environment = environment_model();
        const auto layer2_started = std::chrono::steady_clock::now();
        const auto validation = validate_canonical_cfr_json(
            cfr_document, canonical.state, layer2_config(), aircraft_model(), environment, clock);
        const auto layer2_duration_ms = elapsed_ms(layer2_started);
        if (!std::holds_alternative<ValidatedMissionPlan>(validation)) {
            const auto& rejection = std::get<ValidationRejection>(validation);
            if (scenario == "invalid_input" || scenario == "constraint_violation") {
                json constraint_results = json::array();
                for (const auto& result : rejection.violated_constraints) {
                    constraint_results.push_back({
                        {"constraint_id", result.constraint_id},
                        {"status", constraint_status_name(result.status)},
                        {"actual_value", result.actual_value},
                        {"limit_value", result.limit_value},
                        {"margin", result.margin},
                        {"message", result.message}
                    });
                }
                json result{
                    {"schema", "five_layer_functional_integration.v1"},
                    {"status", "EXPECTED_REJECTION"},
                    {"run_id", run_id},
                    {"scenario_id", scenario_id},
                    {"integration_scenario", scenario},
                    {"layer4_input_quality", layer4_input_quality},
                    {"transport", "in-memory fake; no sockets"},
                    {"layer1", {{"status", "SUCCESS"}, {"cfr", layer1_cfr}}},
                    {"layer2", {
                        {"status", "REJECTED"},
                        {"reason_code", rejection.reason_code},
                        {"reason", rejection.reason_text},
                        {"constraint_results", constraint_results},
                        {"test_constraint_id", "offline-demo-impossible-min-speed"}
                    }},
                    {"layer3", {{"status", "NOT_EXECUTED"}}},
                    {"layer4", {
                        {"status", "CANONICAL_READY_EXECUTION_NOT_SUBMITTED"},
                        {"adapter", "ArduPilotAdapter"},
                        {"canonical_document", canonical_document}
                    }},
                    {"layer5", {
                        {"status", "NOT_ASSESSED"},
                        {"reason", "Layer 2 rejected the mission before Layer 5 mission reporting"}
                    }},
                    {"timings", {
                        {"layer4_connect_ms", layer4_connect_duration_ms},
                        {"canonical_handoff_ms", canonical_duration_ms},
                        {"layer2_validation_ms", layer2_duration_ms},
                        {"layer3_total_ms", nullptr},
                        {"layer4_execution_ms", nullptr},
                        {"layer5_assessment_ms", nullptr}
                    }},
                    {"no_actuator_commands_or_flight_control_outputs", true}
                };
                adapter.disconnect();
                std::cout << result.dump() << '\n';
                return 0;
            }
            throw std::runtime_error(
                "Layer 2 rejected mission: " + rejection.reason_text);
        }
        const auto& vmp = std::get<ValidatedMissionPlan>(validation);
        const auto layer3_started = std::chrono::steady_clock::now();
        auto [mission, adapt_failure] = [&]() {
            auto result = TrajectoryGenerator::adapt_vmp_to_l3(vmp, target_context());
            if (std::holds_alternative<GenerationFailure>(result)) {
                return std::pair<L3Mission, std::optional<GenerationFailure>>{
                    {}, std::get<GenerationFailure>(std::move(result))};
            }
            return std::pair<L3Mission, std::optional<GenerationFailure>>{
                std::get<L3Mission>(std::move(result)), std::nullopt};
        }();
        if (adapt_failure) throw std::runtime_error("Layer 3 adaptation failed: " + adapt_failure->reason_text);
        TrajectoryGenerator generator({}, environment, clock);
        const auto generated = generator.generate(vmp, canonical.state, target_context());
        if (!std::holds_alternative<TrajectoryCommandSequence>(generated)) {
            throw std::runtime_error(
                "Layer 3 generation failed: " +
                std::get<GenerationFailure>(generated).reason_text);
        }
        const auto& sequence = std::get<TrajectoryCommandSequence>(generated);
        const auto layer3_duration_ms = elapsed_ms(layer3_started);

        const auto layer4_execution_started = std::chrono::steady_clock::now();
        const auto prepared = adapter.prepare(sequence, current_time_ms);
        if (!prepared.prepared) {
            throw std::runtime_error("Layer 4 prepare failed: " +
                (prepared.error ? prepared.error->message : "unknown error"));
        }
        const auto execution = adapter.execute(sequence, current_time_ms);
        if (!execution.accepted) {
            throw std::runtime_error("Layer 4 execution submission failed: " +
                (execution.error ? execution.error->message : "unknown error"));
        }
        if (!adapter.acknowledge_execution(execution.execution_id, current_time_ms + 1) ||
            !adapter.complete_execution(execution.execution_id, current_time_ms + 2)) {
            throw std::runtime_error("Layer 4 in-memory execution did not complete");
        }
        const auto final_execution = adapter.get_execution_status(execution.execution_id);
        if (!final_execution.status ||
            final_execution.status->state != layer4::ExecutionState::COMPLETED) {
            throw std::runtime_error("Layer 4 did not report completed in-memory execution");
        }
        const auto layer4_execution_duration_ms = elapsed_ms(layer4_execution_started);

        json resolved_targets = json::array();
        for (const auto& target : mission.resolved_targets) {
            resolved_targets.push_back({
                {"kind", target.kind},
                {"name", target.name},
                {"geometry", target.geometry
                    ? json{{"latitude", target.geometry->latitude},
                           {"longitude", target.geometry->longitude},
                           {"altitude", target.geometry->altitude},
                           {"altitude_reference", target.geometry->altitude_reference ==
                                    AltitudeReferenceFrame::AGL ? "AGL" :
                                target.geometry->altitude_reference ==
                                    AltitudeReferenceFrame::AMSL ? "AMSL" : "INVALID"}}
                    : json(nullptr)}
            });
        }
        json mission_constraints = json::array();
        for (const auto& constraint : mission.constraints) {
            mission_constraints.push_back({
                {"constraint_id", constraint.constraint_id},
                {"kind", constraint.kind},
                {"operator", constraint.op},
                {"operand", constraint.operand}
            });
        }
        json trajectory_points = json::array();
        for (const auto& point : sequence.points) {
            trajectory_points.push_back({
                {"position", {{"latitude", point.position.latitude},
                              {"longitude", point.position.longitude}}},
                {"altitude", point.altitude},
                {"altitude_reference", point.altitude_reference ==
                    AltitudeReferenceFrame::AGL ? "AGL" :
                    point.altitude_reference == AltitudeReferenceFrame::AMSL
                        ? "AMSL" : "INVALID"},
                {"velocity", {{"east", point.velocity.east},
                              {"north", point.velocity.north},
                              {"down", point.velocity.down}}},
                {"heading", point.heading},
                {"time_from_start_s", point.time_from_start_s}
            });
        }
        json constraint_results = json::array();
        for (const auto& result : vmp.constraint_results) {
            constraint_results.push_back({
                {"constraint_id", result.constraint_id},
                {"status", constraint_status_name(result.status)},
                {"actual_value", result.actual_value},
                {"limit_value", result.limit_value},
                {"margin", result.margin},
                {"worst_time_s", result.worst_time_s},
                {"message", result.message}
            });
        }
        const auto make_authoritative_signature = [&]() {
            return json{
                {"layer1_cfr", layer1_cfr},
                {"layer2", {
                    {"status", vmp.status},
                    {"vmp_id", vmp.vmp_id},
                    {"command_id", vmp.command_id},
                    {"schema_version", vmp.schema_version},
                    {"original_cfr", serialize_canonical_cfr(vmp.original_cfr)},
                    {"validated_cfr", serialize_canonical_cfr(vmp.validated_cfr)},
                    {"aircraft_state_timestamp_ms", vmp.aircraft_state_timestamp_ms},
                    {"vmp_created_at_ms", vmp.vmp_created_at_ms},
                    {"vmp_expires_at_ms", vmp.vmp_expires_at_ms}
                }},
                {"layer3", {
                    {"command_id", mission.command_id},
                    {"schema_version", mission.schema_version},
                    {"intent", mission.intent},
                    {"parameters", mission.mission_parameters},
                    {"resolved_targets", resolved_targets},
                    {"constraints", mission_constraints},
                    {"valid_until_ms", mission.valid_until_ms}
                }},
                {"tcs", {
                    {"contract_version", sequence.contract_version},
                    {"command_id", sequence.command_id},
                    {"sequence_id", sequence.sequence_id},
                    {"generated_at_ms", sequence.generated_at_ms},
                    {"valid_until_ms", sequence.valid_until_ms},
                    {"intent", sequence.intent},
                    {"parameters", sequence.parameters},
                    {"velocity_frame", {
                        {"identifier", sequence.velocity_frame.identifier},
                        {"origin_latitude", sequence.velocity_frame.origin_latitude},
                        {"origin_longitude", sequence.velocity_frame.origin_longitude}
                    }},
                    {"points", trajectory_points}
                }},
                {"layer4_execution", {
                    {"state", "COMPLETED"},
                    {"execution_id", execution.execution_id}
                }}
            };
        };
        const auto authoritative_before_layer5 = make_authoritative_signature();
        const auto layer5_now = canonical_document.at("planning_state")
                                    .at("sampled_at_epoch_ms").get<std::uint64_t>();
        const auto layer5_started = std::chrono::steady_clock::now();
        const auto normal = assess_variant(canonical_document, layer5_now, false, false);
        const auto disabled = assess_variant(canonical_document, layer5_now, false, true);
        const auto failed = assess_variant(canonical_document, layer5_now, true, false);
        const auto layer5_duration_ms = elapsed_ms(layer5_started);
        const auto authoritative_after_layer5 = make_authoritative_signature();
        const bool authoritative_unchanged =
            authoritative_before_layer5 == authoritative_after_layer5;
        if (!authoritative_unchanged) {
            throw std::runtime_error(
                "Layer 5 assessment changed an authoritative pipeline output");
        }
        const json authoritative_signature_report{
            {"before_layer5", authoritative_before_layer5},
            {"after_layer5", authoritative_after_layer5}
        };
        json reported_signals = normal.value("assessment", json::object())
                                    .value("signals", json::array());
        json result{
            {"schema", "five_layer_functional_integration.v1"},
            {"status", "SUCCESS"},
            {"run_id", run_id},
            {"scenario_id", scenario_id},
            {"integration_scenario", scenario},
            {"layer4_input_quality", layer4_input_quality},
            {"transport", "in-memory fake; no sockets"},
            {"layer1", {{"status", "SUCCESS"}, {"cfr", layer1_cfr}}},
            {"layer2", {{"status", "VALIDATED"}, {"command_id", vmp.command_id},
                        {"vmp_id", vmp.vmp_id},
                        {"constraint_results", constraint_results}}},
            {"layer3", {{"status", "GENERATED"}, {"command_id", mission.command_id},
                        {"mission_intent", mission.intent},
                        {"mission_parameters", mission.mission_parameters},
                        {"resolved_targets", resolved_targets},
                        {"trajectory_points", trajectory_points},
                        {"tcs_contract_version", sequence.contract_version},
                        {"tcs_command_id", sequence.command_id},
                        {"tcs_sequence_id", sequence.sequence_id},
                        {"point_count", sequence.points.size()},
                        {"points", sequence.points.size()}}},
            {"layer4", {{"status", "COMPLETED"},
                        {"adapter", "ArduPilotAdapter"},
                        {"transport", "in-memory fake; no sockets"},
                        {"vehicle_state", vehicle_state.reason},
                        {"execution_id", execution.execution_id},
                        {"canonical_document", canonical_document}}},
            {"layer5", {{"enabled", normal}, {"disabled", disabled},
                        {"forced_error", failed},
                        {"scenario_assessment", run_quality_scenario(
                            canonical.state, canonical_document, scenario, signal_id)}}},
            {"non_interference", {
                {"enabled_authoritative_signature", authoritative_signature_report},
                {"disabled_authoritative_signature", authoritative_signature_report},
                {"forced_error_authoritative_signature", authoritative_signature_report},
                {"all_signatures_equal", authoritative_unchanged},
                {"full_authoritative_outputs_unchanged", authoritative_unchanged},
                {"no_actuator_commands_or_flight_control_outputs", true}
            }},
            {"registry_signal_count", reported_signals.size()},
            {"layer5_assessment_provenance_matches_layer4",
                normal.value("observed_source", json::object()).value(
                    "fields", json::object()) == canonical_document.at("fields")},
            {"timings", {
                {"layer4_connect_ms", layer4_connect_duration_ms},
                {"canonical_handoff_ms", canonical_duration_ms},
                {"layer2_validation_ms", layer2_duration_ms},
                {"layer3_total_ms", layer3_duration_ms},
                {"layer4_execution_ms", layer4_execution_duration_ms},
                {"layer5_assessment_ms", layer5_duration_ms}
            }}
        };
        adapter.disconnect();
        std::cout << result.dump() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cout << json{
            {"schema", "five_layer_functional_integration.v1"},
            {"status", "ERROR"},
            {"reason", error.what()}
        }.dump() << '\n';
        return 1;
    }
}
