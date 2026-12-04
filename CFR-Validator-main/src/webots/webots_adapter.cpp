#include "cfr_validator/webots/webots_adapter.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <fcntl.h>
#include <limits>
#include <netinet/in.h>
#include <numbers>
#include <sys/socket.h>
#include <stdexcept>
#include <unistd.h>

namespace cfr_validator::webots {
namespace {

constexpr double kEarthRadiusM = 6378137.0;
constexpr double kPointMotionEpsilonM = 0.02;
constexpr double kMotionSpeedEpsilonMps = 0.02;

bool finite_state(const WebotsBridgeState& state) {
    return std::isfinite(state.sim_time_s) && std::isfinite(state.north_m) &&
           std::isfinite(state.east_m) && std::isfinite(state.down_m) &&
           std::isfinite(state.heading_deg) && std::isfinite(state.vn) &&
           std::isfinite(state.ve) && std::isfinite(state.vd);
}

std::optional<std::string> optional_string(const json& message, const char* key) {
    const auto found = message.find(key);
    if (found == message.end() || found->is_null()) return std::nullopt;
    if (!found->is_string()) return std::nullopt;
    return found->get<std::string>();
}

std::optional<double> number(const json& value) {
    if (!value.is_number()) return std::nullopt;
    const double result = value.get<double>();
    if (!std::isfinite(result)) return std::nullopt;
    return result;
}

double speed_unit_to_mps(const std::string& unit) {
    if (unit == "MPS") return 1.0;
    if (unit == "KMH") return 1.0 / 3.6;
    if (unit == "MPH") return 0.44704;
    if (unit == "KNOTS") return 0.5144444444444445;
    return std::numeric_limits<double>::quiet_NaN();
}

double altitude_unit_to_m(const std::string& unit) {
    return unit == "FEET" ? 0.3048 : 1.0;
}

std::optional<double> constraint_limit(const json& constraint, const char* key) {
    const auto params = constraint.find("parameters");
    if (params == constraint.end() || !params->is_object()) return std::nullopt;
    const auto operand = params->find("operand");
    if (operand != params->end() && operand->is_object()) {
        const auto value = operand->find("value");
        if (value != operand->end()) return number(*value);
    }
    const auto value = params->find(key);
    if (value != params->end()) return number(*value);
    const auto limit = params->find("limit");
    if (limit != params->end()) return number(*limit);
    return std::nullopt;
}

std::optional<std::string> constraint_unit(const json& constraint) {
    const auto params = constraint.find("parameters");
    if (params == constraint.end() || !params->is_object()) return std::nullopt;
    const auto operand = params->find("operand");
    if (operand != params->end() && operand->is_object()) {
        const auto unit = operand->find("unit");
        if (unit != operand->end() && unit->is_string()) return unit->get<std::string>();
    }
    const auto unit = params->find("unit");
    if (unit != params->end() && unit->is_string()) return unit->get<std::string>();
    return std::nullopt;
}

std::optional<std::string> constraint_reference(const json& constraint) {
    const auto params = constraint.find("parameters");
    if (params == constraint.end() || !params->is_object()) return std::nullopt;
    const auto operand = params->find("operand");
    if (operand != params->end() && operand->is_object()) {
        const auto reference = operand->find("reference_frame");
        if (reference != operand->end() && reference->is_string()) return reference->get<std::string>();
    }
    const auto reference = params->find("reference_frame");
    if (reference != params->end() && reference->is_string()) return reference->get<std::string>();
    return std::nullopt;
}

std::string altitude_reference_name(cfr_validator::AltitudeReferenceFrame reference) {
    if (reference == cfr_validator::AltitudeReferenceFrame::AGL) return "AGL";
    if (reference == cfr_validator::AltitudeReferenceFrame::AMSL) return "AMSL";
    return "INVALID";
}

} // namespace

struct UdpWebotsTransport::Impl {
    explicit Impl(UdpWebotsTransportConfig value) : config(std::move(value)) {}
    UdpWebotsTransportConfig config;
    int command_socket = -1;
    int state_socket = -1;
    sockaddr_in command_address{};
    bool connected = false;
};

UdpWebotsTransport::UdpWebotsTransport(UdpWebotsTransportConfig config)
    : impl_(std::make_unique<Impl>(std::move(config))) {}

UdpWebotsTransport::~UdpWebotsTransport() {
    disconnect();
}

bool UdpWebotsTransport::connect() {
    if (impl_->connected) return true;
    impl_->command_socket = ::socket(AF_INET, SOCK_DGRAM, 0);
    impl_->state_socket = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (impl_->command_socket < 0 || impl_->state_socket < 0) {
        disconnect();
        return false;
    }

    sockaddr_in command_local{};
    command_local.sin_family = AF_INET;
    command_local.sin_addr.s_addr = htonl(INADDR_ANY);
    command_local.sin_port = 0;
    sockaddr_in state_local{};
    state_local.sin_family = AF_INET;
    state_local.sin_port = htons(impl_->config.state_port);
    if (::inet_pton(AF_INET, impl_->config.state_bind_host.c_str(), &state_local.sin_addr) != 1 ||
        ::inet_pton(AF_INET, impl_->config.host.c_str(), &impl_->command_address.sin_addr) != 1 ||
        ::bind(impl_->command_socket, reinterpret_cast<sockaddr*>(&command_local), sizeof(command_local)) != 0 ||
        ::bind(impl_->state_socket, reinterpret_cast<sockaddr*>(&state_local), sizeof(state_local)) != 0) {
        disconnect();
        return false;
    }
    impl_->command_address.sin_family = AF_INET;
    impl_->command_address.sin_port = htons(impl_->config.command_port);
    for (const int socket_fd : {impl_->command_socket, impl_->state_socket}) {
        const int flags = ::fcntl(socket_fd, F_GETFL, 0);
        if (flags < 0 || ::fcntl(socket_fd, F_SETFL, flags | O_NONBLOCK) != 0) {
            disconnect();
            return false;
        }
    }
    impl_->connected = true;
    return true;
}

void UdpWebotsTransport::disconnect() {
    if (impl_->command_socket >= 0) ::close(impl_->command_socket);
    if (impl_->state_socket >= 0) ::close(impl_->state_socket);
    impl_->command_socket = -1;
    impl_->state_socket = -1;
    impl_->connected = false;
}

bool UdpWebotsTransport::is_connected() const {
    return impl_->connected;
}

bool UdpWebotsTransport::send_command(const json& command) {
    if (!impl_->connected) return false;
    const auto payload = command.dump(-1, ' ', false, json::error_handler_t::strict) + "\n";
    const auto sent = ::sendto(
        impl_->command_socket, payload.data(), payload.size(), 0,
        reinterpret_cast<const sockaddr*>(&impl_->command_address), sizeof(impl_->command_address)
    );
    return sent == static_cast<ssize_t>(payload.size());
}

std::vector<WebotsTransportEvent> UdpWebotsTransport::poll() {
    std::vector<WebotsTransportEvent> events;
    if (!impl_->connected) return events;
    const auto receive = [&events](int socket_fd, bool state_socket) {
        char buffer[65536];
        while (true) {
            const auto received = ::recvfrom(socket_fd, buffer, sizeof(buffer), 0, nullptr, nullptr);
            if (received < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                break;
            }
            try {
                const auto message = json::parse(buffer, buffer + received);
                if (!message.is_object()) continue;
                if (!state_socket && message.value("type", std::string{}) == "ack") {
                    if (!message.contains("command_id") || !message["command_id"].is_string() ||
                        !message.contains("sequence_id") || !message["sequence_id"].is_string() ||
                        !message.contains("accepted") || !message["accepted"].is_boolean()) continue;
                    events.emplace_back(WebotsBridgeAck{
                        message["command_id"].get<std::string>(),
                        message["sequence_id"].get<std::string>(),
                        message["accepted"].get<bool>(),
                        message.value("reason", std::string{})
                    });
                } else if (state_socket && message.value("type", std::string{}) == "state") {
                    WebotsBridgeState state;
                    if (!message.contains("msg_counter") || !message["msg_counter"].is_number_unsigned()) continue;
                    state.msg_counter = message["msg_counter"].get<std::uint64_t>();
                    const auto read_number = [&message](const char* key, double& output) {
                        if (!message.contains(key) || !message[key].is_number()) return false;
                        output = message[key].get<double>();
                        return std::isfinite(output);
                    };
                    if (!read_number("sim_time_s", state.sim_time_s) ||
                        !read_number("north_m", state.north_m) ||
                        !read_number("east_m", state.east_m) ||
                        !read_number("down_m", state.down_m) ||
                        !read_number("heading_deg", state.heading_deg) ||
                        !read_number("vn", state.vn) || !read_number("ve", state.ve) ||
                        !read_number("vd", state.vd)) continue;
                    state.active_command_id = optional_string(message, "active_command_id");
                    state.active_sequence_id = optional_string(message, "active_sequence_id");
                    events.emplace_back(std::move(state));
                }
            } catch (const json::exception&) {
            }
        }
    };
    receive(impl_->command_socket, false);
    receive(impl_->state_socket, true);
    return events;
}

WebotsAdapter::WebotsAdapter(std::shared_ptr<IWebotsTransport> transport, WebotsAdapterConfig config)
    : transport_(std::move(transport)), config_(std::move(config)) {
    if (!transport_) transport_ = std::make_shared<UdpWebotsTransport>();
    if (config_.completion_stable_messages == 0 || config_.heartbeat_timeout_ms == 0 ||
        !std::isfinite(config_.completion_tolerance_m) || config_.completion_tolerance_m <= 0.0 ||
        !std::isfinite(config_.completion_speed_tolerance_mps) || config_.completion_speed_tolerance_mps < 0.0 ||
        !std::isfinite(config_.max_horizontal_offset_m) || config_.max_horizontal_offset_m <= 0.0 ||
        !std::isfinite(config_.max_horizontal_speed_mps) || config_.max_horizontal_speed_mps <= 0.0 ||
        !std::isfinite(config_.max_vertical_offset_m) || config_.max_vertical_offset_m <= 0.0) {
        throw std::invalid_argument("Webots adapter configuration contains invalid limits");
    }
}

layer4::AdapterError WebotsAdapter::make_error(
    layer4::AdapterErrorCode code, std::string message,
    const std::string& command_id, const layer4::ExecutionId& execution_id,
    std::optional<layer4::ExecutionState> state
) {
    return {code, std::move(message), command_id, execution_id, state, json::object()};
}

json WebotsAdapter::canonical_payload(const cfr_validator::TrajectoryCommandSequence& trajectory) {
    json points = json::array();
    for (const auto& point : trajectory.points) {
        points.push_back({
            {"position", {{"latitude", point.position.latitude}, {"longitude", point.position.longitude}}},
            {"altitude", point.altitude},
            {"altitude_reference_frame", static_cast<int>(point.altitude_reference)},
            {"velocity", {{"east", point.velocity.east}, {"north", point.velocity.north}, {"down", point.velocity.down}}},
            {"heading", point.heading},
            {"time_from_start_s", point.time_from_start_s}
        });
    }
    json constraints = json::array();
    for (const auto& constraint : trajectory.constraints) {
        constraints.push_back({
            {"constraint_id", constraint.constraint_id},
            {"description", constraint.description},
            {"type", static_cast<int>(constraint.type)},
            {"parameters", constraint.parameters}
        });
    }
    return {
        {"contract_version", trajectory.contract_version},
        {"command_id", trajectory.command_id},
        {"sequence_id", trajectory.sequence_id},
        {"generated_at_ms", trajectory.generated_at_ms},
        {"valid_until_ms", trajectory.valid_until_ms},
        {"intent", trajectory.intent},
        {"parameters", trajectory.parameters},
        {"velocity_frame", {
            {"identifier", trajectory.velocity_frame.identifier},
            {"origin_latitude", trajectory.velocity_frame.origin_latitude},
            {"origin_longitude", trajectory.velocity_frame.origin_longitude}
        }},
        {"constraints", constraints},
        {"generation_status", static_cast<int>(trajectory.generation_status)},
        {"points", points}
    };
}

std::optional<layer4::AdapterError> WebotsAdapter::map_trajectory(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms,
    const WebotsAdapterConfig& config,
    MappedTrajectory& mapped
) {
    try {
        trajectory.validate(current_time_ms);
    } catch (const std::exception& exception) {
        auto code = layer4::AdapterErrorCode::INVALID_TCS;
        if (trajectory.contract_version != "2.0") code = layer4::AdapterErrorCode::UNSUPPORTED_VERSION;
        else if (trajectory.velocity_frame.identifier != "WGS84_LOCAL_NED_FIXED") code = layer4::AdapterErrorCode::FRAME_MISMATCH;
        else if (current_time_ms >= trajectory.valid_until_ms) code = layer4::AdapterErrorCode::PRECONDITION_FAILED;
        return make_error(code, exception.what(), trajectory.command_id);
    }
    if (trajectory.intent != "WAYPOINT_NAVIGATION" && trajectory.intent != "HOLD_LOITER") {
        return make_error(layer4::AdapterErrorCode::UNSUPPORTED_CAPABILITY,
                          "Webots bridge does not support intent: " + trajectory.intent, trajectory.command_id);
    }

    const auto& first = trajectory.points.front();
    const auto reference = altitude_reference_name(first.altitude_reference);
    for (const auto& point : trajectory.points) {
        if (altitude_reference_name(point.altitude_reference) != reference) {
            return make_error(layer4::AdapterErrorCode::ALTITUDE_REFERENCE_ERROR,
                              "Webots bridge cannot preserve mixed AGL and AMSL altitude references", trajectory.command_id);
        }
    }
    if (reference != "AGL" && reference != "AMSL") {
        return make_error(layer4::AdapterErrorCode::ALTITUDE_REFERENCE_ERROR,
                          "Webots bridge requires an explicit AGL or AMSL altitude reference", trajectory.command_id);
    }

    const double origin_lat_rad = first.position.latitude * std::numbers::pi / 180.0;
    const auto offsets = [&first, origin_lat_rad](const cfr_validator::TrajectoryPointCommand& point) {
        const double north = (point.position.latitude - first.position.latitude) * std::numbers::pi / 180.0 * kEarthRadiusM;
        const double east = (point.position.longitude - first.position.longitude) * std::numbers::pi / 180.0 * kEarthRadiusM * std::cos(origin_lat_rad);
        return std::pair{north, east};
    };
    for (const auto& point : trajectory.points) {
        const auto [north, east] = offsets(point);
        if (std::hypot(north, east) > config.max_horizontal_offset_m) {
            return make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                              "TCS point exceeds the bridge's supported local N/E range", trajectory.command_id);
        }
    }

