#include <gtest/gtest.h>

#include <ardupilotmega/mavlink.h>

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <mutex>
#include <optional>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

#include "cfr_validator/ardupilot/ardupilot_adapter.hpp"
#include "cfr_validator/ardupilot/sitl_network_safety.hpp"
#include "cfr_validator/trajectory_generator.hpp"

using namespace cfr_validator;
using namespace cfr_validator::ardupilot;

namespace {

class StatusProbeTransport final : public IArduPilotTransport {
public:
    bool connected = true;
    TelemetrySnapshot telemetry{};
    std::optional<TrajectoryCommandSequence> submitted_trajectory;

    bool connect() override {
        connected = true;
        return true;
    }

    void disconnect() override {
        connected = false;
    }

    bool is_connected() const override {
        return connected;
    }

    TelemetrySnapshot get_telemetry() const override {
        return telemetry;
    }

    bool supports_intent(const std::string& intent) const override {
        static_cast<void>(intent);
        return true;
    }

    bool supports_cancellation() const override {
        return false;
    }

    bool is_telemetry_fresh(std::uint64_t current_time_ms) const override {
        static_cast<void>(current_time_ms);
        return telemetry.connected && telemetry.vehicle_identified && telemetry.heartbeat_fresh &&
               telemetry.position_fresh && telemetry.altitude_fresh && telemetry.heading_fresh &&
               telemetry.mode_fresh && telemetry.mode_valid && telemetry.armed_valid;
    }

    bool send_command(
        const cfr_validator::TrajectoryCommandSequence& trajectory,
        const std::string& execution_id,
        std::uint64_t current_time_ms
    ) override {
        submitted_trajectory = trajectory;
        static_cast<void>(execution_id);
        static_cast<void>(current_time_ms);
        return true;
    }

    bool acknowledge_command(const std::string& execution_id, std::uint64_t current_time_ms) override {
        static_cast<void>(execution_id);
        static_cast<void>(current_time_ms);
        return true;
    }

    bool complete_command(const std::string& execution_id, std::uint64_t current_time_ms) override {
        static_cast<void>(execution_id);
        static_cast<void>(current_time_ms);
        return true;
    }

    bool cancel_command(const std::string& execution_id) override {
        static_cast<void>(execution_id);
        return true;
    }

    std::optional<layer4::AdapterError> status_for(const std::string& execution_id) const override {
        static_cast<void>(execution_id);
        return std::nullopt;
    }
};

class ProcNetworkFixture {
public:
    explicit ProcNetworkFixture(bool include_external_interface = false)
        : root_(std::filesystem::temp_directory_path() /
                ("fyp-sitl-proc-" + std::to_string(::getpid()) + "-" +
                 std::to_string(next_id_++))),
          process_root_(root_ / std::to_string(process_id)) {
        std::filesystem::create_directories(process_root_ / "net");
        std::filesystem::create_directories(process_root_ / "ns");
        write("comm", "arducopter\n");
        write("net/dev",
              "Inter-| Receive | Transmit\n"
              " face |bytes packets errs drop fifo frame compressed multicast|bytes packets errs drop fifo colls carrier compressed\n"
              "    lo: 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n");
        if (include_external_interface) {
            std::ofstream dev(process_root_ / "net" / "dev", std::ios::app);
            dev << "  eth0: 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n";
        }
        write("net/tcp", socket_header);
        write("net/tcp6", socket_header);
        write("net/udp", std::string(socket_header) +
              "  1: 0100007F:157D 00000000:0000 07 00000000:00000000 00:00000000 00000000 0 0 0 2\n");
        write("net/udp6", socket_header);
        write("net/route",
              "Iface\tDestination\tGateway\tFlags\tRefCnt\tUse\tMetric\tMask\tMTU\tWindow\tIRTT\n");
        write("net/ipv6_route", "");
        std::filesystem::create_symlink("net:[4026539999]", process_root_ / "ns" / "net");
        std::filesystem::create_directories(root_ / "self" / "ns");
        std::filesystem::create_symlink("net:[4026539999]", root_ / "self" / "ns" / "net");
    }

    ~ProcNetworkFixture() {
        std::error_code error;
        std::filesystem::remove_all(root_, error);
    }

    std::uint32_t process_id = 4242;
    std::string proc_root() const { return root_.string(); }

    void set_udp_local_address(const std::string& address) {
        write("net/udp", std::string(socket_header) +
              "  1: " + address + ":157D 00000000:0000 07 00000000:00000000 00:00000000 00000000 0 0 0 2\n");
    }

    void set_tcp_local_address(const std::string& address) {
        write("net/tcp", std::string(socket_header) +
              "  1: " + address + ":157D 00000000:0000 0A 00000000:00000000 00:00000000 00000000 0 0 0 2\n");
    }

    void set_udp6_local_address(const std::string& address) {
        write("net/udp6", std::string(socket_header) +
              "  1: " + address + ":157D 00000000000000000000000000000000:0000 07 00000000:00000000 00:00000000 00000000 0 0 0 2\n");
    }

    void set_tcp6_local_address(const std::string& address) {
        write("net/tcp6", std::string(socket_header) +
              "  1: " + address + ":157D 00000000000000000000000000000000:0000 0A 00000000:00000000 00:00000000 00000000 0 0 0 2\n");
    }

    void set_ipv4_routes(const std::string& entries) {
        write("net/route",
              "Iface\tDestination\tGateway\tFlags\tRefCnt\tUse\tMetric\tMask\tMTU\tWindow\tIRTT\n" +
              entries);
    }

    void set_raw_ipv4_routes(const std::string& contents) {
        write("net/route", contents);
    }

    void set_ipv6_routes(const std::string& entries) {
        write("net/ipv6_route", entries);
    }

    void remove_route_table(const std::string& name) {
        std::filesystem::remove(process_root_ / "net" / name);
    }

    void replace_route_table_with_directory(const std::string& name) {
        const auto path = process_root_ / "net" / name;
        std::filesystem::remove(path);
        std::filesystem::create_directory(path);
    }

    void remove_socket_table(const std::string& name) {
        std::filesystem::remove(process_root_ / "net" / name);
    }

    void set_runner_namespace(const std::string& namespace_id) {
        const auto path = root_ / "self" / "ns" / "net";
        std::filesystem::remove(path);
        std::filesystem::create_symlink(namespace_id, path);
    }

private:
    void write(const std::string& relative_path, const std::string& contents) const {
        std::ofstream output(process_root_ / relative_path);
        output << contents;
    }

