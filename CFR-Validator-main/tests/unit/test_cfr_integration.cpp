#include <gtest/gtest.h>

#include <ardupilotmega/mavlink.h>

#include "cfr_validator/ardupilot/ardupilot_adapter.hpp"
#include "cfr_validator/ardupilot/canonical_state_handoff.hpp"
#include "cfr_validator/json_boundary.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using namespace cfr_validator;
using namespace cfr_validator::ardupilot;

#ifndef CFR_FIXTURE_DIR
#define CFR_FIXTURE_DIR "."
#endif

namespace {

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

Layer2Config config() {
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
    value->model_id = "integration-aircraft";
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
    return value;
}

std::uint16_t reserve_udp_port() {
    const int socket_fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (socket_fd < 0) return 0;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    if (::bind(socket_fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        ::close(socket_fd);
        return 0;
    }
    socklen_t address_length = sizeof(address);
    if (::getsockname(socket_fd, reinterpret_cast<sockaddr*>(&address), &address_length) != 0) {
        ::close(socket_fd);
        return 0;
    }
    const auto port = ntohs(address.sin_port);
    ::close(socket_fd);
    return port;
}

class LoopbackTelemetryPublisher {
public:
    explicit LoopbackTelemetryPublisher(std::uint16_t port)
        : socket_fd_(::socket(AF_INET, SOCK_DGRAM, 0)) {
        target_.sin_family = AF_INET;
        target_.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        target_.sin_port = htons(port);
    }

    ~LoopbackTelemetryPublisher() {
        if (socket_fd_ >= 0) ::close(socket_fd_);
    }

    bool send(const mavlink_message_t& message) const {
        std::uint8_t packet[MAVLINK_MAX_PACKET_LEN]{};
        const auto size = mavlink_msg_to_send_buffer(packet, &message);
        return ::sendto(socket_fd_, packet, size, 0,
                        reinterpret_cast<const sockaddr*>(&target_), sizeof(target_)) ==
               static_cast<ssize_t>(size);
    }

private:
    int socket_fd_;
    sockaddr_in target_{};
};

template <typename Predicate>
bool wait_until(Predicate predicate, std::chrono::milliseconds timeout = std::chrono::seconds(1)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return predicate();
}

mavlink_message_t heartbeat() {
    mavlink_message_t message{};
    mavlink_msg_heartbeat_pack(
        1, 1, &message, MAV_TYPE_QUADROTOR, MAV_AUTOPILOT_ARDUPILOTMEGA,
        MAV_MODE_FLAG_CUSTOM_MODE_ENABLED, 4, MAV_STATE_ACTIVE);
    return message;
}

mavlink_message_t global_position() {
    mavlink_message_t message{};
    mavlink_msg_global_position_int_pack(
        1, 1, &message, 1000, 377749000, -1224194000, 123000, 45000,
        0, 0, 0, 9000);
    return message;
}

mavlink_message_t gps1(std::uint8_t fix_type, std::uint16_t yaw) {
    mavlink_message_t message{};
    mavlink_msg_gps_raw_int_pack(
        1, 1, &message, 1000000, fix_type, 377749000, -1224194000,
        123000, 100, 100, 500, 12345, 10, 123000, 1000, 1000,
        100, 100, yaw);
    return message;
}

mavlink_message_t gps2(std::uint8_t fix_type, std::uint16_t yaw) {
    mavlink_message_t message{};
    mavlink_msg_gps2_raw_pack(
        1, 1, &message, 1000000, fix_type, 377749000, -1224194000,
        123000, 100, 100, 500, 12345, 10, 0, 0, yaw,
        123000, 1000, 1000, 100, 100);
    return message;
}

class CanonicalStateFileFixture {
public:
    CanonicalStateFileFixture() {
        static std::atomic_uint64_t next_id{0};
        path_ = std::filesystem::temp_directory_path() /
            ("fyp-canonical-state-" + std::to_string(::getpid()) + "-" +
             std::to_string(next_id.fetch_add(1)) + ".json");
    }

    ~CanonicalStateFileFixture() {
        std::error_code error;
        std::filesystem::remove(path_, error);
    }

    void write(const json& document) const {
        std::ofstream output(path_, std::ios::trunc);
        if (!output) throw std::runtime_error("Unable to write canonical state test document");
        output << document.dump();
        output.close();
        if (!output) throw std::runtime_error("Unable to complete canonical state test document");
    }

    CanonicalAircraftStateInput read() const {
        return read_canonical_state_file(path_);
    }

private:
    std::filesystem::path path_;
};

json fixture(const std::string& name);

json fixture(const std::string& name) {
    std::ifstream stream(std::string(CFR_FIXTURE_DIR) + "/" + name);
    EXPECT_TRUE(stream.good());
    return json::parse(stream);
}

} // namespace

TEST(CanonicalCfrIntegration, FiveGoldenFixturesReachVmp) {
    for (const auto& name : {"altitude_change.json", "waypoint_navigation.json", "formation_change.json", "hold_loiter.json", "abort_rtl.json"}) {
        const auto document = fixture(name);
        auto result = validate_canonical_cfr_json(document, state(), config(), aircraft(), environment(), make_test_clock(1000000));
        ASSERT_TRUE(std::holds_alternative<ValidatedMissionPlan>(result)) << name;
        const auto& vmp = std::get<ValidatedMissionPlan>(result);
        EXPECT_EQ(vmp.command_id, document["command_id"].get<std::string>());
        EXPECT_EQ(vmp.validated_cfr.intent, document["intent"].get<std::string>());
        EXPECT_EQ(vmp.validated_cfr.parameters, document["parameters"]);
        EXPECT_EQ(vmp.status, "VALIDATED");
    }
}

TEST(CanonicalCfrIntegration, UnknownFieldsAndInvalidCombinationsReject) {
    auto document = fixture("altitude_change.json");
    document["unexpected"] = true;
    auto result = validate_canonical_cfr_json(document, state(), config(), aircraft(), environment(), make_test_clock(1000000));
    ASSERT_TRUE(std::holds_alternative<ValidationRejection>(result));
    EXPECT_EQ(std::get<ValidationRejection>(result).reason_code, "SCHEMA_FAILURE");

    document = fixture("altitude_change.json");
    document["parameters"]["target_altitude"].erase("reference_frame");
    result = validate_canonical_cfr_json(document, state(), config(), aircraft(), environment(), make_test_clock(1000000));
    ASSERT_TRUE(std::holds_alternative<ValidationRejection>(result));
    EXPECT_EQ(std::get<ValidationRejection>(result).reason_code, "SCHEMA_FAILURE");

    document = fixture("altitude_change.json");
    document["constraints"] = {{{"constraint_id", "c1"}, {"kind", "MAX_SPEED"}, {"operator", "GE"}, {"operand", {{"value", 20.0}, {"unit", "MPS"}}}}};
    result = validate_canonical_cfr_json(document, state(), config(), aircraft(), environment(), make_test_clock(1000000));
    ASSERT_TRUE(std::holds_alternative<ValidationRejection>(result));
    EXPECT_EQ(std::get<ValidationRejection>(result).reason_code, "SCHEMA_FAILURE");
}

TEST(CanonicalCfrIntegration, CanonicalSerializationRoundTripPreservesSemantics) {
    const auto original = fixture("hold_loiter.json");
    const auto parsed = deserialize_canonical_cfr(json::parse(original.dump()));
    ASSERT_TRUE(std::holds_alternative<CommandFlightRepresentation>(parsed));
    const auto& cfr = std::get<CommandFlightRepresentation>(parsed);
    EXPECT_EQ(cfr.command_id, original["command_id"].get<std::string>());
    EXPECT_EQ(cfr.intent, original["intent"].get<std::string>());
    EXPECT_EQ(cfr.parameters, original["parameters"]);
    EXPECT_EQ(serialize_canonical_cfr(cfr), original);
}

TEST(CanonicalCfrIntegration, ArduPilotTelemetrySerializedHandoffPreservesGpsHeadingAndFailsClosed) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto transport_config = ArduPilotAdapterConfig::deterministic_default();
    transport_config.mavlink_host = "127.0.0.1";
    transport_config.mavlink_port = port;
    transport_config.heading_max_age_ms = 300;
    transport_config.position_max_age_ms = 2000;
    transport_config.altitude_max_age_ms = 2000;
    MavlinkArduPilotTransport transport(transport_config);
    ASSERT_TRUE(transport.connect());
    LoopbackTelemetryPublisher publisher(port);
    ASSERT_TRUE(publisher.send(heartbeat()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(publisher.send(global_position()));
    ASSERT_TRUE(publisher.send(gps1(3, 12345)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.true_heading_message == "GPS_RAW_INT" && telemetry.true_heading_fresh;
    }));

    CanonicalStateFileFixture handoff_file;
    const auto validate_snapshot = [&](const TelemetrySnapshot& telemetry) {
        const auto serialized = canonical_state_from_telemetry(telemetry);
        handoff_file.write(json::parse(serialized.dump()));
        return std::pair{serialized, handoff_file.read()};
    };
    const auto validate_mission = [&](const CanonicalAircraftStateInput& parsed) {
        return validate_canonical_cfr_json(
            fixture("waypoint_navigation.json"), parsed.state, config(), aircraft(),
            environment(), make_test_clock(parsed.state.timestamp_ms));
    };

    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    ASSERT_TRUE(publisher.send(gps2(3, 18000)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.gps1_heading_eligible && telemetry.gps2_heading_eligible;
    }));
    auto telemetry = transport.get_telemetry();
    ASSERT_EQ(telemetry.true_heading_message, "GPS_RAW_INT");
    auto [gps1_json, gps1_parsed] = validate_snapshot(telemetry);
    ASSERT_TRUE(std::holds_alternative<ValidatedMissionPlan>(validate_mission(gps1_parsed)));
    EXPECT_DOUBLE_EQ(gps1_parsed.state.heading, 123.45);
    EXPECT_EQ(gps1_parsed.source_host, "127.0.0.1");
    EXPECT_NE(gps1_parsed.source_port, 0);
    EXPECT_EQ(gps1_parsed.source_port,
              gps1_json.at("planning_state").at("source").at("source_port"));
    EXPECT_EQ(gps1_parsed.vehicle_type, MAV_TYPE_QUADROTOR);
    const auto& gps1_record = gps1_json.at("fields").at("heading_deg_true_north");
    const auto& gps1_evidence = gps1_parsed.state.field_evidence.at("heading_deg_true_north");
    EXPECT_EQ(gps1_record.at("value"), 123.45);
    EXPECT_EQ(gps1_record.at("reference"), "TRUE_NORTH");
    EXPECT_EQ(gps1_record.at("source_id"), "1:1");
    EXPECT_EQ(gps1_record.at("provenance").at("message"), "GPS_RAW_INT");
    EXPECT_EQ(gps1_record.at("provenance").at("field"), "yaw");
    EXPECT_EQ(gps1_evidence.value, 123.45);
    EXPECT_EQ(gps1_evidence.source_id, "1:1");
    EXPECT_EQ(gps1_evidence.reference, "TRUE_NORTH");
    EXPECT_EQ(gps1_evidence.provenance.at("message"), "GPS_RAW_INT");
    EXPECT_EQ(gps1_evidence.observed_at_ms,
              gps1_record.at("observed_at_epoch_ms").get<std::uint64_t>());
    EXPECT_LE(gps1_parsed.state.timestamp_ms - gps1_evidence.observed_at_ms,
              gps1_evidence.freshness_limit_ms);

