#include <gtest/gtest.h>

#include "cfr_validator/mock_flight_controller_adapter.hpp"
#include "cfr_validator/trajectory_generator.hpp"

#include <array>
#include <utility>

using namespace cfr_validator;
using namespace cfr_validator::layer4;

using Layer4MockAdapter = cfr_validator::layer4::MockFlightControllerAdapter;
using Layer4ExecutionState = cfr_validator::layer4::ExecutionState;

namespace {

TrajectoryCommandSequence make_valid_sequence(const std::string& command_id = "cmd-01",
                                            const std::string& sequence_id = "seq-01",
                                            std::uint64_t generated_at_ms = 1000,
                                            std::uint64_t valid_until_ms = 100000,
                                            std::string intent = "WAYPOINT_NAVIGATION") {
    TrajectoryCommandSequence sequence;
    sequence.contract_version = "2.0";
    sequence.command_id = command_id;
    sequence.sequence_id = sequence_id;
    sequence.generated_at_ms = generated_at_ms;
    sequence.valid_until_ms = valid_until_ms;
    sequence.intent = std::move(intent);
    sequence.parameters = json{{"target", {{"kind", "WAYPOINT"}, {"name", "ALPHA"}}}};
    sequence.velocity_frame = {"WGS84_LOCAL_NED_FIXED", 37.0, -122.0};
    sequence.constraints = {};
    sequence.generation_status = GenerationStatus::GENERATED;

    TrajectoryPointCommand point{};
    point.position = {37.0, -122.0};
    point.altitude = 50.0;
    point.altitude_reference = AltitudeReferenceFrame::AGL;
    point.velocity = {1.0, 2.0, 0.0};
    point.heading = 90.0;
    point.time_from_start_s = 0;
    sequence.points.push_back(point);

    TrajectoryPointCommand second{};
    second.position = {37.0001, -122.0001};
    second.altitude = 55.0;
    second.altitude_reference = AltitudeReferenceFrame::AGL;
    second.velocity = {1.5, 2.5, 0.0};
    second.heading = 90.0;
    second.time_from_start_s = 5;
    sequence.points.push_back(second);

    return sequence;
}

MockAdapterConfiguration default_configuration() {
    auto config = MockAdapterConfiguration::deterministic_default();
    config.connection_succeeds = true;
    config.require_vehicle_state = true;
    config.execution_submission_succeeds = true;
    config.cancellation_supported = true;
    config.cancellation_confirmed = true;
    return config;
}

} // namespace

TEST(Layer4AdapterTests, ConnectAndDisconnectCycle) {
    Layer4MockAdapter adapter(default_configuration());
    EXPECT_FALSE(adapter.get_vehicle_state().availability == VehicleAvailability::AVAILABLE);

    const auto connect_result = adapter.connect();
    ASSERT_TRUE(connect_result.connected);
    EXPECT_FALSE(connect_result.error.has_value());
    EXPECT_EQ(adapter.get_vehicle_state().availability, VehicleAvailability::AVAILABLE);

    const auto disconnect_result = adapter.disconnect();
    ASSERT_TRUE(disconnect_result.disconnected);
    EXPECT_FALSE(disconnect_result.error.has_value());
    EXPECT_EQ(adapter.get_vehicle_state().availability, VehicleAvailability::UNAVAILABLE);
}

TEST(Layer4AdapterTests, ConnectionFailureIsExplicit) {
    MockAdapterConfiguration config = default_configuration();
    config.connection_succeeds = false;
    Layer4MockAdapter adapter(config);

    const auto connect_result = adapter.connect();
    EXPECT_FALSE(connect_result.connected);
    ASSERT_TRUE(connect_result.error.has_value());
    EXPECT_EQ(connect_result.error->code, AdapterErrorCode::CONNECTION_FAILED);

    const auto prepare_result = adapter.prepare(make_valid_sequence(), 1000);
    EXPECT_FALSE(prepare_result.prepared);
    ASSERT_TRUE(prepare_result.error.has_value());
    EXPECT_EQ(prepare_result.error->code, AdapterErrorCode::CONNECTION_FAILED);
}

