// Fake-bridge tests only; not simulator evidence.

#include <gtest/gtest.h>

#include "cfr_validator/webots/webots_adapter.hpp"

#include <arpa/inet.h>
#include <memory>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

using namespace cfr_validator::webots;
using namespace cfr_validator::layer4;
using cfr_validator::AltitudeReferenceFrame;
using cfr_validator::ConstraintType;
using cfr_validator::TrajectoryCommandSequence;
using cfr_validator::TrajectoryPointCommand;

namespace {

struct UdpSocket {
    int fd = -1;
    ~UdpSocket() { close(); }
    void close() {
        if (fd >= 0) ::close(std::exchange(fd, -1));
    }
};

UdpSocket bind_loopback(std::uint16_t& port) {
    UdpSocket socket;
    socket.fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (socket.fd < 0) return socket;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(socket.fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        socket.close();
        return socket;
    }
    socklen_t length = sizeof(address);
    if (::getsockname(socket.fd, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
        socket.close();
        return socket;
    }
    port = ntohs(address.sin_port);
    return socket;
}

class FakeWebotsTransport final : public IWebotsTransport {
public:
    bool connect_succeeds = true;
    bool send_succeeds = true;
    bool connected = false;
    std::vector<json> sent_commands;
    std::vector<WebotsTransportEvent> events;

    bool connect() override {
        connected = connect_succeeds;
        return connected;
    }

    void disconnect() override { connected = false; }
    bool is_connected() const override { return connected; }

    bool send_command(const json& command) override {
        if (!connected || !send_succeeds) return false;
        sent_commands.push_back(command);
        return true;
    }

    std::vector<WebotsTransportEvent> poll() override {
        auto result = std::move(events);
        events.clear();
        return result;
    }

    void push(WebotsTransportEvent event) { events.push_back(std::move(event)); }
};

TrajectoryCommandSequence make_sequence(
    std::string command_id = "cmd-1",
    std::string sequence_id = "seq-1",
    std::string intent = "WAYPOINT_NAVIGATION"
) {
    TrajectoryCommandSequence trajectory;
    trajectory.contract_version = "2.0";
    trajectory.command_id = std::move(command_id);
    trajectory.sequence_id = std::move(sequence_id);
    trajectory.generated_at_ms = 1000;
    trajectory.valid_until_ms = 100000;
    trajectory.intent = std::move(intent);
    if (trajectory.intent == "HOLD_LOITER") {
        trajectory.parameters = {
            {"mode", "HOLD"}, {"hold_position", true}, {"duration_seconds", 30}
        };
    } else if (trajectory.intent == "ALTITUDE_CHANGE") {
        trajectory.parameters = {
            {"direction", "UP"},
            {"target_altitude", {{"value", 51.0}, {"unit", "METERS"}, {"reference_frame", "AGL"}}}
        };
    } else {
        trajectory.parameters = {{"target", {{"kind", "WAYPOINT"}, {"name", "ALPHA"}}}};
    }
    trajectory.velocity_frame = {"WGS84_LOCAL_NED_FIXED", 37.0, -122.0};

    TrajectoryPointCommand first{};
    first.position = {37.0, -122.0};
    first.altitude = 50.0;
    first.altitude_reference = AltitudeReferenceFrame::AGL;
    first.heading = 90.0;
    first.time_from_start_s = 0;
    trajectory.points.push_back(first);

    TrajectoryPointCommand destination{};
    destination.position = {37.00001, -122.0};
    destination.altitude = 51.0;
    destination.altitude_reference = AltitudeReferenceFrame::AGL;
    destination.velocity = {0.0, 1.0, 0.0};
    destination.heading = 90.0;
    destination.time_from_start_s = 1;
    trajectory.points.push_back(destination);
    return trajectory;
}

WebotsBridgeState state(
    std::uint64_t counter,
    double north = 0.0,
    double east = 0.0,
    double down = 0.0,
    double vn = 0.0,
    double ve = 0.0,
    double vd = 0.0,
    std::optional<std::string> command_id = std::nullopt,
    std::optional<std::string> sequence_id = std::nullopt
) {
    WebotsBridgeState result;
    result.msg_counter = counter;
    result.sim_time_s = static_cast<double>(counter) * 0.1;
    result.north_m = north;
    result.east_m = east;
    result.down_m = down;
    result.heading_deg = 90.0;
    result.vn = vn;
    result.ve = ve;
    result.vd = vd;
    result.active_command_id = std::move(command_id);
    result.active_sequence_id = std::move(sequence_id);
    return result;
}

struct Fixture {
    std::shared_ptr<FakeWebotsTransport> transport = std::make_shared<FakeWebotsTransport>();
    std::shared_ptr<std::uint64_t> monotonic_ms = std::make_shared<std::uint64_t>(100);
    WebotsAdapterConfig config;
    WebotsAdapter adapter;

    explicit Fixture(std::uint64_t heartbeat_timeout_ms = 1500)
        : config{}, adapter(transport, configure(heartbeat_timeout_ms, monotonic_ms)) {}

    static WebotsAdapterConfig configure(
        std::uint64_t timeout,
        const std::shared_ptr<std::uint64_t>& monotonic_ms
    ) {
        WebotsAdapterConfig result;
        result.heartbeat_timeout_ms = timeout;
        result.system_time_ms = [] { return 2000; };
        result.monotonic_time_ms = [monotonic_ms] { return *monotonic_ms; };
        return result;
    }

    void connect_with_state() {
        ASSERT_TRUE(adapter.connect().connected);
        transport->push(state(1));
        EXPECT_EQ(adapter.get_vehicle_state().availability, VehicleAvailability::AVAILABLE);
    }

    ExecutionResult submit(TrajectoryCommandSequence trajectory = make_sequence()) {
        EXPECT_TRUE(adapter.prepare(trajectory, 2000).prepared);
        return adapter.execute(trajectory, 2000);
    }

    void acknowledge(const TrajectoryCommandSequence& trajectory, bool accepted = true) {
        transport->push(WebotsBridgeAck{
            trajectory.command_id, trajectory.sequence_id, accepted,
            accepted ? std::string{} : "test rejection"
        });
    }
};

TEST(WebotsAdapterTests, ValidMoveCompletesOnlyAfterAckAndStableArrivalStates) {
    Fixture fixture;
    fixture.connect_with_state();
    auto trajectory = make_sequence();
    const auto submitted = fixture.submit(trajectory);
    ASSERT_TRUE(submitted.accepted);
    EXPECT_EQ(submitted.state, ExecutionState::SUBMITTED);
    ASSERT_EQ(fixture.transport->sent_commands.size(), 1U);
    EXPECT_EQ(fixture.transport->sent_commands.back()["type"], "goto");
    EXPECT_NEAR(fixture.transport->sent_commands.back()["north_m"].get<double>(), 1.1132, 0.01);
    EXPECT_DOUBLE_EQ(fixture.transport->sent_commands.back()["east_m"].get<double>(), 0.0);
    EXPECT_DOUBLE_EQ(fixture.transport->sent_commands.back()["altitude_m"].get<double>(), 1.0);

    fixture.acknowledge(trajectory);
    auto status = fixture.adapter.get_execution_status(submitted.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, ExecutionState::ACKNOWLEDGED);

    for (std::uint64_t counter = 2; counter <= 3; ++counter) {
        fixture.transport->push(state(counter, 1.1132, 0.0, -1.0, 0, 0, 0,
                                       trajectory.command_id, trajectory.sequence_id));
        status = fixture.adapter.get_execution_status(submitted.execution_id);
        ASSERT_TRUE(status.status.has_value());
        if (counter == 2) {
            EXPECT_EQ(status.status->state, ExecutionState::EXECUTING);
        }
        EXPECT_NE(status.status->state, ExecutionState::COMPLETED);
    }
    fixture.transport->push(state(4, 1.1132, 0.0, -1.0, 0, 0, 0,
                                   trajectory.command_id, trajectory.sequence_id));
    status = fixture.adapter.get_execution_status(submitted.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, ExecutionState::COMPLETED);
}

TEST(WebotsAdapterTests, CapabilitiesMatchFrozenBridgeIntents) {
    Fixture fixture;
    const auto capabilities = fixture.adapter.get_capabilities();
    EXPECT_EQ(capabilities.support_for(CapabilityKind::TRAJECTORY_OPERATION, "WAYPOINT_NAVIGATION"),
              CapabilitySupport::SUPPORTED);
    EXPECT_EQ(capabilities.support_for(CapabilityKind::TRAJECTORY_OPERATION, "HOLD_LOITER"),
              CapabilitySupport::SUPPORTED);
    for (const auto* intent : {"ALTITUDE_CHANGE", "FORMATION_CHANGE", "ABORT_RTL"}) {
        EXPECT_EQ(capabilities.support_for(CapabilityKind::TRAJECTORY_OPERATION, intent),
                  CapabilitySupport::UNSUPPORTED);
    }
}

TEST(WebotsAdapterTests, HoldLoiterSendsHoldAndCompletesFromStableState) {
    Fixture fixture;
    fixture.connect_with_state();
    auto trajectory = make_sequence("cmd-hold", "seq-hold", "HOLD_LOITER");
    const auto submitted = fixture.submit(trajectory);
    ASSERT_TRUE(submitted.accepted);
    ASSERT_EQ(fixture.transport->sent_commands.size(), 1U);
    EXPECT_EQ(fixture.transport->sent_commands.back()["type"], "hold");
    fixture.acknowledge(trajectory);
    static_cast<void>(fixture.adapter.get_execution_status(submitted.execution_id));
    for (std::uint64_t counter = 2; counter <= 4; ++counter) {
        fixture.transport->push(state(counter, 0, 0, 0, 0, 0, 0,
                                       trajectory.command_id, trajectory.sequence_id));
    }
    const auto status = fixture.adapter.get_execution_status(submitted.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, ExecutionState::COMPLETED);
}

TEST(WebotsAdapterTests, RejectsHardConstraintViolation) {
    Fixture fixture;
    ASSERT_TRUE(fixture.adapter.connect().connected);
    auto trajectory = make_sequence();
    trajectory.constraints.push_back({
        "max-altitude", "maximum altitude",
        ConstraintType::HARD,
        json{{"kind", "MAX_ALTITUDE"}, {"operator", "LE"},
             {"operand", {{"value", 50.5}, {"unit", "METERS"}, {"reference_frame", "AGL"}}}}
    });
    const auto result = fixture.adapter.prepare(trajectory, 2000);
    EXPECT_FALSE(result.prepared);
    ASSERT_TRUE(result.error.has_value());
    EXPECT_EQ(result.error->code, AdapterErrorCode::PRECONDITION_FAILED);
}

TEST(WebotsAdapterTests, RejectsExpiredTcs) {
    Fixture fixture;
    ASSERT_TRUE(fixture.adapter.connect().connected);
    auto trajectory = make_sequence();
    trajectory.valid_until_ms = 2000;
    const auto result = fixture.adapter.prepare(trajectory, 2000);
    EXPECT_FALSE(result.prepared);
    ASSERT_TRUE(result.error.has_value());
    EXPECT_EQ(result.error->code, AdapterErrorCode::PRECONDITION_FAILED);
}

TEST(WebotsAdapterTests, LastObservedTcsTimeCannotMoveBackward) {
    Fixture fixture;
    ASSERT_TRUE(fixture.adapter.connect().connected);
    auto trajectory = make_sequence("cmd-time", "seq-time");
    trajectory.valid_until_ms = 5000;
    EXPECT_TRUE(fixture.adapter.prepare(trajectory, 4000).prepared);
    const auto at_expiry = fixture.adapter.prepare(trajectory, 5000);
    EXPECT_FALSE(at_expiry.prepared);
    const auto moved_back = fixture.adapter.execute(trajectory, 4000);
    EXPECT_FALSE(moved_back.accepted);
    ASSERT_TRUE(moved_back.error.has_value());
    EXPECT_EQ(moved_back.error->code, AdapterErrorCode::PRECONDITION_FAILED);
}

TEST(WebotsAdapterTests, ReportsBridgeDown) {
    Fixture fixture;
    fixture.transport->connect_succeeds = false;
    const auto result = fixture.adapter.connect();
    EXPECT_FALSE(result.connected);
    ASSERT_TRUE(result.error.has_value());
    EXPECT_EQ(result.error->code, AdapterErrorCode::CONNECTION_FAILED);
}

TEST(WebotsAdapterTests, UnsupportedIntentIsRejected) {
    Fixture fixture;
    ASSERT_TRUE(fixture.adapter.connect().connected);
    const auto result = fixture.adapter.prepare(make_sequence("cmd-alt", "seq-alt", "ALTITUDE_CHANGE"), 2000);
    EXPECT_FALSE(result.prepared);
    ASSERT_TRUE(result.error.has_value());
    EXPECT_EQ(result.error->code, AdapterErrorCode::UNSUPPORTED_CAPABILITY);
}

TEST(WebotsAdapterTests, StaleHeartbeatMakesUnknownPersistentAndIgnoresDuplicateCounter) {
    Fixture fixture(100);
    fixture.connect_with_state();
    auto trajectory = make_sequence();
    const auto submitted = fixture.submit(trajectory);
    ASSERT_TRUE(submitted.accepted);
    fixture.acknowledge(trajectory);
    auto status = fixture.adapter.get_execution_status(submitted.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, ExecutionState::ACKNOWLEDGED);

    *fixture.monotonic_ms = 190;
    fixture.transport->push(state(1, 0, 0, 0, 0, 0, 0,
                                  trajectory.command_id, trajectory.sequence_id));
    EXPECT_EQ(fixture.adapter.get_vehicle_state().availability, VehicleAvailability::AVAILABLE);
    *fixture.monotonic_ms = 201;
    status = fixture.adapter.get_execution_status(submitted.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, ExecutionState::UNKNOWN);

    fixture.transport->push(state(2, 1.1132, 0, -1, 0, 0, 0,
                                  trajectory.command_id, trajectory.sequence_id));
    status = fixture.adapter.get_execution_status(submitted.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, ExecutionState::UNKNOWN);
}

TEST(WebotsAdapterTests, IdenticalIdentityReturnsExistingExecutionAndChangedPayloadConflicts) {
    Fixture fixture;
    fixture.connect_with_state();
    auto trajectory = make_sequence();
    const auto first = fixture.submit(trajectory);
    ASSERT_TRUE(first.accepted);
    const auto duplicate = fixture.adapter.execute(trajectory, 2000);
    EXPECT_EQ(duplicate.execution_id, first.execution_id);
    EXPECT_EQ(fixture.transport->sent_commands.size(), 1U);

    trajectory.points.back().altitude += 0.1;
    const auto conflict = fixture.adapter.execute(trajectory, 2000);
    EXPECT_FALSE(conflict.accepted);
    ASSERT_TRUE(conflict.error.has_value());
    EXPECT_EQ(conflict.error->code, AdapterErrorCode::IDENTITY_CONFLICT);
}

TEST(WebotsAdapterTests, AckAloneDoesNotCompleteExecution) {
    Fixture fixture;
    fixture.connect_with_state();
    auto trajectory = make_sequence();
    const auto submitted = fixture.submit(trajectory);
    fixture.acknowledge(trajectory);
    auto status = fixture.adapter.get_execution_status(submitted.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, ExecutionState::ACKNOWLEDGED);

    for (std::uint64_t counter = 2; counter <= 4; ++counter) {
        fixture.transport->push(state(counter, 0, 0, 0, 0, 0, 0,
                                       trajectory.command_id, trajectory.sequence_id));
        status = fixture.adapter.get_execution_status(submitted.execution_id);
        ASSERT_TRUE(status.status.has_value());
        EXPECT_EQ(status.status->state, ExecutionState::ACKNOWLEDGED);
    }
}

TEST(WebotsAdapterTests, RejectedBridgeAckRejectsExecution) {
    Fixture fixture;
    fixture.connect_with_state();
    auto trajectory = make_sequence();
    const auto submitted = fixture.submit(trajectory);
    fixture.acknowledge(trajectory, false);
    const auto status = fixture.adapter.get_execution_status(submitted.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, ExecutionState::REJECTED);
    ASSERT_TRUE(status.status->error.has_value());
    EXPECT_EQ(status.status->error->code, AdapterErrorCode::COMMAND_REJECTED);
}

TEST(WebotsAdapterTests, DisconnectMarksActiveExecutionUnknown) {
    Fixture fixture;
    fixture.connect_with_state();
    auto trajectory = make_sequence();
    const auto submitted = fixture.submit(trajectory);
    ASSERT_TRUE(submitted.accepted);
    EXPECT_TRUE(fixture.adapter.disconnect().disconnected);
    const auto status = fixture.adapter.get_execution_status(submitted.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, ExecutionState::UNKNOWN);
}

TEST(WebotsAdapterTests, MixedAltitudeReferencesAreRejected) {
    Fixture fixture;
    ASSERT_TRUE(fixture.adapter.connect().connected);
    auto trajectory = make_sequence();
    trajectory.points.back().altitude_reference = AltitudeReferenceFrame::AMSL;
    const auto result = fixture.adapter.prepare(trajectory, 2000);
    EXPECT_FALSE(result.prepared);
    ASSERT_TRUE(result.error.has_value());
    EXPECT_EQ(result.error->code, AdapterErrorCode::ALTITUDE_REFERENCE_ERROR);
}

TEST(WebotsAdapterTests, UdpTransportSendsGotoAndReceivesAckAndStateJson) {
    std::uint16_t command_port = 0;
    auto command_socket = bind_loopback(command_port);
    ASSERT_GE(command_socket.fd, 0);
    std::uint16_t state_port = 0;
    auto state_reservation = bind_loopback(state_port);
    ASSERT_GE(state_reservation.fd, 0);
    state_reservation.close();

    UdpWebotsTransport transport({"127.0.0.1", command_port, "127.0.0.1", state_port});
    ASSERT_TRUE(transport.connect());
    const json command = {
        {"type", "goto"}, {"command_id", "udp-command"}, {"sequence_id", "udp-sequence"},
        {"north_m", 3.0}, {"east_m", 0.0}, {"altitude_m", 1.5},
        {"heading_deg", 0.0}, {"tolerance_m", 0.5}
    };
    ASSERT_TRUE(transport.send_command(command));

    pollfd descriptor{command_socket.fd, POLLIN, 0};
    ASSERT_EQ(::poll(&descriptor, 1, 1000), 1);
    char buffer[2048];
    sockaddr_in client_address{};
    socklen_t client_length = sizeof(client_address);
    const auto received = ::recvfrom(command_socket.fd, buffer, sizeof(buffer), 0,
                                     reinterpret_cast<sockaddr*>(&client_address), &client_length);
    ASSERT_GT(received, 0);
    const auto received_command = json::parse(buffer, buffer + received);
    EXPECT_EQ(received_command["type"], "goto");
    EXPECT_EQ(received_command["command_id"], "udp-command");

    const json ack = {{"type", "ack"}, {"command_id", "udp-command"},
                      {"sequence_id", "udp-sequence"}, {"accepted", true}, {"reason", ""}};
    const auto ack_text = ack.dump();
    ASSERT_EQ(::sendto(command_socket.fd, ack_text.data(), ack_text.size(), 0,
                       reinterpret_cast<sockaddr*>(&client_address), client_length),
              static_cast<ssize_t>(ack_text.size()));

    UdpSocket state_sender;
    state_sender.fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(state_sender.fd, 0);
    sockaddr_in adapter_state_address{};
    adapter_state_address.sin_family = AF_INET;
    adapter_state_address.sin_port = htons(state_port);
    adapter_state_address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const json state_message = {
        {"type", "state"}, {"msg_counter", 1}, {"sim_time_s", 1.0},
        {"north_m", 0.0}, {"east_m", 0.0}, {"down_m", 0.0},
        {"heading_deg", 90.0}, {"vn", 0.0}, {"ve", 0.0}, {"vd", 0.0},
        {"active_command_id", nullptr}, {"active_sequence_id", nullptr}
    };
    const auto state_text = state_message.dump();
    ASSERT_EQ(::sendto(state_sender.fd, state_text.data(), state_text.size(), 0,
                       reinterpret_cast<sockaddr*>(&adapter_state_address), sizeof(adapter_state_address)),
              static_cast<ssize_t>(state_text.size()));

    const auto events = transport.poll();
    ASSERT_EQ(events.size(), 2U);
    const auto* parsed_ack = std::get_if<WebotsBridgeAck>(&events[0]);
    ASSERT_NE(parsed_ack, nullptr);
    EXPECT_TRUE(parsed_ack->accepted);
    const auto* parsed_state = std::get_if<WebotsBridgeState>(&events[1]);
    ASSERT_NE(parsed_state, nullptr);
    EXPECT_EQ(parsed_state->msg_counter, 1U);
    EXPECT_DOUBLE_EQ(parsed_state->heading_deg, 90.0);
    transport.disconnect();
}

} // namespace