    const auto& destination = trajectory.points.back();
    const auto [target_north, target_east] = offsets(destination);
    const double target_altitude = destination.altitude - first.altitude;
    if (target_altitude < 0.2 || target_altitude > config.max_vertical_offset_m) {
        return make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                          "Relative altitude is outside the bridge's supported positive-up range", trajectory.command_id);
    }

    for (const auto& constraint : trajectory.constraints) {
        const auto& parameters = constraint.parameters;
        const auto kind_value = parameters.find("kind");
        if (kind_value == parameters.end() || !kind_value->is_string()) continue;
        const std::string kind = kind_value->get<std::string>();
        if (constraint.type != cfr_validator::ConstraintType::HARD) continue;
        const auto limit = constraint_limit({{"parameters", parameters}}, "limit");
        if (kind == "NO_FLY_ZONE") {
            return make_error(layer4::AdapterErrorCode::UNSUPPORTED_CAPABILITY,
                              "Webots bridge cannot evaluate NO_FLY_ZONE constraints", trajectory.command_id);
        }
        if (!limit) continue;
        const auto unit = constraint_unit({{"parameters", parameters}}).value_or("MPS");
        if (kind == "MAX_SPEED" || kind == "MIN_SPEED") {
            const double limit_mps = *limit * speed_unit_to_mps(unit);
            if (!std::isfinite(limit_mps)) {
                return make_error(layer4::AdapterErrorCode::INVALID_TCS,
                                  "Speed constraint uses an unsupported unit", trajectory.command_id);
            }
            if (kind == "MAX_SPEED" && limit_mps + 1e-9 < config.max_horizontal_speed_mps) {
                return make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                                  "Webots bridge speed cap cannot guarantee the hard MAX_SPEED constraint", trajectory.command_id);
            }
            if (kind == "MIN_SPEED" && limit_mps > 1e-9) {
                return make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                                  "Webots bridge stops at waypoints and cannot preserve a positive MIN_SPEED", trajectory.command_id);
            }
            for (const auto& point : trajectory.points) {
                const double point_speed = std::hypot(point.velocity.north, point.velocity.east);
                if ((kind == "MAX_SPEED" && point_speed > limit_mps + 1e-9) ||
                    (kind == "MIN_SPEED" && point_speed + 1e-9 < limit_mps)) {
                    return make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                                      "TCS point violates hard " + kind + " constraint", trajectory.command_id);
                }
            }
        } else if (kind == "MAX_ALTITUDE" || kind == "MIN_ALTITUDE") {
            const auto frame = constraint_reference({{"parameters", parameters}});
            if (!frame || *frame != reference) {
                return make_error(layer4::AdapterErrorCode::ALTITUDE_REFERENCE_ERROR,
                                  "Altitude constraint frame differs from the TCS point reference", trajectory.command_id);
            }
            const double limit_m = *limit * altitude_unit_to_m(constraint_unit({{"parameters", parameters}}).value_or("METERS"));
            for (const auto& point : trajectory.points) {
                if ((kind == "MAX_ALTITUDE" && point.altitude > limit_m + 1e-9) ||
                    (kind == "MIN_ALTITUDE" && point.altitude + 1e-9 < limit_m)) {
                    return make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                                      "TCS point violates hard " + kind + " constraint", trajectory.command_id);
                }
            }
        }
    }

    mapped.payload = canonical_payload(trajectory).dump();
    mapped.hold = trajectory.intent == "HOLD_LOITER";
    mapped.target_ned = {target_north, target_east, -target_altitude};
    if (mapped.hold) {
        mapped.bridge_command = {
            {"type", "hold"}, {"command_id", trajectory.command_id},
            {"sequence_id", trajectory.sequence_id}, {"heading_deg", destination.heading}
        };
    } else {
        mapped.bridge_command = {
            {"type", "goto"}, {"command_id", trajectory.command_id},
            {"sequence_id", trajectory.sequence_id}, {"north_m", target_north},
            {"east_m", target_east}, {"altitude_m", target_altitude},
            {"heading_deg", destination.heading}, {"tolerance_m", config.completion_tolerance_m}
        };
    }
    return std::nullopt;
}

