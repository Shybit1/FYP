#include "cfr_validator/layer5/fault_recovery.hpp"
#include "cfr_validator/layer5/runtime_advisory.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <set>

using namespace cfr_validator;
using namespace cfr_validator::layer5;

namespace {

struct CanonicalFixture {
    AircraftState state;
    nlohmann::json document;
};

CanonicalFixture canonical_fixture(std::uint64_t timestamp_ms = 1000) {
    CanonicalFixture fixture;
    auto& state = fixture.state;
    state.position = {37.0, -122.0, 100.0};
    state.velocity = {2.0, 1.0, 0.5};
    state.heading = 90.0;
    state.altitude_amsl = 100.0;
    state.vertical_velocity = 0.5;
    state.is_valid = true;
    state.position_valid = true;
    state.velocity_valid = true;
    state.airspeed_valid = false;
    state.timestamp_ms = timestamp_ms;
    state.canonical_v2 = true;

    nlohmann::json fields = nlohmann::json::object();
    const auto add = [&](const std::string& name, const std::string& unit,
                         const std::string& reference, std::optional<double> value) {
        CanonicalFieldEvidence evidence;
        evidence.availability = value
            ? FieldAvailability::AVAILABLE : FieldAvailability::UNAVAILABLE;
        evidence.value = value;
        evidence.unit = unit;
        evidence.reference = reference;
        evidence.source_id = "1:1";
        evidence.observed_at_ms = value ? timestamp_ms - 50 : 0;
        evidence.freshness_limit_ms = 3000;
        evidence.reason = value ? "" : "SOURCE_FIELD_NOT_PUBLISHED";
        evidence.provenance = name == "heading_deg_true_north"
            ? nlohmann::json{{"protocol", "MAVLink"}, {"message", "GPS_RAW_INT"},
                             {"field", "yaw"}}
            : nlohmann::json{{"protocol", "MAVLink"}, {"message", "test"},
                             {"field", name}};
        state.field_evidence.emplace(name, evidence);
        fields[name] = {
            {"status", value ? "AVAILABLE" : "UNAVAILABLE"},
            {"value", value ? nlohmann::json(*value) : nlohmann::json(nullptr)},
            {"unit", unit},
            {"reference", reference},
            {"source_id", "1:1"},
            {"observed_at_epoch_ms", value
                ? nlohmann::json(timestamp_ms - 50) : nlohmann::json(nullptr)},
            {"freshness_limit_ms", 3000},
            {"provenance", evidence.provenance}
        };
        if (!value) fields[name]["reason"] = "SOURCE_FIELD_NOT_PUBLISHED";
    };

    add("latitude_deg", "deg", "WGS84", 37.0);
    add("longitude_deg", "deg", "WGS84", -122.0);
    add("altitude_amsl_m", "m", "AMSL", 100.0);
    add("altitude_agl_m", "m", "AGL", std::nullopt);
    add("velocity_north_mps", "m/s", "NED", 1.0);
    add("velocity_east_mps", "m/s", "NED", 2.0);
    add("velocity_down_mps", "m/s", "NED", 0.5);
    add("heading_deg_true_north", "deg", "TRUE_NORTH", 90.0);
    add("pitch_deg", "deg", "BODY_ATTITUDE", std::nullopt);
    add("roll_deg", "deg", "BODY_ATTITUDE", std::nullopt);
    add("airspeed_mps", "m/s", "AIRSPEED", std::nullopt);
    add("fuel_remaining_percent", "%", "FUEL", std::nullopt);
    add("energy_state", "ratio", "BATTERY_ENERGY", std::nullopt);

    fixture.document = {
        {"contract", "canonical_aircraft_state.v2"},
        {"planning_state", {
            {"contract", "planning_aircraft_state.v2"},
            {"source", {
                {"autopilot_id", 3},
                {"system_id", 1},
                {"component_id", 1},
                {"vehicle_type", 2},
                {"source_host", "127.0.0.1"},
                {"source_port", 14550}
            }},
            {"sampled_at_epoch_ms", timestamp_ms},
            {"requirements", {
                "altitude_amsl_m", "heading_deg_true_north", "latitude_deg",
                "longitude_deg", "velocity_down_mps", "velocity_east_mps",
                "velocity_north_mps"
            }},
            {"max_snapshot_skew_ms", 1000}
        }},
        {"state", {
            {"position", {{"latitude", 37.0}, {"longitude", -122.0}, {"altitude", 100.0}}},
            {"velocity", {{"east", 2.0}, {"north", 1.0}, {"down", 0.5}}},
            {"heading", 90.0},
            {"altitude_amsl", 100.0},
            {"vertical_velocity", 0.5},
            {"is_valid", true},
            {"position_valid", true},
            {"velocity_valid", true},
            {"airspeed_valid", false},
            {"timestamp_ms", timestamp_ms},
            {"pitch", nullptr},
            {"roll", nullptr},
            {"airspeed", nullptr},
            {"altitude_agl", nullptr},
            {"fuel_remaining_percent", nullptr},
            {"energy_state", nullptr}
        }},
        {"fields", std::move(fields)}
    };
    return fixture;
}

} // namespace