    static constexpr const char* socket_header =
        " sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n";
    inline static std::uint32_t next_id_ = 1;
    std::filesystem::path root_;
    std::filesystem::path process_root_;
};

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

std::uint16_t reserve_udp_port() {
    const int socket_fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (socket_fd < 0) return 0;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    if (::bind(socket_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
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

ArduPilotAdapterConfig mavlink_config(std::uint16_t port) {
    auto config = ArduPilotAdapterConfig::deterministic_default();
    config.mavlink_host = "127.0.0.1";
    config.mavlink_port = port;
    config.heartbeat_timeout_ms = 500;
    config.position_max_age_ms = 500;
    config.altitude_max_age_ms = 500;
    config.heading_max_age_ms = 500;
    return config;
}

class MavlinkUdpSender {
public:
    explicit MavlinkUdpSender(std::uint16_t port) : socket_fd_(::socket(AF_INET, SOCK_DGRAM, 0)) {
        target_.sin_family = AF_INET;
        target_.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        target_.sin_port = htons(port);
    }

    ~MavlinkUdpSender() {
        if (socket_fd_ >= 0) ::close(socket_fd_);
    }

    bool valid() const { return socket_fd_ >= 0; }

    bool send(const mavlink_message_t& message) const {
        std::uint8_t buffer[MAVLINK_MAX_PACKET_LEN];
        const auto length = mavlink_msg_to_send_buffer(buffer, &message);
        return ::sendto(socket_fd_, buffer, length, 0,
                        reinterpret_cast<const sockaddr*>(&target_), sizeof(target_)) == static_cast<ssize_t>(length);
    }

    bool send_corrupt(const mavlink_message_t& message) const {
        std::uint8_t buffer[MAVLINK_MAX_PACKET_LEN];
        const auto length = mavlink_msg_to_send_buffer(buffer, &message);
        if (length == 0) return false;
        buffer[length - 1] ^= 0xFF;
        return ::sendto(socket_fd_, buffer, length, 0,
                        reinterpret_cast<const sockaddr*>(&target_), sizeof(target_)) == static_cast<ssize_t>(length);
    }

private:
    int socket_fd_;
    sockaddr_in target_{};
};

mavlink_message_t heartbeat_packet(
    std::uint8_t system_id = 1,
    std::uint8_t component_id = 1,
    std::uint8_t vehicle_type = MAV_TYPE_QUADROTOR,
    std::uint8_t autopilot = MAV_AUTOPILOT_ARDUPILOTMEGA,
    std::uint32_t custom_mode = 4,
    bool armed = false
) {
    mavlink_message_t message{};
    const auto base_mode = static_cast<std::uint8_t>(MAV_MODE_FLAG_CUSTOM_MODE_ENABLED |
        (armed ? MAV_MODE_FLAG_SAFETY_ARMED : 0));
    mavlink_msg_heartbeat_pack(system_id, component_id, &message, vehicle_type, autopilot,
                               base_mode, custom_mode, MAV_STATE_ACTIVE);
    return message;
}

mavlink_message_t global_position_packet(
    std::uint8_t system_id = 1,
    std::uint8_t component_id = 1,
    std::int32_t latitude = 377749000,
    std::int32_t longitude = -1224194000,
    std::uint16_t heading = 12345,
    std::int16_t velocity_north = 0,
    std::int16_t velocity_east = 0,
    std::int16_t velocity_down = 0,
    std::int32_t altitude_mm = 123000
) {
    mavlink_message_t message{};
    mavlink_msg_global_position_int_pack(system_id, component_id, &message, 1000,
                                         latitude, longitude, altitude_mm, 45000,
                                         velocity_north, velocity_east, velocity_down, heading);
    return message;
}

mavlink_message_t gps_raw_int_packet(
    std::uint8_t system_id = 1,
    std::uint8_t fix_type = 3,
    std::int32_t latitude = 377749000,
    std::int32_t longitude = -1224194000,
    std::int32_t altitude_mm = 123000
) {
    mavlink_message_t message{};
    mavlink_msg_gps_raw_int_pack(
        system_id, 1, &message, 1000000, fix_type, latitude, longitude,
        altitude_mm, 100, 100, 0, 0, 10, altitude_mm, 0, 0, 0, 0, 0);
    return message;
}

mavlink_message_t home_position_packet(
    std::uint8_t system_id = 1,
    std::int32_t latitude = 377749000,
    std::int32_t longitude = -1224194000,
    std::int32_t altitude_mm = 123000,
    std::uint8_t component_id = 1
) {
    mavlink_message_t message{};
    constexpr float orientation[4]{1.0F, 0.0F, 0.0F, 0.0F};
    mavlink_msg_home_position_pack(
        system_id, component_id, &message, latitude, longitude, altitude_mm, 0.0F, 0.0F,
        0.0F, orientation, 0.0F, 0.0F, 0.0F, 1000000);
    return message;
}

mavlink_message_t estimator_status_packet(
    std::uint8_t system_id = 1,
    std::uint16_t flags = static_cast<std::uint16_t>(
        ESTIMATOR_ATTITUDE | ESTIMATOR_VELOCITY_HORIZ |
        ESTIMATOR_VELOCITY_VERT | ESTIMATOR_POS_HORIZ_ABS |
        ESTIMATOR_POS_VERT_ABS),
    std::uint8_t component_id = 1,
    float velocity_ratio = 0.1F
) {
    mavlink_message_t message{};
    mavlink_msg_estimator_status_pack(
        system_id, component_id, &message, 1000000, flags,
        velocity_ratio, 0.1F, 0.1F,
        0.1F, 0.1F, 0.1F, 0.5F, 0.5F);
    return message;
}

mavlink_message_t ekf_status_report_packet(
    std::uint8_t system_id = 1,
    std::uint16_t flags = static_cast<std::uint16_t>(
        EKF_ATTITUDE | EKF_VELOCITY_HORIZ | EKF_VELOCITY_VERT |
        EKF_POS_HORIZ_ABS | EKF_POS_VERT_ABS),
    std::uint8_t component_id = 1,
    float velocity_variance = 0.1F
) {
    mavlink_message_t message{};
    mavlink_msg_ekf_status_report_pack(
        system_id, component_id, &message, flags, velocity_variance,
        0.1F, 0.1F, 0.1F, 0.1F, 0.1F);
    return message;
}

mavlink_message_t altitude_packet(
    std::uint8_t system_id = 1,
    std::uint8_t component_id = 1,
    float amsl = 123.0F,
    float relative = 45.0F,
    float terrain = std::numeric_limits<float>::quiet_NaN()
) {
    mavlink_message_t message{};
    mavlink_msg_altitude_pack(system_id, component_id, &message, 1000000,
                              amsl, amsl, 123.0F, relative,
                              terrain,
                              std::numeric_limits<float>::quiet_NaN());
    return message;
}

mavlink_message_t attitude_packet(
    std::uint8_t system_id = 1,
    std::uint8_t component_id = 1,
    float roll = 0.1F,
    float pitch = -0.2F
) {
    mavlink_message_t message{};
    mavlink_msg_attitude_pack(system_id, component_id, &message, 1000,
                              roll, pitch, 0.3F, 0.0F, 0.0F, 0.0F);
    return message;
}

mavlink_message_t vfr_hud_packet(
    std::uint8_t system_id = 1,
    std::uint8_t component_id = 1,
    float airspeed = 12.5F,
    float groundspeed = 99.0F
) {
    mavlink_message_t message{};
    mavlink_msg_vfr_hud_pack(system_id, component_id, &message, airspeed,
                             groundspeed, 90, 0, 123.0F, 0.0F);
    return message;
}

mavlink_message_t sys_status_packet(
    std::uint8_t system_id = 1,
    std::uint8_t component_id = 1,
    std::int8_t battery_remaining = 73
) {
    mavlink_message_t message{};
    mavlink_sys_status_t status{};
    status.voltage_battery = 12000;
    status.current_battery = 100;
    status.battery_remaining = battery_remaining;
    mavlink_msg_sys_status_encode(system_id, component_id, &message, &status);
    return message;
}

mavlink_message_t gps_raw_yaw_packet(
    std::uint8_t system_id = 1,
    std::uint8_t component_id = 1,
    std::uint16_t yaw = 12345
) {
    mavlink_message_t message{};
    mavlink_msg_gps_raw_int_pack(system_id, component_id, &message, 1000000,
                                 3, 377749000, -1224194000, 123000, 100, 100,
                                 500, 12345, 10, 123000, 1000, 1000,
                                 100, 100, yaw);
    return message;
}

mavlink_message_t gps2_raw_yaw_packet(
    std::uint8_t system_id = 1,
    std::uint8_t component_id = 1,
    std::uint16_t yaw = 12345
) {
    mavlink_message_t message{};
    mavlink_msg_gps2_raw_pack(
        system_id, component_id, &message, 1000000, 3, 377749000,
        -1224194000, 123000, 100, 100, 500, 12345, 10, 0, 0, yaw,
        123000, 1000, 1000, 100, 100);
    return message;
}

bool wait_until(const std::function<bool()>& predicate, std::chrono::milliseconds timeout = std::chrono::milliseconds(500)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return predicate();
}

class MissionSitlPeer {
public:
    MissionSitlPeer(std::uint16_t client_port, std::uint8_t system_id = 1,
                    bool armed = false, bool acknowledge = true,
                    bool mismatch_readback = false, bool respond_to_upload = true,
                    std::uint32_t custom_mode = 4,
                    bool normalize_global_frame = false,
                    bool adjust_first_item_home = false,
                    bool mismatch_readback_coordinate = false,
                    bool mismatch_readback_heading = false,
                    bool respond_to_readback = true,
                    bool reject_readback = false,
                    std::uint8_t mission_ack_result = MAV_MISSION_ACCEPTED,
                    bool zero_coordinate_readback = false)
        : client_port_(client_port), system_id_(system_id), armed_(armed),
          acknowledge_(acknowledge), mismatch_readback_(mismatch_readback),
          respond_to_upload_(respond_to_upload), custom_mode_(custom_mode),
          normalize_global_frame_(normalize_global_frame),
          adjust_first_item_home_(adjust_first_item_home),
          mismatch_readback_coordinate_(mismatch_readback_coordinate),
          mismatch_readback_heading_(mismatch_readback_heading),
          respond_to_readback_(respond_to_readback),
          reject_readback_(reject_readback), mission_ack_result_(mission_ack_result),
          zero_coordinate_readback_(zero_coordinate_readback),
          socket_fd_(::socket(AF_INET, SOCK_DGRAM, 0)) {
        if (socket_fd_ < 0) return;
        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        local.sin_port = 0;
        if (::bind(socket_fd_, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0) {
            ::close(socket_fd_);
            socket_fd_ = -1;
            return;
        }
        socklen_t local_length = sizeof(local);
        if (::getsockname(socket_fd_, reinterpret_cast<sockaddr*>(&local), &local_length) != 0) {
            ::close(socket_fd_);
            socket_fd_ = -1;
            return;
        }
        port_ = ntohs(local.sin_port);
        client_.sin_family = AF_INET;
        client_.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        client_.sin_port = htons(client_port_);
        worker_ = std::thread(&MissionSitlPeer::run, this);
    }

    ~MissionSitlPeer() {
        stopping_ = true;
        if (worker_.joinable()) worker_.join();
        if (socket_fd_ >= 0) ::close(socket_fd_);
    }

    bool valid() const { return socket_fd_ >= 0 && port_ != 0; }
    std::uint16_t port() const { return port_; }
    unsigned mission_count_messages() const { return mission_count_messages_.load(); }
    unsigned mission_list_requests() const { return mission_list_requests_.load(); }
    unsigned mission_item_requests() const { return mission_item_requests_.load(); }
    unsigned prohibited_command_messages() const { return prohibited_command_messages_.load(); }
    std::vector<mavlink_mission_item_int_t> stored_mission_items() {
        std::lock_guard lock(mission_mutex_);
        return mission_items_;
    }

    void set_stored_mission(std::vector<mavlink_mission_item_int_t> items) {
        std::lock_guard lock(mission_mutex_);
        mission_items_ = std::move(items);
    }

    void set_upload_request_mission_type(int mission_type) {
        upload_request_mission_type_ = mission_type;
    }

    void set_legacy_upload_request(bool enabled) {
        legacy_upload_request_ = enabled;
    }

    void set_upload_request_sequence(int sequence) {
        upload_request_sequence_ = sequence;
    }

    void set_duplicate_upload_request_before_next(bool enabled) {
        duplicate_upload_request_before_next_ = enabled;
    }

    void set_mission_ack_type(int mission_type) {
        mission_ack_type_ = mission_type;
    }

    void set_readback_count_type(int mission_type) {
        readback_count_type_ = mission_type;
    }

    void set_readback_item_type(int mission_type) {
        readback_item_type_ = mission_type;
    }

    void set_readback_item_sequence(int sequence) {
        readback_item_sequence_ = sequence;
    }

    void set_duplicate_previous_readback_before_next_item(bool enabled) {
        duplicate_previous_readback_before_next_item_ = enabled;
    }

    void set_stale_readback_item_before_count(bool enabled) {
        stale_readback_item_before_count_ = enabled;
    }

    void delay_first_seq0_response_until_next_request() {
        delay_first_seq0_response_ = true;
    }

    void set_readback_item_source(std::uint8_t system_id, std::uint8_t component_id) {
        readback_item_source_system_ = system_id;
        readback_item_source_component_ = component_id;
    }

    void publish_telemetry(
        bool include_gps = true,
        bool include_home = true,
        bool include_estimator = true,
        std::uint8_t gps_fix_type = 3,
        bool use_ekf_status_report = false
    ) const {
        home_position_available_.store(include_home);
        home_position_latitude_ = 377749000;
        home_position_longitude_ = -1224194000;
        home_position_altitude_mm_ = 123000;
        publish_heartbeat_only();
        send_packet(global_position_packet(system_id_));
        send_packet(altitude_packet(system_id_));
        if (include_gps) send_packet(gps_raw_int_packet(system_id_, gps_fix_type));
        if (include_home) send_packet(home_position_packet(system_id_));
        if (include_estimator) {
            send_packet(use_ekf_status_report
                ? ekf_status_report_packet(system_id_)
                : estimator_status_packet(system_id_));
        }
    }

    void publish_position(std::int32_t latitude, std::int32_t longitude,
                          std::int32_t altitude_mm = 123000) const {
        send_packet(global_position_packet(
            system_id_, 1, latitude, longitude, 12345, 0, 0, 0, altitude_mm));
    }

    void publish_gps(std::uint8_t fix_type, std::int32_t latitude,
                     std::int32_t longitude, std::int32_t altitude_mm = 123000) const {
        send_packet(gps_raw_int_packet(
            system_id_, fix_type, latitude, longitude, altitude_mm));
    }

    void publish_home(std::int32_t latitude, std::int32_t longitude,
                      std::int32_t altitude_mm = 123000) const {
        home_position_available_.store(true);
        home_position_latitude_ = latitude;
        home_position_longitude_ = longitude;
        home_position_altitude_mm_ = altitude_mm;
        send_packet(home_position_packet(
            system_id_, latitude, longitude, altitude_mm));
    }

    void publish_home_from_identity(
        std::uint8_t system_id, std::uint8_t component_id,
        std::int32_t latitude, std::int32_t longitude,
        std::int32_t altitude_mm = 123000) const {
        send_packet(home_position_packet(
            system_id, latitude, longitude, altitude_mm, component_id));
    }

    void publish_estimator_status(std::uint16_t flags) const {
        send_packet(estimator_status_packet(system_id_, flags));
    }

    void publish_estimator_status_from(
        std::uint8_t system_id, std::uint8_t component_id = 1) const {
        send_packet(estimator_status_packet(
            system_id, static_cast<std::uint16_t>(
                ESTIMATOR_ATTITUDE | ESTIMATOR_VELOCITY_HORIZ |
                ESTIMATOR_VELOCITY_VERT | ESTIMATOR_POS_HORIZ_ABS |
                ESTIMATOR_POS_VERT_ABS), component_id));
    }

    void publish_ekf_status(std::uint16_t flags) const {
        send_packet(ekf_status_report_packet(system_id_, flags));
    }

    void publish_ekf_status_from(
        std::uint8_t system_id, std::uint8_t component_id = 1) const {
        send_packet(ekf_status_report_packet(
            system_id, static_cast<std::uint16_t>(
                EKF_ATTITUDE | EKF_VELOCITY_HORIZ | EKF_VELOCITY_VERT |
                EKF_POS_HORIZ_ABS | EKF_POS_VERT_ABS), component_id));
    }

    void publish_malformed_ekf_status() const {
        send_packet(ekf_status_report_packet(
            system_id_, static_cast<std::uint16_t>(
                EKF_ATTITUDE | EKF_VELOCITY_HORIZ | EKF_VELOCITY_VERT |
                EKF_POS_HORIZ_ABS | EKF_POS_VERT_ABS), 1,
            std::numeric_limits<float>::quiet_NaN()));
    }

    void set_interval_ack_result(std::uint8_t result) {
        interval_ack_result_ = result;
    }

    void acknowledge_home_request_without_telemetry() {
        home_request_ack_without_telemetry_ = true;
    }

    void set_home_request_ack_result(std::uint8_t result) {
        home_request_ack_result_ = result;
    }

    unsigned estimator_interval_requests() const {
        return estimator_interval_requests_.load();
    }

    std::uint32_t last_estimator_interval_message_id() const {
        return last_estimator_interval_message_id_.load();
    }

    void enable_telemetry_streaming(bool include_estimator = true,
                                   bool use_ekf_status_report = false) {
        stream_estimator_ = include_estimator;
        stream_ekf_status_report_ = use_ekf_status_report;
        telemetry_streaming_ = true;
    }

    void publish_heartbeat_only() const {
        send_packet(heartbeat_packet(system_id_, 1, MAV_TYPE_QUADROTOR,
                                     MAV_AUTOPILOT_ARDUPILOTMEGA, custom_mode_, armed_));
    }

    void publish_heartbeat_with_identity(
        std::uint8_t system_id, std::uint8_t component_id) const {
        send_packet(heartbeat_packet(system_id, component_id, MAV_TYPE_QUADROTOR,
                                     MAV_AUTOPILOT_ARDUPILOTMEGA, custom_mode_, armed_));
    }

private:
    void send_packet(const mavlink_message_t& message) const {
        std::uint8_t packet[MAVLINK_MAX_PACKET_LEN]{};
        const auto length = mavlink_msg_to_send_buffer(packet, &message);
        ::sendto(socket_fd_, packet, length, 0,
                 reinterpret_cast<const sockaddr*>(&client_), sizeof(client_));
    }

    void reply_request(std::uint16_t sequence) {
        mavlink_message_t response{};
        const auto mission_type = upload_request_mission_type_ < 0
            ? static_cast<std::uint8_t>(MAV_MISSION_TYPE_MISSION)
            : static_cast<std::uint8_t>(upload_request_mission_type_.load());
        if (legacy_upload_request_) {
            mavlink_msg_mission_request_pack(
                system_id_, 1, &response, 255, 190, sequence, mission_type);
        } else {
            mavlink_msg_mission_request_int_pack(
                system_id_, 1, &response, 255, 190, sequence, mission_type);
        }
        send_packet(response);
    }

    void send_readback_item(const mavlink_mission_item_int_t& item) {
        mavlink_message_t response{};
        const auto source_system = readback_item_source_system_ < 0
            ? system_id_
            : static_cast<std::uint8_t>(readback_item_source_system_.load());
        const auto source_component = readback_item_source_component_ < 0
            ? static_cast<std::uint8_t>(1)
            : static_cast<std::uint8_t>(readback_item_source_component_.load());
        mavlink_msg_mission_item_int_pack(
            source_system, source_component, &response, 255, 190, item.seq, item.frame,
            item.command, item.current, item.autocontinue, item.param1,
            item.param2, item.param3, item.param4, item.x, item.y, item.z,
            readback_item_type_ < 0
                ? item.mission_type
                : static_cast<std::uint8_t>(readback_item_type_));
        send_packet(response);
    }

    void run() {
        mavlink_message_t parser_message{};
        mavlink_status_t parser_status{};
        std::uint8_t buffer[4096]{};
        auto last_telemetry_sent = std::chrono::steady_clock::now();
        while (!stopping_) {
            pollfd descriptor{socket_fd_, POLLIN, 0};
            if (::poll(&descriptor, 1, 25) <= 0) {
                if (telemetry_streaming_ &&
                    std::chrono::steady_clock::now() - last_telemetry_sent >=
                        std::chrono::milliseconds(25)) {
                    publish_telemetry(true, true, stream_estimator_, 3,
                                      stream_ekf_status_report_);
                    last_telemetry_sent = std::chrono::steady_clock::now();
                }
                continue;
            }
            sockaddr_in source{};
            socklen_t source_length = sizeof(source);
            const auto received = ::recvfrom(
                socket_fd_, buffer, sizeof(buffer), MSG_DONTWAIT,
                reinterpret_cast<sockaddr*>(&source), &source_length);
            if (received <= 0) continue;
            for (ssize_t index = 0; index < received; ++index) {
                mavlink_message_t message{};
                mavlink_status_t status{};
                if (mavlink_frame_char_buffer(
                        &parser_message, &parser_status, buffer[index],
                        &message, &status) != MAVLINK_FRAMING_OK) {
                    continue;
                }
                if (message.msgid == MAVLINK_MSG_ID_MISSION_COUNT) {
                    mavlink_mission_count_t count{};
                    mavlink_msg_mission_count_decode(&message, &count);
                    mission_count_messages_++;
                    if (!respond_to_upload_) continue;
                    {
                        std::lock_guard lock(mission_mutex_);
                        mission_items_.assign(count.count, {});
                        if (!mission_items_.empty()) {
                            auto& home = mission_items_.front();
                            home.seq = 0;
                            home.frame = MAV_FRAME_GLOBAL;
                            home.command = MAV_CMD_NAV_WAYPOINT;
                            home.autocontinue = 1;
                            home.x = home_position_latitude_.load();
                            home.y = home_position_longitude_.load();
                            home.z = static_cast<float>(
                                home_position_altitude_mm_.load() / 1000.0);
                            home.mission_type = MAV_MISSION_TYPE_MISSION;
                        }
                    }
                    if (count.count > 0) {
                        reply_request(upload_request_sequence_ < 0
                            ? 0
                            : static_cast<std::uint16_t>(upload_request_sequence_.load()));
                    }
                } else if (message.msgid == MAVLINK_MSG_ID_MISSION_ITEM_INT) {
                    mavlink_mission_item_int_t item{};
                    mavlink_msg_mission_item_int_decode(&message, &item);
                    bool final_item = false;
                    std::size_t count = 0;
                    {
                        std::lock_guard lock(mission_mutex_);
                        if (item.seq > 0 &&
                            static_cast<std::size_t>(item.seq) < mission_items_.size()) {
                            mission_items_[item.seq] = item;
                        }
                        count = mission_items_.size();
                        final_item = count > 0 &&
                                     static_cast<std::size_t>(item.seq) + 1 == count;
                    }
                    if (!final_item) {
                        if (item.seq == 0 && duplicate_upload_request_before_next_) {
                            reply_request(0);
                        }
                        reply_request(static_cast<std::uint16_t>(item.seq + 1));
                    } else if (acknowledge_) {
                        mavlink_message_t ack{};
                        mavlink_msg_mission_ack_pack(
                            system_id_, 1, &ack, 255, 190,
                            mission_ack_result_,
                            mission_ack_type_ < 0
                                ? static_cast<std::uint8_t>(MAV_MISSION_TYPE_MISSION)
                                : static_cast<std::uint8_t>(mission_ack_type_));
                        send_packet(ack);
                    }
                } else if (message.msgid == MAVLINK_MSG_ID_MISSION_REQUEST_LIST) {
                    mission_list_requests_++;
                    if (!respond_to_readback_) continue;
                    if (reject_readback_) {
                        mavlink_message_t ack{};
                        mavlink_msg_mission_ack_pack(
                            system_id_, 1, &ack, 255, 190,
                            MAV_MISSION_DENIED,
                            mission_ack_type_ < 0
                                ? static_cast<std::uint8_t>(MAV_MISSION_TYPE_MISSION)
                                : static_cast<std::uint8_t>(mission_ack_type_));
                        send_packet(ack);
                        continue;
                    }
                    std::size_t count = 0;
                    std::optional<mavlink_mission_item_int_t> stale_item;
                    {
                        std::lock_guard lock(mission_mutex_);
                        count = mission_items_.size();
                        if (stale_readback_item_before_count_ && !mission_items_.empty()) {
                            stale_item = mission_items_.front();
                        }
                    }
                    if (stale_item) {
                        stale_item->seq = 0;
                        stale_item->x = 0;
                        stale_item->y = 0;
                        stale_item->z = 0.0F;
                        send_readback_item(*stale_item);
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    }
                    mavlink_message_t count_response{};
                    mavlink_msg_mission_count_pack(
                        system_id_, 1, &count_response, 255, 190,
                        static_cast<std::uint16_t>(count),
                        readback_count_type_ < 0
                            ? static_cast<std::uint8_t>(MAV_MISSION_TYPE_MISSION)
                            : static_cast<std::uint8_t>(readback_count_type_));
                    send_packet(count_response);
                } else if (message.msgid == MAVLINK_MSG_ID_MISSION_REQUEST_INT) {
                    mavlink_mission_request_int_t request{};
                    mavlink_msg_mission_request_int_decode(&message, &request);
                    mission_item_requests_++;
                    if (!respond_to_readback_) continue;
                    std::optional<mavlink_mission_item_int_t> item;
                    {
                        std::lock_guard lock(mission_mutex_);
                        if (request.seq < mission_items_.size()) item = mission_items_[request.seq];
                    }
                    if (request.seq == 0 && item &&
                        delay_first_seq0_response_.exchange(false)) {
                        cached_first_readback_item_ = *item;
                        delayed_first_seq0_response_pending_ = true;
                        continue;
                    }
                    if (request.seq == 0 &&
                        delayed_first_seq0_response_pending_.exchange(false)) {
                        std::optional<mavlink_mission_item_int_t> cached_item;
                        {
                            std::lock_guard lock(mission_mutex_);
                            cached_item = cached_first_readback_item_;
                        }
                        if (cached_item) send_readback_item(*cached_item);
                        continue;
                    }
                    if (item) {
                        if (request.seq > 0 && mismatch_readback_) item->z += 1.0F;
                        if (request.seq > 0 && mismatch_readback_coordinate_) item->x += 200;
                        if (request.seq > 0 && mismatch_readback_heading_) item->param4 += 10.0F;
                        if (normalize_global_frame_) item->frame = MAV_FRAME_GLOBAL;
                        if (zero_coordinate_readback_ && request.seq == 0) {
                            item->frame = MAV_FRAME_GLOBAL;
                            item->x = 0;
                            item->y = 0;
                            item->z = 0.0F;
                        }
                        if (adjust_first_item_home_ && request.seq == 0) {
                            item->x += 1;
                            item->y -= 20;
                        }
                        if (readback_item_sequence_ >= 0) {
                            item->seq = static_cast<std::uint16_t>(readback_item_sequence_);
                        }
                        if (request.seq > 0 &&
                            duplicate_previous_readback_before_next_item_ &&
                            last_readback_item_) {
                            send_readback_item(*last_readback_item_);
                        }
                        last_readback_item_ = *item;
                        if (request.seq == 0) cached_first_readback_item_ = *item;
                        send_readback_item(*item);
                    }
                } else if (message.msgid == MAVLINK_MSG_ID_COMMAND_LONG) {
                    mavlink_command_long_t command{};
                    mavlink_msg_command_long_decode(&message, &command);
                    const auto requested_message_id =
                        static_cast<std::uint32_t>(command.param1);
                    const bool supported_interval_request =
                        requested_message_id == MAVLINK_MSG_ID_EKF_STATUS_REPORT ||
                        requested_message_id == MAVLINK_MSG_ID_GPS_RAW_INT ||
                        requested_message_id == MAVLINK_MSG_ID_GPS2_RAW ||
                        requested_message_id == MAVLINK_MSG_ID_GLOBAL_POSITION_INT ||
                        requested_message_id == MAVLINK_MSG_ID_HOME_POSITION;
                    if (command.command == MAV_CMD_GET_HOME_POSITION) {
                        const auto configured_result =
                            home_request_ack_result_.load();
                        const auto result = configured_result >= 0
                            ? static_cast<std::uint8_t>(configured_result)
                            : (home_request_ack_without_telemetry_.load() ||
                               home_position_available_.load()
                                ? MAV_RESULT_ACCEPTED : MAV_RESULT_FAILED);
                        mavlink_message_t acknowledgement{};
                        mavlink_msg_command_ack_pack(
                            system_id_, 1, &acknowledgement,
                            MAV_CMD_GET_HOME_POSITION, result,
                            100, 0, 255, 190);
                        send_packet(acknowledgement);
                        if (home_position_available_.load() &&
                            !home_request_ack_without_telemetry_.load()) {
                            send_packet(home_position_packet(
                                system_id_, home_position_latitude_.load(),
                                home_position_longitude_.load(),
                                home_position_altitude_mm_.load()));
                        }
                    } else if (command.command == MAV_CMD_SET_MESSAGE_INTERVAL &&
                        supported_interval_request) {
                        if (requested_message_id == MAVLINK_MSG_ID_EKF_STATUS_REPORT) {
                            estimator_interval_requests_++;
                            last_estimator_interval_message_id_ =
                                requested_message_id;
                        }
                        mavlink_message_t acknowledgement{};
                        mavlink_msg_command_ack_pack(
                            system_id_, 1, &acknowledgement,
                            MAV_CMD_SET_MESSAGE_INTERVAL, interval_ack_result_,
                            100, 0, 255, 190);
                        send_packet(acknowledgement);
                    } else {
                        prohibited_command_messages_++;
                    }
                } else if (message.msgid == MAVLINK_MSG_ID_COMMAND_INT ||
                           message.msgid == MAVLINK_MSG_ID_SET_MODE ||
                           message.msgid == MAVLINK_MSG_ID_SET_POSITION_TARGET_GLOBAL_INT ||
                           message.msgid == MAVLINK_MSG_ID_SET_POSITION_TARGET_LOCAL_NED ||
                           message.msgid == MAVLINK_MSG_ID_MANUAL_CONTROL) {
                    prohibited_command_messages_++;
                }
            }
        }
    }

    std::uint16_t client_port_;
    std::uint8_t system_id_;
    bool armed_;
    bool acknowledge_;
    bool mismatch_readback_;
    bool respond_to_upload_;
    std::uint32_t custom_mode_;
    bool normalize_global_frame_;
    bool adjust_first_item_home_;
    bool mismatch_readback_coordinate_;
    bool mismatch_readback_heading_;
    bool respond_to_readback_;
    bool reject_readback_;
    std::uint8_t mission_ack_result_;
    bool zero_coordinate_readback_;
    mutable std::atomic<bool> home_position_available_{false};
    std::atomic<bool> home_request_ack_without_telemetry_{false};
    std::atomic<int> home_request_ack_result_{-1};
    mutable std::atomic<std::int32_t> home_position_latitude_{377749000};
    mutable std::atomic<std::int32_t> home_position_longitude_{-1224194000};
    mutable std::atomic<std::int32_t> home_position_altitude_mm_{123000};
    std::atomic<int> upload_request_mission_type_{-1};
    std::atomic<bool> legacy_upload_request_{false};
    std::atomic<int> upload_request_sequence_{-1};
    std::atomic<bool> duplicate_upload_request_before_next_{false};
    std::atomic<int> mission_ack_type_{-1};
    std::atomic<int> readback_count_type_{-1};
    std::atomic<int> readback_item_type_{-1};
    std::atomic<int> readback_item_sequence_{-1};
    std::atomic<bool> duplicate_previous_readback_before_next_item_{false};
    std::atomic<bool> stale_readback_item_before_count_{false};
    std::atomic<bool> delay_first_seq0_response_{false};
    std::atomic<bool> delayed_first_seq0_response_pending_{false};
    std::atomic<int> readback_item_source_system_{-1};
    std::atomic<int> readback_item_source_component_{-1};
    std::optional<mavlink_mission_item_int_t> cached_first_readback_item_;
    std::optional<mavlink_mission_item_int_t> last_readback_item_;
    int socket_fd_ = -1;
    std::uint16_t port_ = 0;
    sockaddr_in client_{};
    std::atomic<bool> stopping_{false};
    std::atomic<bool> telemetry_streaming_{false};
    std::atomic<bool> stream_estimator_{true};
    std::atomic<bool> stream_ekf_status_report_{false};
    std::atomic<unsigned> mission_count_messages_{0};
    std::atomic<unsigned> estimator_interval_requests_{0};
    std::atomic<std::uint32_t> last_estimator_interval_message_id_{0};
    std::atomic<std::uint8_t> interval_ack_result_{MAV_RESULT_ACCEPTED};
    std::atomic<unsigned> mission_list_requests_{0};
    std::atomic<unsigned> mission_item_requests_{0};
    std::atomic<unsigned> prohibited_command_messages_{0};
    std::mutex mission_mutex_;
    std::vector<mavlink_mission_item_int_t> mission_items_;
    std::thread worker_;
};

TrajectoryCommandSequence make_amsl_upload_sequence() {
    auto sequence = make_valid_sequence("upload-cmd", "upload-seq", 1000, 100000);
    for (auto& point : sequence.points) {
        point.altitude_reference = AltitudeReferenceFrame::AMSL;
        point.altitude = 123.0 + point.time_from_start_s;
    }
    return sequence;
}

TrajectoryCommandSequence make_prd25_mismatch_sequence() {
    auto sequence = make_valid_sequence(
        "prd25-zero-readback", "prd25-zero-readback-sequence", 1000, 100000);
    sequence.points.clear();
    const auto make_point = [](double latitude, double longitude, double altitude,
                               Velocity velocity, std::int64_t time_from_start_s) {
        TrajectoryPointCommand point;
        point.position = {latitude, longitude};
        point.altitude = altitude;
        point.altitude_reference = AltitudeReferenceFrame::AMSL;
        point.velocity = velocity;
        point.heading = 0.0;
        point.time_from_start_s = time_from_start_s;
        return point;
    };
    sequence.points = {
        make_point(37.0, -122.0000022, 100.09, {0.0, 0.0, 0.045}, 0),
        make_point(37.00005, -121.9999511, 100.045, {6.339, 7.734, 0.045}, 1),
        make_point(37.0001, -121.9999, 100.0, {0.0, 0.0, 0.0}, 2),
    };
    sequence.velocity_frame.origin_latitude = 37.0;
    sequence.velocity_frame.origin_longitude = -122.0000022;
    return sequence;
}

std::vector<mavlink_mission_item_int_t> expected_mission_items(
    const TrajectoryCommandSequence& sequence) {
    std::vector<mavlink_mission_item_int_t> items;
    mavlink_mission_item_int_t home{};
    home.seq = 0;
    home.frame = MAV_FRAME_GLOBAL;
    home.command = MAV_CMD_NAV_WAYPOINT;
    home.autocontinue = 1;
    home.x = 377749000;
    home.y = -1224194000;
    home.z = 123.0F;
    home.mission_type = MAV_MISSION_TYPE_MISSION;
    items.push_back(home);
    for (std::size_t index = 0; index < sequence.points.size(); ++index) {
        const auto& point = sequence.points[index];
        mavlink_mission_item_int_t item{};
        item.seq = static_cast<std::uint16_t>(index + 1);
        item.frame = MAV_FRAME_GLOBAL_INT;
        item.command = MAV_CMD_NAV_WAYPOINT;
        item.current = 0;
        item.autocontinue = 1;
        item.x = static_cast<std::int32_t>(std::llround(point.position.latitude * 1.0e7));
        item.y = static_cast<std::int32_t>(std::llround(point.position.longitude * 1.0e7));
        item.z = static_cast<float>(point.altitude);
        item.param4 = static_cast<float>(point.heading);
        item.mission_type = MAV_MISSION_TYPE_MISSION;
        items.push_back(item);
    }
    return items;
}

ArduPilotAdapterConfig mission_upload_config(
    std::uint16_t local_port, std::uint16_t target_port) {
    auto config = mavlink_config(local_port);
    config.mission_target_host = "127.0.0.1";
    config.mission_target_port = target_port;
    config.mission_protocol_timeout_ms = 250;
    config.mission_readiness_window_ms = 25;
    return config;
}

} // namespace

TEST(ArduPilotAdapterTests, ConnectAndDisconnectCycle) {
    ArduPilotAdapter adapter;
    const auto connect_result = adapter.connect();
    ASSERT_TRUE(connect_result.connected);
    EXPECT_FALSE(connect_result.error.has_value());

    const auto disconnect_result = adapter.disconnect();
    ASSERT_TRUE(disconnect_result.disconnected);
    EXPECT_FALSE(disconnect_result.error.has_value());
}

TEST(ArduPilotAdapterTests, InvalidTcsIsRejectedBeforeSubmission) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);

    auto invalid = make_valid_sequence();
    invalid.contract_version = "1.0";
    const auto prepare_result = adapter.prepare(invalid, 1000);
    EXPECT_FALSE(prepare_result.prepared);
    ASSERT_TRUE(prepare_result.error.has_value());
    EXPECT_EQ(prepare_result.error->code, cfr_validator::layer4::AdapterErrorCode::UNSUPPORTED_VERSION);
}

TEST(ArduPilotAdapterTests, UnsupportedIntentIsRejected) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);

    auto unsupported = make_valid_sequence("cmd-unsupported", "seq-unsupported");
    unsupported.intent = "FORMATION_CHANGE";
    unsupported.parameters = json{{"formation", {{"type", "WEDGE"}}}};
    const auto prepare_result = adapter.prepare(unsupported, 1000);
    EXPECT_FALSE(prepare_result.prepared);
    ASSERT_TRUE(prepare_result.error.has_value());
    EXPECT_EQ(prepare_result.error->code, cfr_validator::layer4::AdapterErrorCode::UNSUPPORTED_CAPABILITY);
}

TEST(ArduPilotAdapterTests, ContractValidationPrecedesDisconnectedState) {
    ArduPilotAdapter adapter;
    auto invalid_version = make_valid_sequence();
    invalid_version.contract_version = "1.0";
    const auto invalid_result = adapter.prepare(invalid_version, 1000);
    ASSERT_TRUE(invalid_result.error.has_value());
    EXPECT_EQ(invalid_result.error->code, layer4::AdapterErrorCode::UNSUPPORTED_VERSION);

    auto invalid_generation = make_valid_sequence("cmd-invalid-generation", "seq-invalid-generation");
    invalid_generation.generation_status = GenerationStatus::GENERATION_FAILED;
    const auto generation_result = adapter.prepare(invalid_generation, 1000);
    ASSERT_TRUE(generation_result.error.has_value());
    EXPECT_EQ(generation_result.error->code, layer4::AdapterErrorCode::INVALID_TCS);

    const auto valid_result = adapter.prepare(make_valid_sequence(), 1000);
    ASSERT_TRUE(valid_result.error.has_value());
    EXPECT_EQ(valid_result.error->code, layer4::AdapterErrorCode::CONNECTION_FAILED);
}

TEST(ArduPilotAdapterTests, SemanticValidationPrecedesExpiryAndExpiredTcsIsPreconditionFailure) {
    ArduPilotAdapter adapter;
    auto malformed_expired = make_valid_sequence("cmd-malformed-expired", "seq-malformed-expired", 1000, 2000);
    malformed_expired.parameters = json::object();
    const auto malformed_result = adapter.prepare(malformed_expired, 2000);
    ASSERT_TRUE(malformed_result.error.has_value());
    EXPECT_EQ(malformed_result.error->code, layer4::AdapterErrorCode::INVALID_TCS);

    const auto expired_result = adapter.prepare(make_valid_sequence("cmd-expired", "seq-expired", 1000, 2000), 2000);
    ASSERT_TRUE(expired_result.error.has_value());
    EXPECT_EQ(expired_result.error->code, layer4::AdapterErrorCode::PRECONDITION_FAILED);
    EXPECT_NE(expired_result.error->message.find("expired"), std::string::npos);
}