bool WebotsAdapter::is_active(layer4::ExecutionState state) {
    return state == layer4::ExecutionState::SUBMITTED ||
           state == layer4::ExecutionState::ACKNOWLEDGED ||
           state == layer4::ExecutionState::EXECUTING;
}

std::uint64_t WebotsAdapter::default_system_time_ms() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

std::uint64_t WebotsAdapter::default_monotonic_time_ms() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::uint64_t WebotsAdapter::system_time_ms() const {
    return config_.system_time_ms ? config_.system_time_ms() : default_system_time_ms();
}

std::uint64_t WebotsAdapter::monotonic_time_ms() const {
    return config_.monotonic_time_ms ? config_.monotonic_time_ms() : default_monotonic_time_ms();
}

std::uint64_t WebotsAdapter::observe_time(std::uint64_t current_time_ms) const {
    logical_time_ms_ = std::max(logical_time_ms_, current_time_ms);
    return logical_time_ms_;
}

layer4::ConnectionResult WebotsAdapter::connect() {
    std::lock_guard lock(state_mutex_);
    if (connected_) {
        mark_active_unknown_unlocked("Webots connection was replaced while execution outcome was unresolved");
        transport_->disconnect();
    }
    connected_ = transport_->connect();
    observe_time(system_time_ms());
    last_heartbeat_monotonic_ms_ = monotonic_time_ms();
    last_msg_counter_ = 0;
    has_state_ = false;
    latest_state_.reset();
    if (!connected_) {
        return {false, make_error(layer4::AdapterErrorCode::CONNECTION_FAILED,
                                  "Unable to connect to the Webots UDP bridge")};
    }
    return {true, std::nullopt};
}

