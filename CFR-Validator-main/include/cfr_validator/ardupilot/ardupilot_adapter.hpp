#pragma once

#include "cfr_validator/flight_controller_adapter.hpp"
#include "cfr_validator/types.hpp"
#include "cfr_validator/ardupilot/sitl_network_safety.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace cfr_validator::ardupilot {

namespace layer4 = cfr_validator::layer4;

enum class ArduPilotMode {
    UNKNOWN,
    MANUAL,
    ACRO,
    STABILIZE,
    ALT_HOLD,
    CIRCLE,
    TRAINING,
    FBWA,
    FBWB,
    CRUISE,
    AUTOTUNE,
    GUIDED,
    LOITER,
    RTL,
    AUTO,
    HOLD,
    LAND,
    BRAKE
};

enum class MavlinkAltitudeReference {
    UNKNOWN,
    AMSL
};

enum class MavlinkHeadingReference {
    UNKNOWN,
    COMPASS,
    TRUE_NORTH
};

enum class EstimatorTelemetryFormat {
    UNKNOWN,
    ESTIMATOR_STATUS,
    EKF_STATUS_REPORT
};

struct MessageIntervalRequestOutcome {
    std::uint32_t message_id = 0;
    std::string message_name;
    bool attempted = false;
    bool sent = false;
    bool ack_received = false;
    bool acknowledged = false;
    std::uint8_t result = 0;
    std::uint64_t sent_at_ms = 0;
    std::uint64_t ack_received_at_ms = 0;
    std::string status = "NOT_REQUESTED";
};

struct MessageRequestOutcome {
    std::uint32_t message_id = 0;
    std::string message_name;
    bool attempted = false;
    bool sent = false;
    bool ack_received = false;
    bool acknowledged = false;
    std::uint8_t result = 0;
    std::uint64_t sent_at_ms = 0;
    std::uint64_t ack_received_at_ms = 0;
    std::string status = "NOT_REQUESTED";
};