TEST(ArduPilotAdapterTests, UnsupportedIntentPrecedesUnavailableTelemetry) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);

    auto unsupported = make_valid_sequence("cmd-unsupported-no-heartbeat", "seq-unsupported-no-heartbeat");
    unsupported.intent = "FORMATION_CHANGE";
    unsupported.parameters = json{{"formation", {{"type", "WEDGE"}}}};
    const auto result = adapter.prepare(unsupported, 1000);
    ASSERT_TRUE(result.error.has_value());
    EXPECT_EQ(result.error->code, layer4::AdapterErrorCode::UNSUPPORTED_CAPABILITY);
    const auto execution = adapter.execute(unsupported, 1000);
    EXPECT_FALSE(execution.accepted);
    ASSERT_TRUE(execution.error.has_value());
    EXPECT_EQ(execution.error->code, layer4::AdapterErrorCode::UNSUPPORTED_CAPABILITY);
    transport->disconnect();
}

TEST(ArduPilotAdapterTests, ChangedConstraintsConflictForTheSameIdentity) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);
    auto original = make_valid_sequence("cmd-constraints", "seq-constraints");
    ASSERT_TRUE(adapter.prepare(original, 1000).prepared);

    auto changed = original;
    cfr_validator::ConstraintSpec constraint;
    constraint.constraint_id = "speed-limit";
    constraint.description = "Maximum speed";
    constraint.type = cfr_validator::ConstraintType::HARD;
    constraint.parameters = {
        {"kind", "MAX_SPEED"},
        {"operator", "LE"},
        {"operand", {{"value", 8.0}, {"unit", "MPS"}}}
    };
    changed.constraints.push_back(constraint);
    const auto conflict = adapter.prepare(changed, 1000);
    EXPECT_FALSE(conflict.prepared);
    ASSERT_TRUE(conflict.error.has_value());
    EXPECT_EQ(conflict.error->code, layer4::AdapterErrorCode::IDENTITY_CONFLICT);
}

TEST(ArduPilotAdapterTests, ExpiryBetweenPreparationAndExecutionRejectsWithoutSubmission) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);
    auto sequence = make_valid_sequence("cmd-expire-after-prepare", "seq-expire-after-prepare", 1000, 2000);
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);

    const auto execution = adapter.execute(sequence, 2000);
    EXPECT_FALSE(execution.accepted);
    EXPECT_TRUE(execution.execution_id.empty());
    EXPECT_EQ(execution.state, layer4::ExecutionState::REJECTED);
    ASSERT_TRUE(execution.error.has_value());
    EXPECT_EQ(execution.error->code, layer4::AdapterErrorCode::PRECONDITION_FAILED);
}

TEST(ArduPilotAdapterTests, PrepareAndExecuteFlowCreatesExecutionRecord) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence();
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(execution.accepted);
    EXPECT_EQ(execution.state, cfr_validator::layer4::ExecutionState::SUBMITTED);
    ASSERT_FALSE(execution.execution_id.empty());

    const auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, cfr_validator::layer4::ExecutionState::SUBMITTED);
}

TEST(ArduPilotAdapterTests, AcknowledgementDoesNotImplyCompletion) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence("cmd-ack", "seq-ack");
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(execution.accepted);
    EXPECT_TRUE(adapter.acknowledge_execution(execution.execution_id, 2000));

    const auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, cfr_validator::layer4::ExecutionState::ACKNOWLEDGED);
}

TEST(ArduPilotAdapterTests, SubmissionAloneCannotBeMarkedCompleted) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);
    const auto sequence = make_valid_sequence("cmd-no-early-complete", "seq-no-early-complete");
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(execution.accepted);
    ASSERT_EQ(execution.state, layer4::ExecutionState::SUBMITTED);

    EXPECT_FALSE(adapter.complete_execution(execution.execution_id, 2000));
    const auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, layer4::ExecutionState::SUBMITTED);
}

TEST(ArduPilotAdapterTests, CompletionAndCancellationFollowTheControllerContract) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence("cmd-complete", "seq-complete");
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(execution.accepted);
    EXPECT_TRUE(adapter.acknowledge_execution(execution.execution_id, 2000));
    EXPECT_TRUE(adapter.complete_execution(execution.execution_id, 3000));

    const auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, cfr_validator::layer4::ExecutionState::COMPLETED);
    const auto repeated_completed = adapter.execute(sequence, 3000);
    EXPECT_TRUE(repeated_completed.accepted);
    EXPECT_EQ(repeated_completed.execution_id, execution.execution_id);
    EXPECT_EQ(repeated_completed.state, cfr_validator::layer4::ExecutionState::COMPLETED);

    auto second = make_valid_sequence("cmd-cancel", "seq-cancel");
    ASSERT_TRUE(adapter.prepare(second, 1000).prepared);
    const auto second_execution = adapter.execute(second, 1000);
    ASSERT_TRUE(second_execution.accepted);
    const auto cancel_result = adapter.cancel(second_execution.execution_id);
    ASSERT_TRUE(cancel_result.confirmed);
    EXPECT_EQ(cancel_result.state, cfr_validator::layer4::ExecutionState::CANCELLED);
    const auto repeated_cancelled = adapter.execute(second, 3000);
    EXPECT_TRUE(repeated_cancelled.accepted);
    EXPECT_EQ(repeated_cancelled.execution_id, second_execution.execution_id);
    EXPECT_EQ(repeated_cancelled.state, cfr_validator::layer4::ExecutionState::CANCELLED);
}

TEST(ArduPilotAdapterTests, SequenceIdIsScopedByCommandId) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);
    auto first = make_valid_sequence("cmd-sequence-a", "shared-sequence");
    auto second = make_valid_sequence("cmd-sequence-b", "shared-sequence");
    ASSERT_TRUE(adapter.prepare(first, 1000).prepared);
    ASSERT_TRUE(adapter.prepare(second, 1000).prepared);
    const auto first_execution = adapter.execute(first, 1000);
    const auto second_execution = adapter.execute(second, 1000);
    EXPECT_TRUE(first_execution.accepted);
    EXPECT_TRUE(second_execution.accepted);
    EXPECT_NE(first_execution.execution_id, second_execution.execution_id);
}

TEST(ArduPilotAdapterTests, RepeatedCommandWithNewSequenceUsesCompoundIdentity) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);
    auto first = make_valid_sequence("cmd-new-sequence", "seq-first");
    auto regenerated = make_valid_sequence("cmd-new-sequence", "seq-regenerated");
    ASSERT_TRUE(adapter.prepare(first, 1000).prepared);
    ASSERT_TRUE(adapter.prepare(regenerated, 1000).prepared);
    const auto first_execution = adapter.execute(first, 1000);
    const auto regenerated_execution = adapter.execute(regenerated, 1000);
    ASSERT_TRUE(first_execution.accepted);
    ASSERT_TRUE(regenerated_execution.accepted);
    EXPECT_NE(first_execution.execution_id, regenerated_execution.execution_id);
}

TEST(ArduPilotAdapterTests, PreparedPayloadSnapshotRejectsCallerMutationAndExecutesSnapshot) {
    auto transport = std::make_shared<StatusProbeTransport>();
    transport->telemetry.connected = true;
    transport->telemetry.vehicle_identified = true;
    transport->telemetry.heartbeat_fresh = true;
    transport->telemetry.position_fresh = true;
    transport->telemetry.altitude_fresh = true;
    transport->telemetry.heading_fresh = true;
    transport->telemetry.mode_fresh = true;
    transport->telemetry.mode_valid = true;
    transport->telemetry.armed_valid = true;
    transport->telemetry.mode = ArduPilotMode::GUIDED;
    ArduPilotAdapter adapter(transport);
    ASSERT_TRUE(adapter.connect().connected);

    const auto prepared_snapshot = make_valid_sequence("cmd-snapshot", "seq-snapshot");
    auto caller_sequence = prepared_snapshot;
    ASSERT_TRUE(adapter.prepare(caller_sequence, 1000).prepared);
    caller_sequence.points.front().altitude = 99.0;
    auto mutation_result = adapter.execute(caller_sequence, 1000);
    EXPECT_FALSE(mutation_result.accepted);
    ASSERT_TRUE(mutation_result.error.has_value());
    EXPECT_EQ(mutation_result.error->code, layer4::AdapterErrorCode::IDENTITY_CONFLICT);

    const auto execution = adapter.execute(prepared_snapshot, 1000);
    ASSERT_TRUE(execution.accepted);
    ASSERT_TRUE(transport->submitted_trajectory.has_value());
    EXPECT_DOUBLE_EQ(transport->submitted_trajectory->points.front().altitude, 50.0);
    EXPECT_EQ(transport->submitted_trajectory->sequence_id, "seq-snapshot");
}

TEST(ArduPilotAdapterTests, IdentityConflictsPrecedeTransientReadinessFailures) {
    auto transport = std::make_shared<StatusProbeTransport>();
    transport->telemetry.connected = true;
    transport->telemetry.vehicle_identified = true;
    transport->telemetry.heartbeat_fresh = true;
    transport->telemetry.position_fresh = true;
    transport->telemetry.altitude_fresh = true;
    transport->telemetry.heading_fresh = true;
    transport->telemetry.mode_fresh = true;
    transport->telemetry.mode_valid = true;
    transport->telemetry.armed_valid = true;
    transport->telemetry.mode = ArduPilotMode::GUIDED;
    ArduPilotAdapter adapter(transport);
    ASSERT_TRUE(adapter.connect().connected);
    auto original = make_valid_sequence("cmd-conflict-order", "seq-conflict-order");
    ASSERT_TRUE(adapter.prepare(original, 1000).prepared);
    const auto original_execution = adapter.execute(original, 1000);
    ASSERT_TRUE(original_execution.accepted);

    auto conflict = original;
    conflict.points.front().altitude += 1.0;
    transport->telemetry.position_fresh = false;
    const auto prepare_result = adapter.prepare(conflict, 1000);
    ASSERT_TRUE(prepare_result.error.has_value());
    EXPECT_EQ(prepare_result.error->code, layer4::AdapterErrorCode::IDENTITY_CONFLICT);

    const auto execute_result = adapter.execute(conflict, 1000);
    EXPECT_FALSE(execute_result.accepted);
    ASSERT_TRUE(execute_result.error.has_value());
    EXPECT_EQ(execute_result.error->code, layer4::AdapterErrorCode::IDENTITY_CONFLICT);
}

TEST(ArduPilotAdapterTests, OlderTimeCannotReviveExpiredPreparedTrajectory) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);
    auto expiring = make_valid_sequence("cmd-monotonic-expiry", "seq-expiring", 1000, 1500);
    ASSERT_TRUE(adapter.prepare(expiring, 1000).prepared);
    auto time_advance = make_valid_sequence("cmd-time-advance", "seq-time-advance", 1000, 5000);
    ASSERT_TRUE(adapter.prepare(time_advance, 2000).prepared);

    const auto execution = adapter.execute(expiring, 1000);
    EXPECT_FALSE(execution.accepted);
    ASSERT_TRUE(execution.error.has_value());
    EXPECT_EQ(execution.error->code, layer4::AdapterErrorCode::PRECONDITION_FAILED);
    EXPECT_EQ(execution.state, layer4::ExecutionState::REJECTED);
}

TEST(ArduPilotAdapterTests, VehicleStateQueryCanRaceWithDisconnect) {
    auto transport = std::make_shared<FakeArduPilotTransport>();
    ArduPilotAdapter adapter(transport);
    ASSERT_TRUE(adapter.connect().connected);
    std::atomic<bool> start{false};
    std::thread state_reader([&]() {
        while (!start.load()) std::this_thread::yield();
        const auto state = adapter.get_vehicle_state();
        EXPECT_TRUE(state.availability == layer4::VehicleAvailability::AVAILABLE ||
                    state.availability == layer4::VehicleAvailability::UNAVAILABLE);
    });
    std::thread disconnecter([&]() {
        while (!start.load()) std::this_thread::yield();
        EXPECT_TRUE(adapter.disconnect().disconnected);
    });
    start = true;
    state_reader.join();
    disconnecter.join();
}

TEST(ArduPilotAdapterTests, ConcurrentPrepareAndExecuteRemainConsistent) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);
    const auto sequence = make_valid_sequence("cmd-prepare-execute-race", "seq-prepare-execute-race");
    std::atomic<bool> start{false};
    layer4::PrepareResult prepare_result;
    layer4::ExecutionResult execution_result;
    std::thread preparer([&]() {
        while (!start.load()) std::this_thread::yield();
        prepare_result = adapter.prepare(sequence, 1000);
    });
    std::thread executor([&]() {
        while (!start.load()) std::this_thread::yield();
        execution_result = adapter.execute(sequence, 1000);
    });
    start = true;
    preparer.join();
    executor.join();
    ASSERT_TRUE(prepare_result.prepared);
    if (!execution_result.accepted) {
        ASSERT_TRUE(execution_result.error.has_value());
        EXPECT_EQ(execution_result.error->code, layer4::AdapterErrorCode::PRECONDITION_FAILED);
        execution_result = adapter.execute(sequence, 1000);
    }
    EXPECT_TRUE(execution_result.accepted);
}

TEST(ArduPilotAdapterTests, ConcurrentCancelAndCompletionEstablishOneTerminalOutcome) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);
    const auto sequence = make_valid_sequence("cmd-cancel-complete-race", "seq-cancel-complete-race");
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(execution.accepted);
    ASSERT_TRUE(adapter.acknowledge_execution(execution.execution_id, 1100));

    std::atomic<bool> start{false};
    layer4::CancelResult cancel_result;
    bool completion_result = false;
    std::thread canceller([&]() {
        while (!start.load()) std::this_thread::yield();
        cancel_result = adapter.cancel(execution.execution_id);
    });
    std::thread completer([&]() {
        while (!start.load()) std::this_thread::yield();
        completion_result = adapter.complete_execution(execution.execution_id, 1200);
    });
    start = true;
    canceller.join();
    completer.join();

    const auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_TRUE(status.status->state == layer4::ExecutionState::CANCELLED ||
                status.status->state == layer4::ExecutionState::COMPLETED);
    EXPECT_NE(cancel_result.confirmed, completion_result);
}

TEST(ArduPilotAdapterTests, DisconnectMarksActiveUnknownAndInvalidatesPreparedPlans) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);
    auto active_sequence = make_valid_sequence("cmd-active-disconnect", "seq-active-disconnect");
    auto prepared_sequence = make_valid_sequence("cmd-prepared-disconnect", "seq-prepared-disconnect");
    ASSERT_TRUE(adapter.prepare(active_sequence, 1000).prepared);
    ASSERT_TRUE(adapter.prepare(prepared_sequence, 1000).prepared);
    const auto execution = adapter.execute(active_sequence, 1000);
    ASSERT_TRUE(execution.accepted);

    ASSERT_TRUE(adapter.disconnect().disconnected);
    auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, layer4::ExecutionState::UNKNOWN);
    ASSERT_TRUE(status.status->error.has_value());
    EXPECT_EQ(status.status->error->code, layer4::AdapterErrorCode::EXECUTION_UNKNOWN);

    ASSERT_TRUE(adapter.connect().connected);
    const auto repeated = adapter.execute(active_sequence, 1000);
    EXPECT_TRUE(repeated.accepted);
    EXPECT_EQ(repeated.execution_id, execution.execution_id);
    EXPECT_EQ(repeated.state, layer4::ExecutionState::UNKNOWN);
    const auto cancel_unknown = adapter.cancel(execution.execution_id);
    EXPECT_FALSE(cancel_unknown.confirmed);
    EXPECT_EQ(cancel_unknown.state, layer4::ExecutionState::UNKNOWN);
    const auto invalidated = adapter.execute(prepared_sequence, 1000);
    EXPECT_FALSE(invalidated.accepted);
    EXPECT_EQ(invalidated.state, layer4::ExecutionState::REJECTED);
    ASSERT_TRUE(invalidated.error.has_value());
    EXPECT_EQ(invalidated.error->code, layer4::AdapterErrorCode::PRECONDITION_FAILED);
}

TEST(ArduPilotAdapterTests, TransportLossProjectsActiveStatusAsUnknown) {
    auto transport = std::make_shared<FakeArduPilotTransport>();
    ArduPilotAdapter adapter(transport);
    ASSERT_TRUE(adapter.connect().connected);
    auto sequence = make_valid_sequence("cmd-transport-loss", "seq-transport-loss");
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(execution.accepted);

    transport->disconnect();
    const auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, layer4::ExecutionState::UNKNOWN);
    ASSERT_TRUE(status.status->error.has_value());
    EXPECT_EQ(status.status->error->code, layer4::AdapterErrorCode::EXECUTION_UNKNOWN);
}

TEST(ArduPilotAdapterTests, DisconnectPreservesEstablishedTerminalOutcome) {
    ArduPilotAdapter adapter;
    ASSERT_TRUE(adapter.connect().connected);
    auto sequence = make_valid_sequence("cmd-terminal-disconnect", "seq-terminal-disconnect");
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(execution.accepted);
    ASSERT_TRUE(adapter.acknowledge_execution(execution.execution_id, 2000));
    ASSERT_TRUE(adapter.complete_execution(execution.execution_id, 3000));

    ASSERT_TRUE(adapter.disconnect().disconnected);
    const auto status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(status.status.has_value());
    EXPECT_EQ(status.status->state, layer4::ExecutionState::COMPLETED);
    const auto cancel_completed = adapter.cancel(execution.execution_id);
    EXPECT_FALSE(cancel_completed.confirmed);
    EXPECT_EQ(cancel_completed.state, layer4::ExecutionState::COMPLETED);
}