layer4::CapabilityReport WebotsAdapter::get_capabilities() const {
    layer4::CapabilityReport report;
    for (const auto& [intent, support] : std::array<std::pair<const char*, layer4::CapabilitySupport>, 5>{{
             {"WAYPOINT_NAVIGATION", layer4::CapabilitySupport::SUPPORTED},
             {"HOLD_LOITER", layer4::CapabilitySupport::SUPPORTED},
             {"ALTITUDE_CHANGE", layer4::CapabilitySupport::UNSUPPORTED},
             {"FORMATION_CHANGE", layer4::CapabilitySupport::UNSUPPORTED},
             {"ABORT_RTL", layer4::CapabilitySupport::UNSUPPORTED}}}) {
        report.declarations.push_back({layer4::CapabilityKind::TRAJECTORY_OPERATION, intent, support, {}});
    }
    report.declarations.push_back({layer4::CapabilityKind::VELOCITY_FRAME, "WGS84_LOCAL_NED_FIXED",
                                   layer4::CapabilitySupport::SUPPORTED,
                                   {"Positions are projected to local N/E offsets from the first TCS point"}});
    report.declarations.push_back({layer4::CapabilityKind::ALTITUDE_REFERENCE, "AGL",
                                   layer4::CapabilitySupport::CONDITIONAL,
                                   {"All points and altitude constraints must use AGL; bridge receives altitude offset from the first point"}});
    report.declarations.push_back({layer4::CapabilityKind::ALTITUDE_REFERENCE, "AMSL",
                                   layer4::CapabilitySupport::CONDITIONAL,
                                   {"All points and altitude constraints must use AMSL; bridge receives altitude offset from the first point"}});
    report.declarations.push_back({layer4::CapabilityKind::HEADING_SEMANTICS,
                                   "ABSOLUTE_VEHICLE_YAW_TRUE_NORTH_CLOCKWISE_DEGREES_0_360",
                                   layer4::CapabilitySupport::SUPPORTED, {}});
    report.declarations.push_back({layer4::CapabilityKind::EXECUTION_STATUS, "QUERYABLE",
                                   layer4::CapabilitySupport::SUPPORTED, {}});
    report.declarations.push_back({layer4::CapabilityKind::VEHICLE_STATE, "BRIDGE_HEARTBEAT",
                                   layer4::CapabilitySupport::SUPPORTED, {}});
    report.declarations.push_back({layer4::CapabilityKind::CANCELLATION, "CANCEL_ACTIVE_EXECUTION",
                                   layer4::CapabilitySupport::UNSUPPORTED,
                                   {"The frozen goto/hold/ack/state bridge schema has no cancellation command"}});
    return report;
}