TEST(Layer5AircraftStateIntegration, LegacyAircraftStateCannotBePromotedToNormal) {
    AircraftState state{};
    state.position = {37.0, -122.0, 100.0};
    state.velocity = {0.0, 0.0, 0.0};
    state.heading = 90.0;
    state.altitude_amsl = 100.0;
    state.vertical_velocity = 0.0;
    state.pitch = 0.0;
    state.roll = 0.0;
    state.airspeed = 12.0;
    state.altitude_agl = 10.0;
    state.fuel_remaining_percent = 80.0;
    state.energy_state = 0.9;
    state.is_valid = true;
    state.position_valid = true;
    state.velocity_valid = true;
    state.airspeed_valid = true;
    state.timestamp_ms = 1000;

    const auto input = HealthInput::from_aircraft_state(state, 100);
    const auto result = FaultRecoveryMonitor{}.assess(input, 1050);

    EXPECT_NE(result.state, OperatingState::NORMAL);
    EXPECT_FALSE(result.recovery_established);
    EXPECT_TRUE(result.evidence_classified);
    EXPECT_FALSE(result.sensor_health.empty());
}

TEST(Layer5AircraftStateIntegration, RegistryCoversEveryCanonicalAndLegacyConsumedSignal) {
    const auto canonical = canonical_fixture();
    const auto canonical_input = HealthInput::from_aircraft_state(canonical.state, 3000);
    for (const auto& signal : canonical_input.signals) {
        EXPECT_NE(find_signal_definition(signal.signal_id), nullptr) << signal.signal_id;
    }

    AircraftState legacy{};
    legacy.position = {37.0, -122.0, 100.0};
    legacy.velocity = {2.0, 1.0, 0.5};
    legacy.heading = 90.0;
    legacy.altitude_amsl = 100.0;
    legacy.vertical_velocity = 0.5;
    legacy.pitch = 0.0;
    legacy.roll = 0.0;
    legacy.airspeed = 12.0;
    legacy.altitude_agl = 10.0;
    legacy.fuel_remaining_percent = 80.0;
    legacy.energy_state = 0.9;
    legacy.is_valid = true;
    legacy.position_valid = true;
    legacy.velocity_valid = true;
    legacy.airspeed_valid = true;
    legacy.timestamp_ms = 1000;
    const auto legacy_input = HealthInput::from_aircraft_state(legacy, 3000);
    for (const auto& signal : legacy_input.signals) {
        EXPECT_NE(find_signal_definition(signal.signal_id), nullptr) << signal.signal_id;
    }
}