TEST(Layer4AdapterTests, PreparationFailsClosedOnUnsupportedCapability) {
    MockAdapterConfiguration config = default_configuration();
    config.capabilities.declarations.clear();
    config.capabilities.declarations.push_back({CapabilityKind::TRAJECTORY_OPERATION, "WAYPOINT_NAVIGATION", CapabilitySupport::UNSUPPORTED, {}});
    Layer4MockAdapter adapter(config);
    ASSERT_TRUE(adapter.connect().connected);

    const auto prepare_result = adapter.prepare(make_valid_sequence(), 1000);
    EXPECT_FALSE(prepare_result.prepared);
    ASSERT_TRUE(prepare_result.error.has_value());
    EXPECT_EQ(prepare_result.error->code, AdapterErrorCode::UNSUPPORTED_CAPABILITY);
}

TEST(Layer4AdapterTests, UnknownCapabilityIsRejected) {
    MockAdapterConfiguration config = default_configuration();
    config.capabilities.declarations.clear();
    config.capabilities.declarations.push_back({CapabilityKind::TRAJECTORY_OPERATION, "WAYPOINT_NAVIGATION", CapabilitySupport::UNKNOWN, {}});
    Layer4MockAdapter adapter(config);
    ASSERT_TRUE(adapter.connect().connected);

    const auto prepare_result = adapter.prepare(make_valid_sequence(), 1000);
    EXPECT_FALSE(prepare_result.prepared);
    ASSERT_TRUE(prepare_result.error.has_value());
    EXPECT_EQ(prepare_result.error->code, AdapterErrorCode::CAPABILITY_UNKNOWN);
}

TEST(Layer4AdapterTests, VehicleStateMustBeAcceptable) {
    MockAdapterConfiguration config = default_configuration();
    config.vehicle_state = {VehicleAvailability::AVAILABLE, VehicleReadiness::UNACCEPTABLE, 1000, "state not acceptable"};
    Layer4MockAdapter adapter(config);
    ASSERT_TRUE(adapter.connect().connected);

    const auto prepare_result = adapter.prepare(make_valid_sequence(), 1000);
    EXPECT_FALSE(prepare_result.prepared);
    ASSERT_TRUE(prepare_result.error.has_value());
    EXPECT_EQ(prepare_result.error->code, AdapterErrorCode::PRECONDITION_FAILED);
}

TEST(Layer4AdapterTests, InvalidTcsIsRejectedBeforeSubmission) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);

    auto invalid = make_valid_sequence();
    invalid.contract_version = "1.0";
    const auto prepare_result = adapter.prepare(invalid, 1000);
    EXPECT_FALSE(prepare_result.prepared);
    ASSERT_TRUE(prepare_result.error.has_value());
    EXPECT_EQ(prepare_result.error->code, AdapterErrorCode::UNSUPPORTED_VERSION);

    invalid = make_valid_sequence();
    invalid.points.front().heading = 360.0;
    const auto heading_result = adapter.prepare(invalid, 1000);
    EXPECT_FALSE(heading_result.prepared);
    ASSERT_TRUE(heading_result.error.has_value());
    EXPECT_EQ(heading_result.error->code, AdapterErrorCode::INVALID_TCS);
}

TEST(Layer4AdapterTests, PrepareAndExecuteAreDistinct) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence();
    const auto prepare_result = adapter.prepare(sequence, 1000);
    ASSERT_TRUE(prepare_result.prepared);

    const auto execution = adapter.execute(sequence, 1000);
    EXPECT_TRUE(execution.accepted);
    EXPECT_FALSE(execution.execution_id.empty());
    EXPECT_EQ(execution.state, Layer4ExecutionState::SUBMITTED);

    auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, Layer4ExecutionState::SUBMITTED);
}

TEST(Layer4AdapterTests, AcknowledgementDoesNotImplyCompletion) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);
    const auto sequence = make_valid_sequence();
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);

    const auto ack_result = adapter.acknowledge(execution.execution_id, 2000);
    ASSERT_TRUE(ack_result.applied);
    auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, Layer4ExecutionState::ACKNOWLEDGED);
    EXPECT_NE(status.status->state, Layer4ExecutionState::COMPLETED);
}