TEST(ArduPilotAdapterTests, RealMavlinkTransportUsesExplicitSupportedSubset) {
    auto config = mavlink_config(reserve_udp_port());
    MavlinkArduPilotTransport transport(config);
    EXPECT_FALSE(transport.supports_cancellation());

    ArduPilotAdapter adapter(std::make_shared<MavlinkArduPilotTransport>(config), config);
    const auto capabilities = adapter.get_capabilities();
    for (const auto& intent : {"ALTITUDE_CHANGE", "WAYPOINT_NAVIGATION", "FORMATION_CHANGE", "HOLD_LOITER", "ABORT_RTL"}) {
        EXPECT_FALSE(transport.supports_intent(intent));
        EXPECT_EQ(capabilities.support_for(layer4::CapabilityKind::TRAJECTORY_OPERATION, intent),
                  layer4::CapabilitySupport::UNSUPPORTED);
    }
    EXPECT_EQ(capabilities.support_for(layer4::CapabilityKind::CANCELLATION, "CANCEL_ACTIVE_EXECUTION"),
              layer4::CapabilitySupport::UNSUPPORTED);
    for (const auto& [kind, value] : std::array<std::pair<layer4::CapabilityKind, const char*>, 6>{{
             {layer4::CapabilityKind::VELOCITY_FRAME, "WGS84_LOCAL_NED_FIXED"},
             {layer4::CapabilityKind::ALTITUDE_REFERENCE, "AGL"},
             {layer4::CapabilityKind::ALTITUDE_REFERENCE, "AMSL"},
             {layer4::CapabilityKind::HEADING_SEMANTICS,
              "ABSOLUTE_VEHICLE_YAW_TRUE_NORTH_CLOCKWISE_DEGREES_0_360"},
             {layer4::CapabilityKind::EXECUTION_STATUS, "QUERYABLE"},
             {layer4::CapabilityKind::CANCELLATION, "CANCEL_ACTIVE_EXECUTION"}}}) {
        EXPECT_EQ(capabilities.support_for(kind, value), layer4::CapabilitySupport::UNSUPPORTED);
    }

    auto sequence = make_valid_sequence("cmd-mavlink", "seq-mavlink");
    EXPECT_FALSE(transport.send_command(sequence, "exec-mavlink", 1000));
    const auto mapping = transport.last_command();
    EXPECT_FALSE(mapping.has_value());
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyAcceptsLoopbackSocketsAndEmptyRouteTables) {
    ProcNetworkFixture fixture;
    const auto evidence = verify_sitl_network_isolation(
        fixture.process_id, fixture.proc_root());

    ASSERT_TRUE(evidence.verified) << evidence.reason;
    EXPECT_EQ(evidence.interfaces, (std::vector<std::string>{"lo"}));
    ASSERT_EQ(evidence.socket_bindings.size(), 1U);
    EXPECT_EQ(evidence.socket_bindings.front().local_address, "127.0.0.1");
    EXPECT_FALSE(evidence.socket_bindings.front().wildcard);
    EXPECT_TRUE(evidence.ipv4_routes.empty());
    EXPECT_TRUE(evidence.ipv6_routes.empty());
    EXPECT_EQ(evidence.to_json()["verified"], true);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyAcceptsKernelIpv4RouteHeaderSpacing) {
    ProcNetworkFixture fixture;
    fixture.set_raw_ipv4_routes(
        "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n");

    const auto evidence = verify_sitl_network_isolation(
        fixture.process_id, fixture.proc_root());
    ASSERT_TRUE(evidence.verified) << evidence.reason;
    EXPECT_TRUE(evidence.ipv4_routes.empty());
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyAcceptsReviewedLoopbackRoutes) {
    ProcNetworkFixture ipv4_fixture;
    ipv4_fixture.set_ipv4_routes("lo 0000007F 00000000 0001 0 0 0 000000FF 0 0 0\n");
    const auto ipv4_evidence = verify_sitl_network_isolation(
        ipv4_fixture.process_id, ipv4_fixture.proc_root());
    ASSERT_TRUE(ipv4_evidence.verified) << ipv4_evidence.reason;
    ASSERT_EQ(ipv4_evidence.ipv4_routes.size(), 1U);
    EXPECT_EQ(ipv4_evidence.to_json()["ipv4_routes"].size(), 1U);

    ProcNetworkFixture ipv6_fixture;
    ipv6_fixture.set_ipv6_routes(
        "00000000000000000000000001000000 80 "
        "00000000000000000000000000000000 00 "
        "00000000000000000000000000000000 "
        "00000000 00000000 00000000 00200001 lo\n");
    const auto ipv6_evidence = verify_sitl_network_isolation(
        ipv6_fixture.process_id, ipv6_fixture.proc_root());
    ASSERT_TRUE(ipv6_evidence.verified) << ipv6_evidence.reason;
    ASSERT_EQ(ipv6_evidence.ipv6_routes.size(), 1U);
    EXPECT_EQ(ipv6_evidence.to_json()["ipv6_routes"].size(), 1U);

    ProcNetworkFixture ipv6_socket_fixture;
    ipv6_socket_fixture.set_udp6_local_address("00000000000000000000000001000000");
    const auto ipv6_socket_evidence = verify_sitl_network_isolation(
        ipv6_socket_fixture.process_id, ipv6_socket_fixture.proc_root());
    ASSERT_TRUE(ipv6_socket_evidence.verified) << ipv6_socket_evidence.reason;
    ASSERT_EQ(ipv6_socket_evidence.socket_bindings.size(), 2U);
    EXPECT_EQ(ipv6_socket_evidence.socket_bindings.back().local_address, "::1");
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyAcceptsOnlyTheExactKernelIpv6RejectRoutePair) {
    const std::string reject_route =
        "00000000000000000000000000000000 00 "
        "00000000000000000000000000000000 00 "
        "00000000000000000000000000000000 "
        "ffffffff 00000001 00000000 00200200 lo\n";
    const std::string loopback_route =
        "00000000000000000000000000000001 80 "
        "00000000000000000000000000000000 00 "
        "00000000000000000000000000000000 "
        "00000000 00000002 00000000 80200001 lo\n";

    ProcNetworkFixture exact_pair;
    exact_pair.set_ipv6_routes(reject_route + loopback_route + reject_route);
    const auto accepted = verify_sitl_network_isolation(
        exact_pair.process_id, exact_pair.proc_root());
    ASSERT_TRUE(accepted.verified) << accepted.reason;
    EXPECT_EQ(accepted.ipv6_routes.size(), 3U);

    ProcNetworkFixture single_route;
    single_route.set_ipv6_routes(reject_route + loopback_route);
    const auto rejected_single = verify_sitl_network_isolation(
        single_route.process_id, single_route.proc_root());
    EXPECT_FALSE(rejected_single.verified);
    EXPECT_NE(rejected_single.reason.find("reject default route pair"), std::string::npos);

    ProcNetworkFixture unexpected_duplicate;
    unexpected_duplicate.set_ipv6_routes(
        reject_route + loopback_route + reject_route + reject_route);
    const auto rejected_duplicate = verify_sitl_network_isolation(
        unexpected_duplicate.process_id, unexpected_duplicate.proc_root());
    EXPECT_FALSE(rejected_duplicate.verified);
    EXPECT_NE(rejected_duplicate.reason.find("Unexpected duplicate"), std::string::npos);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRejectsNearMissIpv6RejectDefaultRoutes) {
    const std::string prefix =
        "00000000000000000000000000000000 00 "
        "00000000000000000000000000000000 00 ";
    const std::string suffix =
        " ffffffff 00000001 00000000 00200200 lo\n";
    const std::vector<std::pair<std::string, std::string>> rejected_routes{
        {"nonzero gateway",
         prefix + "20010db8000000000000000000000001" + suffix},
        {"unexpected flags",
         prefix + "00000000000000000000000000000000"
                 " ffffffff 00000001 00000000 00200201 lo\n"},
        {"unexpected interface",
         prefix + "00000000000000000000000000000000"
                 " ffffffff 00000001 00000000 00200200 eth0\n"},
        {"usable default route",
         prefix + "00000000000000000000000000000000"
                 " 00000000 00000000 00000000 00000001 lo\n"}
    };

    for (const auto& [description, route] : rejected_routes) {
        SCOPED_TRACE(description);
        ProcNetworkFixture fixture;
        fixture.set_ipv6_routes(route);
        const auto evidence = verify_sitl_network_isolation(
            fixture.process_id, fixture.proc_root());
        EXPECT_FALSE(evidence.verified);
    }
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRejectsUnreadableIpv6RouteEvidence) {
    ProcNetworkFixture fixture;
    fixture.replace_route_table_with_directory("ipv6_route");

    const auto evidence = verify_sitl_network_isolation(
        fixture.process_id, fixture.proc_root());
    EXPECT_FALSE(evidence.verified);
    EXPECT_NE(evidence.reason.find("Unable to read IPv6 route table"), std::string::npos);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyValidatesFreshNamespaceProcEvidence) {
    if (std::getenv("PRD24_REAL_NAMESPACE_CHECK") == nullptr) {
        GTEST_SKIP() << "Set PRD24_REAL_NAMESPACE_CHECK only in the bounded namespace check";
    }

    char original_name[16]{};
    ASSERT_EQ(::prctl(PR_GET_NAME, original_name, 0, 0, 0), 0);
    ASSERT_EQ(::prctl(PR_SET_NAME, "arducopter", 0, 0, 0), 0);
    const auto evidence = verify_sitl_network_isolation(
        static_cast<std::uint32_t>(::getpid()));
    const int restore_result = ::prctl(PR_SET_NAME, original_name, 0, 0, 0);

    ASSERT_EQ(restore_result, 0);
    ASSERT_TRUE(evidence.verified) << evidence.reason;
    EXPECT_EQ(evidence.network_namespace, evidence.runner_network_namespace);
    EXPECT_EQ(evidence.interfaces, (std::vector<std::string>{"lo"}));
    EXPECT_EQ(evidence.ipv6_routes.size(), 3U);
    for (const auto& binding : evidence.socket_bindings) {
        EXPECT_FALSE(binding.wildcard);
        EXPECT_TRUE(
            binding.local_address == "127.0.0.1" ||
            binding.local_address == "::1"
        );
    }
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRejectsDefaultRoutes) {
    ProcNetworkFixture ipv4_fixture;
    ipv4_fixture.set_ipv4_routes("lo 00000000 0100007F 0003 0 0 0 00000000 0 0 0\n");
    const auto ipv4_evidence = verify_sitl_network_isolation(
        ipv4_fixture.process_id, ipv4_fixture.proc_root());
    EXPECT_FALSE(ipv4_evidence.verified);
    EXPECT_NE(ipv4_evidence.reason.find("IPv4 route rejected"), std::string::npos);

    ProcNetworkFixture ipv6_fixture;
    ipv6_fixture.set_ipv6_routes(
        "00000000000000000000000000000000 00 "
        "00000000000000000000000000000000 00 "
        "00000000000000000000000000000000 "
        "00000000 00000000 00000000 00000001 lo\n");
    const auto ipv6_evidence = verify_sitl_network_isolation(
        ipv6_fixture.process_id, ipv6_fixture.proc_root());
    EXPECT_FALSE(ipv6_evidence.verified);
    EXPECT_NE(ipv6_evidence.reason.find("IPv6 route rejected"), std::string::npos);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRejectsExternalRoutes) {
    ProcNetworkFixture ipv4_fixture;
    ipv4_fixture.set_ipv4_routes("eth0 0002A8C0 00000000 0001 0 0 0 00FFFFFF 0 0 0\n");
    const auto ipv4_evidence = verify_sitl_network_isolation(
        ipv4_fixture.process_id, ipv4_fixture.proc_root());
    EXPECT_FALSE(ipv4_evidence.verified);
    EXPECT_NE(ipv4_evidence.reason.find("Unreviewed or external IPv4 route"),
              std::string::npos);

    ProcNetworkFixture ipv6_fixture;
    ipv6_fixture.set_ipv6_routes(
        "20010DB8000000000000000000000000 40 "
        "00000000000000000000000000000000 00 "
        "00000000000000000000000000000000 "
        "00000000 00000000 00000000 00000001 eth0\n");
    const auto ipv6_evidence = verify_sitl_network_isolation(
        ipv6_fixture.process_id, ipv6_fixture.proc_root());
    EXPECT_FALSE(ipv6_evidence.verified);
    EXPECT_NE(ipv6_evidence.reason.find("Unreviewed or external IPv6 route"),
              std::string::npos);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRejectsMalformedAndMissingRouteEvidence) {
    ProcNetworkFixture malformed_ipv4;
    malformed_ipv4.set_raw_ipv4_routes("Iface Destination\nlo 0000007F\n");
    const auto malformed_ipv4_evidence = verify_sitl_network_isolation(
        malformed_ipv4.process_id, malformed_ipv4.proc_root());
    EXPECT_FALSE(malformed_ipv4_evidence.verified);
    EXPECT_NE(malformed_ipv4_evidence.reason.find("IPv4 route table header"),
              std::string::npos);

    ProcNetworkFixture malformed_ipv4_entry;
    malformed_ipv4_entry.set_ipv4_routes("lo 0000007F invalid 0001 0 0 0 000000FF 0 0 0\n");
    const auto malformed_ipv4_entry_evidence = verify_sitl_network_isolation(
        malformed_ipv4_entry.process_id, malformed_ipv4_entry.proc_root());
    EXPECT_FALSE(malformed_ipv4_entry_evidence.verified);
    EXPECT_NE(malformed_ipv4_entry_evidence.reason.find("Malformed IPv4 route entry"),
              std::string::npos);

    ProcNetworkFixture malformed_ipv6;
    malformed_ipv6.set_ipv6_routes("not a valid IPv6 route\n");
    const auto malformed_ipv6_evidence = verify_sitl_network_isolation(
        malformed_ipv6.process_id, malformed_ipv6.proc_root());
    EXPECT_FALSE(malformed_ipv6_evidence.verified);
    EXPECT_NE(malformed_ipv6_evidence.reason.find("Malformed IPv6 route entry"),
              std::string::npos);

    ProcNetworkFixture missing_ipv4;
    missing_ipv4.remove_route_table("route");
    const auto missing_ipv4_evidence = verify_sitl_network_isolation(
        missing_ipv4.process_id, missing_ipv4.proc_root());
    EXPECT_FALSE(missing_ipv4_evidence.verified);
    EXPECT_NE(missing_ipv4_evidence.reason.find("IPv4 route table"),
              std::string::npos);

    ProcNetworkFixture missing_ipv6;
    missing_ipv6.remove_route_table("ipv6_route");
    const auto missing_ipv6_evidence = verify_sitl_network_isolation(
        missing_ipv6.process_id, missing_ipv6.proc_root());
    EXPECT_FALSE(missing_ipv6_evidence.verified);
    EXPECT_NE(missing_ipv6_evidence.reason.find("IPv6 route table"),
              std::string::npos);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRejectsWildcardTcpAndUdpBindings) {
    ProcNetworkFixture tcp_fixture;
    tcp_fixture.set_tcp_local_address("00000000");
    const auto tcp_evidence = verify_sitl_network_isolation(
        tcp_fixture.process_id, tcp_fixture.proc_root());
    EXPECT_FALSE(tcp_evidence.verified);
    EXPECT_NE(tcp_evidence.reason.find("Wildcard socket binding is prohibited"),
              std::string::npos);

    ProcNetworkFixture udp_fixture;
    udp_fixture.set_udp_local_address("00000000");
    const auto udp_evidence = verify_sitl_network_isolation(
        udp_fixture.process_id, udp_fixture.proc_root());
    EXPECT_FALSE(udp_evidence.verified);
    EXPECT_NE(udp_evidence.reason.find("Wildcard socket binding is prohibited"),
              std::string::npos);

    ProcNetworkFixture tcp6_fixture;
    tcp6_fixture.set_tcp6_local_address("00000000000000000000000000000000");
    const auto tcp6_evidence = verify_sitl_network_isolation(
        tcp6_fixture.process_id, tcp6_fixture.proc_root());
    EXPECT_FALSE(tcp6_evidence.verified);
    EXPECT_NE(tcp6_evidence.reason.find("Wildcard socket binding is prohibited"),
              std::string::npos);

    ProcNetworkFixture udp6_fixture;
    udp6_fixture.set_udp6_local_address("00000000000000000000000000000000");
    const auto udp6_evidence = verify_sitl_network_isolation(
        udp6_fixture.process_id, udp6_fixture.proc_root());
    EXPECT_FALSE(udp6_evidence.verified);
    EXPECT_NE(udp6_evidence.reason.find("Wildcard socket binding is prohibited"),
              std::string::npos);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRejectsMissingSocketEvidence) {
    ProcNetworkFixture fixture;
    fixture.remove_socket_table("udp6");
    const auto evidence = verify_sitl_network_isolation(
        fixture.process_id, fixture.proc_root());
    EXPECT_FALSE(evidence.verified);
    EXPECT_NE(evidence.reason.find("Unable to inspect"), std::string::npos);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRejectsExternalInterface) {
    ProcNetworkFixture fixture(true);
    const auto evidence = verify_sitl_network_isolation(
        fixture.process_id, fixture.proc_root());

    EXPECT_FALSE(evidence.verified);
    EXPECT_NE(evidence.reason.find("exactly the loopback interface"), std::string::npos);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRejectsNonLoopbackSocketBinding) {
    ProcNetworkFixture fixture;
    fixture.set_udp_local_address("0101A8C0");
    const auto evidence = verify_sitl_network_isolation(
        fixture.process_id, fixture.proc_root());

    EXPECT_FALSE(evidence.verified);
    EXPECT_NE(evidence.reason.find("Non-loopback socket binding"), std::string::npos);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRequiresRunnerAndSitlToShareNamespace) {
    ProcNetworkFixture fixture;
    fixture.set_runner_namespace("net:[4026540000]");
    const auto evidence = verify_sitl_network_isolation(
        fixture.process_id, fixture.proc_root());

    EXPECT_FALSE(evidence.verified);
    EXPECT_NE(evidence.reason.find("must share the same network namespace"),
              std::string::npos);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRejectsWrongProcessAndMissingIdentity) {
    ProcNetworkFixture fixture;
    const auto wrong_process = verify_sitl_network_isolation(
        0, fixture.proc_root());
    EXPECT_FALSE(wrong_process.verified);
    EXPECT_NE(wrong_process.reason.find("positive ArduCopter"), std::string::npos);

    std::ofstream process_name(
        std::filesystem::path(fixture.proc_root()) /
            std::to_string(fixture.process_id) / "comm");
    process_name << "mavproxy\n";
    process_name.close();
    const auto wrong_identity = verify_sitl_network_isolation(
        fixture.process_id, fixture.proc_root());
    EXPECT_FALSE(wrong_identity.verified);
    EXPECT_NE(wrong_identity.reason.find("not the ArduCopter"), std::string::npos);
}

TEST(ArduPilotAdapterTests, SitlNetworkSafetyRejectsIncompleteProcEvidence) {
    ProcNetworkFixture fixture;
    const auto evidence = verify_sitl_network_isolation(
        fixture.process_id, fixture.proc_root() + "/missing-proc-entry");

    EXPECT_FALSE(evidence.verified);
    EXPECT_NE(evidence.reason.find("Unable to read the configured SITL process identity"),
              std::string::npos);
}

TEST(ArduPilotAdapterTests, RealMavlinkTransportRejectsInvalidEndpointConfiguration) {
    ArduPilotAdapterConfig config = mavlink_config(reserve_udp_port());
    config.mavlink_port = 0;

    MavlinkArduPilotTransport transport(config);
    EXPECT_FALSE(transport.connect());
    EXPECT_FALSE(transport.is_connected());
}

TEST(ArduPilotAdapterTests, MissingHeartbeatDoesNotImplyVehicleIdentityOrReadiness) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);

    const auto telemetry = transport->get_telemetry();
    EXPECT_TRUE(telemetry.connected);
    EXPECT_FALSE(telemetry.vehicle_identified);
    EXPECT_FALSE(telemetry.heartbeat_fresh);
    EXPECT_FALSE(telemetry.has_position);
    EXPECT_FALSE(telemetry.has_altitude);
    EXPECT_FALSE(transport->is_telemetry_fresh(0));
    EXPECT_EQ(adapter.get_vehicle_state().readiness, layer4::VehicleReadiness::UNKNOWN);
}

TEST(ArduPilotAdapterTests, ValidHeartbeatDecodesIdentityModeAndArmedState) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.valid());
    ASSERT_TRUE(sender.send(heartbeat_packet(1, 1, MAV_TYPE_QUADROTOR, MAV_AUTOPILOT_ARDUPILOTMEGA, 4, true)));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));

    const auto telemetry = transport.get_telemetry();
    EXPECT_TRUE(transport.is_connected());
    EXPECT_TRUE(telemetry.heartbeat_fresh);
    EXPECT_TRUE(telemetry.armed_valid);
    EXPECT_TRUE(telemetry.armed);
    EXPECT_EQ(telemetry.system_id, 1);
    EXPECT_EQ(telemetry.component_id, 1);
    EXPECT_EQ(telemetry.autopilot_id, MAV_AUTOPILOT_ARDUPILOTMEGA);
    EXPECT_EQ(telemetry.mode, ArduPilotMode::GUIDED);
    EXPECT_EQ(telemetry.mode_name, "GUIDED");
    EXPECT_TRUE(telemetry.mode_fresh);
    EXPECT_FALSE(telemetry.position_fresh);
    EXPECT_FALSE(telemetry.altitude_fresh);
}

TEST(ArduPilotAdapterTests, UnexpectedHeartbeatIdentitiesAndAutopilotsAreRejected) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet(2, 1)));
    ASSERT_TRUE(sender.send(heartbeat_packet(1, 2)));
    ASSERT_TRUE(sender.send(heartbeat_packet(1, 1, MAV_TYPE_QUADROTOR, MAV_AUTOPILOT_PX4)));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    EXPECT_FALSE(transport.get_telemetry().vehicle_identified);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, ValidPositionAndAltitudeDecodeWithIndependentReceiptTimes) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet(1, 1, MAV_TYPE_QUADROTOR, MAV_AUTOPILOT_ARDUPILOTMEGA, 4, true)));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet(1, 1, 377749000, -1224194000, 12345, 120, -250, 50)));
    ASSERT_TRUE(sender.send(altitude_packet()));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.position_fresh && telemetry.altitude_fresh && telemetry.heading_fresh;
    }));

    const auto telemetry = transport.get_telemetry();
    EXPECT_DOUBLE_EQ(*telemetry.latitude_deg, 37.7749);
    EXPECT_DOUBLE_EQ(*telemetry.longitude_deg, -122.4194);
    EXPECT_DOUBLE_EQ(*telemetry.heading_deg, 123.45);
    EXPECT_EQ(telemetry.heading_reference, MavlinkHeadingReference::COMPASS);
    EXPECT_FLOAT_EQ(static_cast<float>(*telemetry.altitude_amsl_m), 123.0F);
    EXPECT_FLOAT_EQ(static_cast<float>(*telemetry.altitude_above_home_m), 45.0F);
    EXPECT_EQ(telemetry.altitude_reference, MavlinkAltitudeReference::AMSL);
    EXPECT_NE(telemetry.position_received_at_ms, 0u);
    EXPECT_NE(telemetry.altitude_received_at_ms, 0u);
    EXPECT_TRUE(transport.is_telemetry_fresh(0));
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, DecodesOnlyExplicitlySupportedCanonicalTelemetrySources) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet(1, 1, 377749000, -1224194000, 12345, 120, -250, 50)));
    ASSERT_TRUE(sender.send(altitude_packet(1, 1, 123.0F, 45.0F, 42.0F)));
    ASSERT_TRUE(sender.send(attitude_packet()));
    ASSERT_TRUE(sender.send(vfr_hud_packet()));
    ASSERT_TRUE(sender.send(sys_status_packet()));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.position_fresh && telemetry.altitude_agl_fresh &&
               telemetry.attitude_fresh && telemetry.airspeed_fresh &&
               telemetry.energy_state_fresh;
    }));

    const auto telemetry = transport.get_telemetry();
    EXPECT_DOUBLE_EQ(*telemetry.velocity_north_mps, 1.2);
    EXPECT_DOUBLE_EQ(*telemetry.velocity_east_mps, -2.5);
    EXPECT_DOUBLE_EQ(*telemetry.velocity_down_mps, 0.5);
    EXPECT_NEAR(*telemetry.pitch_deg, -0.2 * 180.0 / 3.14159265358979323846, 1e-5);
    EXPECT_NEAR(*telemetry.roll_deg, 0.1 * 180.0 / 3.14159265358979323846, 1e-5);
    EXPECT_DOUBLE_EQ(*telemetry.airspeed_mps, 12.5);
    EXPECT_DOUBLE_EQ(*telemetry.altitude_agl_m, 42.0);
    EXPECT_DOUBLE_EQ(*telemetry.energy_state, 0.73);
    EXPECT_FALSE(telemetry.has_fuel_remaining);
    EXPECT_FALSE(telemetry.fuel_remaining_percent.has_value());
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, EarthReferencedGpsYawIsSeparateFromCompassHeading) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet(1, 1, 377749000, -1224194000, 9000)));
    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 0)));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    EXPECT_FALSE(transport.get_telemetry().has_true_heading);
    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 36000)));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().true_heading_fresh; }));

    auto telemetry = transport.get_telemetry();
    ASSERT_TRUE(telemetry.heading_deg.has_value());
    ASSERT_TRUE(telemetry.true_heading_deg.has_value());
    EXPECT_DOUBLE_EQ(*telemetry.heading_deg, 90.0);
    EXPECT_DOUBLE_EQ(*telemetry.true_heading_deg, 0.0);
    EXPECT_EQ(telemetry.heading_reference, MavlinkHeadingReference::COMPASS);

    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 12345)));
    ASSERT_TRUE(wait_until([&]() {
        const auto current = transport.get_telemetry();
        return current.true_heading_deg && *current.true_heading_deg == 123.45;
    }));

    telemetry = transport.get_telemetry();
    ASSERT_TRUE(telemetry.heading_deg.has_value());
    ASSERT_TRUE(telemetry.true_heading_deg.has_value());
    EXPECT_DOUBLE_EQ(*telemetry.heading_deg, 90.0);
    EXPECT_DOUBLE_EQ(*telemetry.true_heading_deg, 123.45);
    EXPECT_EQ(telemetry.true_heading_message, "GPS_RAW_INT");
    EXPECT_EQ(telemetry.heading_reference, MavlinkHeadingReference::COMPASS);

    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 0)));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    telemetry = transport.get_telemetry();
    EXPECT_FALSE(telemetry.has_true_heading);
    EXPECT_FALSE(telemetry.true_heading_deg.has_value());
    EXPECT_EQ(telemetry.true_heading_reference, MavlinkHeadingReference::UNKNOWN);

    ASSERT_TRUE(sender.send(gps2_raw_yaw_packet(1, 1, 18000)));
    ASSERT_TRUE(wait_until([&]() {
        const auto current = transport.get_telemetry();
        return current.true_heading_deg && *current.true_heading_deg == 180.0;
    }));
    telemetry = transport.get_telemetry();
    ASSERT_TRUE(telemetry.true_heading_deg.has_value());
    EXPECT_DOUBLE_EQ(*telemetry.true_heading_deg, 180.0);
    EXPECT_EQ(telemetry.true_heading_message, "GPS2_RAW");
    EXPECT_EQ(telemetry.true_heading_reference, MavlinkHeadingReference::TRUE_NORTH);

    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, UINT16_MAX)));
    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 36001)));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    telemetry = transport.get_telemetry();
    EXPECT_TRUE(telemetry.has_true_heading);
    EXPECT_DOUBLE_EQ(*telemetry.true_heading_deg, 180.0);
    EXPECT_EQ(telemetry.true_heading_message, "GPS2_RAW");
    EXPECT_EQ(telemetry.true_heading_reference, MavlinkHeadingReference::TRUE_NORTH);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, GpsPrimaryInvalidYawFallsBackToSecondarySource) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet(1, 1, 377749000, -1224194000, 9000)));
    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 12345)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.true_heading_deg && *telemetry.true_heading_deg == 123.45;
    }));

    const auto before_invalid = transport.get_telemetry();
    ASSERT_TRUE(before_invalid.true_heading_received_at_ms != 0u);
    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 0)));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    auto telemetry = transport.get_telemetry();
    EXPECT_FALSE(telemetry.has_true_heading);
    EXPECT_EQ(telemetry.true_heading_reference, MavlinkHeadingReference::UNKNOWN);

    ASSERT_TRUE(sender.send(gps2_raw_yaw_packet(1, 1, 18000)));
    ASSERT_TRUE(wait_until([&]() {
        const auto current = transport.get_telemetry();
        return current.true_heading_deg && *current.true_heading_deg == 180.0;
    }));
    telemetry = transport.get_telemetry();
    ASSERT_TRUE(telemetry.true_heading_deg.has_value());
    EXPECT_DOUBLE_EQ(*telemetry.true_heading_deg, 180.0);
    EXPECT_EQ(telemetry.true_heading_message, "GPS2_RAW");
    EXPECT_EQ(telemetry.true_heading_reference, MavlinkHeadingReference::TRUE_NORTH);
    EXPECT_GE(telemetry.true_heading_received_at_ms, before_invalid.true_heading_received_at_ms);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, GpsPrimaryRegainsPriorityWhenItBecomesEligibleAgain) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet(1, 1, 377749000, -1224194000, 9000)));
    ASSERT_TRUE(sender.send(gps2_raw_yaw_packet(1, 1, 18000)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.true_heading_deg && *telemetry.true_heading_deg == 180.0;
    }));
    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 12345)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.true_heading_deg && *telemetry.true_heading_deg == 123.45 &&
               telemetry.true_heading_message == "GPS_RAW_INT";
    }));
    auto telemetry = transport.get_telemetry();
    ASSERT_TRUE(telemetry.true_heading_deg.has_value());
    EXPECT_DOUBLE_EQ(*telemetry.true_heading_deg, 123.45);
    EXPECT_EQ(telemetry.true_heading_message, "GPS_RAW_INT");
    EXPECT_EQ(telemetry.true_heading_reference, MavlinkHeadingReference::TRUE_NORTH);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, GpsPrimaryExpiryWithoutFurtherPacketsSelectsEligibleSecondarySource) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    config.heading_max_age_ms = 100;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet(1, 1, 377749000, -1224194000, 9000)));
    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 12345)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.true_heading_deg && *telemetry.true_heading_deg == 123.45;
    }));

    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    ASSERT_TRUE(sender.send(gps2_raw_yaw_packet(1, 1, 18000)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.gps2_heading_eligible && telemetry.true_heading_message == "GPS2_RAW" &&
               telemetry.true_heading_deg && *telemetry.true_heading_deg == 180.0;
    }));
    const auto telemetry = transport.get_telemetry();
    EXPECT_FALSE(telemetry.gps1_heading_eligible);
    EXPECT_TRUE(telemetry.gps2_heading_eligible);
    EXPECT_EQ(telemetry.true_heading_message, "GPS2_RAW");
    EXPECT_EQ(telemetry.true_heading_reference, MavlinkHeadingReference::TRUE_NORTH);
    EXPECT_DOUBLE_EQ(*telemetry.true_heading_deg, 180.0);
    EXPECT_EQ(telemetry.true_heading_received_at_ms, telemetry.gps2_true_heading_received_at_ms);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, GpsSecondaryExpiryWithoutFurtherPacketsFailsClosed) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    config.heading_max_age_ms = 75;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet(1, 1, 377749000, -1224194000, 9000)));
    ASSERT_TRUE(sender.send(gps2_raw_yaw_packet(1, 1, 18000)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.true_heading_deg && *telemetry.true_heading_deg == 180.0;
    }));

    std::this_thread::sleep_for(std::chrono::milliseconds(90));
    const auto telemetry = transport.get_telemetry();
    EXPECT_FALSE(telemetry.gps2_heading_eligible);
    EXPECT_FALSE(telemetry.has_true_heading);
    EXPECT_FALSE(telemetry.true_heading_fresh);
    EXPECT_EQ(telemetry.true_heading_reference, MavlinkHeadingReference::UNKNOWN);
    EXPECT_TRUE(telemetry.true_heading_message.empty());
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, InvalidGpsPacketsDoNotRefreshStoredHeadingTimestamps) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet(1, 1, 377749000, -1224194000, 9000)));
    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 12345)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.true_heading_deg && *telemetry.true_heading_deg == 123.45;
    }));

    const auto gps1_before = transport.get_telemetry();
    ASSERT_TRUE(gps1_before.gps1_true_heading_received_at_ms != 0u);
    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 0)));
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
    const auto gps1_after = transport.get_telemetry();
    EXPECT_EQ(gps1_after.gps1_true_heading_received_at_ms, gps1_before.gps1_true_heading_received_at_ms);
    EXPECT_FALSE(gps1_after.has_true_heading);

    ASSERT_TRUE(sender.send(gps2_raw_yaw_packet(1, 1, 18000)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.true_heading_deg && *telemetry.true_heading_deg == 180.0;
    }));
    const auto gps2_before = transport.get_telemetry();
    ASSERT_TRUE(gps2_before.gps2_true_heading_received_at_ms != 0u);
    ASSERT_TRUE(sender.send(gps2_raw_yaw_packet(1, 1, 0)));
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
    const auto gps2_after = transport.get_telemetry();
    EXPECT_EQ(gps2_after.gps2_true_heading_received_at_ms, gps2_before.gps2_true_heading_received_at_ms);
    EXPECT_FALSE(gps2_after.has_true_heading);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, IsTelemetryFreshTracksSelectedTrueHeadingFreshness) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    config.heading_max_age_ms = 60;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet(1, 1, 377749000, -1224194000, 9000)));
    ASSERT_TRUE(sender.send(gps_raw_yaw_packet(1, 1, 12345)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.true_heading_fresh && telemetry.true_heading_message == "GPS_RAW_INT";
    }));

    EXPECT_TRUE(transport.is_telemetry_fresh(0));
    std::this_thread::sleep_for(std::chrono::milliseconds(90));
    const auto stale = transport.get_telemetry();
    EXPECT_FALSE(stale.true_heading_fresh);
    EXPECT_FALSE(transport.is_telemetry_fresh(0));
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, SecondGpsMovingBaselineYawIsTrueNorthWithSourceIdentity) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(gps2_raw_yaw_packet(1, 1, 18000)));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.true_heading_deg && *telemetry.true_heading_deg == 180.0;
    }));
    const auto telemetry = transport.get_telemetry();
    EXPECT_EQ(telemetry.true_heading_message, "GPS2_RAW");
    EXPECT_TRUE(telemetry.true_heading_fresh);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissingOrInvalidCanonicalTelemetryRemainsUnavailable) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(altitude_packet(1, 1, 123.0F, 45.0F, -1001.0F)));
    ASSERT_TRUE(sender.send(vfr_hud_packet(1, 1, std::numeric_limits<float>::quiet_NaN())));
    ASSERT_TRUE(sender.send(sys_status_packet(1, 1, -1)));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    const auto telemetry = transport.get_telemetry();
    EXPECT_FALSE(telemetry.has_altitude_agl);
    EXPECT_FALSE(telemetry.has_airspeed);
    EXPECT_FALSE(telemetry.has_energy_state);
    EXPECT_FALSE(telemetry.has_fuel_remaining);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, GlobalPositionIntegerAltitudesAreConvertedWithoutInventedSentinels) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    mavlink_message_t position{};
    mavlink_msg_global_position_int_pack(1, 1, &position, 1000,
                                         377749000, -1224194000, -1250, 2500,
                                         0, 0, 0, 12345);
    ASSERT_TRUE(sender.send(position));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().altitude_fresh; }));

    const auto telemetry = transport.get_telemetry();
    EXPECT_DOUBLE_EQ(*telemetry.altitude_amsl_m, -1.25);
    EXPECT_DOUBLE_EQ(*telemetry.altitude_above_home_m, 2.5);
    EXPECT_EQ(telemetry.altitude_reference, MavlinkAltitudeReference::AMSL);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, GlobalPositionUnknownHeadingRemainsUnavailable) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport->get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet(1, 1, 377749000, -1224194000, UINT16_MAX)));
    ASSERT_TRUE(wait_until([&]() { return transport->get_telemetry().position_fresh; }));

    const auto telemetry = transport->get_telemetry();
    EXPECT_FALSE(telemetry.has_heading);
    EXPECT_FALSE(telemetry.heading_fresh);
    EXPECT_FALSE(transport->is_telemetry_fresh(0));
    EXPECT_EQ(adapter.get_vehicle_state().readiness, layer4::VehicleReadiness::UNACCEPTABLE);
    transport->disconnect();
}