TEST(Layer5AircraftStateIntegration, PreservesCanonicalIdentityAndFieldProvenance) {
    const auto fixture = canonical_fixture();
    RuntimeAdvisoryAdapter adapter;
    const auto result = adapter.assess(fixture.state, fixture.document, 1000);

    EXPECT_EQ(result.at("status"), "ASSESSED");
    EXPECT_EQ(result.at("observed_source").at("identity").at("system_id"), 1);
    EXPECT_EQ(result.at("observed_source").at("identity").at("source_host"), "127.0.0.1");
    EXPECT_EQ(result.at("observed_source").at("fields"), fixture.document.at("fields"));
    EXPECT_EQ(result.at("assessment").at("state"), "DEGRADED");
    EXPECT_TRUE(result.at("assessment").at("recovery_established").get<bool>());
    bool approved_mapping_visible = false;
    for (const auto& signal : result.at("assessment").at("signals")) {
        if (signal.at("signal_id") == "latitude_deg") {
            approved_mapping_visible =
                signal.at("criticality") == "CRITICAL" &&
                signal.at("proposed_criticality") == "CRITICAL" &&
                signal.at("mapping_approval") == "APPROVED" &&
                signal.at("required").get<bool>();
        }
    }
    EXPECT_TRUE(approved_mapping_visible);
    ASSERT_EQ(result.at("assessment").at("signals").size(), 14U);
    std::set<std::string> registered_signal_ids;
    for (const auto& signal : result.at("assessment").at("signals")) {
        const auto* definition = find_signal_definition(
            signal.at("signal_id").get<std::string>());
        ASSERT_NE(definition, nullptr);
        EXPECT_EQ(signal.at("criticality"), to_string(definition->criticality));
        EXPECT_EQ(signal.at("mapping_approval"), "APPROVED");
        EXPECT_EQ(signal.at("required"), definition->required);
        EXPECT_TRUE(registered_signal_ids.insert(signal.at("signal_id")).second);
    }
    EXPECT_EQ(result.at("allocation_recommendation").at("status"), "UNAVAILABLE");
    EXPECT_FALSE(result.at("allocation_recommendation").contains("commands"));
    bool unavailable_fuel_preserved = false;
    for (const auto& signal : result.at("assessment").at("signals")) {
        if (signal.at("signal_id") == "fuel_remaining_percent") {
            unavailable_fuel_preserved = signal.at("availability") == "UNAVAILABLE" &&
                signal.at("status") == "UNAVAILABLE";
        }
    }
    EXPECT_TRUE(unavailable_fuel_preserved);
    const auto history = adapter.history();
    ASSERT_EQ(history.at("retained_records"), 1U);
    EXPECT_EQ(history.at("records").at(0).at("canonical_fields"),
              fixture.document.at("fields"));
}

TEST(Layer5AircraftStateIntegration, AdvisoryErrorsAreContainedAndSurfaced) {
    const auto standard_error = run_advisory_safely([]() -> nlohmann::json {
        throw std::runtime_error("controlled test failure");
    });
    EXPECT_EQ(standard_error.at("status"), "ERROR");
    EXPECT_NE(standard_error.at("reason").get<std::string>().find("controlled test failure"),
              std::string::npos);

    const auto nonstandard_error = run_advisory_safely([]() -> nlohmann::json {
        throw 7;
    });
    EXPECT_EQ(nonstandard_error.at("status"), "ERROR");
    EXPECT_NE(nonstandard_error.at("reason").get<std::string>().find("non-standard"),
              std::string::npos);
}

TEST(Layer5AircraftStateIntegration, HistoryOrderingAndEmptySemanticsAreExplicit) {
    RuntimeAdvisoryAdapter adapter;
    const auto empty_history = adapter.history();
    EXPECT_TRUE(empty_history.at("history_available").get<bool>());
    EXPECT_FALSE(empty_history.at("empty_history_is_healthy_evidence").get<bool>());
    EXPECT_EQ(empty_history.at("retained_records"), 0U);

    auto fixture = canonical_fixture(1000);
    adapter.assess(fixture.state, fixture.document, 1000);
    fixture = canonical_fixture(1001);
    adapter.assess(fixture.state, fixture.document, 1001);

    const auto history = adapter.history();
    const auto& records = history.at("records");
    ASSERT_EQ(records.size(), 2U);
    EXPECT_EQ(records[0].at("sequence"), 1U);
    EXPECT_EQ(records[1].at("sequence"), 2U);
    EXPECT_LE(records[0].at("timestamp_ms").get<std::uint64_t>(),
              records[1].at("timestamp_ms").get<std::uint64_t>());
    EXPECT_EQ(records[1].at("result").at("allocation_recommendation").at("status"),
              "UNAVAILABLE");
    EXPECT_TRUE(records[1].at("result").at("monitor_history").contains("events"));
    EXPECT_EQ(records[1].at("result").at("assessment").at("signals").size(), 14U);

    EXPECT_THROW(adapter.assess(fixture.state, fixture.document, 999), std::invalid_argument);
    EXPECT_EQ(adapter.history().at("retained_records"), 2U);
}

TEST(Layer5AircraftStateIntegration, RejectsEnvelopeThatDisagreesWithValidatedState) {
    auto fixture = canonical_fixture();
    fixture.document["fields"]["latitude_deg"]["value"] = 38.0;
    RuntimeAdvisoryAdapter adapter;
    const auto result = adapter.assess(fixture.state, fixture.document, 1000);

    EXPECT_EQ(result.at("status"), "INVALID_INPUT");
    EXPECT_FALSE(result.at("assessment").at("recovery_established").get<bool>());
    EXPECT_EQ(result.at("allocation_recommendation").at("status"), "UNAVAILABLE");
    EXPECT_NE(result.at("reason").get<std::string>().find("mismatch"), std::string::npos);
}