    std::this_thread::sleep_for(std::chrono::milliseconds(180));
    telemetry = transport.get_telemetry();
    ASSERT_FALSE(telemetry.gps1_heading_eligible);
    ASSERT_TRUE(telemetry.gps2_heading_eligible);
    ASSERT_EQ(telemetry.true_heading_message, "GPS2_RAW");
    ASSERT_EQ(telemetry.true_heading_received_at_ms,
              telemetry.gps2_true_heading_received_at_ms);
    auto [gps2_json, gps2_parsed] = validate_snapshot(telemetry);
    ASSERT_TRUE(std::holds_alternative<ValidatedMissionPlan>(validate_mission(gps2_parsed)));
    EXPECT_DOUBLE_EQ(gps2_parsed.state.heading, 180.0);
    const auto& gps2_record = gps2_json.at("fields").at("heading_deg_true_north");
    const auto& gps2_evidence = gps2_parsed.state.field_evidence.at("heading_deg_true_north");
    EXPECT_EQ(gps2_record.at("value"), 180.0);
    EXPECT_EQ(gps2_record.at("reference"), "TRUE_NORTH");
    EXPECT_EQ(gps2_record.at("source_id"), "1:1");
    EXPECT_EQ(gps2_record.at("provenance").at("message"), "GPS2_RAW");
    EXPECT_EQ(gps2_record.at("provenance").at("field"), "yaw");
    EXPECT_EQ(gps2_evidence.value, 180.0);
    EXPECT_EQ(gps2_evidence.source_id, "1:1");
    EXPECT_EQ(gps2_evidence.reference, "TRUE_NORTH");
    EXPECT_EQ(gps2_evidence.provenance.at("message"), "GPS2_RAW");
    EXPECT_EQ(gps2_evidence.observed_at_ms,
              gps2_record.at("observed_at_epoch_ms").get<std::uint64_t>());
    EXPECT_LE(gps2_parsed.state.timestamp_ms - gps2_evidence.observed_at_ms,
              gps2_evidence.freshness_limit_ms);