TEST(ArduPilotAdapterTests, MissingPositionOrAltitudeFailsReadinessClosed) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport->get_telemetry().heartbeat_fresh; }));

    const auto telemetry = transport->get_telemetry();
    EXPECT_FALSE(telemetry.position_fresh);
    EXPECT_FALSE(telemetry.altitude_fresh);
    EXPECT_FALSE(transport->is_telemetry_fresh(0));
    EXPECT_EQ(adapter.get_vehicle_state().readiness, layer4::VehicleReadiness::UNACCEPTABLE);
    transport->disconnect();
}

TEST(ArduPilotAdapterTests, HeartbeatCanRemainFreshWhilePositionBecomesStale) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    config.heartbeat_timeout_ms = 500;
    config.position_max_age_ms = 40;
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(sender.send(global_position_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport->get_telemetry().position_fresh; }));

    std::atomic<bool> keepalive{true};
    std::thread heartbeat_sender([&]() {
        while (keepalive.load()) {
            sender.send(heartbeat_packet());
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport->get_telemetry();
        return telemetry.heartbeat_fresh && !telemetry.position_fresh;
    }));
    const auto telemetry = transport->get_telemetry();
    EXPECT_TRUE(telemetry.heartbeat_fresh);
    EXPECT_FALSE(telemetry.position_fresh);
    EXPECT_FALSE(transport->is_telemetry_fresh(0));
    EXPECT_EQ(adapter.get_vehicle_state().readiness, layer4::VehicleReadiness::UNACCEPTABLE);
    keepalive = false;
    heartbeat_sender.join();
    transport->disconnect();
}

TEST(ArduPilotAdapterTests, MissingAndStaleAltitudeRemainDistinctFromHeartbeatFreshness) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    config.heartbeat_timeout_ms = 500;
    config.altitude_max_age_ms = 40;
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport->get_telemetry().heartbeat_fresh; }));
    EXPECT_FALSE(transport->get_telemetry().has_altitude);
    ASSERT_TRUE(sender.send(global_position_packet()));
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport->get_telemetry();
        return telemetry.position_fresh && telemetry.altitude_fresh;
    }));
    ASSERT_TRUE(sender.send(altitude_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport->get_telemetry().altitude_fresh; }));

    std::atomic<bool> keepalive{true};
    std::thread heartbeat_sender([&]() {
        while (keepalive.load()) {
            sender.send(heartbeat_packet());
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport->get_telemetry();
        return telemetry.heartbeat_fresh && !telemetry.altitude_fresh;
    }));
    const auto telemetry = transport->get_telemetry();
    EXPECT_TRUE(telemetry.heartbeat_fresh);
    EXPECT_TRUE(telemetry.position_fresh);
    EXPECT_FALSE(telemetry.altitude_fresh);
    EXPECT_FALSE(transport->is_telemetry_fresh(0));
    EXPECT_EQ(adapter.get_vehicle_state().readiness, layer4::VehicleReadiness::UNACCEPTABLE);
    keepalive = false;
    heartbeat_sender.join();
    transport->disconnect();
}

TEST(ArduPilotAdapterTests, HeartbeatLossMarksVehicleUnavailableWithoutClosingTransport) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    config.heartbeat_timeout_ms = 40;
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport->get_telemetry().heartbeat_fresh; }));
    ASSERT_TRUE(wait_until([&]() { return !transport->get_telemetry().heartbeat_fresh; }));
    EXPECT_TRUE(transport->is_connected());
    EXPECT_EQ(adapter.get_vehicle_state().readiness, layer4::VehicleReadiness::UNKNOWN);
    transport->disconnect();
}

TEST(ArduPilotAdapterTests, ActiveExecutionBecomesUnknownWhenRequiredTelemetryGoesStale) {
    auto status_transport = std::make_shared<StatusProbeTransport>();
    status_transport->telemetry.connected = true;
    status_transport->telemetry.vehicle_identified = true;
    status_transport->telemetry.heartbeat_fresh = true;
    status_transport->telemetry.position_fresh = true;
    status_transport->telemetry.altitude_fresh = true;
    status_transport->telemetry.heading_fresh = true;
    status_transport->telemetry.mode_fresh = true;
    status_transport->telemetry.mode_valid = true;
    status_transport->telemetry.armed_valid = true;
    status_transport->telemetry.mode = ArduPilotMode::GUIDED;

    ArduPilotAdapter adapter(status_transport);
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence("cmd-stale-status", "seq-stale-status");
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(execution.accepted);

    status_transport->telemetry.heartbeat_fresh = false;
    const auto stale_status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(stale_status.status.has_value());
    EXPECT_EQ(stale_status.status->state, layer4::ExecutionState::UNKNOWN);
    ASSERT_TRUE(stale_status.status->error.has_value());
    EXPECT_EQ(stale_status.status->error->code, layer4::AdapterErrorCode::EXECUTION_UNKNOWN);

    status_transport->telemetry.heartbeat_fresh = true;
    const auto refresh_status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(refresh_status.status.has_value());
    EXPECT_EQ(refresh_status.status->state, layer4::ExecutionState::UNKNOWN);
}

TEST(ArduPilotAdapterTests, TerminalOutcomeRemainsTerminalAfterTelemetryStaleness) {
    auto status_transport = std::make_shared<StatusProbeTransport>();
    status_transport->telemetry.connected = true;
    status_transport->telemetry.vehicle_identified = true;
    status_transport->telemetry.heartbeat_fresh = true;
    status_transport->telemetry.position_fresh = true;
    status_transport->telemetry.altitude_fresh = true;
    status_transport->telemetry.heading_fresh = true;
    status_transport->telemetry.mode_fresh = true;
    status_transport->telemetry.mode_valid = true;
    status_transport->telemetry.armed_valid = true;
    status_transport->telemetry.mode = ArduPilotMode::GUIDED;

    ArduPilotAdapter adapter(status_transport);
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence("cmd-terminal-stale", "seq-terminal-stale");
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(execution.accepted);
    ASSERT_TRUE(adapter.acknowledge_execution(execution.execution_id, 2000));
    ASSERT_TRUE(adapter.complete_execution(execution.execution_id, 3000));

    status_transport->telemetry.heartbeat_fresh = false;
    const auto stale_status = adapter.get_execution_status(execution.execution_id);
    ASSERT_TRUE(stale_status.status.has_value());
    EXPECT_EQ(stale_status.status->state, layer4::ExecutionState::COMPLETED);
}

TEST(ArduPilotAdapterTests, ReconnectDoesNotResolveUncertainExecution) {
    auto status_transport = std::make_shared<StatusProbeTransport>();
    status_transport->telemetry.connected = true;
    status_transport->telemetry.vehicle_identified = true;
    status_transport->telemetry.heartbeat_fresh = true;
    status_transport->telemetry.position_fresh = true;
    status_transport->telemetry.altitude_fresh = true;
    status_transport->telemetry.heading_fresh = true;
    status_transport->telemetry.mode_fresh = true;
    status_transport->telemetry.mode_valid = true;
    status_transport->telemetry.armed_valid = true;
    status_transport->telemetry.mode = ArduPilotMode::GUIDED;

    ArduPilotAdapter adapter(status_transport);
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence("cmd-reconnect-uncertain", "seq-reconnect-uncertain");
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(execution.accepted);

    status_transport->telemetry.heartbeat_fresh = false;
    ASSERT_EQ(adapter.get_execution_status(execution.execution_id).status->state, layer4::ExecutionState::UNKNOWN);

    status_transport->connected = false;
    ASSERT_TRUE(adapter.disconnect().disconnected);
    ASSERT_TRUE(adapter.connect().connected);
    const auto rerun = adapter.execute(sequence, 1000);
    EXPECT_TRUE(rerun.accepted);
    EXPECT_EQ(rerun.state, layer4::ExecutionState::UNKNOWN);
}

TEST(ArduPilotAdapterTests, ConcurrentDisconnectAndStatusQueryRemainStable) {
    auto transport = std::make_shared<FakeArduPilotTransport>();
    ArduPilotAdapter adapter(transport);
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence("cmd-concurrent-status", "seq-concurrent-status");
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);
    const auto execution = adapter.execute(sequence, 1000);
    ASSERT_TRUE(execution.accepted);

    std::atomic<bool> start{false};
    std::thread status_reader([&]() {
        while (!start.load()) {
            std::this_thread::yield();
        }
        const auto result = adapter.get_execution_status(execution.execution_id);
        EXPECT_TRUE(result.status.has_value());
    });

    std::thread disconnecter([&]() {
        while (!start.load()) {
            std::this_thread::yield();
        }
        (void)adapter.disconnect();
    });

    start = true;
    status_reader.join();
    disconnecter.join();
}

TEST(ArduPilotAdapterTests, ConcurrentDuplicateExecuteCallsAreDeduplicated) {
    auto transport = std::make_shared<FakeArduPilotTransport>();
    ArduPilotAdapter adapter(transport);
    ASSERT_TRUE(adapter.connect().connected);

    auto sequence = make_valid_sequence("cmd-concurrent-duplicate", "seq-concurrent-duplicate");
    ASSERT_TRUE(adapter.prepare(sequence, 1000).prepared);

    std::atomic<bool> ready{false};
    std::vector<layer4::ExecutionResult> results;
    std::mutex results_mutex;

    auto worker = [&](int) {
        while (!ready.load()) std::this_thread::yield();
        const auto result = adapter.execute(sequence, 1000);
        std::lock_guard lock(results_mutex);
        results.push_back(result);
    };

    std::thread first(worker, 1);
    std::thread second(worker, 2);
    ready = true;
    first.join();
    second.join();

    ASSERT_EQ(results.size(), 2u);
    EXPECT_EQ(results[0].execution_id, results[1].execution_id);
}

TEST(ArduPilotAdapterTests, PlaneModeUsesPlaneCustomModeNumbers) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet(1, 1, MAV_TYPE_FIXED_WING, MAV_AUTOPILOT_ARDUPILOTMEGA, 11, false)));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().mode_valid; }));
    const auto telemetry = transport.get_telemetry();
    EXPECT_EQ(telemetry.mode, ArduPilotMode::RTL);
    EXPECT_EQ(telemetry.mode_name, "RTL");
    EXPECT_FALSE(telemetry.armed);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, UnsupportedModeCanBeFreshButRemainsUnknown) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet(1, 1, MAV_TYPE_QUADROTOR, MAV_AUTOPILOT_ARDUPILOTMEGA, 99, false)));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    const auto telemetry = transport.get_telemetry();
    EXPECT_TRUE(telemetry.heartbeat_fresh);
    EXPECT_TRUE(telemetry.mode_fresh);
    EXPECT_FALSE(telemetry.mode_valid);
    EXPECT_EQ(telemetry.mode, ArduPilotMode::UNKNOWN);
    EXPECT_FALSE(transport.is_telemetry_fresh(0));
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, UnexpectedComponentTelemetryAndMalformedPacketsAreIgnored) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send_corrupt(heartbeat_packet()));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    EXPECT_FALSE(transport.get_telemetry().vehicle_identified);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet(1, 2)));
    ASSERT_TRUE(sender.send(altitude_packet(2, 1)));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    const auto telemetry = transport.get_telemetry();
    EXPECT_FALSE(telemetry.has_position);
    EXPECT_FALSE(telemetry.has_altitude);
    EXPECT_TRUE(telemetry.heartbeat_fresh);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, ReconnectionStartsWithUnavailableTelemetry) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    auto config = mavlink_config(port);
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    transport.disconnect();

    ASSERT_TRUE(transport.connect());
    auto telemetry = transport.get_telemetry();
    EXPECT_TRUE(telemetry.connected);
    EXPECT_FALSE(telemetry.vehicle_identified);
    EXPECT_FALSE(telemetry.has_position);
    EXPECT_FALSE(telemetry.has_altitude);
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().heartbeat_fresh; }));
    telemetry = transport.get_telemetry();
    EXPECT_FALSE(telemetry.position_fresh);
    EXPECT_FALSE(telemetry.altitude_fresh);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, ConcurrentTelemetryReadsAndReceiveShutdownAreSafe) {
    const auto port = reserve_udp_port();
    ASSERT_NE(port, 0u);
    MavlinkArduPilotTransport transport(mavlink_config(port));
    ASSERT_TRUE(transport.connect());
    MavlinkUdpSender sender(port);
    std::atomic<bool> reading{true};
    std::thread reader([&]() {
        while (reading.load()) {
            const auto telemetry = transport.get_telemetry();
            static_cast<void>(telemetry.heartbeat_fresh);
            static_cast<void>(transport.last_command());
        }
    });
    ASSERT_TRUE(sender.send(heartbeat_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().vehicle_identified; }));
    ASSERT_TRUE(sender.send(global_position_packet()));
    ASSERT_TRUE(sender.send(altitude_packet()));
    ASSERT_TRUE(wait_until([&]() { return transport.get_telemetry().altitude_fresh; }));
    transport.disconnect();
    reading = false;
    reader.join();
    EXPECT_FALSE(transport.is_connected());
    EXPECT_FALSE(transport.get_telemetry().vehicle_identified);
}