layer4::VehicleState WebotsAdapter::get_vehicle_state() const {
    std::lock_guard lock(state_mutex_);
    observe_time(system_time_ms());
    poll_transport_unlocked();
    expire_active_if_stale_unlocked();
    if (!connected_) {
        return {layer4::VehicleAvailability::UNAVAILABLE, layer4::VehicleReadiness::UNKNOWN,
                logical_time_ms_, "Webots adapter is disconnected"};
    }
    if (!has_state_ || monotonic_time_ms() - last_heartbeat_monotonic_ms_ > config_.heartbeat_timeout_ms) {
        return {layer4::VehicleAvailability::UNKNOWN, layer4::VehicleReadiness::UNKNOWN,
                logical_time_ms_, "Webots state heartbeat is stale or unavailable"};
    }
    return {layer4::VehicleAvailability::AVAILABLE, layer4::VehicleReadiness::ACCEPTABLE,
            logical_time_ms_, "Webots state heartbeat is fresh"};
}

layer4::PrepareResult WebotsAdapter::prepare(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms
) {
    std::lock_guard lock(state_mutex_);
    const auto effective_time = observe_time(current_time_ms);
    poll_transport_unlocked();
    const IdentityKey key{trajectory.command_id, trajectory.sequence_id};
    MappedTrajectory mapped;
    if (auto error = map_trajectory(trajectory, effective_time, config_, mapped)) {
        return {false, trajectory.command_id, trajectory.sequence_id, std::move(error)};
    }
    if (!connected_ || !transport_->is_connected()) {
        return {false, trajectory.command_id, trajectory.sequence_id,
                make_error(layer4::AdapterErrorCode::CONNECTION_FAILED,
                           "Webots UDP transport is not connected", trajectory.command_id)};
    }
    const auto existing = prepared_.find(key);
    if (existing != prepared_.end() && existing->second.mapped.payload != mapped.payload) {
        return {false, trajectory.command_id, trajectory.sequence_id,
                make_error(layer4::AdapterErrorCode::IDENTITY_CONFLICT,
                           "Command and sequence identity already belongs to a different TCS",
                           trajectory.command_id)};
    }
    const auto execution = identities_.find(key);
    if (execution != identities_.end() && executions_.at(execution->second).mapped.payload != mapped.payload) {
        return {false, trajectory.command_id, trajectory.sequence_id,
                make_error(layer4::AdapterErrorCode::IDENTITY_CONFLICT,
                           "Command and sequence identity already belongs to a different execution",
                           trajectory.command_id, execution->second)};
    }
    prepared_.insert_or_assign(key, PreparedRecord{std::move(mapped)});
    return {true, trajectory.command_id, trajectory.sequence_id, std::nullopt};
}