TEST(Layer4AdapterTests, CompletionAndFailureReportingAreExplicit) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);
    const auto sequence = make_valid_sequence();
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);

    EXPECT_TRUE(adapter.acknowledge(execution.execution_id, 2000).applied);
    EXPECT_TRUE(adapter.start_execution(execution.execution_id, 3000).applied);
    EXPECT_TRUE(adapter.complete_execution(execution.execution_id, 4000).applied);

    auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, Layer4ExecutionState::COMPLETED);

    auto second = make_valid_sequence("cmd-02", "seq-02");
    ASSERT_TRUE(adapter.prepare(second, 1000).prepared);
    const auto second_exec = adapter.execute(second, 1000);
    EXPECT_TRUE(adapter.fail_execution(second_exec.execution_id, "mock failure", 5000).applied);
    status = adapter.get_execution_status(second_exec.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, Layer4ExecutionState::FAILED);
    ASSERT_TRUE(status.status->error.has_value());
    EXPECT_EQ(status.status->error->code, AdapterErrorCode::EXECUTION_FAILED);
}

TEST(Layer4AdapterTests, CommunicationLossIsUnknownNotSuccessful) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);
    auto sequence = make_valid_sequence();
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    EXPECT_TRUE(adapter.acknowledge(execution.execution_id, 2000).applied);
    EXPECT_TRUE(adapter.start_execution(execution.execution_id, 3000).applied);

    const auto loss = adapter.simulate_communication_loss(execution.execution_id, 4000);
    ASSERT_TRUE(loss.applied);
    auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, Layer4ExecutionState::UNKNOWN);
    ASSERT_TRUE(status.status->error.has_value());
    EXPECT_EQ(status.status->error->code, AdapterErrorCode::EXECUTION_UNKNOWN);
}

TEST(Layer4AdapterTests, DuplicateSubmissionIsIdempotentForSameIdentity) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);
    auto sequence = make_valid_sequence();
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);

    const auto first = adapter.execute(sequence, 1000);
    ASSERT_TRUE(first.accepted);
    const auto second = adapter.execute(sequence, 1000);
    EXPECT_TRUE(second.accepted);
    EXPECT_EQ(second.execution_id, first.execution_id);
    EXPECT_EQ(second.command_id, first.command_id);
    EXPECT_EQ(second.sequence_id, first.sequence_id);
}

TEST(Layer4AdapterTests, IdentityConflictRejectsChangedPayload) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);

    auto first = make_valid_sequence("cmd-dup", "seq-dup");
    ASSERT_TRUE(adapter.prepare(first, 1000).prepared);
    const auto execution = adapter.execute(first, 1000);
    ASSERT_TRUE(execution.accepted);

    auto second = make_valid_sequence("cmd-dup", "seq-dup");
    second.points.back().altitude = 123.0;
    const auto conflict_prepare = adapter.prepare(second, 1000);
    EXPECT_FALSE(conflict_prepare.prepared);
    ASSERT_TRUE(conflict_prepare.error.has_value());
    EXPECT_EQ(conflict_prepare.error->code, AdapterErrorCode::IDENTITY_CONFLICT);

    const auto conflict = adapter.execute(second, 1000);
    EXPECT_FALSE(conflict.accepted);
    ASSERT_TRUE(conflict.error.has_value());
    EXPECT_EQ(conflict.error->code, AdapterErrorCode::IDENTITY_CONFLICT);
    EXPECT_EQ(execution.execution_id, conflict.execution_id);
}

TEST(Layer4AdapterTests, CancelActiveExecutionAfterConfirmation) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);
    auto sequence = make_valid_sequence();
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(adapter.acknowledge(execution.execution_id, 2000).applied);
    EXPECT_TRUE(adapter.start_execution(execution.execution_id, 3000).applied);

    const auto cancel_result = adapter.cancel(execution.execution_id);
    ASSERT_TRUE(cancel_result.confirmed);
    EXPECT_EQ(cancel_result.state, Layer4ExecutionState::CANCELLED);

    auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, Layer4ExecutionState::CANCELLED);
}