TEST(ArduPilotAdapterTests, LoopbackMissionUploadRequiresAckAndMatchingReadback) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port, 1, false, true, false, true, 4, true, false);
    ASSERT_TRUE(sitl.valid());
    MavlinkArduPilotTransport transport(
        mission_upload_config(local_port, sitl.port()));
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified &&
               transport.is_telemetry_fresh(1000);
    }));

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "upload-once", 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_TRUE(result.upload_acknowledged);
    EXPECT_EQ(result.upload_ack["message"], "MISSION_ACK");
    EXPECT_EQ(result.upload_ack["type"], MAV_MISSION_ACCEPTED);
    EXPECT_EQ(result.upload_ack["mission_type"], MAV_MISSION_TYPE_MISSION);
    EXPECT_FALSE(result.readback_verified);
    EXPECT_NE(result.reason.find("provenance is indeterminate"), std::string::npos);
    EXPECT_EQ(result.readback_item_count, 3u);
    ASSERT_EQ(result.item_comparisons.size(), 3u);
    EXPECT_EQ(result.item_comparisons[0]["kind"], "home_position");
    EXPECT_TRUE(result.item_comparisons[0]["matched"].get<bool>());
    EXPECT_EQ(result.item_comparisons[0]["reference_status"], "AVAILABLE");
    EXPECT_EQ(result.item_comparisons[0]["expected"]["source"]["message"],
              "HOME_POSITION");
    EXPECT_TRUE(result.item_comparisons[1]["matched"].get<bool>());
    EXPECT_EQ(result.item_comparisons[1]["actual"]["command"], MAV_CMD_NAV_WAYPOINT);
    EXPECT_EQ(result.item_count, 2u);
    EXPECT_EQ(result.scope, "AMSL_WAYPOINT_ROUTE_STORAGE_ONLY");
    ASSERT_EQ(result.lifecycle.size(), 3U);
    EXPECT_EQ(result.lifecycle[0]["state"], "SUBMITTED");
    EXPECT_EQ(result.lifecycle[1]["state"], "ACKNOWLEDGED");
    EXPECT_EQ(result.lifecycle[2]["state"], "UNKNOWN");
    EXPECT_NE(result.lifecycle[0]["evidence"].get<std::string>().find(
                  "remote receipt is not inferred"),
              std::string::npos);
    EXPECT_TRUE(result.safety_gate_passed);
    EXPECT_FALSE(result.vehicle_armed_at_submission);
    EXPECT_TRUE(result.vehicle_armed_valid_at_submission);
    EXPECT_EQ(result.vehicle_mode, "GUIDED");
    EXPECT_TRUE(result.vehicle_mode_valid_at_submission);
    EXPECT_EQ(sitl.mission_count_messages(), 1u);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    EXPECT_FALSE(transport.supports_intent("WAYPOINT_NAVIGATION"));
    EXPECT_FALSE(transport.send_command(
        make_amsl_upload_sequence(), "generic-command", 1000));
    EXPECT_EQ(transport.upload_mission(
                  make_amsl_upload_sequence(), "upload-once", 1000).outcome,
              MissionUploadOutcome::REJECTED);
    EXPECT_EQ(sitl.mission_count_messages(), 1u);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, ArduPilotEkfStatusPassesHealthGateAndIntervalAckIsVerified) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.mission_readiness_window_ms = 80;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry(true, true, true, 3, true);
    sitl.enable_telemetry_streaming(true, true);

    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.estimator_interval_request_ack_received &&
               telemetry.estimator_interval_request_acknowledged &&
               telemetry.estimator_status_format ==
                   EstimatorTelemetryFormat::EKF_STATUS_REPORT;
    }));
    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "ekf-status-ready", 1000);
    EXPECT_TRUE(result.safety_gate_passed);
    EXPECT_EQ(result.telemetry_readiness.value("status", ""), "READY");
    EXPECT_EQ(result.telemetry_readiness["checks"]["estimator_health"]["format"],
              "EKF_STATUS_REPORT");
    EXPECT_EQ(result.telemetry_readiness["checks"]["estimator_health"]["source_system"],
              1);
    EXPECT_EQ(result.telemetry_readiness["checks"]["estimator_health"]["source_component"],
              1);
    EXPECT_EQ(result.telemetry_readiness["checks"]["estimator_health"]
                  ["interval_request"]["status"],
              "ACKNOWLEDGED");
    EXPECT_TRUE(result.telemetry_readiness["checks"]["estimator_health"]
                    ["interval_request"]["ack_received"].get<bool>());
    EXPECT_EQ(sitl.last_estimator_interval_message_id(),
              MAVLINK_MSG_ID_EKF_STATUS_REPORT);
    EXPECT_GE(sitl.estimator_interval_requests(), 1u);
    EXPECT_EQ(sitl.mission_count_messages(), 1u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, ReadOnlyTelemetryReadinessUsesProductionTransportAndCaptureObserver) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    std::atomic<unsigned> captured_rx{0};
    std::atomic<unsigned> captured_tx{0};
    auto config = mission_upload_config(local_port, sitl.port());
    config.mavlink_datagram_observer =
        [&](bool outgoing, const std::string&, std::uint16_t,
            const std::uint8_t*, std::size_t) {
            (outgoing ? captured_tx : captured_rx)++;
        };
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry(true, true, true, 3, true);
    sitl.enable_telemetry_streaming(true, true);

    ASSERT_TRUE(wait_until([&]() {
        return transport.get_read_only_telemetry_readiness().value(
                   "status", "NOT_READY") == "READY";
    }));
    const auto readiness = transport.get_read_only_telemetry_readiness();
    EXPECT_EQ(readiness["checks"]["vehicle_identity"]["observed_system_id"], 1);
    EXPECT_TRUE(readiness["checks"]["vehicle_identity"]["endpoint_is_loopback"]);
    EXPECT_EQ(readiness["checks"]["estimator_interval_request"]["result"],
              MAV_RESULT_ACCEPTED);
    EXPECT_EQ(readiness["checks"]["estimator_health"]["format"],
              "EKF_STATUS_REPORT");
    EXPECT_TRUE(readiness["checks"]["gps"]["passed"]);
    EXPECT_TRUE(readiness["checks"]["global_position"]["passed"]);
    EXPECT_TRUE(readiness["checks"]["home_position"]["passed"]);
    EXPECT_TRUE(readiness["checks"]["gps_global_consistency"]["passed"]);
    EXPECT_TRUE(readiness["checks"]["required_stream_interval_requests"]["passed"]);
    EXPECT_EQ(readiness["checks"]["required_stream_interval_requests"]["requests"].size(),
              5U);
    EXPECT_TRUE(readiness["requests"]["home_position"]["accepted"]);
    EXPECT_EQ(readiness["requests"]["home_position"]["command"],
              "MAV_CMD_GET_HOME_POSITION");
    EXPECT_GE(captured_rx.load(), 1u);
    EXPECT_GE(captured_tx.load(), 1u);
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, AcceptedHomeRequestAckWithoutTelemetryDoesNotPassReadiness) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    sitl.acknowledge_home_request_without_telemetry();
    auto config = mission_upload_config(local_port, sitl.port());
    config.heartbeat_timeout_ms = 250;
    config.mission_readiness_window_ms = 25;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry(true, false, true, 3, true);

    ASSERT_TRUE(wait_until([&]() {
        return transport.get_read_only_telemetry_readiness()
            ["requests"]["home_position"]["ack_received"].get<bool>();
    }));
    const auto readiness = transport.get_read_only_telemetry_readiness();
    EXPECT_TRUE(readiness["requests"]["home_position"]
                    ["acknowledged"].get<bool>());
    EXPECT_EQ(readiness["requests"]["home_position"]["command_id"],
              MAV_CMD_GET_HOME_POSITION);
    EXPECT_FALSE(readiness["checks"]["home_position"]["available"].get<bool>());
    EXPECT_FALSE(readiness["checks"]["home_position"]["passed"].get<bool>());
    EXPECT_EQ(readiness.value("status", ""), "NOT_READY");

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "home-ack-without-frame", 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_FALSE(result.safety_gate_passed);
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, ValidHomeTelemetryPassesDespiteRejectedHomeRequest) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    sitl.set_home_request_ack_result(MAV_RESULT_FAILED);
    auto config = mission_upload_config(local_port, sitl.port());
    config.heartbeat_timeout_ms = 250;
    config.mission_readiness_window_ms = 25;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry(true, true, true, 3, true);
    sitl.enable_telemetry_streaming(true, true);

    ASSERT_TRUE(wait_until([&]() {
        const auto readiness = transport.get_read_only_telemetry_readiness();
        return readiness.value("status", "NOT_READY") == "READY" &&
               readiness["requests"]["home_position"]["ack_received"].get<bool>();
    }));
    const auto readiness = transport.get_read_only_telemetry_readiness();
    EXPECT_TRUE(readiness["checks"]["home_position"]["passed"].get<bool>());
    EXPECT_FALSE(readiness["requests"]["home_position"]["accepted"].get<bool>());
    EXPECT_EQ(readiness["requests"]["home_position"]["result"], MAV_RESULT_FAILED);
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, CommonEstimatorStatusRemainsSupported) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.mission_readiness_window_ms = 50;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    sitl.enable_telemetry_streaming();

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "common-estimator-ready", 1000);
    EXPECT_TRUE(result.safety_gate_passed);
    EXPECT_EQ(result.telemetry_readiness["checks"]["estimator_health"]["format"],
              "ESTIMATOR_STATUS");
    EXPECT_EQ(sitl.mission_count_messages(), 1u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, DeniedEstimatorIntervalRequestIsNotReportedAsSuccessful) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    sitl.set_interval_ack_result(MAV_RESULT_DENIED);
    auto config = mission_upload_config(local_port, sitl.port());
    config.heartbeat_timeout_ms = 100;
    config.mission_readiness_window_ms = 25;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry(true, true, false);

    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().estimator_interval_request_status ==
               "REJECTED_RESULT_2";
    }));
    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "denied-ekf-request", 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_FALSE(result.telemetry_readiness["checks"]["estimator_health"]["passed"]
                     .get<bool>());
    EXPECT_EQ(result.telemetry_readiness["checks"]["estimator_health"]
                  ["interval_request"]["status"],
              "REJECTED_RESULT_2");
    EXPECT_TRUE(result.telemetry_readiness["checks"]["estimator_health"]
                    ["interval_request"]["ack_received"].get<bool>());
    EXPECT_FALSE(result.telemetry_readiness["checks"]["estimator_health"]
                     ["interval_request"]["acknowledged"].get<bool>());
    EXPECT_EQ(sitl.last_estimator_interval_message_id(),
              MAVLINK_MSG_ID_EKF_STATUS_REPORT);
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, WrongSourceAndMalformedEkfStatusFailClosed) {
    const auto run_rejection = [](bool malformed) {
        const auto local_port = reserve_udp_port();
        EXPECT_NE(local_port, 0u);
        MissionSitlPeer sitl(local_port);
        EXPECT_TRUE(sitl.valid());
        auto config = mission_upload_config(local_port, sitl.port());
        config.heartbeat_timeout_ms = 100;
        config.mission_readiness_window_ms = 25;
        MavlinkArduPilotTransport transport(config);
        EXPECT_TRUE(transport.connect());
        sitl.publish_telemetry(true, true, false);
        if (malformed) {
            sitl.publish_malformed_ekf_status();
        } else {
            sitl.publish_ekf_status_from(2);
        }

        const auto result = transport.upload_mission(
            make_amsl_upload_sequence(),
            malformed ? "malformed-ekf" : "wrong-source-ekf", 1000);
        EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
        EXPECT_FALSE(result.telemetry_readiness["checks"]["estimator_health"]["passed"]
                         .get<bool>());
        EXPECT_EQ(sitl.mission_count_messages(), 0u);
        transport.disconnect();
    };
    run_rejection(false);
    run_rejection(true);
}

TEST(ArduPilotAdapterTests, UnhealthyEkfFlagsAndEstimatorFaultResetReadiness) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.heartbeat_timeout_ms = 250;
    config.mission_readiness_window_ms = 120;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry(true, true, true, 3, true);
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().estimator_status_format ==
               EstimatorTelemetryFormat::EKF_STATUS_REPORT;
    }));
    std::thread inject_estimator_fault([&]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(45));
        sitl.publish_ekf_status(static_cast<std::uint16_t>(
            EKF_ATTITUDE | EKF_VELOCITY_HORIZ | EKF_VELOCITY_VERT |
            EKF_POS_HORIZ_ABS | EKF_POS_VERT_ABS | EKF_GPS_GLITCHING));
    });

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "ekf-fault-resets-window", 1000);
    inject_estimator_fault.join();
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_FALSE(result.telemetry_readiness["checks"]["estimator_health"]["passed"]
                     .get<bool>());
    EXPECT_EQ(result.telemetry_readiness.value("status", ""), "NOT_READY");
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, StaleEkfStatusFailsWhileOtherTelemetryRemainsFresh) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.heartbeat_timeout_ms = 500;
    config.position_max_age_ms = 100;
    config.altitude_max_age_ms = 100;
    config.mission_readiness_window_ms = 150;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry(true, true, true, 3, true);
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().estimator_status_fresh;
    }));
    sitl.enable_telemetry_streaming(false);

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "stale-ekf-status", 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_FALSE(result.telemetry_readiness["checks"]["estimator_health"]["passed"]
                     .get<bool>());
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadFailsClosedOnUnreadyTelemetry) {
    const auto verify_not_ready = [](
        const std::function<void(MissionSitlPeer&)>& publish,
        const std::string& failed_check) {
        const auto local_port = reserve_udp_port();
        EXPECT_NE(local_port, 0u);
        MissionSitlPeer sitl(local_port);
        EXPECT_TRUE(sitl.valid());
        auto config = mission_upload_config(local_port, sitl.port());
        config.heartbeat_timeout_ms = 80;
        config.mission_readiness_window_ms = 20;
        MavlinkArduPilotTransport transport(config);
        EXPECT_TRUE(transport.connect());
        publish(sitl);
        EXPECT_TRUE(wait_until([&]() {
            return transport.get_telemetry().vehicle_identified;
        }));

        const auto result = transport.upload_mission(
            make_amsl_upload_sequence(), "unready-telemetry", 1000);
        EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
        EXPECT_FALSE(result.safety_gate_passed);
        EXPECT_EQ(result.telemetry_readiness.value("status", ""), "NOT_READY");
        EXPECT_FALSE(result.telemetry_readiness["checks"][failed_check]["passed"].get<bool>());
        EXPECT_EQ(sitl.mission_count_messages(), 0u);
        transport.disconnect();
    };

    verify_not_ready([](MissionSitlPeer& sitl) {
        sitl.publish_telemetry(false, true, true);
    }, "gps");
    verify_not_ready([](MissionSitlPeer& sitl) {
        sitl.publish_telemetry(true, true, true, 1);
    }, "gps");
    verify_not_ready([](MissionSitlPeer& sitl) {
        sitl.publish_telemetry();
        sitl.publish_position(0, 0, 0);
    }, "global_position");
    verify_not_ready([](MissionSitlPeer& sitl) {
        sitl.publish_telemetry();
        sitl.publish_position(910000000, -1224194000);
    }, "global_position");
    verify_not_ready([](MissionSitlPeer& sitl) {
        sitl.publish_telemetry();
        sitl.publish_position(377749000, -1810000000);
    }, "global_position");
    verify_not_ready([](MissionSitlPeer& sitl) {
        sitl.publish_telemetry(true, false, true);
    }, "home_position");
    verify_not_ready([](MissionSitlPeer& sitl) {
        sitl.publish_telemetry();
        sitl.publish_home(0, 0, 0);
    }, "home_position");
    verify_not_ready([](MissionSitlPeer& sitl) {
        sitl.publish_telemetry(true, true, false);
    }, "estimator_health");
    verify_not_ready([](MissionSitlPeer& sitl) {
        sitl.publish_telemetry();
        sitl.publish_estimator_status(0);
    }, "estimator_health");
    verify_not_ready([](MissionSitlPeer& sitl) {
        sitl.publish_telemetry();
        sitl.publish_gps(3, 377759000, -1224194000);
    }, "gps_global_consistency");
    verify_not_ready([](MissionSitlPeer& sitl) {
        sitl.publish_telemetry();
        sitl.publish_gps(3, 377749000, -1224194000, 200000);
    }, "gps_global_consistency");
}

TEST(ArduPilotAdapterTests, MissionUploadRejectsStaleRequiredTelemetry) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.heartbeat_timeout_ms = 80;
    config.position_max_age_ms = 5;
    config.mission_readiness_window_ms = 20;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified;
    }));
    std::this_thread::sleep_for(std::chrono::milliseconds(15));

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "stale-telemetry", 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_FALSE(result.safety_gate_passed);
    EXPECT_EQ(result.telemetry_readiness.value("status", ""), "NOT_READY");
    EXPECT_FALSE(result.telemetry_readiness["checks"]["global_position"]["passed"].get<bool>());
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadRequiresTelemetryToRemainReadyForWindow) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.heartbeat_timeout_ms = 250;
    config.mission_readiness_window_ms = 100;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry(true, true, true, 3, true);
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.vehicle_identified && telemetry.has_gps &&
               telemetry.has_home_position && telemetry.has_estimator_status &&
               telemetry.estimator_status_format ==
                   EstimatorTelemetryFormat::EKF_STATUS_REPORT;
    }));
    sitl.enable_telemetry_streaming(true, true);

    const auto ready_result = transport.upload_mission(
        make_amsl_upload_sequence(), "stable-telemetry", 1000);
    EXPECT_TRUE(ready_result.safety_gate_passed);
    EXPECT_EQ(ready_result.telemetry_readiness.value("status", ""), "READY");
    EXPECT_GE(ready_result.telemetry_readiness["stable_duration_ms"].get<std::int64_t>(), 100);
    EXPECT_EQ(sitl.mission_count_messages(), 1u);

    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadHonorsFiveSecondReadinessWindow) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.mission_readiness_window_ms = 5000;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry(true, true, true, 3, true);
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.vehicle_identified && telemetry.has_gps &&
               telemetry.has_home_position && telemetry.has_estimator_status &&
               telemetry.estimator_status_format ==
                   EstimatorTelemetryFormat::EKF_STATUS_REPORT;
    }));
    sitl.enable_telemetry_streaming(true, true);

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "five-second-stability", 1000);
    EXPECT_TRUE(result.safety_gate_passed);
    EXPECT_EQ(result.telemetry_readiness.value("status", ""), "READY");
    EXPECT_EQ(result.telemetry_readiness["checks"]["estimator_health"]["format"],
              "EKF_STATUS_REPORT");
    EXPECT_EQ(result.telemetry_readiness["observation_window_ms"].get<std::uint32_t>(), 5000u);
    EXPECT_GE(result.telemetry_readiness["stable_duration_ms"].get<std::int64_t>(), 5000);
    EXPECT_EQ(sitl.mission_count_messages(), 1u);

    transport.disconnect();
}

TEST(ArduPilotAdapterTests, BriefValidTelemetryCannotSatisfyReadinessWindow) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.heartbeat_timeout_ms = 150;
    config.mission_readiness_window_ms = 100;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport.get_telemetry();
        return telemetry.vehicle_identified && telemetry.has_gps &&
               telemetry.has_home_position && telemetry.has_estimator_status;
    }));

    std::thread invalidate_telemetry([&]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(35));
        sitl.publish_estimator_status(0);
    });
    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "briefly-valid-telemetry", 1000);
    invalidate_telemetry.join();

    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_FALSE(result.safety_gate_passed);
    EXPECT_EQ(result.telemetry_readiness.value("status", ""), "NOT_READY");
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadRejectsUnexpectedRequestAndAckMissionTypes) {
    const auto run_with_wrong_type = [](bool wrong_ack, bool legacy_request) {
        const auto local_port = reserve_udp_port();
        EXPECT_NE(local_port, 0u);
        MissionSitlPeer sitl(local_port);
        EXPECT_TRUE(sitl.valid());
        sitl.set_legacy_upload_request(legacy_request);
        if (wrong_ack) {
            sitl.set_mission_ack_type(MAV_MISSION_TYPE_FENCE);
        } else {
            sitl.set_upload_request_mission_type(MAV_MISSION_TYPE_FENCE);
        }
        MavlinkArduPilotTransport transport(
            mission_upload_config(local_port, sitl.port()));
        EXPECT_TRUE(transport.connect());
        sitl.publish_telemetry();
        EXPECT_TRUE(wait_until([&]() {
            return transport.get_telemetry().vehicle_identified &&
                   transport.is_telemetry_fresh(1000);
        }));

        const auto result = transport.upload_mission(
            make_amsl_upload_sequence(),
            wrong_ack ? "wrong-ack-mission-type" :
                (legacy_request ? "wrong-legacy-request-mission-type" :
                                  "wrong-request-mission-type"),
            1000);
        EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN);
        EXPECT_NE(result.reason.find("unexpected mission type"), std::string::npos);
        EXPECT_FALSE(result.upload_acknowledged);
        EXPECT_EQ(sitl.mission_count_messages(), 1u);
        EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
        transport.disconnect();
    };

    run_with_wrong_type(false, false);
    run_with_wrong_type(false, true);
    run_with_wrong_type(true, false);
}

TEST(ArduPilotAdapterTests, MissionUploadRejectsDuplicateAndOutOfRangeRequests) {
    const auto run_with_invalid_request = [](bool duplicate) {
        const auto local_port = reserve_udp_port();
        EXPECT_NE(local_port, 0u);
        MissionSitlPeer sitl(local_port);
        EXPECT_TRUE(sitl.valid());
        if (duplicate) {
            sitl.set_duplicate_upload_request_before_next(true);
        } else {
            sitl.set_upload_request_sequence(99);
        }
        MavlinkArduPilotTransport transport(
            mission_upload_config(local_port, sitl.port()));
        EXPECT_TRUE(transport.connect());
        sitl.publish_telemetry();
        EXPECT_TRUE(wait_until([&]() {
            return transport.get_telemetry().vehicle_identified &&
                   transport.is_telemetry_fresh(1000);
        }));

        const auto result = transport.upload_mission(
            make_amsl_upload_sequence(),
            duplicate ? "duplicate-upload-request" : "out-of-range-upload-request",
            1000);
        EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN);
        EXPECT_FALSE(result.upload_acknowledged);
        EXPECT_NE(result.reason.find("invalid or duplicate mission item"),
                  std::string::npos);
        EXPECT_EQ(sitl.mission_count_messages(), 1u);
        EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
        transport.disconnect();
    };

    run_with_invalid_request(true);
    run_with_invalid_request(false);
}

TEST(ArduPilotAdapterTests, MissionUploadRejectsUnexpectedReadbackCountAndItemTypes) {
    const auto run_with_wrong_type = [](bool wrong_item) {
        const auto local_port = reserve_udp_port();
        EXPECT_NE(local_port, 0u);
        MissionSitlPeer sitl(local_port);
        EXPECT_TRUE(sitl.valid());
        if (wrong_item) {
            sitl.set_readback_item_type(MAV_MISSION_TYPE_FENCE);
        } else {
            sitl.set_readback_count_type(MAV_MISSION_TYPE_FENCE);
        }
        MavlinkArduPilotTransport transport(
            mission_upload_config(local_port, sitl.port()));
        EXPECT_TRUE(transport.connect());
        sitl.publish_telemetry();
        EXPECT_TRUE(wait_until([&]() {
            return transport.get_telemetry().vehicle_identified &&
                   transport.is_telemetry_fresh(1000);
        }));

        const auto result = transport.upload_mission(
            make_amsl_upload_sequence(),
            wrong_item ? "wrong-readback-item-type" : "wrong-readback-count-type",
            1000);
        EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN);
        EXPECT_TRUE(result.upload_acknowledged);
        EXPECT_FALSE(result.readback_verified);
        EXPECT_NE(result.reason.find("unexpected mission type"), std::string::npos);
        EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
        transport.disconnect();
    };

    run_with_wrong_type(false);
    run_with_wrong_type(true);
}