struct TelemetrySnapshot {
    bool connected = false;
    bool vehicle_identified = false;
    bool heartbeat_fresh = false;
    bool position_fresh = false;
    bool altitude_fresh = false;
    bool heading_fresh = false;
    bool true_heading_fresh = false;
    bool attitude_fresh = false;
    bool airspeed_fresh = false;
    bool energy_state_fresh = false;
    bool altitude_agl_fresh = false;
    bool fuel_remaining_fresh = false;
    bool gps_fresh = false;
    bool home_position_fresh = false;
    bool estimator_status_fresh = false;
    bool has_gps = false;
    bool has_home_position = false;
    bool has_estimator_status = false;
    bool gps1_heading_eligible = false;
    bool gps2_heading_eligible = false;
    bool estimator_status_valid = false;
    bool estimator_interval_request_attempted = false;
    bool estimator_interval_request_sent = false;
    bool estimator_interval_request_ack_received = false;
    bool estimator_interval_request_acknowledged = false;
    bool mode_fresh = false;
    bool armed_valid = false;
    bool armed = false;
    bool has_position = false;
    bool has_altitude = false;
    bool has_heading = false;
    bool has_true_heading = false;
    bool has_attitude = false;
    bool has_airspeed = false;
    bool has_energy_state = false;
    bool has_altitude_agl = false;
    bool has_fuel_remaining = false;
    bool mode_valid = false;
    ArduPilotMode mode = ArduPilotMode::UNKNOWN;
    std::uint64_t observed_at_ms = 0;
    std::uint64_t heartbeat_received_at_ms = 0;
    std::uint64_t position_received_at_ms = 0;
    std::uint64_t altitude_received_at_ms = 0;
    std::uint64_t heading_received_at_ms = 0;
    std::uint64_t true_heading_received_at_ms = 0;
    std::uint64_t mode_received_at_ms = 0;
    std::uint64_t attitude_received_at_ms = 0;
    std::uint64_t airspeed_received_at_ms = 0;
    std::uint64_t energy_state_received_at_ms = 0;
    std::uint64_t altitude_agl_received_at_ms = 0;
    std::uint64_t fuel_remaining_received_at_ms = 0;
    std::uint64_t gps_received_at_ms = 0;
    std::uint64_t home_position_received_at_ms = 0;
    std::uint64_t estimator_status_received_at_ms = 0;
    std::uint64_t estimator_interval_request_sent_at_ms = 0;
    std::uint64_t estimator_interval_request_ack_received_at_ms = 0;
    std::vector<MessageIntervalRequestOutcome> message_interval_requests;
    MessageRequestOutcome home_position_message_request;
    std::uint8_t system_id = 0;
    std::uint8_t component_id = 0;
    std::uint8_t estimator_status_system_id = 0;
    std::uint8_t estimator_status_component_id = 0;
    std::uint8_t estimator_interval_request_result = 0;
    std::uint8_t autopilot_id = 0;
    std::uint8_t vehicle_type = 0;
    std::string source_host;
    std::uint16_t source_port = 0;
    std::optional<double> latitude_deg;
    std::optional<double> longitude_deg;
    std::optional<double> altitude_amsl_m;
    std::optional<double> altitude_above_home_m;
    std::optional<double> altitude_agl_m;
    MavlinkAltitudeReference altitude_reference = MavlinkAltitudeReference::UNKNOWN;
    MavlinkHeadingReference heading_reference = MavlinkHeadingReference::UNKNOWN;
    MavlinkHeadingReference true_heading_reference = MavlinkHeadingReference::UNKNOWN;
    std::optional<double> heading_deg;
    std::optional<double> true_heading_deg;
    std::string true_heading_message;
    std::optional<double> velocity_north_mps;
    std::optional<double> velocity_east_mps;
    std::optional<double> velocity_down_mps;
    std::optional<double> pitch_deg;
    std::optional<double> roll_deg;
    std::optional<double> airspeed_mps;
    std::optional<double> energy_state;
    std::optional<double> fuel_remaining_percent;
    std::uint8_t gps_fix_type = 0;
    std::uint8_t gps_satellites_visible = 0;
    std::optional<double> gps_latitude_deg;
    std::optional<double> gps_longitude_deg;
    std::optional<double> gps_altitude_amsl_m;
    std::optional<double> gps1_true_heading_deg;
    std::optional<double> gps2_true_heading_deg;
    std::uint64_t gps1_true_heading_received_at_ms = 0;
    std::uint64_t gps2_true_heading_received_at_ms = 0;
    std::uint64_t gps1_received_at_ms = 0;
    std::uint64_t gps2_received_at_ms = 0;
    bool gps1_heading_valid = false;
    bool gps2_heading_valid = false;
    bool gps1_fix_valid = false;
    bool gps2_fix_valid = false;
    std::optional<double> home_latitude_deg;
    std::optional<double> home_longitude_deg;
    std::optional<double> home_altitude_amsl_m;
    std::uint16_t estimator_status_flags = 0;
    EstimatorTelemetryFormat estimator_status_format = EstimatorTelemetryFormat::UNKNOWN;
    std::string estimator_interval_request_status = "NOT_REQUESTED";
    std::string mode_name;
    std::string reason;
};

struct MavlinkCommandDescriptor {
    std::string command_name = "MAV_CMD_NAV_WAYPOINT";
    std::string mavlink_command = "MAV_CMD_NAV_WAYPOINT";
    std::string controller_mode = "GUIDED";
    std::string safety_policy = "NO_AUTO_ARM_OR_TAKEOFF";
    std::string intent = "WAYPOINT_NAVIGATION";
    std::string command_id;
};

struct ReadOnlyMissionReadiness {
    bool connected = false;
    bool heartbeat_received = false;
    bool heartbeat_fresh = false;
    std::uint8_t observed_system_id = 0;
    std::uint8_t observed_component_id = 0;
    std::uint8_t expected_system_id = 0;
    std::uint8_t expected_component_id = 0;
    std::uint8_t observed_vehicle_type = 0;
    std::uint8_t expected_vehicle_type = 0;
    bool identity_verified = false;
    bool endpoint_verified = false;
    bool mission_read_supported = false;
    std::string endpoint;
    std::string expected_endpoint;
    std::string failure_reason;

    bool ready() const;
    json to_json() const;
};

enum class MissionUploadOutcome { VERIFIED, REJECTED, UNKNOWN };

struct MissionVerificationResult {
    MissionUploadOutcome outcome = MissionUploadOutcome::REJECTED;
    std::string verification_id;
    std::string endpoint;
    std::string reason;
    std::uint8_t system_id = 0;
    std::uint8_t component_id = 0;
    std::size_t expected_item_count = 0;
    std::size_t stored_item_count = 0;
    std::uint64_t started_at_ms = 0;
    std::uint64_t completed_at_ms = 0;
    bool identity_verified = false;
    bool safety_gate_passed = false;
    bool readback_completed = false;
    ReadOnlyMissionReadiness readiness;
    std::vector<json> item_comparisons;
};