    ASSERT_TRUE(publisher.send(gps1(3, 23456)));
    ASSERT_TRUE(wait_until([&]() {
        const auto current = transport.get_telemetry();
        return current.true_heading_message == "GPS_RAW_INT" && current.gps1_heading_eligible;
    }));
    telemetry = transport.get_telemetry();
    ASSERT_DOUBLE_EQ(*telemetry.true_heading_deg, 234.56);
    auto [restored_json, restored_parsed] = validate_snapshot(telemetry);
    EXPECT_EQ(restored_json.at("fields").at("heading_deg_true_north")
                  .at("provenance").at("message"), "GPS_RAW_INT");
    EXPECT_DOUBLE_EQ(restored_parsed.state.heading, 234.56);

    ASSERT_TRUE(publisher.send(gps2(3, 18000)));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().gps2_heading_eligible; }));
    ASSERT_TRUE(publisher.send(gps1(3, 0)));
    ASSERT_TRUE(wait_until([&]() {
        const auto current = transport.get_telemetry();
        return !current.gps1_heading_valid && current.true_heading_message == "GPS2_RAW";
    }));
    ASSERT_TRUE(publisher.send(gps2(3, 0)));
    ASSERT_TRUE(wait_until([&]() { return !transport.get_telemetry().gps2_heading_valid; }));
    telemetry = transport.get_telemetry();
    ASSERT_TRUE(telemetry.heading_deg.has_value());
    EXPECT_FALSE(telemetry.has_true_heading);
    EXPECT_THROW(canonical_state_from_telemetry(telemetry), std::runtime_error);

    ASSERT_TRUE(publisher.send(gps2(2, 18000)));
    ASSERT_TRUE(wait_until([&]() {
        const auto current = transport.get_telemetry();
        return !current.gps2_fix_valid && !current.gps2_heading_eligible;
    }));
    telemetry = transport.get_telemetry();
    EXPECT_FALSE(telemetry.has_true_heading);
    EXPECT_THROW(canonical_state_from_telemetry(telemetry), std::runtime_error);

    ASSERT_TRUE(publisher.send(gps2(3, 18000)));
    ASSERT_TRUE(wait_until([&]() {
        const auto current = transport.get_telemetry();
        return current.gps2_heading_eligible && current.true_heading_message == "GPS2_RAW";
    }));
    std::this_thread::sleep_for(std::chrono::milliseconds(330));
    telemetry = transport.get_telemetry();
    EXPECT_FALSE(telemetry.gps1_heading_eligible);
    EXPECT_FALSE(telemetry.gps2_heading_eligible);
    EXPECT_FALSE(telemetry.has_true_heading);
    EXPECT_FALSE(telemetry.true_heading_fresh);
    EXPECT_EQ(telemetry.true_heading_reference, MavlinkHeadingReference::UNKNOWN);
    EXPECT_THROW(canonical_state_from_telemetry(telemetry), std::runtime_error);

    auto compass_only = telemetry;
    compass_only.has_true_heading = false;
    compass_only.true_heading_deg.reset();
    compass_only.true_heading_message.clear();
    compass_only.true_heading_reference = MavlinkHeadingReference::UNKNOWN;
    compass_only.true_heading_fresh = false;
    EXPECT_TRUE(compass_only.heading_deg.has_value());
    EXPECT_THROW(canonical_state_from_telemetry(compass_only), std::runtime_error);

    const auto fresh_json = gps2_json;
    auto invalid_json = fresh_json;
    invalid_json["fields"]["heading_deg_true_north"]["value"] = 360.0;
    invalid_json["state"]["heading"] = 360.0;
    handoff_file.write(invalid_json);
    EXPECT_THROW(handoff_file.read(), std::invalid_argument);

    invalid_json = fresh_json;
    invalid_json["fields"]["heading_deg_true_north"]["provenance"]["message"] =
        "GLOBAL_POSITION_INT";
    invalid_json["fields"]["heading_deg_true_north"]["provenance"]["field"] = "hdg";
    handoff_file.write(invalid_json);
    EXPECT_THROW(handoff_file.read(), std::invalid_argument);

    invalid_json = fresh_json;
    invalid_json["fields"]["heading_deg_true_north"]["observed_at_epoch_ms"] =
        gps2_parsed.state.timestamp_ms - gps2_evidence.freshness_limit_ms - 1;
    handoff_file.write(invalid_json);
    EXPECT_THROW(handoff_file.read(), std::invalid_argument);

    invalid_json = fresh_json;
    invalid_json["fields"]["heading_deg_true_north"]["status"] = "UNAVAILABLE";
    invalid_json["fields"]["heading_deg_true_north"]["value"] = nullptr;
    invalid_json["fields"]["heading_deg_true_north"]["observed_at_epoch_ms"] = nullptr;
    invalid_json["fields"]["heading_deg_true_north"]["reason"] = "NO_GPS_YAW";
    handoff_file.write(invalid_json);
    EXPECT_THROW(handoff_file.read(), std::invalid_argument);

    invalid_json = fresh_json;
    invalid_json["fields"].erase("heading_deg_true_north");
    handoff_file.write(invalid_json);
    EXPECT_THROW(handoff_file.read(), std::exception);
    transport.disconnect();
}