TEST(ArduPilotAdapterTests, ArduPilotHomeSequenceZeroIsSeparateFromTcsWaypoints) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(
        local_port, 1, false, true, false, true, 4, false, false,
        false, false, true, false, MAV_MISSION_ACCEPTED, true);
    ASSERT_TRUE(sitl.valid());
    MavlinkArduPilotTransport transport(
        mission_upload_config(local_port, sitl.port()));
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified &&
               transport.is_telemetry_fresh(1000);
    }));
    sitl.publish_home(370000000, -1220000000, 100000);

    const auto sequence = make_prd25_mismatch_sequence();
    const auto controller_items = mission_upload_items_json(sequence);
    ASSERT_EQ(controller_items.size(), sequence.points.size() + 1);
    EXPECT_EQ(controller_items[0]["sequence"], 0);
    EXPECT_EQ(controller_items[0]["latitude_deg"],
              sequence.points.front().position.latitude);
    EXPECT_EQ(controller_items[1]["sequence"], 1);
    EXPECT_EQ(controller_items[1]["latitude_deg"],
              sequence.points.front().position.latitude);
    EXPECT_EQ(controller_items[1]["longitude_deg"],
              sequence.points.front().position.longitude);

    const auto result = transport.upload_mission(
        sequence, "ardupilot-home-sequence-zero", 1000);

    const auto uploaded_items = sitl.stored_mission_items();
    ASSERT_EQ(uploaded_items.size(), 4u)
        << "outcome=" << static_cast<int>(result.outcome)
        << " reason=" << result.reason;
    EXPECT_EQ(uploaded_items[0].seq, 0u);
    EXPECT_EQ(uploaded_items[0].frame, MAV_FRAME_GLOBAL);
    EXPECT_EQ(uploaded_items[0].x, 370000000);
    EXPECT_EQ(uploaded_items[0].y, -1220000000);
    EXPECT_EQ(uploaded_items[1].seq, 1u);
    EXPECT_EQ(uploaded_items[1].frame, MAV_FRAME_GLOBAL_INT);
    EXPECT_EQ(uploaded_items[1].command, MAV_CMD_NAV_WAYPOINT);
    EXPECT_EQ(uploaded_items[1].x, 370000000);
    EXPECT_EQ(uploaded_items[1].y, -1220000022);
    EXPECT_FLOAT_EQ(uploaded_items[1].z, 100.09F);
    EXPECT_EQ(uploaded_items[2].seq, 2u);
    EXPECT_EQ(uploaded_items[2].x, 370000500);
    EXPECT_EQ(uploaded_items[2].y, -1219999511);
    EXPECT_EQ(uploaded_items[3].seq, 3u);
    EXPECT_EQ(uploaded_items[3].x, 370001000);
    EXPECT_EQ(uploaded_items[3].y, -1219999000);

    EXPECT_EQ(result.upload_acknowledged, true);
    EXPECT_EQ(result.upload_ack["type"], MAV_MISSION_ACCEPTED);
    EXPECT_EQ(result.readback_item_count, 4u);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_FALSE(result.readback_verified);
    ASSERT_EQ(result.item_comparisons.size(), 1u);
    EXPECT_EQ(result.item_comparisons[0]["kind"], "home_position");
    EXPECT_EQ(result.item_comparisons[0]["reference_status"], "AVAILABLE");
    EXPECT_FALSE(result.item_comparisons[0]["matched"].get<bool>());
    EXPECT_EQ(result.item_comparisons[0]["mismatch"], "position");
    EXPECT_EQ(result.item_comparisons[0]["actual"]["latitude_deg"], 0.0);
    EXPECT_EQ(result.item_comparisons[0]["actual"]["longitude_deg"], 0.0);
    EXPECT_EQ(result.item_comparisons[0]["actual"]["altitude_amsl_m"], 0.0);
    EXPECT_EQ(sitl.mission_item_requests(), 1u);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    ASSERT_EQ(result.lifecycle.size(), 3u);
    EXPECT_EQ(result.lifecycle[1]["state"], "ACKNOWLEDGED");
    EXPECT_EQ(result.lifecycle[2]["state"], "FAILED");
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadRemainsUnknownWhenReadbackTimesOutAfterAck) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(
        local_port, 1, false, true, false, true, 4,
        false, false, false, false, false);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.mission_protocol_timeout_ms = 80;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified &&
               transport.is_telemetry_fresh(1000);
    }));

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "readback-timeout-after-ack", 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_TRUE(result.upload_acknowledged);
    EXPECT_EQ(result.upload_ack["type"], MAV_MISSION_ACCEPTED);
    EXPECT_FALSE(result.readback_verified);
    EXPECT_EQ(result.readback_item_count, 0u);
    EXPECT_TRUE(result.item_comparisons.empty());
    EXPECT_EQ(sitl.mission_count_messages(), 1u);
    EXPECT_EQ(sitl.mission_list_requests(), 1u);
    ASSERT_EQ(result.lifecycle.size(), 3u);
    EXPECT_EQ(result.lifecycle[1]["state"], "ACKNOWLEDGED");
    EXPECT_EQ(result.lifecycle[2]["state"], "UNKNOWN");
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadRevalidatesIsolationBeforeReadback) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    unsigned isolation_checks = 0;
    config.before_mission_readback_check = [&] {
        ++isolation_checks;
        SitlNetworkIsolationEvidence evidence;
        evidence.verified = false;
        evidence.reason = "synthetic isolation change";
        return evidence;
    };
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified &&
               transport.is_telemetry_fresh(1000);
    }));

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "readback-isolation-reject", 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_TRUE(result.upload_acknowledged);
    EXPECT_FALSE(result.readback_verified);
    EXPECT_EQ(isolation_checks, 1U);
    EXPECT_FALSE(result.isolation_before_readback["verified"].get<bool>());
    EXPECT_EQ(result.isolation_before_readback["reason"], "synthetic isolation change");
    EXPECT_EQ(sitl.mission_count_messages(), 1U);
    EXPECT_EQ(sitl.mission_list_requests(), 0U);
    ASSERT_EQ(result.lifecycle.size(), 3U);
    EXPECT_EQ(result.lifecycle[1]["state"], "ACKNOWLEDGED");
    EXPECT_EQ(result.lifecycle[2]["state"], "UNKNOWN");
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadReportsControllerAckRejectionAsFailure) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port, 1, false, true, false, true, 4,
                         false, false, false, false, true, false,
                         MAV_MISSION_DENIED);
    ASSERT_TRUE(sitl.valid());
    MavlinkArduPilotTransport transport(
        mission_upload_config(local_port, sitl.port()));
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified &&
               transport.is_telemetry_fresh(1000);
    }));

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "rejected-ack", 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_FALSE(result.upload_acknowledged);
    ASSERT_FALSE(result.lifecycle.empty());
    EXPECT_EQ(result.lifecycle.back()["state"], "FAILED");
    EXPECT_EQ(sitl.mission_count_messages(), 1u);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadRequiresExplicitReachableLoopbackEndpoint) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto missing_endpoint_config = mavlink_config(local_port);
    missing_endpoint_config.mission_target_host.clear();
    missing_endpoint_config.mission_target_port = 0;
    MavlinkArduPilotTransport missing_endpoint(missing_endpoint_config);
    ASSERT_TRUE(missing_endpoint.connect());
    const auto missing_result = missing_endpoint.upload_mission(
        make_amsl_upload_sequence(), "missing-endpoint", 1000);
    EXPECT_EQ(missing_result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_FALSE(missing_result.safety_gate_passed);
    EXPECT_NE(missing_result.reason.find("explicit mission target"),
              std::string::npos);
    missing_endpoint.disconnect();

    const auto disconnected_local_port = reserve_udp_port();
    const auto unreachable_target_port = reserve_udp_port();
    ASSERT_NE(disconnected_local_port, 0u);
    ASSERT_NE(unreachable_target_port, 0u);
    auto unreachable_config = mission_upload_config(
        disconnected_local_port, unreachable_target_port);
    unreachable_config.heartbeat_timeout_ms = 60;
    MavlinkArduPilotTransport unreachable_target(unreachable_config);
    ASSERT_TRUE(unreachable_target.connect());
    const auto unreachable_result = unreachable_target.upload_mission(
        make_amsl_upload_sequence(), "unreachable-loopback-target", 1000);
    EXPECT_EQ(unreachable_result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_FALSE(unreachable_result.safety_gate_passed);
    EXPECT_NE(unreachable_result.reason.find("No fresh validated heartbeat"),
              std::string::npos);
    unreachable_target.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadRejectsArmedVehicleBeforeSending) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port, 1, true);
    ASSERT_TRUE(sitl.valid());
    MavlinkArduPilotTransport transport(
        mission_upload_config(local_port, sitl.port()));
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified &&
               transport.is_telemetry_fresh(1000);
    }));

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "armed-upload", 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_TRUE(result.vehicle_armed_valid_at_submission);
    EXPECT_TRUE(result.vehicle_armed_at_submission);
    EXPECT_FALSE(result.safety_gate_passed);
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadRejectsAutoModeBeforeSending) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port, 1, false, true, false, true, 3);
    ASSERT_TRUE(sitl.valid());
    MavlinkArduPilotTransport transport(
        mission_upload_config(local_port, sitl.port()));
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified &&
               transport.is_telemetry_fresh(1000);
    }));

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "auto-mode-upload", 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_TRUE(result.vehicle_mode_valid_at_submission);
    EXPECT_EQ(result.vehicle_mode, "AUTO");
    EXPECT_FALSE(result.safety_gate_passed);
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, AdapterUploadEvidenceDoesNotCreateExecutionStatus) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    const auto config = mission_upload_config(local_port, sitl.port());
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport->get_telemetry().vehicle_identified &&
               transport->is_telemetry_fresh(1000);
    }));

    const auto result = adapter.upload_validated_mission(
        make_amsl_upload_sequence(), 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_TRUE(result.upload_acknowledged);
    EXPECT_FALSE(result.readback_verified);
    const auto status = adapter.get_execution_status(result.upload_id);
    EXPECT_FALSE(status.status.has_value());
    EXPECT_EQ(sitl.mission_count_messages(), 1u);
    adapter.disconnect();
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionReadinessAcceptsFreshHeartbeatWithoutStateTelemetry) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    const auto config = mission_upload_config(local_port, sitl.port());
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_heartbeat_only();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_read_only_mission_readiness().heartbeat_fresh;
    }));

    const auto readiness = transport.get_read_only_mission_readiness();
    EXPECT_TRUE(readiness.ready()) << readiness.failure_reason;
    EXPECT_TRUE(readiness.connected);
    EXPECT_TRUE(readiness.heartbeat_received);
    EXPECT_TRUE(readiness.heartbeat_fresh);
    EXPECT_EQ(readiness.observed_system_id, config.expected_system_id);
    EXPECT_EQ(readiness.observed_component_id, config.expected_component_id);
    EXPECT_EQ(readiness.expected_system_id, config.expected_system_id);
    EXPECT_EQ(readiness.expected_component_id, config.expected_component_id);
    EXPECT_TRUE(readiness.identity_verified);
    EXPECT_TRUE(readiness.endpoint_verified);
    EXPECT_TRUE(readiness.mission_read_supported);
    EXPECT_EQ(readiness.endpoint, "127.0.0.1:" + std::to_string(sitl.port()));
    EXPECT_EQ(readiness.to_json()["ready"], true);

    const auto telemetry = transport.get_telemetry();
    EXPECT_FALSE(telemetry.position_fresh);
    EXPECT_FALSE(telemetry.altitude_fresh);
    EXPECT_FALSE(telemetry.heading_fresh);
    EXPECT_FALSE(transport.is_telemetry_fresh(0));
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionReadinessRejectsMissingAndStaleHeartbeats) {
    {
        const auto local_port = reserve_udp_port();
        ASSERT_NE(local_port, 0u);
        MissionSitlPeer sitl(local_port);
        ASSERT_TRUE(sitl.valid());
        const auto config = mission_upload_config(local_port, sitl.port());
        MavlinkArduPilotTransport transport(config);
        ASSERT_TRUE(transport.connect());

        const auto readiness = transport.get_read_only_mission_readiness();
        EXPECT_FALSE(readiness.ready());
        EXPECT_FALSE(readiness.heartbeat_received);
        EXPECT_FALSE(readiness.heartbeat_fresh);
        EXPECT_NE(readiness.failure_reason.find("No validated ArduPilot heartbeat"),
                  std::string::npos);
        transport.disconnect();
    }

    {
        const auto local_port = reserve_udp_port();
        ASSERT_NE(local_port, 0u);
        MissionSitlPeer sitl(local_port);
        ASSERT_TRUE(sitl.valid());
        auto config = mission_upload_config(local_port, sitl.port());
        config.heartbeat_timeout_ms = 40;
        MavlinkArduPilotTransport transport(config);
        ASSERT_TRUE(transport.connect());
        sitl.publish_heartbeat_only();
        ASSERT_TRUE(wait_until([&]() {
            return transport.get_read_only_mission_readiness().heartbeat_fresh;
        }));
        std::this_thread::sleep_for(std::chrono::milliseconds(60));

        const auto readiness = transport.get_read_only_mission_readiness();
        EXPECT_FALSE(readiness.ready());
        EXPECT_TRUE(readiness.heartbeat_received);
        EXPECT_FALSE(readiness.heartbeat_fresh);
        EXPECT_NE(readiness.failure_reason.find("heartbeat is stale"),
                  std::string::npos);
        transport.disconnect();
    }
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionReadinessRejectsUnexpectedIdentityAndEndpoint) {
    {
        const auto local_port = reserve_udp_port();
        ASSERT_NE(local_port, 0u);
        MissionSitlPeer sitl(local_port, 2);
        ASSERT_TRUE(sitl.valid());
        const auto config = mission_upload_config(local_port, sitl.port());
        MavlinkArduPilotTransport transport(config);
        ASSERT_TRUE(transport.connect());
        sitl.publish_heartbeat_only();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));

        const auto readiness = transport.get_read_only_mission_readiness();
        EXPECT_FALSE(readiness.ready());
        EXPECT_FALSE(readiness.identity_verified);
        EXPECT_FALSE(readiness.heartbeat_received);
        transport.disconnect();
    }

    {
        const auto local_port = reserve_udp_port();
        ASSERT_NE(local_port, 0u);
        MissionSitlPeer sitl(local_port);
        ASSERT_TRUE(sitl.valid());
        const auto config = mission_upload_config(local_port, sitl.port());
        MavlinkArduPilotTransport transport(config);
        ASSERT_TRUE(transport.connect());
        sitl.publish_heartbeat_with_identity(1, 2);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));

        const auto readiness = transport.get_read_only_mission_readiness();
        EXPECT_FALSE(readiness.ready());
        EXPECT_FALSE(readiness.identity_verified);
        EXPECT_FALSE(readiness.heartbeat_received);
        transport.disconnect();
    }

    {
        const auto local_port = reserve_udp_port();
        ASSERT_NE(local_port, 0u);
        MissionSitlPeer sitl(local_port);
        ASSERT_TRUE(sitl.valid());
        auto config = mission_upload_config(local_port, sitl.port());
        config.mission_target_port = 1;
        MavlinkArduPilotTransport transport(config);
        ASSERT_TRUE(transport.connect());
        sitl.publish_heartbeat_only();
        ASSERT_TRUE(wait_until([&]() {
            return transport.get_read_only_mission_readiness().identity_verified;
        }));

        const auto readiness = transport.get_read_only_mission_readiness();
        EXPECT_FALSE(readiness.ready());
        EXPECT_TRUE(readiness.identity_verified);
        EXPECT_FALSE(readiness.endpoint_verified);
        EXPECT_NE(readiness.failure_reason.find("mission endpoint"),
                  std::string::npos);
        transport.disconnect();
    }
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionReadinessRejectsUnsupportedMissionReadCapability) {
    ReadOnlyMissionReadiness readiness;
    readiness.connected = true;
    readiness.heartbeat_received = true;
    readiness.heartbeat_fresh = true;
    readiness.identity_verified = true;
    readiness.endpoint_verified = true;
    readiness.mission_read_supported = true;
    EXPECT_TRUE(readiness.ready());

    readiness.mission_read_supported = false;
    readiness.failure_reason = "Read-only mission protocol is not supported";
    EXPECT_FALSE(readiness.ready());
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationDoesNotRequireCanonicalPositionTelemetry) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    sitl.set_stored_mission(expected_mission_items(sequence));
    const auto config = mission_upload_config(local_port, sitl.port());
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_heartbeat_only();
    ASSERT_TRUE(wait_until([&]() {
        return transport->get_read_only_mission_readiness().ready();
    }));
    const auto telemetry = transport->get_telemetry();
    EXPECT_FALSE(telemetry.position_fresh);
    EXPECT_FALSE(telemetry.altitude_fresh);
    EXPECT_FALSE(telemetry.heading_fresh);
    EXPECT_FALSE(transport->is_telemetry_fresh(1000));

    const auto result = adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN) << result.reason;
    EXPECT_TRUE(result.readiness.ready());
    EXPECT_EQ(result.readiness.endpoint, "127.0.0.1:" + std::to_string(sitl.port()));
    EXPECT_TRUE(result.safety_gate_passed);
    EXPECT_TRUE(result.readback_completed);
    ASSERT_EQ(result.item_comparisons.size(), sequence.points.size() + 1);
    EXPECT_EQ(result.item_comparisons.front()["kind"], "home_position");
    EXPECT_TRUE(result.item_comparisons.front()["matched"].is_null());
    EXPECT_EQ(result.item_comparisons.front()["reference_status"], "UNAVAILABLE");
    EXPECT_EQ(result.item_comparisons.front()["actual"]["latitude_deg"], 37.7749);
    EXPECT_EQ(result.item_comparisons.front()["actual"]["longitude_deg"], -122.4194);
    EXPECT_EQ(result.item_comparisons.front()["actual"]["altitude_amsl_m"], 123.0);
    EXPECT_EQ(sitl.mission_list_requests(), 1u);
    EXPECT_EQ(sitl.mission_item_requests(), sequence.points.size() + 1);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    adapter.disconnect();
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationMatchesTcsAndHomeWithinTolerance) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto stored_items = expected_mission_items(sequence);
    stored_items.front().z += 0.005F;
    sitl.set_stored_mission(std::move(stored_items));
    const auto config = mission_upload_config(local_port, sitl.port());
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport->get_telemetry().vehicle_identified &&
               transport->is_telemetry_fresh(1000);
    }));

    const auto result = adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_TRUE(result.identity_verified);
    EXPECT_TRUE(result.safety_gate_passed);
    EXPECT_TRUE(result.readback_completed);
    EXPECT_EQ(result.expected_item_count, sequence.points.size() + 1);
    EXPECT_EQ(result.stored_item_count, sequence.points.size() + 1);
    ASSERT_EQ(result.item_comparisons.size(), sequence.points.size() + 1);
    EXPECT_EQ(result.item_comparisons.front()["kind"], "home_position");
    EXPECT_TRUE(result.item_comparisons.front()["matched"].get<bool>());
    EXPECT_EQ(result.item_comparisons.front()["reference_status"], "AVAILABLE");
    EXPECT_EQ(result.item_comparisons.front()["expected"]["latitude_deg"], 37.7749);
    EXPECT_EQ(result.item_comparisons.front()["expected"]["longitude_deg"], -122.4194);
    EXPECT_EQ(result.item_comparisons.front()["expected"]["altitude_amsl_m"], 123.0);
    EXPECT_NEAR(result.item_comparisons.front()["actual"]["altitude_amsl_m"].get<double>(),
                123.0, 0.01);
    EXPECT_EQ(result.item_comparisons.front()["comparison_rules"]["altitude_tolerance_m"],
              0.01);
    EXPECT_EQ(result.item_comparisons.front()["expected"]["source"]["system_id"], 1);
    EXPECT_EQ(result.item_comparisons.front()["expected"]["source"]["component_id"], 1);
    for (std::size_t index = 1; index < result.item_comparisons.size(); ++index) {
        EXPECT_TRUE(result.item_comparisons[index].at("matched").get<bool>());
    }
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    EXPECT_EQ(sitl.mission_list_requests(), 1u);
    EXPECT_EQ(sitl.mission_item_requests(), sequence.points.size() + 1);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    EXPECT_FALSE(adapter.get_execution_status(result.verification_id).status.has_value());
    adapter.disconnect();
}

TEST(ArduPilotAdapterTests, HomeReferenceUnavailableWhenMissingStaleInvalidOrWrongIdentity) {
    enum class HomeCase { MISSING, STALE, INVALID, WRONG_IDENTITY };
    const auto verify_without_reference = [](HomeCase home_case) {
        const auto local_port = reserve_udp_port();
        EXPECT_NE(local_port, 0u);
        auto sequence = make_amsl_upload_sequence();
        MissionSitlPeer sitl(local_port);
        EXPECT_TRUE(sitl.valid());
        sitl.set_stored_mission(expected_mission_items(sequence));
        auto config = mission_upload_config(local_port, sitl.port());
        if (home_case == HomeCase::STALE) config.position_max_age_ms = 25;
        auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
        ArduPilotAdapter adapter(transport, config);
        EXPECT_TRUE(adapter.connect().connected);

        sitl.publish_heartbeat_only();
        EXPECT_TRUE(wait_until([&]() {
            return transport->get_telemetry().vehicle_identified;
        }));
        if (home_case == HomeCase::STALE) {
            sitl.publish_home(377749000, -1224194000, 123000);
            EXPECT_TRUE(wait_until([&]() {
                return transport->get_telemetry().has_home_position;
            }));
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        } else if (home_case == HomeCase::INVALID) {
            sitl.publish_home(900000001, -1224194000, 123000);
            EXPECT_TRUE(wait_until([&]() {
                return transport->get_telemetry().has_home_position;
            }));
        } else if (home_case == HomeCase::WRONG_IDENTITY) {
            sitl.publish_home_from_identity(
                2, 1, 377749000, -1224194000, 123000);
        }

        const auto result = adapter.verify_stored_mission(sequence, 1000);
        EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN);
        EXPECT_TRUE(result.readback_completed);
        ASSERT_FALSE(result.item_comparisons.empty());
        EXPECT_TRUE(result.item_comparisons.front()["matched"].is_null());
        if (home_case == HomeCase::STALE) {
            EXPECT_EQ(result.item_comparisons.front()["reference_status"], "STALE");
        } else if (home_case == HomeCase::INVALID) {
            EXPECT_EQ(result.item_comparisons.front()["reference_status"], "INVALID");
        } else {
            EXPECT_EQ(result.item_comparisons.front()["reference_status"], "UNAVAILABLE");
        }
        EXPECT_FALSE(result.item_comparisons.front()["expected"].is_object());
        EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
        adapter.disconnect();
    };

    verify_without_reference(HomeCase::MISSING);
    verify_without_reference(HomeCase::STALE);
    verify_without_reference(HomeCase::INVALID);
    verify_without_reference(HomeCase::WRONG_IDENTITY);
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationRejectsHomeReferenceMismatch) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto stored_items = expected_mission_items(sequence);
    stored_items.front().x += 1;
    sitl.set_stored_mission(std::move(stored_items));
    const auto config = mission_upload_config(local_port, sitl.port());
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        const auto telemetry = transport->get_telemetry();
        return telemetry.vehicle_identified &&
               telemetry.has_home_position &&
               transport->is_telemetry_fresh(1000);
    }));

    const auto result = adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_TRUE(result.readback_completed);
    ASSERT_FALSE(result.item_comparisons.empty());
    EXPECT_EQ(result.item_comparisons.front()["reference_status"], "AVAILABLE");
    EXPECT_FALSE(result.item_comparisons.front()["matched"].get<bool>());
    EXPECT_EQ(result.item_comparisons.front()["mismatch"], "position");
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    adapter.disconnect();
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationAcceptsDocumentedArduPilotNormalization) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer sitl(local_port, 1, false, true, false, true, 4,
                         true, false);
    ASSERT_TRUE(sitl.valid());
    sitl.set_stored_mission(expected_mission_items(sequence));
    const auto config = mission_upload_config(local_port, sitl.port());
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport->get_telemetry().vehicle_identified &&
               transport->is_telemetry_fresh(1000);
    }));

    const auto result = adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN);
    ASSERT_EQ(result.item_comparisons.size(), sequence.points.size() + 1);
    EXPECT_EQ(result.item_comparisons.front()["kind"], "home_position");
    EXPECT_TRUE(result.item_comparisons.front()["matched"].get<bool>());
    EXPECT_TRUE(result.item_comparisons.front()["normalizations"].empty());
    EXPECT_EQ(result.item_comparisons[1]["normalizations"].size(), 1u);
    EXPECT_EQ(result.item_comparisons[2]["normalizations"].size(), 1u);
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    adapter.disconnect();
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationReportsCoordinateAltitudeAndHeadingMismatches) {
    const auto verify_with_mismatch = [](bool coordinate, bool altitude, bool heading,
                                         const std::string& expected_mismatch) {
        const auto local_port = reserve_udp_port();
        EXPECT_NE(local_port, 0u);
        auto sequence = make_amsl_upload_sequence();
        MissionSitlPeer sitl(local_port, 1, false, true, altitude, true, 4,
                             false, false, coordinate, heading);
        EXPECT_TRUE(sitl.valid());
        sitl.set_stored_mission(expected_mission_items(sequence));
        const auto config = mission_upload_config(local_port, sitl.port());
        auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
        ArduPilotAdapter adapter(transport, config);
        EXPECT_TRUE(adapter.connect().connected);
        sitl.publish_telemetry();
        EXPECT_TRUE(wait_until([&]() {
            return transport->get_telemetry().vehicle_identified &&
                   transport->is_telemetry_fresh(1000);
        }));

        const auto result = adapter.verify_stored_mission(sequence, 1000);
        EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
        ASSERT_FALSE(result.item_comparisons.empty());
        ASSERT_GE(result.item_comparisons.size(), 2u);
        EXPECT_EQ(result.item_comparisons[1]["mismatch"], expected_mismatch);
        EXPECT_TRUE(result.item_comparisons[1]["normalizations"].empty());
        EXPECT_EQ(sitl.mission_count_messages(), 0u);
        EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
        adapter.disconnect();
    };

    verify_with_mismatch(true, false, false, "position");
    verify_with_mismatch(false, true, false, "altitude");
    verify_with_mismatch(false, false, true, "heading");
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationRejectsWrongTypeOrOutOfOrderItems) {
    const auto verify_with_fault = [](int item_type, int item_sequence,
                                      bool duplicate_previous) {
        const auto local_port = reserve_udp_port();
        EXPECT_NE(local_port, 0u);
        auto sequence = make_amsl_upload_sequence();
        MissionSitlPeer sitl(local_port);
        EXPECT_TRUE(sitl.valid());
        sitl.set_stored_mission(expected_mission_items(sequence));
        if (item_type >= 0) sitl.set_readback_item_type(item_type);
        if (item_sequence >= 0) sitl.set_readback_item_sequence(item_sequence);
        sitl.set_duplicate_previous_readback_before_next_item(duplicate_previous);
        const auto config = mission_upload_config(local_port, sitl.port());
        auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
        ArduPilotAdapter adapter(transport, config);
        EXPECT_TRUE(adapter.connect().connected);
        sitl.publish_telemetry();
        EXPECT_TRUE(wait_until([&]() {
            return transport->get_telemetry().vehicle_identified &&
                   transport->is_telemetry_fresh(1000);
        }));

        const auto result = adapter.verify_stored_mission(sequence, 1000);
        EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
        EXPECT_FALSE(result.readback_completed);
        if (duplicate_previous) {
            EXPECT_EQ(result.item_comparisons.size(), 1u);
            if (!result.item_comparisons.empty()) {
                EXPECT_TRUE(result.item_comparisons.front()["matched"].get<bool>());
            }
        } else {
            EXPECT_TRUE(result.item_comparisons.empty());
        }
        EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
        adapter.disconnect();
        return result.reason;
    };

    EXPECT_NE(verify_with_fault(MAV_MISSION_TYPE_FENCE, -1, false)
                  .find("unexpected mission type"),
              std::string::npos);
    EXPECT_NE(verify_with_fault(-1, 1, false).find("response sequence"),
              std::string::npos);
    EXPECT_NE(verify_with_fault(-1, -1, true).find("response sequence"),
              std::string::npos);
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationDiscardsQueuedPreRequestItems) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    sitl.set_stored_mission(expected_mission_items(sequence));
    sitl.set_stale_readback_item_before_count(true);
    const auto config = mission_upload_config(local_port, sitl.port());
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport->get_telemetry().vehicle_identified &&
               transport->is_telemetry_fresh(1000);
    }));

    const auto result = adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN) << result.reason;
    EXPECT_TRUE(result.readback_completed);
    ASSERT_EQ(result.item_comparisons.size(), sequence.points.size() + 1);
    EXPECT_TRUE(result.item_comparisons.front()["matched"].get<bool>());
    for (std::size_t index = 1; index < result.item_comparisons.size(); ++index) {
        EXPECT_TRUE(result.item_comparisons[index]["matched"].get<bool>());
    }
    EXPECT_EQ(sitl.mission_item_requests(), sequence.points.size() + 1);
    adapter.disconnect();
}

