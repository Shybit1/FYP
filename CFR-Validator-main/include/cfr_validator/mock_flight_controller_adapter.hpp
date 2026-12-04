#pragma once

#include "cfr_validator/flight_controller_adapter.hpp"

#include <map>
#include <set>
#include <utility>

namespace cfr_validator::layer4 {

struct MockAdapterConfiguration {
    CapabilityReport capabilities;
    VehicleState vehicle_state;
    std::set<std::string> satisfied_conditions;
    std::string execution_id_prefix = "mock-exec";
    bool connection_succeeds = true;
    bool require_vehicle_state = true;
    bool execution_submission_succeeds = true;
    bool cancellation_supported = true;
    bool cancellation_confirmed = true;

    static MockAdapterConfiguration deterministic_default();
};

struct MockEventResult {
    bool applied = false;
    std::optional<AdapterError> error;
};

class MockFlightControllerAdapter final : public IFlightControllerAdapter {
public:
    explicit MockFlightControllerAdapter(
        MockAdapterConfiguration configuration = MockAdapterConfiguration::deterministic_default()
    );

    ConnectionResult connect() override;
    CapabilityReport get_capabilities() const override;
    VehicleState get_vehicle_state() const override;
    PrepareResult prepare(const TrajectoryCommandSequence& trajectory, std::uint64_t current_time_ms) override;
    ExecutionResult execute(const TrajectoryCommandSequence& trajectory, std::uint64_t current_time_ms) override;
    ExecutionStatusResult get_execution_status(const ExecutionId& execution_id) const override;
    CancelResult cancel(const ExecutionId& execution_id) override;
    DisconnectResult disconnect() override;

    MockEventResult acknowledge(const ExecutionId& execution_id, std::uint64_t event_time_ms);
    MockEventResult start_execution(const ExecutionId& execution_id, std::uint64_t event_time_ms);
    MockEventResult complete_execution(const ExecutionId& execution_id, std::uint64_t event_time_ms);
    MockEventResult reject_execution(const ExecutionId& execution_id, std::string reason, std::uint64_t event_time_ms);
    MockEventResult fail_execution(const ExecutionId& execution_id, std::string reason, std::uint64_t event_time_ms);
    MockEventResult simulate_ack_timeout(const ExecutionId& execution_id, std::uint64_t event_time_ms);
    MockEventResult simulate_communication_loss(const ExecutionId& execution_id, std::uint64_t event_time_ms);
    MockEventResult simulate_malformed_status(const ExecutionId& execution_id, std::uint64_t event_time_ms);

private:
    struct ExecutionRecord {
        json payload;
        ExecutionStatus status;
    };

    using IdentityKey = std::pair<std::string, std::string>;

    static json canonical_payload(const TrajectoryCommandSequence& trajectory);
    static AdapterError make_error(
        AdapterErrorCode code,
        std::string message,
        const std::string& command_id = {},
        const ExecutionId& execution_id = {},
        std::optional<ExecutionState> state = std::nullopt
    );
    std::optional<AdapterError> validate_for_preparation(
        const TrajectoryCommandSequence& trajectory,
        std::uint64_t current_time_ms
    ) const;
    std::optional<AdapterError> require_capability(
        CapabilityKind kind,
        const std::string& value,
        const std::string& command_id
    ) const;
    MockEventResult transition(
        const ExecutionId& execution_id,
        ExecutionState next_state,
        std::uint64_t event_time_ms,
        std::optional<AdapterError> terminal_error = std::nullopt
    );
    ExecutionRecord* find_record(const ExecutionId& execution_id);
    const ExecutionRecord* find_record(const ExecutionId& execution_id) const;

    MockAdapterConfiguration configuration_;
    bool connected_ = false;
    std::uint64_t logical_time_ms_ = 0;
    std::uint64_t next_execution_number_ = 1;
    std::map<ExecutionId, ExecutionRecord> executions_;
    std::map<IdentityKey, ExecutionId> identities_;
    std::map<IdentityKey, json> prepared_payloads_;
};

} // namespace cfr_validator::layer4