layer4::ExecutionResult WebotsAdapter::execute(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms
) {
    std::lock_guard lock(state_mutex_);
    const auto effective_time = observe_time(current_time_ms);
    poll_transport_unlocked();
    const IdentityKey key{trajectory.command_id, trajectory.sequence_id};
    const auto payload = canonical_payload(trajectory).dump();
    const auto existing = identities_.find(key);
    if (existing != identities_.end()) {
        const auto& record = executions_.at(existing->second);
        if (record.mapped.payload != payload) {
            auto error = make_error(layer4::AdapterErrorCode::IDENTITY_CONFLICT,
                                    "Command and sequence identity already belongs to a different execution payload",
                                    trajectory.command_id, existing->second, record.status.state);
            return {false, existing->second, trajectory.command_id, trajectory.sequence_id,
                    record.status.state, std::move(error)};
        }
        return {record.status.state != layer4::ExecutionState::FAILED &&
                    record.status.state != layer4::ExecutionState::REJECTED,
                existing->second, trajectory.command_id, trajectory.sequence_id,
                record.status.state, record.status.error};
    }
    const auto prepared = prepared_.find(key);
    if (prepared != prepared_.end() && prepared->second.mapped.payload != payload) {
        auto error = make_error(layer4::AdapterErrorCode::IDENTITY_CONFLICT,
                                "Command and sequence identity already belongs to a different prepared TCS",
                                trajectory.command_id);
        return {false, {}, trajectory.command_id, trajectory.sequence_id,
                layer4::ExecutionState::REJECTED, std::move(error)};
    }
    MappedTrajectory validation_mapping;
    if (auto error = map_trajectory(trajectory, effective_time, config_, validation_mapping)) {
        return {false, {}, trajectory.command_id, trajectory.sequence_id,
                layer4::ExecutionState::REJECTED, std::move(error)};
    }
    if (!connected_ || !transport_->is_connected()) {
        return {false, {}, trajectory.command_id, trajectory.sequence_id,
                layer4::ExecutionState::REJECTED,
                make_error(layer4::AdapterErrorCode::CONNECTION_FAILED,
                           "Webots UDP transport is not connected", trajectory.command_id)};
    }
    if (prepared == prepared_.end()) {
        return {false, {}, trajectory.command_id, trajectory.sequence_id,
                layer4::ExecutionState::REJECTED,
                make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                           "Trajectory must be prepared with the same payload before execution",
                           trajectory.command_id)};
    }
    MappedTrajectory mapped = prepared->second.mapped;
    if (mapped.hold) {
        if (!has_state_ || monotonic_time_ms() - last_heartbeat_monotonic_ms_ > config_.heartbeat_timeout_ms) {
            return {false, {}, trajectory.command_id, trajectory.sequence_id,
                    layer4::ExecutionState::REJECTED,
                    make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                               "A fresh state message is required to establish a hold target",
                               trajectory.command_id)};
        }
        mapped.target_ned = {latest_state_->north_m, latest_state_->east_m, latest_state_->down_m};
    }
    const auto execution_id = "webots-exec-" + std::to_string(next_execution_number_++);
    layer4::ExecutionStatus status{execution_id, trajectory.command_id, trajectory.sequence_id,
                                   layer4::ExecutionState::SUBMITTED, logical_time_ms_, std::nullopt};
    ExecutionRecord record{mapped, status, latest_state_, false, 0};
    const bool sent = transport_->send_command(mapped.bridge_command);
    if (!sent) {
        record.status.state = layer4::ExecutionState::FAILED;
        record.status.error = make_error(layer4::AdapterErrorCode::COMMAND_REJECTED,
                                         "Webots UDP transport could not send the command",
                                         trajectory.command_id, execution_id, record.status.state);
    }
    executions_.emplace(execution_id, std::move(record));
    identities_.emplace(key, execution_id);
    const auto& saved = executions_.at(execution_id).status;
    return {sent, execution_id, trajectory.command_id, trajectory.sequence_id, saved.state, saved.error};
}