TEST(ArduPilotAdapterTests, DelayedIdenticalResponseAfterTimeoutCannotVerifyCurrentMission) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto stored_items = expected_mission_items(sequence);
    sitl.set_stored_mission(stored_items);
    sitl.delay_first_seq0_response_until_next_request();
    auto config = mission_upload_config(local_port, sitl.port());
    config.mission_protocol_timeout_ms = 80;
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport->get_telemetry().vehicle_identified &&
               transport->is_telemetry_fresh(1000);
    }));

    const auto timed_out = adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(timed_out.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_FALSE(timed_out.readback_completed);
    EXPECT_TRUE(timed_out.item_comparisons.empty());

    stored_items.front().x += 200;
    sitl.set_stored_mission(std::move(stored_items));
    const auto recovered = adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(recovered.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_TRUE(recovered.readback_completed);
    EXPECT_NE(recovered.reason.find("provenance is indeterminate"), std::string::npos);
    ASSERT_EQ(recovered.item_comparisons.size(), sequence.points.size() + 1);
    EXPECT_TRUE(recovered.item_comparisons.front()["matched"].get<bool>());
    for (std::size_t index = 1; index < recovered.item_comparisons.size(); ++index) {
        EXPECT_TRUE(recovered.item_comparisons[index]["matched"].get<bool>());
    }
    const auto current_storage = sitl.stored_mission_items();
    ASSERT_FALSE(current_storage.empty());
    EXPECT_NE(current_storage.front().x,
              expected_mission_items(sequence).front().x);
    EXPECT_EQ(sitl.mission_item_requests(), sequence.points.size() + 2);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    adapter.disconnect();
}

TEST(ArduPilotAdapterTests, DelayedIdenticalResponseAcrossSocketRecreationRemainsUnknown) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    auto stored_items = expected_mission_items(sequence);
    const auto original_home_item = stored_items.front();
    sitl.set_stored_mission(stored_items);
    sitl.delay_first_seq0_response_until_next_request();
    auto config = mission_upload_config(local_port, sitl.port());
    config.mission_protocol_timeout_ms = 80;
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport->get_telemetry().vehicle_identified &&
               transport->is_telemetry_fresh(1000);
    }));

    const auto first_transaction = adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(first_transaction.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_FALSE(first_transaction.readback_completed);
    EXPECT_TRUE(first_transaction.item_comparisons.empty());

    stored_items.front().x += 200;
    sitl.set_stored_mission(stored_items);
    EXPECT_TRUE(adapter.disconnect().disconnected);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport->get_telemetry().vehicle_identified &&
               transport->is_telemetry_fresh(1000);
    }));

    const auto retry_on_new_socket =
        adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(retry_on_new_socket.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_TRUE(retry_on_new_socket.readback_completed);
    EXPECT_NE(retry_on_new_socket.reason.find("provenance is indeterminate"),
              std::string::npos);
    EXPECT_EQ(retry_on_new_socket.system_id, 1);
    EXPECT_EQ(retry_on_new_socket.component_id, 1);
    EXPECT_TRUE(retry_on_new_socket.identity_verified);
    EXPECT_EQ(retry_on_new_socket.endpoint,
              "127.0.0.1:" + std::to_string(sitl.port()));
    ASSERT_EQ(retry_on_new_socket.item_comparisons.size(),
              sequence.points.size() + 1);
    const auto& delayed_home = retry_on_new_socket.item_comparisons.front();
    EXPECT_TRUE(delayed_home["matched"].get<bool>());
    EXPECT_EQ(delayed_home["actual"]["sequence"], original_home_item.seq);
    EXPECT_EQ(delayed_home["actual"]["mission_type"],
              MAV_MISSION_TYPE_MISSION);
    EXPECT_DOUBLE_EQ(delayed_home["actual"]["latitude_deg"].get<double>(),
                     static_cast<double>(original_home_item.x) / 1.0e7);
    EXPECT_DOUBLE_EQ(delayed_home["actual"]["longitude_deg"].get<double>(),
                     static_cast<double>(original_home_item.y) / 1.0e7);
    const auto current_storage = sitl.stored_mission_items();
    ASSERT_FALSE(current_storage.empty());
    EXPECT_NE(current_storage.front().x, original_home_item.x);
    for (std::size_t index = 1;
         index < retry_on_new_socket.item_comparisons.size(); ++index) {
        EXPECT_TRUE(
            retry_on_new_socket.item_comparisons[index]["matched"].get<bool>());
    }
    EXPECT_EQ(sitl.mission_item_requests(), sequence.points.size() + 2);
    EXPECT_EQ(sitl.prohibited_command_messages(), 0u);
    adapter.disconnect();
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationRejectsUnexpectedCountType) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    sitl.set_stored_mission(expected_mission_items(sequence));
    sitl.set_readback_count_type(MAV_MISSION_TYPE_FENCE);
    const auto config = mission_upload_config(local_port, sitl.port());
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport->get_telemetry().vehicle_identified &&
               transport->is_telemetry_fresh(1000);
    }));

    const auto result = adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_NE(result.reason.find("unexpected mission type"), std::string::npos);
    EXPECT_FALSE(result.readback_completed);
    EXPECT_EQ(sitl.mission_item_requests(), 0u);
    adapter.disconnect();
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationRejectsUnexpectedAckType) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer sitl(local_port, 1, false, true, false, true, 4,
                         false, false, false, false, true, true);
    ASSERT_TRUE(sitl.valid());
    sitl.set_stored_mission(expected_mission_items(sequence));
    sitl.set_mission_ack_type(MAV_MISSION_TYPE_FENCE);
    const auto config = mission_upload_config(local_port, sitl.port());
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport->get_telemetry().vehicle_identified &&
               transport->is_telemetry_fresh(1000);
    }));

    const auto result = adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_NE(result.reason.find("unexpected mission type"), std::string::npos);
    EXPECT_FALSE(result.readback_completed);
    EXPECT_EQ(sitl.mission_item_requests(), 0u);
    adapter.disconnect();
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationDropsWrongSourceIdentity) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    sitl.set_stored_mission(expected_mission_items(sequence));
    sitl.set_readback_item_source(1, 42);
    auto config = mission_upload_config(local_port, sitl.port());
    config.mission_protocol_timeout_ms = 80;
    auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
    ArduPilotAdapter adapter(transport, config);
    ASSERT_TRUE(adapter.connect().connected);
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport->get_telemetry().vehicle_identified &&
               transport->is_telemetry_fresh(1000);
    }));

    const auto result = adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_FALSE(result.readback_completed);
    EXPECT_TRUE(result.item_comparisons.empty());
    EXPECT_EQ(sitl.mission_item_requests(), 1u);
    adapter.disconnect();
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationRejectsMissingOrAdditionalItems) {
    for (const int count_delta : {-1, 1}) {
        const auto local_port = reserve_udp_port();
        ASSERT_NE(local_port, 0u);
        auto sequence = make_amsl_upload_sequence();
        MissionSitlPeer sitl(local_port);
        ASSERT_TRUE(sitl.valid());
        auto items = expected_mission_items(sequence);
        if (count_delta < 0) {
            items.pop_back();
        } else {
            auto extra = items.back();
            extra.seq = static_cast<std::uint16_t>(items.size());
            items.push_back(extra);
        }
        sitl.set_stored_mission(std::move(items));
        const auto config = mission_upload_config(local_port, sitl.port());
        auto transport = std::make_shared<MavlinkArduPilotTransport>(config);
        ArduPilotAdapter adapter(transport, config);
        ASSERT_TRUE(adapter.connect().connected);
        sitl.publish_telemetry();
        ASSERT_TRUE(wait_until([&]() {
            return transport->get_telemetry().vehicle_identified &&
                   transport->is_telemetry_fresh(1000);
        }));

        const auto result = adapter.verify_stored_mission(sequence, 1000);
        EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
        EXPECT_EQ(result.stored_item_count,
                  static_cast<std::size_t>(
                      static_cast<int>(sequence.points.size()) + 1 + count_delta));
        ASSERT_EQ(result.item_comparisons.size(), 1u);
        EXPECT_EQ(result.item_comparisons.front()["kind"], "item_count");
        EXPECT_FALSE(result.item_comparisons.front()["matched"].get<bool>());
        EXPECT_EQ(sitl.mission_count_messages(), 0u);
        EXPECT_EQ(sitl.mission_item_requests(), 0u);
        adapter.disconnect();
    }
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationReportsReadbackFailureAndUnknownTimeout) {
    const auto rejected_port = reserve_udp_port();
    ASSERT_NE(rejected_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer rejecting_sitl(rejected_port, 1, false, true, false, true, 4,
                                    false, false, false, false, true, true);
    ASSERT_TRUE(rejecting_sitl.valid());
    rejecting_sitl.set_stored_mission(expected_mission_items(sequence));
    auto rejected_config = mission_upload_config(rejected_port, rejecting_sitl.port());
    auto rejected_transport = std::make_shared<MavlinkArduPilotTransport>(rejected_config);
    ArduPilotAdapter rejecting_adapter(rejected_transport, rejected_config);
    ASSERT_TRUE(rejecting_adapter.connect().connected);
    rejecting_sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return rejected_transport->get_telemetry().vehicle_identified &&
               rejected_transport->is_telemetry_fresh(1000);
    }));
    const auto rejected = rejecting_adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(rejected.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_EQ(rejected.reason, "Controller rejected the read-only mission-list request");
    EXPECT_EQ(rejecting_sitl.mission_count_messages(), 0u);
    rejecting_adapter.disconnect();

    const auto timeout_port = reserve_udp_port();
    ASSERT_NE(timeout_port, 0u);
    MissionSitlPeer silent_sitl(timeout_port, 1, false, true, false, true, 4,
                                 false, false, false, false, false);
    ASSERT_TRUE(silent_sitl.valid());
    silent_sitl.set_stored_mission(expected_mission_items(sequence));
    auto timeout_config = mission_upload_config(timeout_port, silent_sitl.port());
    timeout_config.mission_protocol_timeout_ms = 80;
    auto timeout_transport = std::make_shared<MavlinkArduPilotTransport>(timeout_config);
    ArduPilotAdapter timeout_adapter(timeout_transport, timeout_config);
    ASSERT_TRUE(timeout_adapter.connect().connected);
    silent_sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return timeout_transport->get_telemetry().vehicle_identified &&
               timeout_transport->is_telemetry_fresh(1000);
    }));
    const auto timeout = timeout_adapter.verify_stored_mission(sequence, 1000);
    EXPECT_EQ(timeout.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_FALSE(timeout.readback_completed);
    EXPECT_EQ(silent_sitl.mission_count_messages(), 0u);
    EXPECT_EQ(silent_sitl.mission_list_requests(), 1u);
    timeout_adapter.disconnect();
}

TEST(ArduPilotAdapterTests, ReadOnlyMissionVerificationFailsClosedOnEndpointOrIdentityMismatch) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    auto sequence = make_amsl_upload_sequence();
    MissionSitlPeer sitl(local_port, 2);
    ASSERT_TRUE(sitl.valid());
    sitl.set_stored_mission(expected_mission_items(sequence));

    auto wrong_identity_config = mission_upload_config(local_port, sitl.port());
    wrong_identity_config.heartbeat_timeout_ms = 60;
    MavlinkArduPilotTransport wrong_identity(wrong_identity_config);
    ASSERT_TRUE(wrong_identity.connect());
    sitl.publish_telemetry();
    const auto identity_result = wrong_identity.verify_stored_mission(
        sequence, "wrong-sysid", 1000);
    EXPECT_NE(identity_result.outcome, MissionUploadOutcome::VERIFIED);
    EXPECT_FALSE(identity_result.identity_verified);
    EXPECT_FALSE(identity_result.safety_gate_passed);
    EXPECT_EQ(sitl.mission_list_requests(), 0u);
    wrong_identity.disconnect();

    const auto endpoint_local_port = reserve_udp_port();
    ASSERT_NE(endpoint_local_port, 0u);
    MissionSitlPeer endpoint_sitl(endpoint_local_port);
    ASSERT_TRUE(endpoint_sitl.valid());
    auto non_loopback_config = mission_upload_config(
        endpoint_local_port, endpoint_sitl.port());
    non_loopback_config.mission_target_host = "192.0.2.1";
    MavlinkArduPilotTransport non_loopback(non_loopback_config);
    ASSERT_TRUE(non_loopback.connect());
    endpoint_sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return non_loopback.get_telemetry().vehicle_identified &&
               non_loopback.is_telemetry_fresh(1000);
    }));
    const auto endpoint_result = non_loopback.verify_stored_mission(
        sequence, "non-loopback", 1000);
    EXPECT_EQ(endpoint_result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_FALSE(endpoint_result.safety_gate_passed);
    EXPECT_EQ(endpoint_sitl.mission_list_requests(), 0u);
    non_loopback.disconnect();
}

TEST(ArduPilotAdapterTests, UnknownUploadOutcomeCannotBeAutomaticallyResubmitted) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port, 1, false, false);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.mission_protocol_timeout_ms = 80;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified &&
               transport.is_telemetry_fresh(1000);
    }));

    const auto sequence = make_amsl_upload_sequence();
    const auto first = transport.upload_mission(sequence, "no-ack-upload", 1000);
    EXPECT_EQ(first.outcome, MissionUploadOutcome::UNKNOWN);
    EXPECT_FALSE(first.upload_acknowledged);
    EXPECT_FALSE(first.readback_verified);
    const auto second = transport.upload_mission(sequence, "no-ack-upload", 1000);
    EXPECT_EQ(second.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_EQ(sitl.mission_count_messages(), 1u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, InterruptedMissionUploadReturnsUnknownWithoutRetry) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port, 1, false, true, false, false);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.mission_protocol_timeout_ms = 80;
    MavlinkArduPilotTransport transport(config);
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified &&
               transport.is_telemetry_fresh(1000);
    }));

    const auto sequence = make_amsl_upload_sequence();
    const auto first = transport.upload_mission(sequence, "interrupted-upload", 1000);
    EXPECT_EQ(first.outcome, MissionUploadOutcome::UNKNOWN);
    const auto second = transport.upload_mission(sequence, "interrupted-upload", 1000);
    EXPECT_EQ(second.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_EQ(sitl.mission_count_messages(), 1u);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadRejectsReadbackMismatch) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port, 1, false, true, true);
    ASSERT_TRUE(sitl.valid());
    MavlinkArduPilotTransport transport(
        mission_upload_config(local_port, sitl.port()));
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified &&
               transport.is_telemetry_fresh(1000);
    }));

    const auto result = transport.upload_mission(
        make_amsl_upload_sequence(), "mismatched-readback", 1000);
    EXPECT_EQ(result.outcome, MissionUploadOutcome::REJECTED);
    EXPECT_TRUE(result.upload_acknowledged);
    EXPECT_FALSE(result.readback_verified);
    EXPECT_NE(result.reason.find("item 1 differs in altitude"), std::string::npos);
    transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadRejectsUnsafeEndpointVehicleAndIntent) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port, 2);
    ASSERT_TRUE(sitl.valid());
    auto config = mission_upload_config(local_port, sitl.port());
    config.expected_system_id = 1;
    MavlinkArduPilotTransport wrong_identity(config);
    ASSERT_TRUE(wrong_identity.connect());
    sitl.publish_telemetry();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    EXPECT_FALSE(wrong_identity.get_telemetry().vehicle_identified);
    EXPECT_EQ(wrong_identity.upload_mission(
                  make_amsl_upload_sequence(), "wrong-identity", 1000).outcome,
              MissionUploadOutcome::REJECTED);
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    wrong_identity.disconnect();

    const auto second_local_port = reserve_udp_port();
    ASSERT_NE(second_local_port, 0u);
    MissionSitlPeer armed_sitl(second_local_port, 1, true);
    ASSERT_TRUE(armed_sitl.valid());
    MavlinkArduPilotTransport armed_transport(
        mission_upload_config(second_local_port, armed_sitl.port()));
    ASSERT_TRUE(armed_transport.connect());
    armed_sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return armed_transport.get_telemetry().vehicle_identified &&
               armed_transport.is_telemetry_fresh(1000);
    }));
    EXPECT_EQ(armed_transport.upload_mission(
                  make_amsl_upload_sequence(), "armed-target", 1000).outcome,
              MissionUploadOutcome::REJECTED);
    EXPECT_EQ(armed_sitl.mission_count_messages(), 0u);
    armed_transport.disconnect();

    auto non_loopback_config = mission_upload_config(second_local_port, armed_sitl.port());
    non_loopback_config.mission_target_host = "192.0.2.1";
    MavlinkArduPilotTransport non_loopback(non_loopback_config);
    EXPECT_EQ(non_loopback.upload_mission(
                  make_amsl_upload_sequence(), "non-loopback", 1000).outcome,
              MissionUploadOutcome::REJECTED);

    const auto intent_local_port = reserve_udp_port();
    ASSERT_NE(intent_local_port, 0u);
    MissionSitlPeer intent_sitl(intent_local_port);
    ASSERT_TRUE(intent_sitl.valid());
    MavlinkArduPilotTransport intent_transport(
        mission_upload_config(intent_local_port, intent_sitl.port()));
    ASSERT_TRUE(intent_transport.connect());
    intent_sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return intent_transport.get_telemetry().vehicle_identified &&
               intent_transport.is_telemetry_fresh(1000);
    }));
    const auto prohibited = make_valid_sequence(
        "prohibited", "prohibited-seq", 1000, 100000, "TAKEOFF");
    EXPECT_EQ(intent_transport.upload_mission(
                  prohibited, "prohibited-intent", 1000).outcome,
              MissionUploadOutcome::REJECTED);
    EXPECT_EQ(intent_sitl.mission_count_messages(), 0u);
    intent_transport.disconnect();
}

TEST(ArduPilotAdapterTests, MissionUploadRequiresAmSlTrajectoryBeforeDispatch) {
    const auto local_port = reserve_udp_port();
    ASSERT_NE(local_port, 0u);
    MissionSitlPeer sitl(local_port);
    ASSERT_TRUE(sitl.valid());
    MavlinkArduPilotTransport transport(
        mission_upload_config(local_port, sitl.port()));
    ASSERT_TRUE(transport.connect());
    sitl.publish_telemetry();
    ASSERT_TRUE(wait_until([&]() {
        return transport.get_telemetry().vehicle_identified &&
               transport.is_telemetry_fresh(1000);
    }));
    auto invalid = make_amsl_upload_sequence();
    invalid.points.front().altitude_reference = AltitudeReferenceFrame::AGL;
    EXPECT_EQ(transport.upload_mission(invalid, "invalid-frame", 1000).outcome,
              MissionUploadOutcome::REJECTED);
    EXPECT_EQ(sitl.mission_count_messages(), 0u);
    transport.disconnect();
}

// Offline fake transport only; no real transport or network connection.
TEST(FakeTelemetryFreshnessRegression, ConnectionAndConfiguredFreshnessAreRequired) {
    auto config = ArduPilotAdapterConfig::deterministic_default();
    FakeArduPilotTransport transport(config);
    EXPECT_FALSE(transport.is_telemetry_fresh(0));
    EXPECT_FALSE(transport.is_telemetry_fresh(1));
    ASSERT_TRUE(transport.connect());
    EXPECT_TRUE(transport.is_telemetry_fresh(0));
    EXPECT_TRUE(transport.is_telemetry_fresh(100000));
    transport.disconnect();
    EXPECT_FALSE(transport.is_telemetry_fresh(1));
    config.telemetry_fresh = false;
    FakeArduPilotTransport stale(config);
    ASSERT_TRUE(stale.connect());
    EXPECT_FALSE(stale.is_telemetry_fresh(0));
}