TEST(Layer5AircraftStateIntegration, MalformedEnvelopeIsReportedWithoutThrowing) {
    const auto fixture = canonical_fixture();
    const nlohmann::json malformed{{"contract", "canonical_aircraft_state.v2"}};
    RuntimeAdvisoryAdapter adapter;
    const auto result = adapter.assess(fixture.state, malformed, 1000);

    EXPECT_EQ(result.at("status"), "INVALID_INPUT");
    EXPECT_FALSE(result.at("assessment").at("recovery_established").get<bool>());
    EXPECT_EQ(result.at("allocation_recommendation").at("status"), "UNAVAILABLE");
    EXPECT_FALSE(result.at("reason").get<std::string>().empty());
}

TEST(Layer5AircraftStateIntegration, CanonicalFreshnessLimitCannotBeRelaxed) {
    auto fixture = canonical_fixture();
    fixture.state.field_evidence.at("latitude_deg").freshness_limit_ms = 5000;
    fixture.document["fields"]["latitude_deg"]["freshness_limit_ms"] = 5000;
    RuntimeAdvisoryAdapter adapter;
    const auto result = adapter.assess(fixture.state, fixture.document, 1000);

    EXPECT_EQ(result.at("status"), "INVALID_INPUT");
    EXPECT_FALSE(result.at("assessment").at("recovery_established").get<bool>());
    EXPECT_NE(result.at("reason").get<std::string>().find("evidence mismatch"),
              std::string::npos);
}

TEST(Layer5AircraftStateIntegration, RequiredFieldSnapshotSkewIsEnforced) {
    auto fixture = canonical_fixture(5000);
    fixture.state.field_evidence.at("latitude_deg").observed_at_ms = 3000;
    fixture.document["fields"]["latitude_deg"]["observed_at_epoch_ms"] = 3000;
    RuntimeAdvisoryAdapter adapter;
    const auto result = adapter.assess(fixture.state, fixture.document, 5000);

    EXPECT_EQ(result.at("status"), "INVALID_INPUT");
    EXPECT_FALSE(result.at("assessment").at("recovery_established").get<bool>());
    EXPECT_NE(result.at("reason").get<std::string>().find("snapshot-skew"),
              std::string::npos);
}

TEST(Layer5AircraftStateIntegration, CanonicalEvidenceAgedAfterValidationBecomesStale) {
    const auto fixture = canonical_fixture();
    RuntimeAdvisoryAdapter adapter;
    const auto result = adapter.assess(fixture.state, fixture.document, 5000);

    EXPECT_EQ(result.at("status"), "ASSESSED");
    EXPECT_EQ(result.at("assessment").at("state"), "CRITICAL");
    EXPECT_FALSE(result.at("assessment").at("recovery_established").get<bool>());
    bool latitude_stale = false;
    for (const auto& signal : result.at("assessment").at("signals")) {
        if (signal.at("signal_id") == "latitude_deg") {
            latitude_stale = signal.at("status") == "STALE";
        }
    }
    EXPECT_TRUE(latitude_stale);
}

TEST(Layer5AircraftStateIntegration, BoundedAuditHistoryReportsDroppedRecords) {
    BoundedInProcessFaultHistory history_store;
    for (std::uint64_t sequence = 0; sequence < 257; ++sequence) {
        history_store.append({{"sequence", sequence}});
    }

    const auto history = history_store.snapshot();
    EXPECT_EQ(history.at("capacity"), BoundedInProcessFaultHistory::capacity);
    EXPECT_EQ(history.at("retained_records"), BoundedInProcessFaultHistory::capacity);
    EXPECT_EQ(history.at("dropped_records"), 1U);
    EXPECT_TRUE(history.at("truncated").get<bool>());
    EXPECT_FALSE(history.at("durable_persistence").get<bool>());
    EXPECT_EQ(history.at("records").at(0).at("sequence"), 1U);
    EXPECT_EQ(history.at("records").at(255).at("sequence"), 256U);
    EXPECT_TRUE(history.at("history_loss_reported").get<bool>());
    EXPECT_FALSE(history.at("empty_history_is_healthy_evidence").get<bool>());
}