layer4::ExecutionStatusResult WebotsAdapter::get_execution_status(
    const layer4::ExecutionId& execution_id
) const {
    std::lock_guard lock(state_mutex_);
    observe_time(system_time_ms());
    poll_transport_unlocked();
    expire_active_if_stale_unlocked();
    const auto* record = find_record_unlocked(execution_id);
    if (record == nullptr) {
        return {std::nullopt, make_error(layer4::AdapterErrorCode::EXECUTION_NOT_FOUND,
                                         "Execution identifier was not found", {}, execution_id)};
    }
    return {record->status, std::nullopt};
}

layer4::CancelResult WebotsAdapter::cancel(const layer4::ExecutionId& execution_id) {
    std::lock_guard lock(state_mutex_);
    const auto found = executions_.find(execution_id);
    if (found == executions_.end()) {
        return {false, execution_id, layer4::ExecutionState::UNKNOWN,
                make_error(layer4::AdapterErrorCode::EXECUTION_NOT_FOUND,
                           "Execution identifier was not found", {}, execution_id)};
    }
    return {false, execution_id, found->second.status.state,
            make_error(layer4::AdapterErrorCode::CANCELLATION_FAILED,
                       "The frozen Webots bridge schema has no cancellation command",
                       found->second.status.command_id, execution_id, found->second.status.state)};
}

layer4::DisconnectResult WebotsAdapter::disconnect() {
    std::lock_guard lock(state_mutex_);
    mark_active_unknown_unlocked("Webots adapter disconnected while execution outcome was unresolved");
    connected_ = false;
    prepared_.clear();
    transport_->disconnect();
    return {true, std::nullopt};
}

void WebotsAdapter::poll_transport_unlocked() const {
    if (!connected_ || !transport_->is_connected()) return;
    for (const auto& event : transport_->poll()) {
        if (const auto* ack = std::get_if<WebotsBridgeAck>(&event)) apply_ack_unlocked(*ack);
        else apply_state_unlocked(std::get<WebotsBridgeState>(event));
    }
}