TEST(Layer4AdapterTests, CancelUnsupportedOrUnknownExecutionFailsCleanly) {
    MockAdapterConfiguration config = default_configuration();
    config.cancellation_supported = false;
    Layer4MockAdapter adapter(config);
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence();
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    const auto invalid_cancel = adapter.cancel(execution.execution_id);
    EXPECT_FALSE(invalid_cancel.confirmed);
    ASSERT_TRUE(invalid_cancel.error.has_value());
    EXPECT_EQ(invalid_cancel.error->code, AdapterErrorCode::CANCELLATION_FAILED);

    const auto missing = adapter.cancel("missing-execution");
    EXPECT_FALSE(missing.confirmed);
    ASSERT_TRUE(missing.error.has_value());
    EXPECT_EQ(missing.error->code, AdapterErrorCode::EXECUTION_NOT_FOUND);
}

TEST(Layer4AdapterTests, StatusQueryForUnknownExecutionReturnsNotFound) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);

    const auto status = adapter.get_execution_status("nope");
    EXPECT_FALSE(status.status.has_value());
    ASSERT_TRUE(status.error.has_value());
    EXPECT_EQ(status.error->code, AdapterErrorCode::EXECUTION_NOT_FOUND);
}

TEST(Layer4AdapterTests, InvalidStateTransitionsAreRejected) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);
    auto sequence = make_valid_sequence();
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);

    const auto bad_transition = adapter.acknowledge(execution.execution_id, 2000);
    EXPECT_TRUE(bad_transition.applied);
    const auto bad_result = adapter.acknowledge(execution.execution_id, 2500);
    EXPECT_FALSE(bad_result.applied);
    ASSERT_TRUE(bad_result.error.has_value());
    EXPECT_EQ(bad_result.error->code, AdapterErrorCode::INVALID_STATE_TRANSITION);
}

TEST(Layer4AdapterTests, ExecutionRevalidationRejectsExpiredTrajectory) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);

    auto expired = make_valid_sequence();
    expired.valid_until_ms = 2000;
    ASSERT_TRUE(adapter.prepare(expired, 1000).prepared);

    const auto attempt = adapter.execute(expired, 2500);
    EXPECT_FALSE(attempt.accepted);
    ASSERT_TRUE(attempt.error.has_value());
    EXPECT_EQ(attempt.error->code, AdapterErrorCode::INVALID_TCS);
}

TEST(Layer4AdapterTests, SupportForConnectionStatusAndCancellationIsExplicit) {
    MockAdapterConfiguration config = default_configuration();
    config.cancellation_supported = false;
    Layer4MockAdapter adapter(config);
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence();
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    const auto cancel_result = adapter.cancel(execution.execution_id);
    EXPECT_FALSE(cancel_result.confirmed);
    ASSERT_TRUE(cancel_result.error.has_value());
    EXPECT_EQ(cancel_result.error->code, AdapterErrorCode::CANCELLATION_FAILED);
}

TEST(Layer4AdapterTests, MockCanFailExecutionAndTimeoutAcknowledgement) {
    Layer4MockAdapter adapter(default_configuration());
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence();
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(adapter.acknowledge(execution.execution_id, 2000).applied);
    ASSERT_TRUE(adapter.start_execution(execution.execution_id, 2500).applied);
    const auto fail = adapter.fail_execution(execution.execution_id, "execution failed", 3000);
    ASSERT_TRUE(fail.applied);
    ASSERT_TRUE(adapter.get_execution_status(execution.execution_id).status.has_value());

    auto second = make_valid_sequence("cmd-bad-ack", "seq-bad-ack");
    ASSERT_TRUE(adapter.prepare(second, 1000).prepared);
    const auto second_execution = adapter.execute(second, 1000);
    const auto timeout = adapter.simulate_ack_timeout(second_execution.execution_id, 2000);
    ASSERT_TRUE(timeout.applied);
    auto status = adapter.get_execution_status(second_execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, Layer4ExecutionState::UNKNOWN);
    ASSERT_TRUE(status.status->error.has_value());
    EXPECT_EQ(status.status->error->code, AdapterErrorCode::ACK_TIMEOUT);
}