struct MissionUploadResult {
    MissionUploadOutcome outcome = MissionUploadOutcome::REJECTED;
    std::string upload_id;
    std::string endpoint;
    std::string scope = "AMSL_WAYPOINT_ROUTE_STORAGE_ONLY";
    std::string reason;
    std::uint8_t system_id = 0;
    std::uint8_t component_id = 0;
    std::size_t item_count = 0;
    std::string vehicle_mode;
    std::uint64_t submitted_at_ms = 0;
    std::uint64_t acknowledged_at_ms = 0;
    std::uint64_t verified_at_ms = 0;
    bool upload_acknowledged = false;
    nlohmann::json upload_ack = nullptr;
    bool readback_verified = false;
    std::size_t readback_item_count = 0;
    bool safety_gate_passed = false;
    nlohmann::json telemetry_readiness = nlohmann::json::object();
    bool vehicle_mode_valid_at_submission = false;
    bool vehicle_armed_at_submission = false;
    bool vehicle_armed_valid_at_submission = false;
    nlohmann::json isolation_before_readback = nullptr;
    std::vector<json> item_comparisons;
    std::vector<json> lifecycle;
};

class IArduPilotTransport {
public:
    virtual ~IArduPilotTransport() = default;

    virtual bool connect() = 0;
    virtual void disconnect() = 0;
    virtual bool is_connected() const = 0;

    virtual TelemetrySnapshot get_telemetry() const = 0;
    virtual bool supports_intent(const std::string& intent) const = 0;
    virtual bool supports_cancellation() const = 0;
    virtual bool is_telemetry_fresh(std::uint64_t current_time_ms) const = 0;
    virtual bool send_command(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        const std::string& execution_id,
        std::uint64_t current_time_ms
    ) = 0;
    virtual bool acknowledge_command(
        const std::string& execution_id,
        std::uint64_t current_time_ms
    ) = 0;
    virtual bool complete_command(
        const std::string& execution_id,
        std::uint64_t current_time_ms
    ) = 0;
    virtual bool cancel_command(const std::string& execution_id) = 0;
    virtual std::optional<layer4::AdapterError> status_for(
        const std::string& execution_id
    ) const = 0;
};

class ArduPilotAdapterConfig {
public:
    bool connection_succeeds = true;
    bool require_vehicle_state = true;
    bool telemetry_fresh = true;
    bool execution_submission_succeeds = true;
    bool cancellation_supported = true;
    bool cancellation_confirmed = true;
    bool command_acknowledged = true;
    bool command_completed = true;
    bool supports_guided_mode = true;
    std::string execution_id_prefix = "ardupilot-exec";
    std::string mavlink_host = "127.0.0.1";
    std::uint16_t mavlink_port = 14540;
    std::uint32_t heartbeat_timeout_ms = 5000;
    std::uint32_t position_max_age_ms = 3000;
    std::uint32_t altitude_max_age_ms = 3000;
    std::uint32_t heading_max_age_ms = 3000;
    std::uint32_t mission_readiness_window_ms = 5000;
    std::uint8_t expected_system_id = 1;
    std::uint8_t expected_component_id = 1;
    std::uint8_t expected_vehicle_type = 2;
    std::string mission_target_host;
    std::uint16_t mission_target_port = 0;
    std::uint32_t mission_protocol_timeout_ms = 2000;
    std::uint64_t telemetry_max_age_ms = 8000;
    std::uint32_t telemetry_message_interval_us = 200000;
    std::function<SitlNetworkIsolationEvidence()> before_mission_readback_check;
    std::function<void(bool, const std::string&, std::uint16_t,
                       const std::uint8_t*, std::size_t)> mavlink_datagram_observer;

    std::vector<std::string> supported_intents = {
        "WAYPOINT_NAVIGATION",
        "ALTITUDE_CHANGE",
        "HOLD_LOITER",
        "ABORT_RTL"
    };
    std::vector<std::string> supported_velocity_frames = {
        "WGS84_LOCAL_NED_FIXED"
    };
    std::vector<std::string> supported_altitude_references = {
        "AGL",
        "AMSL"
    };
    std::vector<std::string> supported_heading_semantics = {
        "ABSOLUTE_VEHICLE_YAW_TRUE_NORTH_CLOCKWISE_DEGREES_0_360"
    };