void WebotsAdapter::apply_ack_unlocked(const WebotsBridgeAck& ack) const {
    for (auto& [execution_id, record] : executions_) {
        if (record.status.command_id != ack.command_id || record.status.sequence_id != ack.sequence_id ||
            !is_active(record.status.state)) continue;
        if (ack.accepted) {
            record.acknowledged = true;
            if (record.status.state == layer4::ExecutionState::SUBMITTED) {
                record.status.state = layer4::ExecutionState::ACKNOWLEDGED;
            }
            record.status.updated_at_ms = observe_time(system_time_ms());
        } else {
            record.status.state = layer4::ExecutionState::REJECTED;
            record.status.updated_at_ms = observe_time(system_time_ms());
            record.status.error = make_error(layer4::AdapterErrorCode::COMMAND_REJECTED,
                                             ack.reason.empty() ? "Webots bridge rejected the command" : ack.reason,
                                             ack.command_id, execution_id, record.status.state);
        }
        break;
    }
}

void WebotsAdapter::apply_state_unlocked(const WebotsBridgeState& state) const {
    if (state.msg_counter == 0 || state.msg_counter <= last_msg_counter_ || !finite_state(state)) return;
    last_msg_counter_ = state.msg_counter;
    has_state_ = true;
    latest_state_ = state;
    last_heartbeat_monotonic_ms_ = monotonic_time_ms();
    observe_time(system_time_ms());

    const double speed = std::sqrt(state.vn * state.vn + state.ve * state.ve + state.vd * state.vd);
    for (auto& [execution_id, record] : executions_) {
        if (!is_active(record.status.state)) continue;
        if (state.active_command_id != record.status.command_id ||
            state.active_sequence_id != record.status.sequence_id) continue;

        bool observed_motion = speed > kMotionSpeedEpsilonMps;
        if (record.previous_state) {
            const auto& previous = *record.previous_state;
            const double displacement = std::sqrt(
                std::pow(state.north_m - previous.north_m, 2) +
                std::pow(state.east_m - previous.east_m, 2) +
                std::pow(state.down_m - previous.down_m, 2));
            observed_motion = observed_motion || displacement > kPointMotionEpsilonM;
        }
        if (observed_motion && record.status.state != layer4::ExecutionState::EXECUTING) {
            record.status.state = layer4::ExecutionState::EXECUTING;
            record.status.updated_at_ms = logical_time_ms_;
        }

        const double distance = std::sqrt(
            std::pow(state.north_m - record.mapped.target_ned[0], 2) +
            std::pow(state.east_m - record.mapped.target_ned[1], 2) +
            std::pow(state.down_m - record.mapped.target_ned[2], 2));
        if (distance <= config_.completion_tolerance_m &&
            speed <= config_.completion_speed_tolerance_mps) {
            ++record.settled_messages;
        } else {
            record.settled_messages = 0;
        }
        if (record.acknowledged && record.settled_messages >= config_.completion_stable_messages) {
            record.status.state = layer4::ExecutionState::COMPLETED;
            record.status.updated_at_ms = logical_time_ms_;
        }
        record.previous_state = state;
    }
}

void WebotsAdapter::mark_active_unknown_unlocked(const std::string& reason) const {
    for (auto& [execution_id, record] : executions_) {
        if (!is_active(record.status.state)) continue;
        record.status.state = layer4::ExecutionState::UNKNOWN;
        record.status.updated_at_ms = logical_time_ms_;
        record.status.error = make_error(layer4::AdapterErrorCode::EXECUTION_UNKNOWN,
                                         reason, record.status.command_id,
                                         execution_id, record.status.state);
    }
}

void WebotsAdapter::expire_active_if_stale_unlocked() const {
    const auto now = monotonic_time_ms();
    if (now >= last_heartbeat_monotonic_ms_ &&
        now - last_heartbeat_monotonic_ms_ > config_.heartbeat_timeout_ms) {
        mark_active_unknown_unlocked("Webots state heartbeat became stale; execution outcome is unknown");
    }
}

WebotsAdapter::ExecutionRecord* WebotsAdapter::find_record_unlocked(const layer4::ExecutionId& execution_id) {
    const auto found = executions_.find(execution_id);
    return found == executions_.end() ? nullptr : &found->second;
}

const WebotsAdapter::ExecutionRecord* WebotsAdapter::find_record_unlocked(
    const layer4::ExecutionId& execution_id
) const {
    const auto found = executions_.find(execution_id);
    return found == executions_.end() ? nullptr : &found->second;
}

} // namespace cfr_validator::webots