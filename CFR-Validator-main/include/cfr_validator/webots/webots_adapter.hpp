#pragma once

#include "cfr_validator/flight_controller_adapter.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace cfr_validator::webots {

namespace layer4 = cfr_validator::layer4;

struct WebotsBridgeAck {
    std::string command_id;
    std::string sequence_id;
    bool accepted = false;
    std::string reason;
};

struct WebotsBridgeState {
    std::uint64_t msg_counter = 0;
    double sim_time_s = 0.0;
    double north_m = 0.0;
    double east_m = 0.0;
    double down_m = 0.0;
    double heading_deg = 0.0;
    double vn = 0.0;
    double ve = 0.0;
    double vd = 0.0;
    std::optional<std::string> active_command_id;
    std::optional<std::string> active_sequence_id;
};

using WebotsTransportEvent = std::variant<WebotsBridgeAck, WebotsBridgeState>;

class IWebotsTransport {
public:
    virtual ~IWebotsTransport() = default;
    virtual bool connect() = 0;
    virtual void disconnect() = 0;
    virtual bool is_connected() const = 0;
    virtual bool send_command(const json& command) = 0;
    virtual std::vector<WebotsTransportEvent> poll() = 0;
};

struct UdpWebotsTransportConfig {
    std::string host = "127.0.0.1";
    std::uint16_t command_port = 9100;
    std::string state_bind_host = "127.0.0.1";
    std::uint16_t state_port = 9101;
};

class UdpWebotsTransport final : public IWebotsTransport {
public:
    explicit UdpWebotsTransport(UdpWebotsTransportConfig config = {});
    ~UdpWebotsTransport() override;

    bool connect() override;
    void disconnect() override;
    bool is_connected() const override;
    bool send_command(const json& command) override;
    std::vector<WebotsTransportEvent> poll() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct WebotsAdapterConfig {
    std::uint64_t heartbeat_timeout_ms = 1500;
    std::uint32_t completion_stable_messages = 3;
    double completion_tolerance_m = 0.5;
    double completion_speed_tolerance_mps = 0.05;
    double max_horizontal_offset_m = 20.0;
    double max_horizontal_speed_mps = 2.0;
    double max_vertical_offset_m = 8.0;
    std::function<std::uint64_t()> system_time_ms;
    std::function<std::uint64_t()> monotonic_time_ms;
};

class WebotsAdapter final : public layer4::IFlightControllerAdapter {
public:
    explicit WebotsAdapter(
        std::shared_ptr<IWebotsTransport> transport = std::make_shared<UdpWebotsTransport>(),
        WebotsAdapterConfig config = {}
    );

    layer4::ConnectionResult connect() override;
    layer4::CapabilityReport get_capabilities() const override;
    layer4::VehicleState get_vehicle_state() const override;
    layer4::PrepareResult prepare(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        std::uint64_t current_time_ms
    ) override;
    layer4::ExecutionResult execute(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        std::uint64_t current_time_ms
    ) override;
    layer4::ExecutionStatusResult get_execution_status(const layer4::ExecutionId& execution_id) const override;
    layer4::CancelResult cancel(const layer4::ExecutionId& execution_id) override;
    layer4::DisconnectResult disconnect() override;

private:
    using IdentityKey = std::pair<std::string, std::string>;

    struct MappedTrajectory {
        std::string payload;
        json bridge_command;
        std::array<double, 3> target_ned{};
        bool hold = false;
    };

    struct PreparedRecord {
        MappedTrajectory mapped;
    };

    struct ExecutionRecord {
        MappedTrajectory mapped;
        layer4::ExecutionStatus status;
        std::optional<WebotsBridgeState> previous_state;
        bool acknowledged = false;
        std::uint32_t settled_messages = 0;
    };

    static layer4::AdapterError make_error(
        layer4::AdapterErrorCode code,
        std::string message,
        const std::string& command_id = {},
        const layer4::ExecutionId& execution_id = {},
        std::optional<layer4::ExecutionState> state = std::nullopt
    );
    static json canonical_payload(const cfr_validator::TrajectoryCommandSequence& trajectory);
    static std::optional<layer4::AdapterError> map_trajectory(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        std::uint64_t current_time_ms,
        const WebotsAdapterConfig& config,
        MappedTrajectory& mapped
    );
    static bool is_active(layer4::ExecutionState state);
    static std::uint64_t default_system_time_ms();
    static std::uint64_t default_monotonic_time_ms();

    std::uint64_t system_time_ms() const;
    std::uint64_t monotonic_time_ms() const;
    std::uint64_t observe_time(std::uint64_t current_time_ms) const;
    void poll_transport_unlocked() const;
    void apply_ack_unlocked(const WebotsBridgeAck& ack) const;
    void apply_state_unlocked(const WebotsBridgeState& state) const;
    void mark_active_unknown_unlocked(const std::string& reason) const;
    void expire_active_if_stale_unlocked() const;
    ExecutionRecord* find_record_unlocked(const layer4::ExecutionId& execution_id);
    const ExecutionRecord* find_record_unlocked(const layer4::ExecutionId& execution_id) const;

    std::shared_ptr<IWebotsTransport> transport_;
    WebotsAdapterConfig config_;
    mutable std::mutex state_mutex_;
    mutable bool connected_ = false;
    mutable std::uint64_t logical_time_ms_ = 0;
    mutable std::uint64_t last_heartbeat_monotonic_ms_ = 0;
    mutable std::uint64_t last_msg_counter_ = 0;
    mutable bool has_state_ = false;
    mutable std::optional<WebotsBridgeState> latest_state_;
    mutable std::uint64_t next_execution_number_ = 1;
    mutable std::map<layer4::ExecutionId, ExecutionRecord> executions_;
    mutable std::map<IdentityKey, layer4::ExecutionId> identities_;
    mutable std::map<IdentityKey, PreparedRecord> prepared_;
};

} // namespace cfr_validator::webots