    cfr_validator::layer4::VehicleState vehicle_state = {
        cfr_validator::layer4::VehicleAvailability::AVAILABLE,
        cfr_validator::layer4::VehicleReadiness::ACCEPTABLE,
        0,
        "ArduPilot SITL is ready"
    };

    static ArduPilotAdapterConfig deterministic_default();
};

std::vector<nlohmann::json> mission_upload_items_json(
    const cfr_validator::TrajectoryCommandSequence& trajectory
);

class FakeArduPilotTransport final : public IArduPilotTransport {
public:
    explicit FakeArduPilotTransport(ArduPilotAdapterConfig config = ArduPilotAdapterConfig::deterministic_default());

    bool connect() override;
    void disconnect() override;
    bool is_connected() const override;

    TelemetrySnapshot get_telemetry() const override;
    bool supports_intent(const std::string& intent) const override;
    bool supports_cancellation() const override;
    bool is_telemetry_fresh(std::uint64_t current_time_ms) const override;
    bool send_command(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        const std::string& execution_id,
        std::uint64_t current_time_ms
    ) override;
    bool acknowledge_command(
        const std::string& execution_id,
        std::uint64_t current_time_ms
    ) override;
    bool complete_command(
        const std::string& execution_id,
        std::uint64_t current_time_ms
    ) override;
    bool cancel_command(const std::string& execution_id) override;
    std::optional<layer4::AdapterError> status_for(
        const std::string& execution_id
    ) const override;

private:
    ArduPilotAdapterConfig config_;
    bool connected_ = false;
    std::map<std::string, layer4::ExecutionState> execution_states_;
};

class MavlinkArduPilotTransport final : public IArduPilotTransport {
public:
    explicit MavlinkArduPilotTransport(ArduPilotAdapterConfig config = ArduPilotAdapterConfig::deterministic_default());
    ~MavlinkArduPilotTransport() override;

    bool connect() override;
    void disconnect() override;
    bool is_connected() const override;

    TelemetrySnapshot get_telemetry() const override;
    bool supports_intent(const std::string& intent) const override;
    bool supports_cancellation() const override;
    bool is_telemetry_fresh(std::uint64_t current_time_ms) const override;
    bool send_command(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        const std::string& execution_id,
        std::uint64_t current_time_ms
    ) override;
    bool acknowledge_command(
        const std::string& execution_id,
        std::uint64_t current_time_ms
    ) override;
    bool complete_command(
        const std::string& execution_id,
        std::uint64_t current_time_ms
    ) override;
    bool cancel_command(const std::string& execution_id) override;
    std::optional<layer4::AdapterError> status_for(
        const std::string& execution_id
    ) const override;

    std::optional<MavlinkCommandDescriptor> last_command() const;
    MissionUploadResult upload_mission(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        const std::string& upload_id,
        std::uint64_t current_time_ms
    );
    MissionVerificationResult verify_stored_mission(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        const std::string& verification_id,
        std::uint64_t current_time_ms
    );
    ReadOnlyMissionReadiness get_read_only_mission_readiness() const;
    nlohmann::json get_read_only_telemetry_readiness() const;

private:
    struct MissionProtocolMessage {
        std::uint32_t message_id = 0;
        std::uint8_t system_id = 0;
        std::uint8_t component_id = 0;
        std::uint16_t sequence = 0;
        std::uint16_t count = 0;
        std::uint64_t received_at_ns = 0;
        std::uint8_t acknowledgement = 0;
        std::uint8_t frame = 0;
        std::uint16_t command = 0;
        std::int32_t x = 0;
        std::int32_t y = 0;
        float z = 0.0F;
        float param1 = 0.0F;
        float param2 = 0.0F;
        float param3 = 0.0F;
        float yaw = 0.0F;
        std::uint8_t current = 0;
        std::uint8_t autocontinue = 0;
        std::uint8_t mission_type = 0;
    };

    void receive_loop(int socket_fd);
    void refresh_selected_true_heading();

    static std::optional<MavlinkCommandDescriptor> map_intent_to_mavlink(
        const std::string& intent,
        const std::string& execution_id = {}
    );

    ArduPilotAdapterConfig config_;
    mutable std::mutex telemetry_mutex_;
    bool connected_ = false;
    int socket_fd_ = -1;
    std::atomic<bool> stop_receiver_{false};
    std::thread receiver_thread_;
    TelemetrySnapshot telemetry_;
    std::map<std::string, layer4::ExecutionState> execution_states_;
    std::optional<MavlinkCommandDescriptor> last_command_;
    std::string telemetry_peer_host_;
    std::uint16_t telemetry_peer_port_ = 0;
    bool telemetry_peer_verified_ = false;
    std::size_t next_message_interval_request_index_ = 0;
    std::uint32_t pending_message_interval_request_id_ = 0;
    std::mutex upload_mutex_;
    std::atomic<bool> mission_protocol_active_{false};
    std::mutex protocol_mutex_;
    std::condition_variable protocol_condition_;
    std::deque<MissionProtocolMessage> protocol_messages_;
    std::set<std::string> upload_attempts_;
};

class ArduPilotAdapter final : public cfr_validator::layer4::IFlightControllerAdapter {
public:
    explicit ArduPilotAdapter(
        std::shared_ptr<IArduPilotTransport> transport = std::make_shared<FakeArduPilotTransport>(),
        ArduPilotAdapterConfig config = ArduPilotAdapterConfig::deterministic_default()
    );

    layer4::ConnectionResult connect() override;
    layer4::CapabilityReport get_capabilities() const override;
    layer4::VehicleState get_vehicle_state() const override;
    layer4::PrepareResult prepare(const cfr_validator::TrajectoryCommandSequence& trajectory, std::uint64_t current_time_ms) override;
    layer4::ExecutionResult execute(const cfr_validator::TrajectoryCommandSequence& trajectory, std::uint64_t current_time_ms) override;
    layer4::ExecutionStatusResult get_execution_status(const layer4::ExecutionId& execution_id) const override;
    layer4::CancelResult cancel(const layer4::ExecutionId& execution_id) override;
    layer4::DisconnectResult disconnect() override;

    bool acknowledge_execution(const layer4::ExecutionId& execution_id, std::uint64_t current_time_ms);
    bool complete_execution(const layer4::ExecutionId& execution_id, std::uint64_t current_time_ms);
    MissionUploadResult upload_validated_mission(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        std::uint64_t current_time_ms
    );
    MissionVerificationResult verify_stored_mission(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        std::uint64_t current_time_ms
    );

private:
    struct ExecutionRecord {
        json payload;
        layer4::ExecutionStatus status;
    };

    struct PreparedRecord {
        json payload;
        cfr_validator::TrajectoryCommandSequence trajectory;
    };

    using IdentityKey = std::pair<std::string, std::string>;

    static json canonical_payload(const cfr_validator::TrajectoryCommandSequence& trajectory);
    static layer4::AdapterError make_error(
        layer4::AdapterErrorCode code,
        std::string message,
        const std::string& command_id = {},
        const layer4::ExecutionId& execution_id = {},
        std::optional<layer4::ExecutionState> state = std::nullopt
    );
    std::optional<layer4::AdapterError> validate_for_preparation(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        std::uint64_t current_time_ms
    ) const;
    std::optional<layer4::AdapterError> validate_tcs_contract(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        std::uint64_t current_time_ms
    ) const;
    void mark_active_executions_unknown(const std::string& reason);
    layer4::VehicleState get_vehicle_state_unlocked() const;
    std::optional<layer4::AdapterError> require_capability(
        layer4::CapabilityKind kind,
        const std::string& value,
        const std::string& command_id
    ) const;

    ExecutionRecord* find_record(const layer4::ExecutionId& execution_id);
    const ExecutionRecord* find_record(const layer4::ExecutionId& execution_id) const;

    std::shared_ptr<IArduPilotTransport> transport_;
    ArduPilotAdapterConfig config_;
    mutable std::mutex state_mutex_;
    bool connected_ = false;
    std::uint64_t logical_time_ms_ = 0;
    std::uint64_t next_execution_number_ = 1;
    std::map<layer4::ExecutionId, ExecutionRecord> executions_;
    std::map<IdentityKey, layer4::ExecutionId> identities_;
    std::map<IdentityKey, PreparedRecord> prepared_payloads_;
};

} // namespace cfr_validator::ardupilot
