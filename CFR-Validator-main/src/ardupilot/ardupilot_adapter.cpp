#include "cfr_validator/ardupilot/ardupilot_adapter.hpp"

#include <ardupilotmega/mavlink.h>

#include <arpa/inet.h>
#include <chrono>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace cfr_validator::ardupilot {
namespace {

constexpr const char* coordinate_frame = "WGS84_GEOGRAPHIC_LATLON";
constexpr const char* heading_semantics = "ABSOLUTE_VEHICLE_YAW_TRUE_NORTH_CLOCKWISE_DEGREES_0_360";

bool is_active(layer4::ExecutionState state) {
    return state == layer4::ExecutionState::SUBMITTED ||
           state == layer4::ExecutionState::ACKNOWLEDGED ||
           state == layer4::ExecutionState::EXECUTING;
}

std::pair<ArduPilotMode, std::string> decode_mode(std::uint8_t vehicle_type, std::uint32_t custom_mode) {
    if (vehicle_type == MAV_TYPE_QUADROTOR) {
        switch (custom_mode) {
        case 0: return {ArduPilotMode::STABILIZE, "STABILIZE"};
        case 2: return {ArduPilotMode::ALT_HOLD, "ALT_HOLD"};
        case 3: return {ArduPilotMode::AUTO, "AUTO"};
        case 4: return {ArduPilotMode::GUIDED, "GUIDED"};
        case 5: return {ArduPilotMode::LOITER, "LOITER"};
        case 6: return {ArduPilotMode::RTL, "RTL"};
        case 9: return {ArduPilotMode::LAND, "LAND"};
        case 17: return {ArduPilotMode::BRAKE, "BRAKE"};
        default: return {ArduPilotMode::UNKNOWN, "UNKNOWN"};
        }
    }

    if (vehicle_type == MAV_TYPE_FIXED_WING) {
        switch (custom_mode) {
        case 0: return {ArduPilotMode::MANUAL, "MANUAL"};
        case 1: return {ArduPilotMode::CIRCLE, "CIRCLE"};
        case 2: return {ArduPilotMode::STABILIZE, "STABILIZE"};
        case 3: return {ArduPilotMode::TRAINING, "TRAINING"};
        case 4: return {ArduPilotMode::ACRO, "ACRO"};
        case 5: return {ArduPilotMode::FBWA, "FBWA"};
        case 6: return {ArduPilotMode::FBWB, "FBWB"};
        case 7: return {ArduPilotMode::CRUISE, "CRUISE"};
        case 8: return {ArduPilotMode::AUTOTUNE, "AUTOTUNE"};
        case 10: return {ArduPilotMode::AUTO, "AUTO"};
        case 11: return {ArduPilotMode::RTL, "RTL"};
        case 12: return {ArduPilotMode::LOITER, "LOITER"};
        case 15: return {ArduPilotMode::GUIDED, "GUIDED"};
        default: return {ArduPilotMode::UNKNOWN, "UNKNOWN"};
        }
    }

    return {ArduPilotMode::UNKNOWN, "UNKNOWN"};
}

std::uint64_t monotonic_ms() {
    using Clock = std::chrono::steady_clock;
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

std::uint64_t monotonic_ns() {
    using Clock = std::chrono::steady_clock;
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count());
}

std::uint64_t epoch_ms() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

bool gps_yaw_is_valid(std::uint16_t yaw) {
    return yaw >= 1U && yaw <= 36000U;
}

double decode_true_north_yaw(std::uint16_t yaw) {
    return yaw == 36000U ? 0.0 : static_cast<double>(yaw) / 100.0;
}

bool gps_fix_is_eligible(std::uint8_t fix_type,
                         const std::optional<double>& latitude_deg,
                         const std::optional<double>& longitude_deg,
                         const std::optional<double>& altitude_amsl_m) {
    if (fix_type < 3U) return false;
    if (!latitude_deg || !longitude_deg || !altitude_amsl_m) return false;
    if (!std::isfinite(*latitude_deg) || !std::isfinite(*longitude_deg) ||
        !std::isfinite(*altitude_amsl_m)) {
        return false;
    }
    if (*latitude_deg < -90.0 || *latitude_deg > 90.0 ||
        *longitude_deg < -180.0 || *longitude_deg > 180.0) {
        return false;
    }
    if (*latitude_deg == 0.0 && *longitude_deg == 0.0) return false;
    if (*altitude_amsl_m == static_cast<double>(std::numeric_limits<std::int32_t>::max()) / 1000.0) {
        return false;
    }
    return true;
}

bool is_fresh(std::uint64_t received_at_ms, std::uint32_t max_age_ms) {
    if (received_at_ms == 0) return false;
    const auto now_ms = monotonic_ms();
    return now_ms >= received_at_ms && now_ms - received_at_ms <= max_age_ms;
}


std::vector<MessageIntervalRequestOutcome> required_interval_requests() {
    return {
        {MAVLINK_MSG_ID_EKF_STATUS_REPORT, "EKF_STATUS_REPORT"},
        {MAVLINK_MSG_ID_GPS_RAW_INT, "GPS_RAW_INT"},
        {MAVLINK_MSG_ID_GPS2_RAW, "GPS2_RAW"},
        {MAVLINK_MSG_ID_GLOBAL_POSITION_INT, "GLOBAL_POSITION_INT"},
        {MAVLINK_MSG_ID_HOME_POSITION, "HOME_POSITION"}
    };
}

bool is_loopback_ipv4(in_addr address) {
    return (ntohl(address.s_addr) >> 24U) == 127U;
}

bool valid_coordinates(const std::optional<double>& latitude,
                       const std::optional<double>& longitude) {
    return latitude && longitude && std::isfinite(*latitude) &&
           std::isfinite(*longitude) && *latitude >= -90.0 &&
           *latitude <= 90.0 && *longitude >= -180.0 &&
           *longitude <= 180.0 && (*latitude != 0.0 || *longitude != 0.0);
}

bool finite_nonnegative(float value) {
    return std::isfinite(value) && value >= 0.0F;
}

bool estimator_flags_healthy(EstimatorTelemetryFormat format,
                             std::uint16_t flags) {
    if (format == EstimatorTelemetryFormat::ESTIMATOR_STATUS) {
        constexpr std::uint16_t required =
            ESTIMATOR_ATTITUDE | ESTIMATOR_VELOCITY_HORIZ |
            ESTIMATOR_VELOCITY_VERT | ESTIMATOR_POS_HORIZ_ABS |
            ESTIMATOR_POS_VERT_ABS;
        constexpr std::uint16_t known =
            ESTIMATOR_ATTITUDE | ESTIMATOR_VELOCITY_HORIZ |
            ESTIMATOR_VELOCITY_VERT | ESTIMATOR_POS_HORIZ_REL |
            ESTIMATOR_POS_HORIZ_ABS | ESTIMATOR_POS_VERT_ABS |
            ESTIMATOR_POS_VERT_AGL | ESTIMATOR_CONST_POS_MODE |
            ESTIMATOR_PRED_POS_HORIZ_REL | ESTIMATOR_PRED_POS_HORIZ_ABS |
            ESTIMATOR_GPS_GLITCH | ESTIMATOR_ACCEL_ERROR;
        constexpr std::uint16_t unhealthy =
            ESTIMATOR_GPS_GLITCH | ESTIMATOR_ACCEL_ERROR;
        return (flags & required) == required &&
               (flags & unhealthy) == 0 &&
               (flags & static_cast<std::uint16_t>(~known)) == 0;
    }

    if (format == EstimatorTelemetryFormat::EKF_STATUS_REPORT) {
        constexpr std::uint16_t required =
            EKF_ATTITUDE | EKF_VELOCITY_HORIZ | EKF_VELOCITY_VERT |
            EKF_POS_HORIZ_ABS | EKF_POS_VERT_ABS;
        constexpr std::uint16_t known =
            EKF_ATTITUDE | EKF_VELOCITY_HORIZ | EKF_VELOCITY_VERT |
            EKF_POS_HORIZ_REL | EKF_POS_HORIZ_ABS | EKF_POS_VERT_ABS |
            EKF_POS_VERT_AGL | EKF_CONST_POS_MODE |
            EKF_PRED_POS_HORIZ_REL | EKF_PRED_POS_HORIZ_ABS |
            EKF_UNINITIALIZED | EKF_GPS_GLITCHING;
        constexpr std::uint16_t unhealthy =
            EKF_UNINITIALIZED | EKF_GPS_GLITCHING;
        return (flags & required) == required &&
               (flags & unhealthy) == 0 &&
               (flags & static_cast<std::uint16_t>(~known)) == 0;
    }

    return false;
}

const char* estimator_format_name(EstimatorTelemetryFormat format) {
    switch (format) {
    case EstimatorTelemetryFormat::ESTIMATOR_STATUS: return "ESTIMATOR_STATUS";
    case EstimatorTelemetryFormat::EKF_STATUS_REPORT: return "EKF_STATUS_REPORT";
    case EstimatorTelemetryFormat::UNKNOWN: return "UNKNOWN";
    }
    return "UNKNOWN";
}

double horizontal_distance_m(double lat1, double lon1, double lat2, double lon2) {
    constexpr double degrees_to_radians = 3.14159265358979323846 / 180.0;
    const double north_m = (lat2 - lat1) * 111320.0;
    const double east_m = (lon2 - lon1) * 111320.0 *
                          std::cos((lat1 + lat2) * 0.5 * degrees_to_radians);
    return std::hypot(north_m, east_m);
}

json mission_telemetry_readiness(const TelemetrySnapshot& telemetry,
                                 std::uint64_t now_ms,
                                 bool& ready) {
    const auto age_ms = [now_ms](std::uint64_t timestamp) -> json {
        if (timestamp == 0 || timestamp > now_ms) return nullptr;
        return now_ms - timestamp;
    };
    const bool global_position_valid =
        telemetry.has_position && telemetry.latitude_deg &&
        telemetry.longitude_deg && valid_coordinates(
            telemetry.latitude_deg, telemetry.longitude_deg) &&
        telemetry.has_altitude && telemetry.altitude_amsl_m &&
        std::isfinite(*telemetry.altitude_amsl_m) &&
        !(*telemetry.latitude_deg == 0.0 &&
          *telemetry.longitude_deg == 0.0 &&
          *telemetry.altitude_amsl_m == 0.0);
    const bool gps_position_valid =
        telemetry.has_gps && valid_coordinates(
            telemetry.gps_latitude_deg, telemetry.gps_longitude_deg) &&
        telemetry.gps_altitude_amsl_m &&
        std::isfinite(*telemetry.gps_altitude_amsl_m) &&
        *telemetry.gps_altitude_amsl_m !=
            static_cast<double>(std::numeric_limits<std::int32_t>::max()) / 1000.0;
    const bool home_valid =
        telemetry.has_home_position && valid_coordinates(
            telemetry.home_latitude_deg, telemetry.home_longitude_deg) &&
        telemetry.home_altitude_amsl_m &&
        std::isfinite(*telemetry.home_altitude_amsl_m) &&
        !(*telemetry.home_latitude_deg == 0.0 &&
          *telemetry.home_longitude_deg == 0.0 &&
          *telemetry.home_altitude_amsl_m == 0.0);
    const auto required_estimator_flags = static_cast<std::uint16_t>(
        ESTIMATOR_ATTITUDE | ESTIMATOR_VELOCITY_HORIZ |
        ESTIMATOR_VELOCITY_VERT | ESTIMATOR_POS_HORIZ_ABS |
        ESTIMATOR_POS_VERT_ABS);
    const bool estimator_healthy = telemetry.has_estimator_status &&
        telemetry.estimator_status_valid &&
        estimator_flags_healthy(telemetry.estimator_status_format,
                                telemetry.estimator_status_flags);
    constexpr double max_gps_global_altitude_delta_m = 10.0;
    const double gps_global_altitude_delta_m =
        gps_position_valid && global_position_valid
            ? std::abs(*telemetry.gps_altitude_amsl_m -
                       *telemetry.altitude_amsl_m)
            : std::numeric_limits<double>::infinity();
    const bool gps_global_consistent = gps_position_valid &&
        global_position_valid &&
        std::llabs(static_cast<long long>(telemetry.gps_received_at_ms) -
                   static_cast<long long>(telemetry.position_received_at_ms)) <= 1000 &&
        horizontal_distance_m(
            *telemetry.gps_latitude_deg, *telemetry.gps_longitude_deg,
            *telemetry.latitude_deg, *telemetry.longitude_deg) <= 25.0 &&
        gps_global_altitude_delta_m <= max_gps_global_altitude_delta_m;

    json checks{
        {"gps", {
            {"passed", telemetry.gps_fresh && telemetry.gps_fix_type >= 3 &&
                           gps_position_valid},
            {"available", telemetry.has_gps},
            {"fresh", telemetry.gps_fresh},
            {"fix_type", telemetry.has_gps ? json(telemetry.gps_fix_type) : json(nullptr)},
            {"minimum_fix_type", 3},
            {"satellites_visible", telemetry.has_gps
                ? json(telemetry.gps_satellites_visible) : json(nullptr)},
            {"age_ms", age_ms(telemetry.gps_received_at_ms)}
        }},
        {"global_position", {
            {"passed", telemetry.position_fresh && telemetry.altitude_fresh &&
                           global_position_valid},
            {"available", telemetry.has_position && telemetry.has_altitude},
            {"fresh", telemetry.position_fresh && telemetry.altitude_fresh},
            {"latitude_deg", telemetry.latitude_deg ? json(*telemetry.latitude_deg) : json(nullptr)},
            {"longitude_deg", telemetry.longitude_deg ? json(*telemetry.longitude_deg) : json(nullptr)},
            {"altitude_amsl_m", telemetry.altitude_amsl_m
                ? json(*telemetry.altitude_amsl_m) : json(nullptr)},
            {"position_age_ms", age_ms(telemetry.position_received_at_ms)},
            {"altitude_age_ms", age_ms(telemetry.altitude_received_at_ms)}
        }},
        {"home_position", {
            {"passed", telemetry.home_position_fresh && home_valid},
            {"available", telemetry.has_home_position},
            {"fresh", telemetry.home_position_fresh},
            {"latitude_deg", telemetry.home_latitude_deg
                ? json(*telemetry.home_latitude_deg) : json(nullptr)},
            {"longitude_deg", telemetry.home_longitude_deg
                ? json(*telemetry.home_longitude_deg) : json(nullptr)},
            {"altitude_amsl_m", telemetry.home_altitude_amsl_m
                ? json(*telemetry.home_altitude_amsl_m) : json(nullptr)},
            {"age_ms", age_ms(telemetry.home_position_received_at_ms)}
        }},
        {"estimator_health", {
            {"passed", telemetry.estimator_status_fresh && estimator_healthy},
            {"available", telemetry.has_estimator_status},
            {"fresh", telemetry.estimator_status_fresh},
            {"valid", telemetry.estimator_status_valid},
            {"format", estimator_format_name(telemetry.estimator_status_format)},
            {"flags", telemetry.has_estimator_status
                ? json(telemetry.estimator_status_flags) : json(nullptr)},
            {"source_system", telemetry.has_estimator_status
                ? json(telemetry.estimator_status_system_id) : json(nullptr)},
            {"source_component", telemetry.has_estimator_status
                ? json(telemetry.estimator_status_component_id) : json(nullptr)},
            {"required_flags", required_estimator_flags},
            {"age_ms", age_ms(telemetry.estimator_status_received_at_ms)},
            {"interval_request", {
                {"attempted", telemetry.estimator_interval_request_attempted},
                {"sent", telemetry.estimator_interval_request_sent},
                {"ack_received", telemetry.estimator_interval_request_ack_received},
                {"acknowledged", telemetry.estimator_interval_request_acknowledged},
                {"status", telemetry.estimator_interval_request_status},
                {"result", telemetry.estimator_interval_request_sent
                    ? json(telemetry.estimator_interval_request_result) : json(nullptr)},
                {"sent_age_ms", age_ms(telemetry.estimator_interval_request_sent_at_ms)},
                {"ack_received_age_ms",
                    age_ms(telemetry.estimator_interval_request_ack_received_at_ms)}
            }}
        }},
        {"gps_global_consistency", {
            {"passed", telemetry.gps_fresh && telemetry.position_fresh &&
                           gps_global_consistent},
            {"max_position_delta_m", 25.0},
            {"max_altitude_delta_m", max_gps_global_altitude_delta_m},
            {"max_timestamp_skew_ms", 1000},
            {"position_delta_m", gps_position_valid && global_position_valid
                ? json(horizontal_distance_m(
                    *telemetry.gps_latitude_deg, *telemetry.gps_longitude_deg,
                    *telemetry.latitude_deg, *telemetry.longitude_deg))
                : json(nullptr)},
            {"altitude_delta_m", std::isfinite(gps_global_altitude_delta_m)
                ? json(gps_global_altitude_delta_m) : json(nullptr)}
        }}
    };
    ready = std::all_of(checks.begin(), checks.end(), [](const auto& entry) {
        return entry.value("passed", false);
    });
    std::vector<std::string> failures;
    for (auto entry = checks.begin(); entry != checks.end(); ++entry) {
        if (!entry.value().value("passed", false)) failures.push_back(entry.key());
    }
    return {
        {"status", ready ? "READY" : "NOT_READY"},
        {"checks", std::move(checks)},
        {"failure_reasons", failures},
        {"observed_at_monotonic_ms", now_ms}
    };
}

constexpr std::uint16_t ARDUPILOT_HOME_SEQUENCE = 0;
constexpr std::uint16_t ARDUPILOT_FIRST_WAYPOINT_SEQUENCE = 1;

std::size_t ardupilot_mission_item_count(std::size_t waypoint_count) {
    return waypoint_count + ARDUPILOT_FIRST_WAYPOINT_SEQUENCE;
}

std::string ipv4_text(in_addr address) {
    char text[INET_ADDRSTRLEN]{};
    if (::inet_ntop(AF_INET, &address, text, sizeof(text)) == nullptr) return {};
    return text;
}

mavlink_mission_item_int_t mission_item_for_point(
    const cfr_validator::TrajectoryPointCommand& point,
    std::uint16_t sequence
) {
    mavlink_mission_item_int_t item{};
    item.seq = sequence;
    item.frame = MAV_FRAME_GLOBAL_INT;
    item.command = MAV_CMD_NAV_WAYPOINT;
    item.current = 0;
    item.autocontinue = 1;
    item.x = static_cast<std::int32_t>(std::llround(point.position.latitude * 1.0e7));
    item.y = static_cast<std::int32_t>(std::llround(point.position.longitude * 1.0e7));
    item.z = static_cast<float>(point.altitude);
    item.param4 = static_cast<float>(point.heading);
    item.mission_type = MAV_MISSION_TYPE_MISSION;
    return item;
}

std::string mission_item_mismatch(
    const mavlink_mission_item_int_t& actual,
    const mavlink_mission_item_int_t& expected
) {
    const auto close = [](float left, float right, float tolerance) {
        return std::isfinite(left) && std::isfinite(right) &&
               std::abs(left - right) <= tolerance;
    };
    if (actual.seq != expected.seq) return "sequence";
    if (actual.frame != MAV_FRAME_GLOBAL && actual.frame != MAV_FRAME_GLOBAL_INT) {
        return "altitude reference";
    }
    if (actual.command != expected.command) return "command";
    if (actual.x != expected.x || actual.y != expected.y) {
        return "position";
    }
    if (!close(actual.z, expected.z, 0.01F)) return "altitude";
    if (!close(actual.param1, expected.param1, 0.001F)) return "param1";
    if (!close(actual.param2, expected.param2, 0.001F)) return "param2";
    if (!close(actual.param3, expected.param3, 0.001F)) return "param3";
    if (!close(actual.param4, expected.param4, 0.01F)) return "heading";
    if (actual.current != expected.current) return "current flag";
    if (actual.autocontinue != expected.autocontinue) return "autocontinue flag";
    if (actual.mission_type != expected.mission_type) return "mission type";
    return {};
}

json mission_item_json(const mavlink_mission_item_int_t& item);

struct HomePositionReference {
    bool available = false;
    std::string status = "UNAVAILABLE";
    std::string reason = "The validated vehicle has not published HOME_POSITION";
    std::int32_t latitude_e7 = 0;
    std::int32_t longitude_e7 = 0;
    double altitude_amsl_m = 0.0;
    std::uint64_t received_at_ms = 0;
    std::uint64_t captured_at_ms = 0;
    std::uint8_t system_id = 0;
    std::uint8_t component_id = 0;
    std::string source_host;
    std::uint16_t source_port = 0;
};

HomePositionReference capture_home_position_reference(
    const TelemetrySnapshot& telemetry,
    const ArduPilotAdapterConfig& config,
    std::uint64_t captured_at_ms
) {
    HomePositionReference reference;
    reference.captured_at_ms = captured_at_ms;
    if (!telemetry.vehicle_identified ||
        telemetry.system_id != config.expected_system_id ||
        telemetry.component_id != config.expected_component_id ||
        telemetry.vehicle_type != config.expected_vehicle_type ||
        telemetry.source_host != config.mission_target_host ||
        telemetry.source_port != config.mission_target_port) {
        reference.status = "IDENTITY_MISMATCH";
        reference.reason = "HOME_POSITION is not associated with the verified mission peer identity";
        return reference;
    }
    if (!telemetry.has_home_position) return reference;
    if (telemetry.home_position_received_at_ms == 0 ||
        captured_at_ms < telemetry.home_position_received_at_ms ||
        captured_at_ms - telemetry.home_position_received_at_ms >
            config.position_max_age_ms) {
        reference.status = "STALE";
        reference.reason = "HOME_POSITION is stale at the operation boundary";
        return reference;
    }
    if (!valid_coordinates(telemetry.home_latitude_deg,
                           telemetry.home_longitude_deg) ||
        !telemetry.home_altitude_amsl_m ||
        !std::isfinite(*telemetry.home_altitude_amsl_m) ||
        (*telemetry.home_latitude_deg == 0.0 &&
         *telemetry.home_longitude_deg == 0.0 &&
         *telemetry.home_altitude_amsl_m == 0.0)) {
        reference.status = "INVALID";
        reference.reason = "HOME_POSITION has invalid coordinates or AMSL altitude";
        return reference;
    }

    reference.available = true;
    reference.status = "AVAILABLE";
    reference.reason.clear();
    reference.latitude_e7 = static_cast<std::int32_t>(
        std::llround(*telemetry.home_latitude_deg * 1.0e7));
    reference.longitude_e7 = static_cast<std::int32_t>(
        std::llround(*telemetry.home_longitude_deg * 1.0e7));
    reference.altitude_amsl_m = *telemetry.home_altitude_amsl_m;
    reference.received_at_ms = telemetry.home_position_received_at_ms;
    reference.system_id = telemetry.system_id;
    reference.component_id = telemetry.component_id;
    reference.source_host = telemetry.source_host;
    reference.source_port = telemetry.source_port;
    return reference;
}

json home_position_comparison(const mavlink_mission_item_int_t& actual,
                              const HomePositionReference& reference) {
    const bool structure_valid =
        (actual.frame == MAV_FRAME_GLOBAL || actual.frame == MAV_FRAME_GLOBAL_INT) &&
        actual.command == MAV_CMD_NAV_WAYPOINT;
    json expected = nullptr;
    json matched = nullptr;
    json mismatch = nullptr;
    std::string reason = reference.reason;
    if (reference.available) {
        expected = {
            {"sequence", ARDUPILOT_HOME_SEQUENCE},
            {"latitude_deg", static_cast<double>(reference.latitude_e7) / 1.0e7},
            {"longitude_deg", static_cast<double>(reference.longitude_e7) / 1.0e7},
            {"altitude_amsl_m", reference.altitude_amsl_m},
            {"coordinate_reference", "WGS84"},
            {"altitude_reference", "AMSL"},
            {"source", {
                {"message", "HOME_POSITION"},
                {"system_id", reference.system_id},
                {"component_id", reference.component_id},
                {"host", reference.source_host},
                {"port", reference.source_port},
                {"received_at_monotonic_ms", reference.received_at_ms},
                {"captured_at_monotonic_ms", reference.captured_at_ms},
                {"age_at_capture_ms", reference.captured_at_ms - reference.received_at_ms}
            }}
        };
        if (!structure_valid) {
            mismatch = "home item structure";
        } else if (actual.x != reference.latitude_e7 ||
                   actual.y != reference.longitude_e7) {
            mismatch = "position";
        } else if (!std::isfinite(actual.z) ||
                   std::abs(static_cast<double>(actual.z) -
                            reference.altitude_amsl_m) > 0.01) {
            mismatch = "altitude";
        }
        matched = mismatch.is_null();
        reason = mismatch.is_null() ? std::string{} : mismatch.get<std::string>();
    }
    return {
        {"kind", "home_position"},
        {"sequence", ARDUPILOT_HOME_SEQUENCE},
        {"reference_status", reference.status},
        {"expected", std::move(expected)},
        {"actual", mission_item_json(actual)},
        {"matched", std::move(matched)},
        {"mismatch", std::move(mismatch)},
        {"comparison_rules", {
            {"coordinates", "exact MAVLink degE7 equality"},
            {"altitude_tolerance_m", 0.01}
        }},
        {"normalizations", json::array()},
        {"reason", reason}
    };
}

std::string mission_provenance_unknown_reason(
    const HomePositionReference& home_reference
) {
    const std::string home_evidence = home_reference.available
        ? "The independent HOME_POSITION reference matched sequence 0."
        : "The sequence-0 home reference is " + home_reference.status +
              ": " + home_reference.reason + ".";
    return home_evidence +
           " MAVLink does not identify a response transaction; stored mission "
           "provenance is indeterminate.";
}

bool home_item_structure_is_valid(const mavlink_mission_item_int_t& item) {
    return (item.frame == MAV_FRAME_GLOBAL || item.frame == MAV_FRAME_GLOBAL_INT) &&
           item.command == MAV_CMD_NAV_WAYPOINT;
}

json mission_item_json(const mavlink_mission_item_int_t& item) {
    return {
        {"sequence", item.seq},
        {"frame", item.frame},
        {"command", item.command},
        {"latitude_deg", static_cast<double>(item.x) / 1.0e7},
        {"longitude_deg", static_cast<double>(item.y) / 1.0e7},
        {"altitude_amsl_m", item.z},
        {"param1", item.param1},
        {"param2", item.param2},
        {"param3", item.param3},
        {"heading_deg_true_north", item.param4},
        {"current", item.current},
        {"autocontinue", item.autocontinue},
        {"mission_type", item.mission_type}
    };
}

} // namespace

std::vector<nlohmann::json> mission_upload_items_json(
    const cfr_validator::TrajectoryCommandSequence& trajectory
) {
    std::vector<nlohmann::json> items;
    items.reserve(ardupilot_mission_item_count(trajectory.points.size()));
    if (trajectory.points.empty()) return items;
    items.push_back(mission_item_json(mission_item_for_point(
        trajectory.points.front(), ARDUPILOT_HOME_SEQUENCE)));
    for (std::size_t index = 0; index < trajectory.points.size(); ++index) {
        items.push_back(mission_item_json(mission_item_for_point(
            trajectory.points[index],
            static_cast<std::uint16_t>(index + ARDUPILOT_FIRST_WAYPOINT_SEQUENCE))));
    }
    return items;
}

ArduPilotAdapterConfig ArduPilotAdapterConfig::deterministic_default() {
    ArduPilotAdapterConfig config;
    config.vehicle_state = {
        layer4::VehicleAvailability::AVAILABLE,
        layer4::VehicleReadiness::ACCEPTABLE,
        0,
        "ArduPilot SITL telemetry is fresh"
    };
    return config;
}

bool ReadOnlyMissionReadiness::ready() const {
    return connected && heartbeat_received && heartbeat_fresh && identity_verified &&
           endpoint_verified && mission_read_supported && failure_reason.empty();
}

json ReadOnlyMissionReadiness::to_json() const {
    return {
        {"connected", connected},
        {"heartbeat_received", heartbeat_received},
        {"heartbeat_fresh", heartbeat_fresh},
        {"observed_system_id", observed_system_id},
        {"observed_component_id", observed_component_id},
        {"expected_system_id", expected_system_id},
        {"expected_component_id", expected_component_id},
        {"observed_vehicle_type", observed_vehicle_type},
        {"expected_vehicle_type", expected_vehicle_type},
        {"identity_verified", identity_verified},
        {"endpoint_verified", endpoint_verified},
        {"mission_read_supported", mission_read_supported},
        {"endpoint", endpoint},
        {"expected_endpoint", expected_endpoint},
        {"ready", ready()},
        {"failure_reason", failure_reason.empty() ? json(nullptr) : json(failure_reason)}
    };
}

MissionVerificationResult MavlinkArduPilotTransport::verify_stored_mission(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    const std::string& verification_id,
    std::uint64_t current_time_ms
) {
    std::lock_guard operation_guard(upload_mutex_);
    static_cast<void>(current_time_ms);
    MissionVerificationResult result;
    result.verification_id = verification_id;
    result.expected_item_count = ardupilot_mission_item_count(trajectory.points.size());
    result.started_at_ms = epoch_ms();

    const auto reject = [&](std::string reason) {
        result.outcome = MissionUploadOutcome::REJECTED;
        result.reason = std::move(reason);
        result.completed_at_ms = epoch_ms();
        return result;
    };
    const auto unknown = [&](std::string reason) {
        result.outcome = MissionUploadOutcome::UNKNOWN;
        result.reason = std::move(reason);
        result.completed_at_ms = epoch_ms();
        return result;
    };

    if (verification_id.empty()) return reject("Verification identity is required");
    if (config_.mission_target_port == 0 || config_.mission_protocol_timeout_ms == 0) {
        return reject("An explicit mission target and positive protocol timeout are required");
    }
    sockaddr_in target{};
    target.sin_family = AF_INET;
    target.sin_port = htons(config_.mission_target_port);
    if (::inet_pton(AF_INET, config_.mission_target_host.c_str(), &target.sin_addr) != 1 ||
        !is_loopback_ipv4(target.sin_addr)) {
        return reject("Mission target must be an explicit IPv4 loopback endpoint");
    }
    result.endpoint = config_.mission_target_host + ":" +
                      std::to_string(config_.mission_target_port);

    try {
        trajectory.validate(trajectory.generated_at_ms);
    } catch (const std::exception& error) {
        return reject(std::string("TCS validation failed: ") + error.what());
    }
    if (trajectory.contract_version != "2.0" ||
        trajectory.generation_status != cfr_validator::GenerationStatus::GENERATED ||
        trajectory.intent != "WAYPOINT_NAVIGATION" ||
        !trajectory.constraints.empty() || trajectory.points.empty() ||
        trajectory.points.size() > 16) {
        return reject("Only bounded, generated, unconstrained TCS v2.0 waypoint missions can be verified");
    }

    std::vector<mavlink_mission_item_int_t> expected_items;
    expected_items.reserve(trajectory.points.size());
    const auto& origin = trajectory.points.front().position;
    for (std::size_t index = 0; index < trajectory.points.size(); ++index) {
        const auto& point = trajectory.points[index];
        if (point.altitude_reference != cfr_validator::AltitudeReferenceFrame::AMSL ||
            point.time_from_start_s < 0 ||
            point.time_from_start_s > static_cast<std::int64_t>(MAX_TRAJECTORY_HORIZON_S)) {
            return reject("Mission verification supports only explicitly AMSL waypoints within 300 seconds");
        }
        const double north_m = (point.position.latitude - origin.latitude) * 111320.0;
        const double east_m = (point.position.longitude - origin.longitude) * 111320.0 *
                              std::cos(origin.latitude * 3.14159265358979323846 / 180.0);
        if (std::hypot(north_m, east_m) > 1000.0 ||
            point.altitude < 0.0 || point.altitude > 1000.0 ||
            point.heading < 0.0 || point.heading >= 360.0) {
            return reject("Waypoint exceeds the 1000 m horizontal/altitude bounds or has invalid heading");
        }
        expected_items.push_back(mission_item_for_point(
            point, static_cast<std::uint16_t>(
                index + ARDUPILOT_FIRST_WAYPOINT_SEQUENCE)));
    }

    TelemetrySnapshot telemetry;
    bool runtime_gate_passed = false;
    const auto telemetry_deadline = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(config_.heartbeat_timeout_ms);
    do {
        telemetry = get_telemetry();
        result.readiness = get_read_only_mission_readiness();
        if (!result.readiness.endpoint.empty()) {
            result.endpoint = result.readiness.endpoint;
        }
        result.system_id = result.readiness.observed_system_id;
        result.component_id = result.readiness.observed_component_id;
        result.identity_verified = result.readiness.identity_verified;

        if (!result.readiness.connected || !telemetry.connected) {
            return unknown("MAVLink connection was lost before read-back verification");
        }
        if (result.readiness.heartbeat_received &&
            !result.readiness.identity_verified) {
            return reject("Fresh MAVLink identity does not match the configured SITL target");
        }
        if (telemetry.armed_valid && telemetry.armed) {
            return reject("Read-back verification is prohibited while the SITL vehicle is armed");
        }
        if (telemetry.mode_valid &&
            (telemetry.mode == ArduPilotMode::AUTO ||
             telemetry.mode == ArduPilotMode::UNKNOWN)) {
            return reject("Read-back verification requires a known, non-AUTO SITL mode");
        }
        if (result.readiness.ready() &&
            telemetry.armed_valid && !telemetry.armed && telemetry.mode_valid &&
            telemetry.mode != ArduPilotMode::UNKNOWN &&
            telemetry.mode != ArduPilotMode::AUTO) {
            runtime_gate_passed = true;
            break;
        }
        if (std::chrono::steady_clock::now() >= telemetry_deadline) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (true);

    if (!runtime_gate_passed) {
        const auto reason = result.readiness.ready()
            ? "Known non-AUTO mode and positively disarmed-state evidence is incomplete"
            : result.readiness.failure_reason;
        return unknown(reason.empty()
            ? "Read-only mission readiness is incomplete"
            : reason);
    }

    const auto home_telemetry = get_telemetry();
    const auto home_reference = capture_home_position_reference(
        home_telemetry, config_, monotonic_ms());

    sockaddr_in local{};
    socklen_t local_length = sizeof(local);
    if (socket_fd_ < 0 ||
        ::getsockname(socket_fd_, reinterpret_cast<sockaddr*>(&local), &local_length) != 0 ||
        local.sin_family != AF_INET || !is_loopback_ipv4(local.sin_addr)) {
        return reject("Bound MAVLink socket is not positively verified as loopback");
    }
    result.safety_gate_passed = true;

    {
        std::lock_guard lock(protocol_mutex_);
        protocol_messages_.clear();
    }
    mission_protocol_active_ = true;
    struct ProtocolActiveGuard {
        std::atomic<bool>& active;
        ~ProtocolActiveGuard() { active = false; }
    } active_guard{mission_protocol_active_};

    const auto send_message = [&](mavlink_message_t& message) {
        std::uint8_t packet[MAVLINK_MAX_PACKET_LEN]{};
        const auto packet_size = mavlink_msg_to_send_buffer(packet, &message);
        const auto sent = ::sendto(
            socket_fd_, packet, packet_size, 0,
            reinterpret_cast<const sockaddr*>(&target), sizeof(target));
        return sent == static_cast<ssize_t>(packet_size);
    };
    const auto wait_for_message = [&](const std::set<std::uint32_t>& message_ids,
                                      std::uint64_t request_started_at_ns)
        -> std::optional<MissionProtocolMessage> {
        const auto deadline = std::chrono::steady_clock::now() +
            std::chrono::milliseconds(config_.mission_protocol_timeout_ms);
        std::unique_lock lock(protocol_mutex_);
        while (mission_protocol_active_.load()) {
            std::erase_if(protocol_messages_, [&](const MissionProtocolMessage& message) {
                return message.received_at_ns <= request_started_at_ns;
            });
            const auto found = std::find_if(
                protocol_messages_.begin(), protocol_messages_.end(),
                [&](const MissionProtocolMessage& message) {
                    return message.system_id == config_.expected_system_id &&
                           message.component_id == config_.expected_component_id &&
                           message_ids.contains(message.message_id);
                });
            if (found != protocol_messages_.end()) {
                auto result_message = *found;
                protocol_messages_.erase(found);
                return result_message;
            }
            if (protocol_condition_.wait_until(lock, deadline) == std::cv_status::timeout) {
                return std::nullopt;
            }
        }
        return std::nullopt;
    };

    mavlink_message_t list_message{};
    mavlink_msg_mission_request_list_pack(
        255, 190, &list_message, config_.expected_system_id,
        config_.expected_component_id, MAV_MISSION_TYPE_MISSION);
    const auto list_request_started_at_ns = monotonic_ns();
    if (!send_message(list_message)) {
        return unknown("Read-only mission-list request could not be transmitted");
    }
    const auto count = wait_for_message({
        MAVLINK_MSG_ID_MISSION_COUNT, MAVLINK_MSG_ID_MISSION_ACK},
        list_request_started_at_ns);
    if (!count) return unknown("Stored mission count was not received");
    if (count->message_id == MAVLINK_MSG_ID_MISSION_ACK) {
        if (count->mission_type != MAV_MISSION_TYPE_MISSION) {
            return reject("Read-only mission-list acknowledgement has an unexpected mission type");
        }
        return reject("Controller rejected the read-only mission-list request");
    }
    if (count->mission_type != MAV_MISSION_TYPE_MISSION) {
        return reject("Stored mission count has an unexpected mission type");
    }
    result.stored_item_count = count->count;
    const auto expected_controller_item_count =
        ardupilot_mission_item_count(expected_items.size());
    if (count->count != expected_controller_item_count) {
        result.item_comparisons.push_back({
            {"kind", "item_count"},
            {"expected", expected_controller_item_count},
            {"actual", count->count},
            {"matched", false}
        });
        result.readback_completed = true;
        return reject("Stored mission item count differs from the original TCS");
    }

    for (std::size_t index = 0; index < expected_controller_item_count; ++index) {
        mavlink_message_t request{};
        mavlink_msg_mission_request_int_pack(
            255, 190, &request, config_.expected_system_id,
            config_.expected_component_id, static_cast<std::uint16_t>(index),
            MAV_MISSION_TYPE_MISSION);
        const auto item_request_started_at_ns = monotonic_ns();
        if (!send_message(request)) {
            return unknown("Read-only mission-item request could not be transmitted");
        }
        const auto response = wait_for_message({
            MAVLINK_MSG_ID_MISSION_ITEM_INT, MAVLINK_MSG_ID_MISSION_ACK},
            item_request_started_at_ns);
        if (!response) {
            return unknown("Stored mission item " + std::to_string(index) +
                           " was not received");
        }
        if (response->message_id != MAVLINK_MSG_ID_MISSION_ITEM_INT) {
            if (response->mission_type != MAV_MISSION_TYPE_MISSION) {
                return reject("Read-back acknowledgement has an unexpected mission type");
            }
            return reject("Controller rejected read-back of mission item " +
                          std::to_string(index));
        }
        if (response->mission_type != MAV_MISSION_TYPE_MISSION) {
            return reject("Stored mission item has an unexpected mission type");
        }
        if (response->sequence != index) {
            return reject("Stored mission item response sequence " +
                          std::to_string(response->sequence) +
                          " does not match the outstanding request sequence " +
                          std::to_string(index));
        }
        mavlink_mission_item_int_t actual{};
        actual.seq = response->sequence;
        actual.frame = response->frame;
        actual.command = response->command;
        actual.x = response->x;
        actual.y = response->y;
        actual.z = response->z;
        actual.param1 = response->param1;
        actual.param2 = response->param2;
        actual.param3 = response->param3;
        actual.param4 = response->yaw;
        actual.current = response->current;
        actual.autocontinue = response->autocontinue;
        actual.mission_type = response->mission_type;
        if (index == ARDUPILOT_HOME_SEQUENCE) {
            auto comparison = home_position_comparison(actual, home_reference);
            if (!home_item_structure_is_valid(actual)) {
                result.item_comparisons.push_back(std::move(comparison));
                result.readback_completed = true;
                return reject("Stored mission sequence 0 is not a valid ArduPilot home item");
            }
            result.item_comparisons.push_back(std::move(comparison));
            continue;
        }
        const auto& expected = expected_items[index - ARDUPILOT_FIRST_WAYPOINT_SEQUENCE];
        const auto mismatch = mission_item_mismatch(actual, expected);
        json comparison{
            {"kind", "mission_item"},
            {"sequence", index},
            {"expected", mission_item_json(expected)},
            {"actual", mission_item_json(actual)},
            {"matched", mismatch.empty()},
            {"mismatch", mismatch.empty() ? json(nullptr) : json(mismatch)},
            {"normalizations", json::array()}
        };
        if (mismatch.empty()) {
            if (actual.frame != expected.frame) {
                comparison["normalizations"].push_back("GLOBAL_INT normalized to equivalent GLOBAL frame");
            }
        }
        result.item_comparisons.push_back(std::move(comparison));
    }
    result.readback_completed = true;
    result.completed_at_ms = epoch_ms();
    if (std::any_of(result.item_comparisons.begin(), result.item_comparisons.end(),
                    [](const json& item) {
                        const auto matched = item.find("matched");
                        return matched != item.end() && matched->is_boolean() &&
                               !matched->get<bool>();
                    })) {
        return reject("One or more stored mission items differ from the original TCS");
    }
    return unknown(mission_provenance_unknown_reason(home_reference));
}

FakeArduPilotTransport::FakeArduPilotTransport(ArduPilotAdapterConfig config)
    : config_(std::move(config)) {}

bool FakeArduPilotTransport::connect() {
    if (!config_.connection_succeeds) {
        connected_ = false;
        return false;
    }
    connected_ = true;
    return true;
}

void FakeArduPilotTransport::disconnect() {
    connected_ = false;
}

bool FakeArduPilotTransport::is_connected() const {
    return connected_;
}

TelemetrySnapshot FakeArduPilotTransport::get_telemetry() const {
    TelemetrySnapshot snapshot;
    snapshot.connected = connected_;
    snapshot.vehicle_identified = connected_;
    snapshot.heartbeat_fresh = connected_;
    snapshot.position_fresh = connected_;
    snapshot.altitude_fresh = connected_;
    snapshot.heading_fresh = connected_;
    snapshot.mode_fresh = connected_;
    snapshot.armed_valid = connected_;
    snapshot.armed = true;
    snapshot.has_position = true;
    snapshot.has_altitude = true;
    snapshot.has_heading = true;
    snapshot.mode_valid = true;
    snapshot.mode = ArduPilotMode::GUIDED;
    snapshot.mode_name = "GUIDED";
    snapshot.observed_at_ms = 0;
    snapshot.reason = "Deterministic SITL telemetry";
    return snapshot;
}

bool FakeArduPilotTransport::supports_intent(const std::string& intent) const {
    return std::find(config_.supported_intents.begin(), config_.supported_intents.end(), intent) !=
           config_.supported_intents.end();
}

bool FakeArduPilotTransport::supports_cancellation() const {
    return config_.cancellation_supported;
}

bool FakeArduPilotTransport::is_telemetry_fresh(std::uint64_t current_time_ms) const {
    if (!config_.telemetry_fresh) return false;
    const auto snapshot = get_telemetry();
    // The deterministic fake uses zero as its synthetic timestamp sentinel.
    if (!snapshot.connected) return false;
    if (snapshot.observed_at_ms == 0) return true;
    if (snapshot.observed_at_ms > current_time_ms) return false;
    return (current_time_ms - snapshot.observed_at_ms) <= config_.telemetry_max_age_ms;
}

bool FakeArduPilotTransport::send_command(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    const std::string& execution_id,
    std::uint64_t current_time_ms
) {
    if (!connected_) return false;
    execution_states_[execution_id] = layer4::ExecutionState::SUBMITTED;
    return config_.execution_submission_succeeds && (!trajectory.command_id.empty());
}

bool FakeArduPilotTransport::acknowledge_command(const std::string& execution_id, std::uint64_t current_time_ms) {
    if (!connected_) return false;
    const auto found = execution_states_.find(execution_id);
    if (found == execution_states_.end()) return false;
    if (!config_.command_acknowledged) return false;
    execution_states_[execution_id] = layer4::ExecutionState::ACKNOWLEDGED;
    return true;
}

bool FakeArduPilotTransport::complete_command(const std::string& execution_id, std::uint64_t current_time_ms) {
    if (!connected_) return false;
    const auto found = execution_states_.find(execution_id);
    if (found == execution_states_.end()) return false;
    if (!config_.command_completed) return false;
    execution_states_[execution_id] = layer4::ExecutionState::COMPLETED;
    return true;
}

bool FakeArduPilotTransport::cancel_command(const std::string& execution_id) {
    if (!connected_ || !config_.cancellation_supported) return false;
    const auto found = execution_states_.find(execution_id);
    if (found == execution_states_.end()) return false;
    execution_states_[execution_id] = layer4::ExecutionState::CANCELLED;
    return config_.cancellation_confirmed;
}

std::optional<layer4::AdapterError> FakeArduPilotTransport::status_for(
    const std::string& execution_id
) const {
    const auto found = execution_states_.find(execution_id);
    if (found == execution_states_.end()) {
        return layer4::AdapterError{
            layer4::AdapterErrorCode::EXECUTION_NOT_FOUND,
            "Execution was not known to the controller transport",
            {},
            execution_id,
            std::nullopt
        };
    }
    return std::nullopt;
}

MavlinkArduPilotTransport::MavlinkArduPilotTransport(ArduPilotAdapterConfig config)
    : config_(std::move(config)) {}

MavlinkArduPilotTransport::~MavlinkArduPilotTransport() {
    disconnect();
}

bool MavlinkArduPilotTransport::connect() {
    disconnect();
    if (!config_.connection_succeeds) {
        return false;
    }

    if (config_.mavlink_host.empty() || config_.mavlink_port == 0 ||
        config_.expected_system_id == 0 || config_.expected_component_id == 0 ||
        config_.telemetry_message_interval_us == 0) {
        return false;
    }

    const int socket_fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_fd < 0) {
        return false;
    }

    sockaddr_in local_address{};
    std::memset(&local_address, 0, sizeof(local_address));
    local_address.sin_family = AF_INET;
    local_address.sin_port = htons(config_.mavlink_port);
    if (::inet_pton(AF_INET, config_.mavlink_host.c_str(), &local_address.sin_addr) != 1 ||
        !is_loopback_ipv4(local_address.sin_addr) ||
        ::bind(socket_fd, reinterpret_cast<const sockaddr*>(&local_address), sizeof(local_address)) != 0) {
        ::close(socket_fd);
        return false;
    }

    socket_fd_ = socket_fd;
    stop_receiver_ = false;
    {
        std::lock_guard lock(telemetry_mutex_);
        connected_ = true;
        telemetry_ = {};
        telemetry_.connected = true;
        telemetry_.reason = "UDP transport connected; awaiting a validated ArduPilot heartbeat";
        telemetry_.message_interval_requests = required_interval_requests();
        telemetry_.home_position_message_request = {
            MAVLINK_MSG_ID_HOME_POSITION, "HOME_POSITION"
        };
        telemetry_peer_host_.clear();
        telemetry_peer_port_ = 0;
        telemetry_peer_verified_ = false;
        next_message_interval_request_index_ = 0;
        pending_message_interval_request_id_ = 0;
    }

    try {
        receiver_thread_ = std::thread(&MavlinkArduPilotTransport::receive_loop, this, socket_fd_);
    } catch (...) {
        ::close(socket_fd_);
        socket_fd_ = -1;
        std::lock_guard lock(telemetry_mutex_);
        connected_ = false;
        telemetry_ = {};
        return false;
    }
    return true;
}

void MavlinkArduPilotTransport::disconnect() {
    std::lock_guard upload_guard(upload_mutex_);
    stop_receiver_ = true;
    mission_protocol_active_ = false;
    protocol_condition_.notify_all();
    if (receiver_thread_.joinable()) receiver_thread_.join();
    if (socket_fd_ >= 0) {
        ::close(socket_fd_);
        socket_fd_ = -1;
    }
    {
        std::lock_guard lock(telemetry_mutex_);
        connected_ = false;
        telemetry_ = {};
        last_command_.reset();
        telemetry_peer_host_.clear();
        telemetry_peer_port_ = 0;
        telemetry_peer_verified_ = false;
        next_message_interval_request_index_ = 0;
        pending_message_interval_request_id_ = 0;
    }
    {
        std::lock_guard lock(protocol_mutex_);
        protocol_messages_.clear();
    }
}

bool MavlinkArduPilotTransport::is_connected() const {
    std::lock_guard lock(telemetry_mutex_);
    return connected_;
}

TelemetrySnapshot MavlinkArduPilotTransport::get_telemetry() const {
    TelemetrySnapshot snapshot;
    {
        std::lock_guard lock(telemetry_mutex_);
        snapshot = telemetry_;
        snapshot.source_host = telemetry_peer_host_;
        snapshot.source_port = telemetry_peer_port_;
    }

    const auto now_ms = monotonic_ms();
    const auto is_fresh = [now_ms](std::uint64_t received_at_ms, std::uint32_t max_age_ms) {
        return received_at_ms != 0 && now_ms >= received_at_ms && now_ms - received_at_ms <= max_age_ms;
    };

    snapshot.gps1_heading_eligible = snapshot.gps1_fix_valid && snapshot.gps1_heading_valid &&
                                     snapshot.gps1_true_heading_received_at_ms != 0 &&
                                     is_fresh(snapshot.gps1_true_heading_received_at_ms,
                                              config_.heading_max_age_ms);
    snapshot.gps2_heading_eligible = snapshot.gps2_fix_valid && snapshot.gps2_heading_valid &&
                                     snapshot.gps2_true_heading_received_at_ms != 0 &&
                                     is_fresh(snapshot.gps2_true_heading_received_at_ms,
                                              config_.heading_max_age_ms);

    snapshot.has_true_heading = false;
    snapshot.true_heading_deg.reset();
    snapshot.true_heading_message.clear();
    snapshot.true_heading_reference = MavlinkHeadingReference::UNKNOWN;
    snapshot.true_heading_received_at_ms = 0;

    if (snapshot.gps1_heading_eligible) {
        snapshot.true_heading_deg = snapshot.gps1_true_heading_deg;
        snapshot.true_heading_message = "GPS_RAW_INT";
        snapshot.true_heading_reference = MavlinkHeadingReference::TRUE_NORTH;
        snapshot.true_heading_received_at_ms = snapshot.gps1_true_heading_received_at_ms;
        snapshot.has_true_heading = true;
    } else if (snapshot.gps2_heading_eligible) {
        snapshot.true_heading_deg = snapshot.gps2_true_heading_deg;
        snapshot.true_heading_message = "GPS2_RAW";
        snapshot.true_heading_reference = MavlinkHeadingReference::TRUE_NORTH;
        snapshot.true_heading_received_at_ms = snapshot.gps2_true_heading_received_at_ms;
        snapshot.has_true_heading = true;
    }

    snapshot.heartbeat_fresh = snapshot.vehicle_identified && is_fresh(snapshot.heartbeat_received_at_ms, config_.heartbeat_timeout_ms);
    snapshot.position_fresh = snapshot.has_position && is_fresh(snapshot.position_received_at_ms, config_.position_max_age_ms);
    snapshot.altitude_fresh = snapshot.has_altitude && is_fresh(snapshot.altitude_received_at_ms, config_.altitude_max_age_ms);
    snapshot.heading_fresh = snapshot.has_heading && is_fresh(snapshot.heading_received_at_ms, config_.heading_max_age_ms);
    snapshot.true_heading_fresh = snapshot.has_true_heading &&
        is_fresh(snapshot.true_heading_received_at_ms, config_.heading_max_age_ms);
    snapshot.mode_fresh = snapshot.vehicle_identified && is_fresh(snapshot.mode_received_at_ms, config_.heartbeat_timeout_ms);
    snapshot.attitude_fresh = snapshot.has_attitude && is_fresh(snapshot.attitude_received_at_ms, config_.position_max_age_ms);
    snapshot.airspeed_fresh = snapshot.has_airspeed && is_fresh(snapshot.airspeed_received_at_ms, config_.position_max_age_ms);
    snapshot.energy_state_fresh = snapshot.has_energy_state && is_fresh(snapshot.energy_state_received_at_ms, config_.position_max_age_ms);
    snapshot.altitude_agl_fresh = snapshot.has_altitude_agl && is_fresh(snapshot.altitude_agl_received_at_ms, config_.altitude_max_age_ms);
    snapshot.fuel_remaining_fresh = snapshot.has_fuel_remaining && is_fresh(snapshot.fuel_remaining_received_at_ms, config_.position_max_age_ms);
    snapshot.gps_fresh = snapshot.has_gps &&
        is_fresh(snapshot.gps_received_at_ms, config_.position_max_age_ms);
    snapshot.home_position_fresh = snapshot.has_home_position &&
        is_fresh(snapshot.home_position_received_at_ms, config_.position_max_age_ms);
    snapshot.estimator_status_fresh = snapshot.has_estimator_status &&
        is_fresh(snapshot.estimator_status_received_at_ms, config_.position_max_age_ms);
    if (!snapshot.heartbeat_fresh) {
        snapshot.reason = snapshot.vehicle_identified ? "ArduPilot heartbeat is missing or stale" : "Awaiting a validated ArduPilot heartbeat";
    } else if (!snapshot.position_fresh || !snapshot.altitude_fresh || !snapshot.heading_fresh ||
               !snapshot.mode_fresh || !snapshot.mode_valid || !snapshot.armed_valid) {
        snapshot.reason = "Required position, altitude, heading, or mode telemetry is missing, stale, or unknown";
    } else if (!snapshot.true_heading_fresh) {
        snapshot.reason = "True-north heading telemetry is missing or stale";
    } else {
        snapshot.reason = "Required ArduPilot telemetry is fresh";
    }
    return snapshot;
}

bool MavlinkArduPilotTransport::supports_intent(const std::string& intent) const {
    static_cast<void>(intent);
    return false;
}

bool MavlinkArduPilotTransport::supports_cancellation() const {
    return false;
}

bool MavlinkArduPilotTransport::is_telemetry_fresh(std::uint64_t current_time_ms) const {
    static_cast<void>(current_time_ms);
    const auto telemetry = get_telemetry();
    const bool true_heading_requirement_present =
        telemetry.gps1_true_heading_received_at_ms != 0 ||
        telemetry.gps2_true_heading_received_at_ms != 0;
    return telemetry.connected && telemetry.vehicle_identified && telemetry.heartbeat_fresh &&
            telemetry.position_fresh && telemetry.altitude_fresh && telemetry.heading_fresh &&
            (!true_heading_requirement_present || telemetry.true_heading_fresh) &&
            telemetry.mode_fresh && telemetry.mode_valid && telemetry.armed_valid;
}

void MavlinkArduPilotTransport::refresh_selected_true_heading() {
    const bool primary_valid = telemetry_.gps1_fix_valid && telemetry_.gps1_heading_valid &&
                               telemetry_.gps1_true_heading_received_at_ms != 0 &&
                               is_fresh(telemetry_.gps1_true_heading_received_at_ms,
                                        config_.heading_max_age_ms);
    const bool secondary_valid = telemetry_.gps2_fix_valid && telemetry_.gps2_heading_valid &&
                                 telemetry_.gps2_true_heading_received_at_ms != 0 &&
                                 is_fresh(telemetry_.gps2_true_heading_received_at_ms,
                                          config_.heading_max_age_ms);

    if (primary_valid) {
        telemetry_.true_heading_deg = telemetry_.gps1_true_heading_deg;
        telemetry_.true_heading_message = "GPS_RAW_INT";
        telemetry_.true_heading_reference = MavlinkHeadingReference::TRUE_NORTH;
        telemetry_.true_heading_received_at_ms = telemetry_.gps1_true_heading_received_at_ms;
        telemetry_.has_true_heading = true;
        return;
    }
    if (secondary_valid) {
        telemetry_.true_heading_deg = telemetry_.gps2_true_heading_deg;
        telemetry_.true_heading_message = "GPS2_RAW";
        telemetry_.true_heading_reference = MavlinkHeadingReference::TRUE_NORTH;
        telemetry_.true_heading_received_at_ms = telemetry_.gps2_true_heading_received_at_ms;
        telemetry_.has_true_heading = true;
        return;
    }

    telemetry_.true_heading_deg.reset();
    telemetry_.true_heading_message.clear();
    telemetry_.true_heading_reference = MavlinkHeadingReference::UNKNOWN;
    telemetry_.true_heading_received_at_ms = 0;
    telemetry_.has_true_heading = false;
}

ReadOnlyMissionReadiness MavlinkArduPilotTransport::get_read_only_mission_readiness() const {
    const auto telemetry = get_telemetry();
    ReadOnlyMissionReadiness readiness;
    readiness.connected = is_connected() && telemetry.connected;
    readiness.heartbeat_received =
        telemetry.vehicle_identified && telemetry.heartbeat_received_at_ms != 0;
    readiness.heartbeat_fresh = telemetry.heartbeat_fresh;
    readiness.observed_system_id = telemetry.system_id;
    readiness.observed_component_id = telemetry.component_id;
    readiness.expected_system_id = config_.expected_system_id;
    readiness.expected_component_id = config_.expected_component_id;
    readiness.observed_vehicle_type = telemetry.vehicle_type;
    readiness.expected_vehicle_type = config_.expected_vehicle_type;
    readiness.identity_verified =
        readiness.heartbeat_received &&
        readiness.expected_system_id != 0 &&
        readiness.expected_component_id != 0 &&
        readiness.observed_system_id == readiness.expected_system_id &&
        readiness.observed_component_id == readiness.expected_component_id &&
        readiness.observed_vehicle_type == readiness.expected_vehicle_type;
    readiness.mission_read_supported = true;
    readiness.endpoint = telemetry.source_host.empty()
        ? std::string{}
        : telemetry.source_host + ":" + std::to_string(telemetry.source_port);
    readiness.expected_endpoint = config_.mission_target_host.empty() ||
                                  config_.mission_target_port == 0
        ? std::string{}
        : config_.mission_target_host + ":" +
              std::to_string(config_.mission_target_port);

    sockaddr_in expected_target{};
    const bool target_is_loopback =
        config_.mission_target_port != 0 &&
        ::inet_pton(AF_INET, config_.mission_target_host.c_str(),
                    &expected_target.sin_addr) == 1 &&
        is_loopback_ipv4(expected_target.sin_addr);
    bool peer_verified = false;
    {
        std::lock_guard lock(telemetry_mutex_);
        peer_verified = telemetry_peer_verified_;
    }
    readiness.endpoint_verified =
        readiness.connected && target_is_loopback && peer_verified &&
        telemetry.source_host == config_.mission_target_host &&
        telemetry.source_port == config_.mission_target_port;

    if (!readiness.connected) {
        readiness.failure_reason = "MAVLink transport is not connected";
    } else if (!readiness.heartbeat_received) {
        readiness.failure_reason = "No validated ArduPilot heartbeat has been received";
    } else if (!readiness.heartbeat_fresh) {
        readiness.failure_reason = "ArduPilot heartbeat is stale";
    } else if (!readiness.identity_verified) {
        readiness.failure_reason =
            "Heartbeat system, component, or vehicle type does not match the expected SITL identity";
    } else if (!readiness.mission_read_supported) {
        readiness.failure_reason = "Read-only mission protocol is not supported";
    } else if (!readiness.endpoint_verified) {
        readiness.failure_reason =
            "Heartbeat source is not verified as the configured loopback mission endpoint";
    }
    return readiness;
}

nlohmann::json MavlinkArduPilotTransport::get_read_only_telemetry_readiness() const {
    const auto telemetry = get_telemetry();
    bool telemetry_checks_passed = false;
    auto readiness = mission_telemetry_readiness(
        telemetry, monotonic_ms(), telemetry_checks_passed);

    in_addr source_address{};
    const bool loopback_endpoint =
        !telemetry.source_host.empty() && telemetry.source_port != 0 &&
        ::inet_pton(AF_INET, telemetry.source_host.c_str(), &source_address) == 1 &&
        is_loopback_ipv4(source_address);
    const bool identity_passed =
        telemetry.connected && telemetry.vehicle_identified &&
        telemetry.heartbeat_fresh &&
        telemetry.system_id == config_.expected_system_id &&
        telemetry.component_id == config_.expected_component_id &&
        telemetry.vehicle_type == config_.expected_vehicle_type &&
        telemetry.autopilot_id == MAV_AUTOPILOT_ARDUPILOTMEGA &&
        loopback_endpoint;
    const bool interval_request_passed =
        telemetry.estimator_interval_request_attempted &&
        telemetry.estimator_interval_request_sent &&
        telemetry.estimator_interval_request_ack_received &&
        telemetry.estimator_interval_request_acknowledged &&
        telemetry.estimator_interval_request_result == MAV_RESULT_ACCEPTED &&
        telemetry.estimator_interval_request_status == "ACKNOWLEDGED";

    auto& checks = readiness["checks"];
    checks["vehicle_identity"] = {
        {"passed", identity_passed},
        {"connected", telemetry.connected},
        {"heartbeat_fresh", telemetry.heartbeat_fresh},
        {"observed_system_id", telemetry.system_id},
        {"expected_system_id", config_.expected_system_id},
        {"observed_component_id", telemetry.component_id},
        {"expected_component_id", config_.expected_component_id},
        {"observed_vehicle_type", telemetry.vehicle_type},
        {"expected_vehicle_type", config_.expected_vehicle_type},
        {"autopilot_is_ardupilot", telemetry.autopilot_id == MAV_AUTOPILOT_ARDUPILOTMEGA},
        {"endpoint_host", telemetry.source_host.empty()
            ? nlohmann::json(nullptr) : nlohmann::json(telemetry.source_host)},
        {"endpoint_port", telemetry.source_port == 0
            ? nlohmann::json(nullptr) : nlohmann::json(telemetry.source_port)},
        {"endpoint_is_loopback", loopback_endpoint}
    };
    checks["estimator_interval_request"] = {
        {"passed", interval_request_passed},
        {"attempted", telemetry.estimator_interval_request_attempted},
        {"sent", telemetry.estimator_interval_request_sent},
        {"ack_received", telemetry.estimator_interval_request_ack_received},
        {"acknowledged", telemetry.estimator_interval_request_acknowledged},
        {"result", telemetry.estimator_interval_request_attempted
            ? nlohmann::json(telemetry.estimator_interval_request_result)
            : nlohmann::json(nullptr)},
        {"status", telemetry.estimator_interval_request_status},
        {"sent_at_monotonic_ms", telemetry.estimator_interval_request_sent_at_ms == 0
            ? nlohmann::json(nullptr)
            : nlohmann::json(telemetry.estimator_interval_request_sent_at_ms)},
        {"ack_received_at_monotonic_ms",
            telemetry.estimator_interval_request_ack_received_at_ms == 0
                ? nlohmann::json(nullptr)
                : nlohmann::json(telemetry.estimator_interval_request_ack_received_at_ms)}
    };
    nlohmann::json stream_requests = nlohmann::json::array();
    const bool stream_requests_passed =
        telemetry.message_interval_requests.size() == required_interval_requests().size() &&
        std::all_of(
            telemetry.message_interval_requests.begin(),
            telemetry.message_interval_requests.end(),
            [](const MessageIntervalRequestOutcome& request) {
                return request.attempted && request.sent && request.ack_received &&
                       request.acknowledged && request.result == MAV_RESULT_ACCEPTED &&
                       request.status == "ACKNOWLEDGED";
            });
    for (const auto& request : telemetry.message_interval_requests) {
        stream_requests.push_back({
            {"message_id", request.message_id},
            {"message_name", request.message_name},
            {"attempted", request.attempted},
            {"sent", request.sent},
            {"ack_received", request.ack_received},
            {"acknowledged", request.acknowledged},
            {"result", request.attempted ? nlohmann::json(request.result)
                                         : nlohmann::json(nullptr)},
            {"sent_at_monotonic_ms", request.sent_at_ms == 0
                ? nlohmann::json(nullptr) : nlohmann::json(request.sent_at_ms)},
            {"ack_received_at_monotonic_ms", request.ack_received_at_ms == 0
                ? nlohmann::json(nullptr)
                : nlohmann::json(request.ack_received_at_ms)},
            {"status", request.status}
        });
    }
    checks["required_stream_interval_requests"] = {
        {"passed", stream_requests_passed},
        {"requests", std::move(stream_requests)}
    };
    const auto& home_request = telemetry.home_position_message_request;
    readiness["requests"]["home_position"] = {
        {"command", "MAV_CMD_GET_HOME_POSITION"},
        {"command_id", MAV_CMD_GET_HOME_POSITION},
        {"message_id", home_request.message_id},
        {"message_name", home_request.message_name},
        {"attempted", home_request.attempted},
        {"sent", home_request.sent},
        {"ack_received", home_request.ack_received},
        {"acknowledged", home_request.acknowledged},
        {"accepted", home_request.ack_received &&
                         home_request.acknowledged &&
                         home_request.result == MAV_RESULT_ACCEPTED},
        {"result", home_request.attempted
            ? nlohmann::json(home_request.result) : nlohmann::json(nullptr)},
        {"sent_at_monotonic_ms", home_request.sent_at_ms == 0
            ? nlohmann::json(nullptr) : nlohmann::json(home_request.sent_at_ms)},
        {"ack_received_at_monotonic_ms", home_request.ack_received_at_ms == 0
            ? nlohmann::json(nullptr)
            : nlohmann::json(home_request.ack_received_at_ms)},
        {"status", home_request.status}
    };

    std::vector<std::string> failures;
    bool all_checks_passed = true;
    for (auto entry = checks.begin(); entry != checks.end(); ++entry) {
        if (!entry.value().value("passed", false)) {
            all_checks_passed = false;
            failures.push_back(entry.key());
        }
    }
    readiness["status"] =
        telemetry_checks_passed && all_checks_passed ? "READY" : "NOT_READY";
    readiness["failure_reasons"] = std::move(failures);
    readiness["source"] = {
        {"system_id", telemetry.system_id},
        {"component_id", telemetry.component_id},
        {"vehicle_type", telemetry.vehicle_type},
        {"autopilot_id", telemetry.autopilot_id},
        {"host", telemetry.source_host},
        {"port", telemetry.source_port}
    };
    return readiness;
}

void MavlinkArduPilotTransport::receive_loop(int socket_fd) {
    mavlink_message_t parser_message{};
    mavlink_status_t parser_status{};
    mavlink_message_t message{};
    mavlink_status_t message_status{};
    std::uint8_t buffer[8192];
    const auto send_interval_request =
        [this, socket_fd](std::uint32_t message_id,
                          const std::string& peer_host,
                          std::uint16_t peer_port,
                          std::uint8_t target_system,
                          std::uint8_t target_component) {
            sockaddr_in destination{};
            destination.sin_family = AF_INET;
            destination.sin_port = htons(peer_port);
            if (::inet_pton(AF_INET, peer_host.c_str(),
                            &destination.sin_addr) != 1) {
                std::lock_guard lock(telemetry_mutex_);
                const auto request = std::find_if(
                    telemetry_.message_interval_requests.begin(),
                    telemetry_.message_interval_requests.end(),
                    [message_id](const MessageIntervalRequestOutcome& candidate) {
                        return candidate.message_id == message_id;
                    });
                if (request != telemetry_.message_interval_requests.end()) {
                    request->status = "INVALID_PEER_ADDRESS";
                }
                pending_message_interval_request_id_ = 0;
                if (message_id == MAVLINK_MSG_ID_EKF_STATUS_REPORT) {
                    telemetry_.estimator_interval_request_status =
                        "INVALID_PEER_ADDRESS";
                }
                return;
            }

            mavlink_message_t request_message{};
            mavlink_msg_command_long_pack(
                255, 190, &request_message, target_system, target_component,
                MAV_CMD_SET_MESSAGE_INTERVAL, 0,
                static_cast<float>(message_id),
                static_cast<float>(config_.telemetry_message_interval_us),
                0.0F, 0.0F, 0.0F, 0.0F, 0.0F);
            std::uint8_t packet[MAVLINK_MAX_PACKET_LEN]{};
            const auto packet_size =
                mavlink_msg_to_send_buffer(packet, &request_message);
            const auto sent = ::sendto(
                socket_fd, packet, packet_size, 0,
                reinterpret_cast<const sockaddr*>(&destination),
                sizeof(destination));
            const auto sent_at_ms = monotonic_ms();
            if (sent == static_cast<ssize_t>(packet_size) &&
                config_.mavlink_datagram_observer) {
                config_.mavlink_datagram_observer(
                    true, peer_host, peer_port, packet, packet_size);
            }

            std::lock_guard lock(telemetry_mutex_);
            const auto request = std::find_if(
                telemetry_.message_interval_requests.begin(),
                telemetry_.message_interval_requests.end(),
                [message_id](const MessageIntervalRequestOutcome& candidate) {
                    return candidate.message_id == message_id;
                });
            const bool request_sent = sent == static_cast<ssize_t>(packet_size);
            if (request != telemetry_.message_interval_requests.end()) {
                request->sent = request_sent;
                request->sent_at_ms = sent_at_ms;
                request->status = request_sent ? "SENT" : "SEND_FAILED";
            }
            if (!request_sent) pending_message_interval_request_id_ = 0;
            if (message_id == MAVLINK_MSG_ID_EKF_STATUS_REPORT) {
                telemetry_.estimator_interval_request_sent = request_sent;
                telemetry_.estimator_interval_request_sent_at_ms = sent_at_ms;
                if (!request_sent) {
                    telemetry_.estimator_interval_request_status = "SEND_FAILED";
                }
            }
        };
    const auto send_home_position_request =
        [this, socket_fd](const std::string& peer_host,
                          std::uint16_t peer_port,
                          std::uint8_t target_system,
                          std::uint8_t target_component) {
            sockaddr_in destination{};
            destination.sin_family = AF_INET;
            destination.sin_port = htons(peer_port);
            if (::inet_pton(AF_INET, peer_host.c_str(),
                            &destination.sin_addr) != 1) {
                std::lock_guard lock(telemetry_mutex_);
                telemetry_.home_position_message_request.status =
                    "INVALID_PEER_ADDRESS";
                return;
            }

            mavlink_message_t request_message{};
            mavlink_msg_command_long_pack(
                255, 190, &request_message, target_system, target_component,
                MAV_CMD_GET_HOME_POSITION, 0,
                0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F);
            std::uint8_t packet[MAVLINK_MAX_PACKET_LEN]{};
            const auto packet_size =
                mavlink_msg_to_send_buffer(packet, &request_message);
            const auto sent = ::sendto(
                socket_fd, packet, packet_size, 0,
                reinterpret_cast<const sockaddr*>(&destination),
                sizeof(destination));
            const auto sent_at_ms = monotonic_ms();
            if (sent == static_cast<ssize_t>(packet_size) &&
                config_.mavlink_datagram_observer) {
                config_.mavlink_datagram_observer(
                    true, peer_host, peer_port, packet, packet_size);
            }

            std::lock_guard lock(telemetry_mutex_);
            auto& request = telemetry_.home_position_message_request;
            request.sent = sent == static_cast<ssize_t>(packet_size);
            request.sent_at_ms = sent_at_ms;
            request.status = request.sent ? "SENT" : "SEND_FAILED";
        };

    while (!stop_receiver_.load()) {
        pollfd descriptor{socket_fd, POLLIN, 0};
        const int poll_result = ::poll(&descriptor, 1, 100);
        if (poll_result < 0) {
            if (errno == EINTR) continue;
            std::lock_guard lock(telemetry_mutex_);
            connected_ = false;
            telemetry_.connected = false;
            telemetry_.reason = "MAVLink UDP receive poll failed";
            return;
        }
        if (poll_result == 0) continue;
        if (!(descriptor.revents & POLLIN)) {
            if (stop_receiver_.load()) break;
            std::lock_guard lock(telemetry_mutex_);
            connected_ = false;
            telemetry_.connected = false;
            telemetry_.reason = "MAVLink UDP socket reported a receive error";
            return;
        }

        sockaddr_in remote_address{};
        socklen_t remote_address_length = sizeof(remote_address);
        const ssize_t bytes_received = ::recvfrom(
            socket_fd, buffer, sizeof(buffer), MSG_DONTWAIT,
            reinterpret_cast<sockaddr*>(&remote_address), &remote_address_length);
        if (bytes_received < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
            std::lock_guard lock(telemetry_mutex_);
            connected_ = false;
            telemetry_.connected = false;
            telemetry_.reason = "MAVLink UDP receive failed";
            return;
        }
        if (remote_address.sin_family != AF_INET ||
            !is_loopback_ipv4(remote_address.sin_addr)) {
            continue;
        }
        const std::string remote_host = ipv4_text(remote_address.sin_addr);
        const std::uint16_t remote_port = ntohs(remote_address.sin_port);
        if (config_.mavlink_datagram_observer) {
            config_.mavlink_datagram_observer(
                false, remote_host, remote_port,
                buffer, static_cast<std::size_t>(bytes_received));
        }

        for (ssize_t index = 0; index < bytes_received; ++index) {
            const auto framing = mavlink_frame_char_buffer(
                &parser_message, &parser_status, buffer[index], &message, &message_status);
            if (framing == MAVLINK_FRAMING_OK) {
                const auto received_at_ms = monotonic_ms();
                if (message.msgid == MAVLINK_MSG_ID_MISSION_REQUEST_INT ||
                    message.msgid == MAVLINK_MSG_ID_MISSION_REQUEST ||
                    message.msgid == MAVLINK_MSG_ID_MISSION_ACK ||
                    message.msgid == MAVLINK_MSG_ID_MISSION_COUNT ||
                    message.msgid == MAVLINK_MSG_ID_MISSION_ITEM_INT) {
                    MissionProtocolMessage protocol;
                    protocol.message_id = message.msgid;
                    protocol.system_id = message.sysid;
                    protocol.component_id = message.compid;
                    protocol.received_at_ns = monotonic_ns();
                    if (message.msgid == MAVLINK_MSG_ID_MISSION_REQUEST_INT) {
                        mavlink_mission_request_int_t decoded{};
                        mavlink_msg_mission_request_int_decode(&message, &decoded);
                        protocol.sequence = decoded.seq;
                        protocol.mission_type = decoded.mission_type;
                    } else if (message.msgid == MAVLINK_MSG_ID_MISSION_REQUEST) {
                        mavlink_mission_request_t decoded{};
                        mavlink_msg_mission_request_decode(&message, &decoded);
                        protocol.sequence = decoded.seq;
                        protocol.mission_type = decoded.mission_type;
                    } else if (message.msgid == MAVLINK_MSG_ID_MISSION_ACK) {
                        mavlink_mission_ack_t decoded{};
                        mavlink_msg_mission_ack_decode(&message, &decoded);
                        protocol.acknowledgement = decoded.type;
                        protocol.mission_type = decoded.mission_type;
                    } else if (message.msgid == MAVLINK_MSG_ID_MISSION_COUNT) {
                        mavlink_mission_count_t decoded{};
                        mavlink_msg_mission_count_decode(&message, &decoded);
                        protocol.count = decoded.count;
                        protocol.mission_type = decoded.mission_type;
                    } else if (message.msgid == MAVLINK_MSG_ID_MISSION_ITEM_INT) {
                        mavlink_mission_item_int_t decoded{};
                        mavlink_msg_mission_item_int_decode(&message, &decoded);
                        protocol.sequence = decoded.seq;
                        protocol.frame = decoded.frame;
                        protocol.command = decoded.command;
                        protocol.x = decoded.x;
                        protocol.y = decoded.y;
                        protocol.z = decoded.z;
                        protocol.param1 = decoded.param1;
                        protocol.param2 = decoded.param2;
                        protocol.param3 = decoded.param3;
                        protocol.yaw = decoded.param4;
                        protocol.current = decoded.current;
                        protocol.autocontinue = decoded.autocontinue;
                        protocol.mission_type = decoded.mission_type;
                    }
                    bool from_pinned_vehicle = false;
                    {
                        std::lock_guard lock(telemetry_mutex_);
                        from_pinned_vehicle = telemetry_.vehicle_identified &&
                            message.sysid == telemetry_.system_id &&
                            message.compid == telemetry_.component_id &&
                            remote_host == telemetry_peer_host_ &&
                            remote_port == telemetry_peer_port_;
                    }
                    if (mission_protocol_active_.load() && from_pinned_vehicle) {
                        std::lock_guard lock(protocol_mutex_);
                        protocol_messages_.push_back(protocol);
                        if (protocol_messages_.size() > 64) protocol_messages_.pop_front();
                        protocol_condition_.notify_all();
                    }
                }
                if (message.msgid == MAVLINK_MSG_ID_HEARTBEAT) {
                    mavlink_heartbeat_t heartbeat{};
                    mavlink_msg_heartbeat_decode(&message, &heartbeat);
                    if (heartbeat.autopilot != MAV_AUTOPILOT_ARDUPILOTMEGA) continue;

                    const bool system_matches = config_.expected_system_id == 0 || message.sysid == config_.expected_system_id;
                    const bool component_matches = config_.expected_component_id == 0 || message.compid == config_.expected_component_id;
                    if (!system_matches || !component_matches) continue;

                    std::uint32_t request_message_id = 0;
                    {
                        std::lock_guard lock(telemetry_mutex_);
                        if (!telemetry_peer_host_.empty() &&
                            (remote_host != telemetry_peer_host_ ||
                             remote_port != telemetry_peer_port_)) continue;
                        if (telemetry_.vehicle_identified &&
                            (message.sysid != telemetry_.system_id ||
                             message.compid != telemetry_.component_id)) continue;

                        if (telemetry_peer_host_.empty()) {
                            telemetry_peer_host_ = remote_host;
                            telemetry_peer_port_ = remote_port;
                            telemetry_peer_verified_ =
                                config_.mission_target_port != 0 &&
                                config_.mission_target_host == remote_host &&
                                config_.mission_target_port == remote_port;
                        }
                        telemetry_.vehicle_identified = true;
                        telemetry_.system_id = message.sysid;
                        telemetry_.component_id = message.compid;
                        telemetry_.autopilot_id = heartbeat.autopilot;
                        telemetry_.vehicle_type = heartbeat.type;
                        telemetry_.heartbeat_received_at_ms = received_at_ms;
                        telemetry_.armed_valid = true;
                        telemetry_.armed =
                            (heartbeat.base_mode & MAV_MODE_FLAG_SAFETY_ARMED) != 0;
                        telemetry_.mode_received_at_ms = received_at_ms;
                        if (heartbeat.base_mode & MAV_MODE_FLAG_CUSTOM_MODE_ENABLED) {
                            const auto [mode, mode_name] =
                                decode_mode(heartbeat.type, heartbeat.custom_mode);
                            telemetry_.mode = mode;
                            telemetry_.mode_name = mode_name;
                            telemetry_.mode_valid = mode != ArduPilotMode::UNKNOWN;
                        } else {
                            telemetry_.mode = ArduPilotMode::UNKNOWN;
                            telemetry_.mode_name = "UNKNOWN";
                            telemetry_.mode_valid = false;
                        }
                        telemetry_.observed_at_ms = received_at_ms;
                        if (pending_message_interval_request_id_ == 0 &&
                            next_message_interval_request_index_ <
                                telemetry_.message_interval_requests.size()) {
                            auto& request = telemetry_.message_interval_requests[
                                next_message_interval_request_index_];
                            if (!request.attempted) {
                                request.attempted = true;
                                request.status = "PENDING";
                                pending_message_interval_request_id_ =
                                    request.message_id;
                                request_message_id = request.message_id;
                                if (request.message_id ==
                                    MAVLINK_MSG_ID_EKF_STATUS_REPORT) {
                                    telemetry_.estimator_interval_request_attempted = true;
                                    telemetry_.estimator_interval_request_status = "PENDING";
                                }
                            }
                        }
                    }

                    if (request_message_id != 0) {
                        send_interval_request(
                            request_message_id, remote_host, remote_port,
                            message.sysid, message.compid);
                    }
                    continue;
                }

                if (message.msgid == MAVLINK_MSG_ID_COMMAND_ACK) {
                    mavlink_command_ack_t acknowledgement{};
                    mavlink_msg_command_ack_decode(&message, &acknowledgement);
                    if (acknowledgement.command == MAV_CMD_GET_HOME_POSITION) {
                        std::lock_guard lock(telemetry_mutex_);
                        auto& request =
                            telemetry_.home_position_message_request;
                        if (!telemetry_.vehicle_identified ||
                            message.sysid != telemetry_.system_id ||
                            message.compid != telemetry_.component_id ||
                            remote_host != telemetry_peer_host_ ||
                            remote_port != telemetry_peer_port_ ||
                            (acknowledgement.target_system != 0 &&
                             acknowledgement.target_system != 255) ||
                            (acknowledgement.target_component != 0 &&
                             acknowledgement.target_component != 190) ||
                            !request.attempted || !request.sent ||
                            received_at_ms < request.sent_at_ms) {
                            continue;
                        }
                        request.result = acknowledgement.result;
                        request.ack_received = true;
                        request.acknowledged =
                            acknowledgement.result == MAV_RESULT_ACCEPTED;
                        request.ack_received_at_ms = received_at_ms;
                        request.status = request.acknowledged
                            ? "ACKNOWLEDGED"
                            : "REJECTED_RESULT_" +
                                  std::to_string(acknowledgement.result);
                        continue;
                    }
                    if (acknowledgement.command != MAV_CMD_SET_MESSAGE_INTERVAL) {
                        continue;
                    }
                    std::uint32_t next_request_id = 0;
                    bool send_home_request = false;
                    {
                        std::lock_guard lock(telemetry_mutex_);
                        if (!telemetry_.vehicle_identified ||
                            message.sysid != telemetry_.system_id ||
                            message.compid != telemetry_.component_id ||
                            remote_host != telemetry_peer_host_ ||
                            remote_port != telemetry_peer_port_ ||
                            (acknowledgement.target_system != 0 &&
                             acknowledgement.target_system != 255) ||
                            (acknowledgement.target_component != 0 &&
                             acknowledgement.target_component != 190) ||
                            pending_message_interval_request_id_ == 0) {
                            continue;
                        }
                        const auto request = std::find_if(
                            telemetry_.message_interval_requests.begin(),
                            telemetry_.message_interval_requests.end(),
                            [this](const MessageIntervalRequestOutcome& candidate) {
                                return candidate.message_id ==
                                    pending_message_interval_request_id_;
                            });
                        if (request == telemetry_.message_interval_requests.end() ||
                            !request->attempted || !request->sent ||
                            received_at_ms < request->sent_at_ms) {
                            continue;
                        }
                        request->result = acknowledgement.result;
                        request->ack_received = true;
                        request->acknowledged =
                            acknowledgement.result == MAV_RESULT_ACCEPTED;
                        request->ack_received_at_ms = received_at_ms;
                        request->status = request->acknowledged
                            ? "ACKNOWLEDGED"
                            : "REJECTED_RESULT_" +
                                  std::to_string(acknowledgement.result);

                        if (request->message_id ==
                            MAVLINK_MSG_ID_EKF_STATUS_REPORT) {
                            telemetry_.estimator_interval_request_result =
                                acknowledgement.result;
                            telemetry_.estimator_interval_request_ack_received = true;
                            telemetry_.estimator_interval_request_acknowledged =
                                request->acknowledged;
                            telemetry_.estimator_interval_request_ack_received_at_ms =
                                received_at_ms;
                            telemetry_.estimator_interval_request_status =
                                request->status;
                        }

                        pending_message_interval_request_id_ = 0;
                        if (request->acknowledged) {
                            ++next_message_interval_request_index_;
                            if (next_message_interval_request_index_ <
                                telemetry_.message_interval_requests.size()) {
                                auto& next_request =
                                    telemetry_.message_interval_requests[
                                        next_message_interval_request_index_];
                                next_request.attempted = true;
                                next_request.status = "PENDING";
                                pending_message_interval_request_id_ =
                                    next_request.message_id;
                                next_request_id = next_request.message_id;
                            } else if (request->message_id ==
                                       MAVLINK_MSG_ID_HOME_POSITION) {
                                auto& home_request =
                                    telemetry_.home_position_message_request;
                                home_request.attempted = true;
                                home_request.status = "PENDING";
                                send_home_request = true;
                            }
                        }
                    }
                    if (next_request_id != 0) {
                        send_interval_request(
                            next_request_id, remote_host, remote_port,
                            message.sysid, message.compid);
                    } else if (send_home_request) {
                        send_home_position_request(
                            remote_host, remote_port,
                            message.sysid, message.compid);
                    }
                    continue;
                }

                if (message.msgid == MAVLINK_MSG_ID_GLOBAL_POSITION_INT) {
                    mavlink_global_position_int_t position{};
                    mavlink_msg_global_position_int_decode(&message, &position);
                    const bool valid_position = position.lat >= -900000000 && position.lat <= 900000000 &&
                                                position.lon >= -1800000000 && position.lon <= 1800000000;
                    const bool valid_heading = position.hdg != UINT16_MAX && position.hdg < 36000;

                    std::lock_guard lock(telemetry_mutex_);
                    if (!telemetry_.vehicle_identified || message.sysid != telemetry_.system_id ||
                        message.compid != telemetry_.component_id ||
                        remote_host != telemetry_peer_host_ || remote_port != telemetry_peer_port_) continue;
                    if (valid_position) {
                        telemetry_.latitude_deg = static_cast<double>(position.lat) / 1.0e7;
                        telemetry_.longitude_deg = static_cast<double>(position.lon) / 1.0e7;
                        telemetry_.has_position = true;
                    } else {
                        telemetry_.latitude_deg.reset();
                        telemetry_.longitude_deg.reset();
                        telemetry_.has_position = false;
                    }
                    telemetry_.position_received_at_ms = received_at_ms;
                    telemetry_.velocity_north_mps = static_cast<double>(position.vx) / 100.0;
                    telemetry_.velocity_east_mps = static_cast<double>(position.vy) / 100.0;
                    telemetry_.velocity_down_mps = static_cast<double>(position.vz) / 100.0;
                    telemetry_.altitude_amsl_m = static_cast<double>(position.alt) / 1000.0;
                    telemetry_.altitude_above_home_m = static_cast<double>(position.relative_alt) / 1000.0;
                    telemetry_.has_altitude = true;
                    telemetry_.altitude_reference = MavlinkAltitudeReference::AMSL;
                    telemetry_.altitude_received_at_ms = received_at_ms;
                    if (valid_heading) {
                        telemetry_.heading_deg = static_cast<double>(position.hdg) / 100.0;
                        telemetry_.has_heading = true;
                        telemetry_.heading_reference = MavlinkHeadingReference::COMPASS;
                        telemetry_.heading_received_at_ms = received_at_ms;
                    } else {
                        telemetry_.heading_deg.reset();
                        telemetry_.has_heading = false;
                        telemetry_.heading_reference = MavlinkHeadingReference::UNKNOWN;
                        telemetry_.heading_received_at_ms = 0;
                    }
                    telemetry_.observed_at_ms = received_at_ms;
                    continue;
                }

                if (message.msgid == MAVLINK_MSG_ID_GPS_RAW_INT ||
                    message.msgid == MAVLINK_MSG_ID_GPS2_RAW) {
                    const bool is_primary_gps = message.msgid == MAVLINK_MSG_ID_GPS_RAW_INT;
                    std::lock_guard lock(telemetry_mutex_);
                    if (!telemetry_.vehicle_identified || message.sysid != telemetry_.system_id ||
                        message.compid != telemetry_.component_id ||
                        remote_host != telemetry_peer_host_ || remote_port != telemetry_peer_port_) continue;

                    if (is_primary_gps) {
                        mavlink_gps_raw_int_t gps{};
                        mavlink_msg_gps_raw_int_decode(&message, &gps);
                        const auto latitude = static_cast<double>(gps.lat) / 1.0e7;
                        const auto longitude = static_cast<double>(gps.lon) / 1.0e7;
                        const auto altitude = static_cast<double>(gps.alt) / 1000.0;
                        const bool fix_eligible = gps_fix_is_eligible(
                            gps.fix_type, latitude, longitude, altitude);
                        const bool yaw_valid = gps_yaw_is_valid(gps.yaw);
                        telemetry_.gps_fix_type = gps.fix_type;
                        telemetry_.gps_satellites_visible = gps.satellites_visible;
                        telemetry_.gps1_received_at_ms = received_at_ms;
                        telemetry_.has_gps = true;
                        telemetry_.gps_latitude_deg = latitude;
                        telemetry_.gps_longitude_deg = longitude;
                        telemetry_.gps_altitude_amsl_m = altitude;
                        telemetry_.gps_received_at_ms = received_at_ms;
                        telemetry_.gps1_fix_valid = fix_eligible;
                        telemetry_.gps1_heading_valid = yaw_valid;
                        if (fix_eligible && yaw_valid) {
                            telemetry_.gps1_true_heading_deg = decode_true_north_yaw(gps.yaw);
                            telemetry_.gps1_true_heading_received_at_ms = received_at_ms;
                        }
                    } else {
                        mavlink_gps2_raw_t gps2{};
                        mavlink_msg_gps2_raw_decode(&message, &gps2);
                        const auto latitude = static_cast<double>(gps2.lat) / 1.0e7;
                        const auto longitude = static_cast<double>(gps2.lon) / 1.0e7;
                        const auto altitude = static_cast<double>(gps2.alt) / 1000.0;
                        const bool fix_eligible = gps_fix_is_eligible(
                            gps2.fix_type, latitude, longitude, altitude);
                        const bool yaw_valid = gps_yaw_is_valid(gps2.yaw);
                        telemetry_.gps2_received_at_ms = received_at_ms;
                        telemetry_.gps2_fix_valid = fix_eligible;
                        telemetry_.gps2_heading_valid = yaw_valid;
                        if (fix_eligible && yaw_valid) {
                            telemetry_.gps2_true_heading_deg = decode_true_north_yaw(gps2.yaw);
                            telemetry_.gps2_true_heading_received_at_ms = received_at_ms;
                        }
                    }

                    refresh_selected_true_heading();
                    telemetry_.observed_at_ms = received_at_ms;
                    continue;
                }

                if (message.msgid == MAVLINK_MSG_ID_HOME_POSITION) {
                    mavlink_home_position_t home{};
                    mavlink_msg_home_position_decode(&message, &home);
                    std::lock_guard lock(telemetry_mutex_);
                    if (!telemetry_.vehicle_identified || message.sysid != telemetry_.system_id ||
                        message.compid != telemetry_.component_id ||
                        remote_host != telemetry_peer_host_ || remote_port != telemetry_peer_port_) continue;
                    telemetry_.has_home_position = true;
                    telemetry_.home_latitude_deg = static_cast<double>(home.latitude) / 1.0e7;
                    telemetry_.home_longitude_deg = static_cast<double>(home.longitude) / 1.0e7;
                    telemetry_.home_altitude_amsl_m = static_cast<double>(home.altitude) / 1000.0;
                    telemetry_.home_position_received_at_ms = received_at_ms;
                    telemetry_.observed_at_ms = received_at_ms;
                    continue;
                }

                if (message.msgid == MAVLINK_MSG_ID_ESTIMATOR_STATUS) {
                    mavlink_estimator_status_t estimator{};
                    mavlink_msg_estimator_status_decode(&message, &estimator);
                    const std::array<float, 8> values{
                        estimator.vel_ratio, estimator.pos_horiz_ratio,
                        estimator.pos_vert_ratio, estimator.mag_ratio,
                        estimator.hagl_ratio, estimator.tas_ratio,
                        estimator.pos_horiz_accuracy,
                        estimator.pos_vert_accuracy};
                    const bool values_valid = std::all_of(
                        values.begin(), values.end(), finite_nonnegative);
                    std::lock_guard lock(telemetry_mutex_);
                    if (!telemetry_.vehicle_identified || message.sysid != telemetry_.system_id ||
                        message.compid != telemetry_.component_id ||
                        remote_host != telemetry_peer_host_ || remote_port != telemetry_peer_port_) continue;
                    telemetry_.has_estimator_status = true;
                    telemetry_.estimator_status_valid = values_valid;
                    telemetry_.estimator_status_format =
                        EstimatorTelemetryFormat::ESTIMATOR_STATUS;
                    telemetry_.estimator_status_flags = estimator.flags;
                    telemetry_.estimator_status_received_at_ms = received_at_ms;
                    telemetry_.estimator_status_system_id = message.sysid;
                    telemetry_.estimator_status_component_id = message.compid;
                    telemetry_.observed_at_ms = received_at_ms;
                    continue;
                }

                if (message.msgid == MAVLINK_MSG_ID_EKF_STATUS_REPORT) {
                    mavlink_ekf_status_report_t estimator{};
                    mavlink_msg_ekf_status_report_decode(&message, &estimator);
                    const std::array<float, 6> values{
                        estimator.velocity_variance,
                        estimator.pos_horiz_variance,
                        estimator.pos_vert_variance,
                        estimator.compass_variance,
                        estimator.terrain_alt_variance,
                        estimator.airspeed_variance};
                    const bool values_valid = std::all_of(
                        values.begin(), values.end(), finite_nonnegative);
                    std::lock_guard lock(telemetry_mutex_);
                    if (!telemetry_.vehicle_identified ||
                        message.sysid != telemetry_.system_id ||
                        message.compid != telemetry_.component_id ||
                        remote_host != telemetry_peer_host_ ||
                        remote_port != telemetry_peer_port_) continue;
                    telemetry_.has_estimator_status = true;
                    telemetry_.estimator_status_valid = values_valid;
                    telemetry_.estimator_status_format =
                        EstimatorTelemetryFormat::EKF_STATUS_REPORT;
                    telemetry_.estimator_status_flags = estimator.flags;
                    telemetry_.estimator_status_received_at_ms = received_at_ms;
                    telemetry_.estimator_status_system_id = message.sysid;
                    telemetry_.estimator_status_component_id = message.compid;
                    telemetry_.observed_at_ms = received_at_ms;
                    continue;
                }

                if (message.msgid == MAVLINK_MSG_ID_ATTITUDE) {
                    mavlink_attitude_t attitude{};
                    mavlink_msg_attitude_decode(&message, &attitude);
                    if (!std::isfinite(attitude.roll) || !std::isfinite(attitude.pitch)) continue;

                    std::lock_guard lock(telemetry_mutex_);
                    if (!telemetry_.vehicle_identified || message.sysid != telemetry_.system_id ||
                        message.compid != telemetry_.component_id ||
                        remote_host != telemetry_peer_host_ || remote_port != telemetry_peer_port_) continue;
                    constexpr double radians_to_degrees = 180.0 / 3.14159265358979323846;
                    telemetry_.roll_deg = static_cast<double>(attitude.roll) * radians_to_degrees;
                    telemetry_.pitch_deg = static_cast<double>(attitude.pitch) * radians_to_degrees;
                    telemetry_.has_attitude = true;
                    telemetry_.attitude_received_at_ms = received_at_ms;
                    telemetry_.observed_at_ms = received_at_ms;
                    continue;
                }

                if (message.msgid == MAVLINK_MSG_ID_VFR_HUD) {
                    mavlink_vfr_hud_t hud{};
                    mavlink_msg_vfr_hud_decode(&message, &hud);
                    if (!std::isfinite(hud.airspeed) || hud.airspeed < 0.0F) continue;

                    std::lock_guard lock(telemetry_mutex_);
                    if (!telemetry_.vehicle_identified || message.sysid != telemetry_.system_id ||
                        message.compid != telemetry_.component_id ||
                        remote_host != telemetry_peer_host_ || remote_port != telemetry_peer_port_) continue;
                    telemetry_.airspeed_mps = static_cast<double>(hud.airspeed);
                    telemetry_.has_airspeed = true;
                    telemetry_.airspeed_received_at_ms = received_at_ms;
                    telemetry_.observed_at_ms = received_at_ms;
                    continue;
                }

                if (message.msgid == MAVLINK_MSG_ID_SYS_STATUS) {
                    mavlink_sys_status_t status{};
                    mavlink_msg_sys_status_decode(&message, &status);
                    if (status.battery_remaining < 0 || status.battery_remaining > 100) continue;

                    std::lock_guard lock(telemetry_mutex_);
                    if (!telemetry_.vehicle_identified || message.sysid != telemetry_.system_id ||
                        message.compid != telemetry_.component_id ||
                        remote_host != telemetry_peer_host_ || remote_port != telemetry_peer_port_) continue;
                    telemetry_.energy_state = static_cast<double>(status.battery_remaining) / 100.0;
                    telemetry_.has_energy_state = true;
                    telemetry_.energy_state_received_at_ms = received_at_ms;
                    telemetry_.observed_at_ms = received_at_ms;
                    continue;
                }

                if (message.msgid == MAVLINK_MSG_ID_ALTITUDE) {
                    mavlink_altitude_t altitude{};
                    mavlink_msg_altitude_decode(&message, &altitude);
                    const bool valid_amsl = std::isfinite(altitude.altitude_amsl);
                    const bool valid_relative = std::isfinite(altitude.altitude_relative);
                    const bool valid_agl = std::isfinite(altitude.altitude_terrain) &&
                                           altitude.altitude_terrain >= -1000.0F;

                    std::lock_guard lock(telemetry_mutex_);
                    if (!telemetry_.vehicle_identified || message.sysid != telemetry_.system_id ||
                        message.compid != telemetry_.component_id ||
                        remote_host != telemetry_peer_host_ || remote_port != telemetry_peer_port_) continue;
                    if (!valid_amsl) continue;
                    telemetry_.altitude_amsl_m = altitude.altitude_amsl;
                    telemetry_.altitude_above_home_m = valid_relative
                        ? std::optional<double>(altitude.altitude_relative)
                        : std::nullopt;
                    if (valid_agl) {
                        telemetry_.altitude_agl_m = static_cast<double>(altitude.altitude_terrain);
                        telemetry_.has_altitude_agl = true;
                        telemetry_.altitude_agl_received_at_ms = received_at_ms;
                    }
                    telemetry_.has_altitude = true;
                    telemetry_.altitude_reference = MavlinkAltitudeReference::AMSL;
                    telemetry_.altitude_received_at_ms = received_at_ms;
                    telemetry_.observed_at_ms = received_at_ms;
                }
            }
        }
    }
}

std::optional<MavlinkCommandDescriptor> MavlinkArduPilotTransport::map_intent_to_mavlink(
    const std::string& intent,
    const std::string& execution_id
) {
    if (!execution_id.empty()) {
        static_cast<void>(execution_id);
    }
    if (intent == "WAYPOINT_NAVIGATION") {
        return MavlinkCommandDescriptor{"MAV_CMD_NAV_WAYPOINT", "MAV_CMD_NAV_WAYPOINT", "GUIDED", "NO_AUTO_ARM_OR_TAKEOFF", intent, execution_id};
    }
    if (intent == "ALTITUDE_CHANGE") {
        return MavlinkCommandDescriptor{"MAV_CMD_NAV_WAYPOINT", "MAV_CMD_NAV_WAYPOINT", "GUIDED", "NO_AUTO_ARM_OR_TAKEOFF", intent, execution_id};
    }
    if (intent == "HOLD_LOITER") {
        return MavlinkCommandDescriptor{"MAV_CMD_NAV_LOITER_UNLIM", "MAV_CMD_NAV_LOITER_UNLIM", "LOITER", "NO_AUTO_ARM_OR_TAKEOFF", intent, execution_id};
    }
    if (intent == "ABORT_RTL") {
        return MavlinkCommandDescriptor{"MAV_CMD_DO_SET_MODE", "MAV_CMD_DO_SET_MODE", "RTL", "NO_AUTO_ARM_OR_TAKEOFF", intent, execution_id};
    }
    return std::nullopt;
}

bool MavlinkArduPilotTransport::send_command(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    const std::string& execution_id,
    std::uint64_t current_time_ms
) {
    static_cast<void>(trajectory);
    static_cast<void>(execution_id);
    static_cast<void>(current_time_ms);
    return false;
}

bool MavlinkArduPilotTransport::acknowledge_command(const std::string& execution_id, std::uint64_t current_time_ms) {
    static_cast<void>(execution_id);
    static_cast<void>(current_time_ms);
    return false;
}

bool MavlinkArduPilotTransport::complete_command(const std::string& execution_id, std::uint64_t current_time_ms) {
    static_cast<void>(execution_id);
    static_cast<void>(current_time_ms);
    return false;
}

bool MavlinkArduPilotTransport::cancel_command(const std::string& execution_id) {
    static_cast<void>(execution_id);
    return false;
}

std::optional<layer4::AdapterError> MavlinkArduPilotTransport::status_for(
    const std::string& execution_id
) const {
    const auto found = execution_states_.find(execution_id);
    if (found == execution_states_.end()) {
        return layer4::AdapterError{
            layer4::AdapterErrorCode::EXECUTION_NOT_FOUND,
            "Execution was not known to the MAVLink transport",
            {},
            execution_id,
            std::nullopt
        };
    }
    return std::nullopt;
}

std::optional<MavlinkCommandDescriptor> MavlinkArduPilotTransport::last_command() const {
    std::lock_guard lock(telemetry_mutex_);
    return last_command_;
}

MissionUploadResult MavlinkArduPilotTransport::upload_mission(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    const std::string& upload_id,
    std::uint64_t current_time_ms
) {
    std::lock_guard upload_guard(upload_mutex_);
    MissionUploadResult result;
    result.upload_id = upload_id;
    result.item_count = trajectory.points.size();

    const auto reject = [&](std::string reason) {
        result.outcome = MissionUploadOutcome::REJECTED;
        result.reason = std::move(reason);
        return result;
    };
    const auto unknown = [&](std::string reason) {
        result.outcome = MissionUploadOutcome::UNKNOWN;
        result.reason = std::move(reason);
        if (result.submitted_at_ms != 0) {
            result.lifecycle.push_back({
                {"state", "UNKNOWN"},
                {"timestamp_ms", epoch_ms()},
                {"evidence", result.reason}
            });
        }
        return result;
    };

    if (upload_id.empty()) return reject("Upload identity is required");
    if (config_.mission_target_port == 0 || config_.mission_protocol_timeout_ms == 0) {
        return reject("An explicit mission target and positive protocol timeout are required");
    }
    sockaddr_in target{};
    target.sin_family = AF_INET;
    target.sin_port = htons(config_.mission_target_port);
    if (::inet_pton(AF_INET, config_.mission_target_host.c_str(), &target.sin_addr) != 1 ||
        !is_loopback_ipv4(target.sin_addr)) {
        return reject("Mission target must be an explicit IPv4 loopback endpoint");
    }
    result.endpoint = config_.mission_target_host + ":" +
                      std::to_string(config_.mission_target_port);

    try {
        trajectory.validate(current_time_ms);
    } catch (const std::exception& error) {
        return reject(std::string("TCS validation failed: ") + error.what());
    }
    if (trajectory.contract_version != "2.0" ||
        trajectory.generation_status != cfr_validator::GenerationStatus::GENERATED) {
        return reject("Only generated TCS v2.0 trajectories may be uploaded");
    }
    if (trajectory.intent != "WAYPOINT_NAVIGATION") {
        return reject("Mission upload supports only WAYPOINT_NAVIGATION");
    }
    if (!trajectory.constraints.empty()) {
        return reject("Mission upload cannot preserve the trajectory constraints");
    }
    if (trajectory.points.empty() || trajectory.points.size() > 16) {
        return reject("Mission must contain between 1 and 16 bounded waypoints");
    }
    const auto& origin = trajectory.points.front().position;
    for (const auto& point : trajectory.points) {
        if (point.altitude_reference != cfr_validator::AltitudeReferenceFrame::AMSL) {
            return reject("Mission upload only supports explicitly AMSL-referenced points");
        }
        if (point.time_from_start_s < 0 ||
            point.time_from_start_s > static_cast<std::int64_t>(MAX_TRAJECTORY_HORIZON_S)) {
            return reject("Mission point exceeds the 300-second trajectory horizon");
        }
        const double north_m = (point.position.latitude - origin.latitude) * 111320.0;
        const double east_m = (point.position.longitude - origin.longitude) * 111320.0 *
                              std::cos(origin.latitude * 3.14159265358979323846 / 180.0);
        if (std::hypot(north_m, east_m) > 1000.0 ||
            point.altitude < 0.0 || point.altitude > 1000.0 ||
            point.heading < 0.0 || point.heading >= 360.0) {
            return reject("Waypoint exceeds the 1000 m horizontal/altitude bound or has invalid heading");
        }
    }
    if (upload_attempts_.contains(upload_id)) {
        return reject("This mission upload identity has already been consumed");
    }

    TelemetrySnapshot telemetry;
    std::string peer_host;
    std::uint16_t peer_port = 0;
    bool peer_verified = false;
    bool runtime_gate_passed = false;
    std::optional<std::chrono::steady_clock::time_point> readiness_window_start;
    const auto readiness_window = std::chrono::milliseconds(
        config_.mission_readiness_window_ms);
    const auto telemetry_deadline = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(config_.heartbeat_timeout_ms) + readiness_window;
    do {
        telemetry = get_telemetry();
        {
            std::lock_guard lock(telemetry_mutex_);
            peer_host = telemetry_peer_host_;
            peer_port = telemetry_peer_port_;
            peer_verified = telemetry_peer_verified_;
        }
        result.system_id = telemetry.system_id;
        result.component_id = telemetry.component_id;
        result.vehicle_mode = telemetry.mode_name;
        result.vehicle_mode_valid_at_submission = telemetry.mode_valid;
        result.vehicle_armed_at_submission = telemetry.armed;
        result.vehicle_armed_valid_at_submission = telemetry.armed_valid;
        bool position_telemetry_ready = false;
        result.telemetry_readiness = mission_telemetry_readiness(
            telemetry, monotonic_ms(), position_telemetry_ready);

        if (!is_connected() || !telemetry.connected) {
            return reject("MAVLink connection was lost before the mission safety gate");
        }
        if (telemetry.vehicle_identified &&
            (telemetry.system_id != config_.expected_system_id ||
             telemetry.component_id != config_.expected_component_id ||
             telemetry.vehicle_type != config_.expected_vehicle_type)) {
            return reject("Fresh MAVLink identity does not match the configured SITL target");
        }
        if (telemetry.armed_valid && telemetry.armed) {
            return reject("Mission upload is prohibited while the SITL vehicle is armed");
        }
        if (telemetry.mode_valid && telemetry.mode == ArduPilotMode::AUTO) {
            return reject("Mission upload is prohibited while the SITL vehicle is in AUTO mode");
        }
        if (telemetry.vehicle_identified && telemetry.heartbeat_fresh &&
            telemetry.armed_valid && !telemetry.armed && telemetry.mode_valid &&
            telemetry.mode != ArduPilotMode::UNKNOWN &&
            telemetry.mode != ArduPilotMode::AUTO && peer_verified &&
            peer_host == config_.mission_target_host &&
            peer_port == config_.mission_target_port &&
            is_telemetry_fresh(current_time_ms) && position_telemetry_ready) {
            if (!readiness_window_start) {
                readiness_window_start = std::chrono::steady_clock::now();
            }
            const auto stable_duration = std::chrono::steady_clock::now() -
                                         *readiness_window_start;
            result.telemetry_readiness["observation_window_ms"] =
                config_.mission_readiness_window_ms;
            result.telemetry_readiness["stable_duration_ms"] =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    stable_duration).count();
            if (stable_duration >= readiness_window) {
                runtime_gate_passed = true;
                result.telemetry_readiness["status"] = "READY";
                result.telemetry_readiness["failure_reasons"] = json::array();
                break;
            }
        } else {
            readiness_window_start.reset();
            result.telemetry_readiness["observation_window_ms"] =
                config_.mission_readiness_window_ms;
            result.telemetry_readiness["stable_duration_ms"] = 0;
        }
        if (std::chrono::steady_clock::now() >= telemetry_deadline) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    } while (true);

    if (!runtime_gate_passed) {
        if (!telemetry.vehicle_identified || !telemetry.heartbeat_fresh) {
            return reject("No fresh validated heartbeat established the configured SITL identity");
        }
        if (!peer_verified || peer_host != config_.mission_target_host ||
            peer_port != config_.mission_target_port) {
            return reject("Fresh telemetry source does not match the configured loopback SITL endpoint");
        }
        if (!telemetry.mode_valid || telemetry.mode == ArduPilotMode::UNKNOWN ||
            !telemetry.armed_valid) {
            return reject("Fresh SITL mode and armed-state evidence is incomplete");
        }
        return reject(
            "Required mission telemetry was NOT_READY or failed to remain ready across "
            "the observation window");
    }

    const auto home_reference = capture_home_position_reference(
        telemetry, config_, monotonic_ms());
    if (!home_reference.available) {
        return reject(
            "A fresh HOME_POSITION from the verified mission peer is required before upload: " +
            home_reference.reason);
    }

    sockaddr_in local{};
    socklen_t local_length = sizeof(local);
    if (socket_fd_ < 0 ||
        ::getsockname(socket_fd_, reinterpret_cast<sockaddr*>(&local), &local_length) != 0 ||
        local.sin_family != AF_INET || !is_loopback_ipv4(local.sin_addr)) {
        return reject("Bound MAVLink socket is not positively verified as loopback");
    }
    result.safety_gate_passed = true;

    std::vector<mavlink_mission_item_int_t> mission_items;
    mission_items.reserve(ardupilot_mission_item_count(trajectory.points.size()));
    mission_items.push_back(mission_item_for_point(
        trajectory.points.front(), ARDUPILOT_HOME_SEQUENCE));
    for (std::size_t index = 0; index < trajectory.points.size(); ++index) {
        mission_items.push_back(mission_item_for_point(
            trajectory.points[index], static_cast<std::uint16_t>(
                index + ARDUPILOT_FIRST_WAYPOINT_SEQUENCE)));
    }

    upload_attempts_.insert(upload_id);
    {
        std::lock_guard lock(protocol_mutex_);
        protocol_messages_.clear();
    }
    mission_protocol_active_ = true;
    struct UploadActiveGuard {
        std::atomic<bool>& active;
        ~UploadActiveGuard() { active = false; }
    } active_guard{mission_protocol_active_};

    const auto send_message = [&](mavlink_message_t& message) {
        std::uint8_t packet[MAVLINK_MAX_PACKET_LEN]{};
        const auto packet_size = mavlink_msg_to_send_buffer(packet, &message);
        const auto sent = ::sendto(
            socket_fd_, packet, packet_size, 0,
            reinterpret_cast<const sockaddr*>(&target), sizeof(target));
        return sent == static_cast<ssize_t>(packet_size);
    };
    const auto make_waypoint_message = [&](const mavlink_mission_item_int_t& item) {
        mavlink_message_t message{};
        mavlink_msg_mission_item_int_pack(
            255, 190, &message, config_.expected_system_id,
            config_.expected_component_id, item.seq, item.frame, item.command,
            item.current, item.autocontinue, item.param1, item.param2, item.param3,
            item.param4, item.x, item.y, item.z, item.mission_type);
        return message;
    };
    const auto wait_for_message = [&](const std::set<std::uint32_t>& message_ids,
                                      std::uint64_t request_started_at_ns)
        -> std::optional<MissionProtocolMessage> {
        const auto deadline = std::chrono::steady_clock::now() +
            std::chrono::milliseconds(config_.mission_protocol_timeout_ms);
        std::unique_lock lock(protocol_mutex_);
        while (mission_protocol_active_.load()) {
            std::erase_if(protocol_messages_, [&](const MissionProtocolMessage& message) {
                return message.received_at_ns <= request_started_at_ns;
            });
            const auto found = std::find_if(
                protocol_messages_.begin(), protocol_messages_.end(),
                [&](const MissionProtocolMessage& message) {
                    return message.system_id == config_.expected_system_id &&
                           message.component_id == config_.expected_component_id &&
                           message_ids.contains(message.message_id);
                });
            if (found != protocol_messages_.end()) {
                auto result_message = *found;
                protocol_messages_.erase(found);
                return result_message;
            }
            if (protocol_condition_.wait_until(lock, deadline) == std::cv_status::timeout) {
                return std::nullopt;
            }
        }
        return std::nullopt;
    };

    mavlink_message_t count_message{};
    mavlink_msg_mission_count_pack(
        255, 190, &count_message, config_.expected_system_id,
        config_.expected_component_id, static_cast<std::uint16_t>(mission_items.size()),
        MAV_MISSION_TYPE_MISSION);
    auto response_started_at_ns = monotonic_ns();
    if (!send_message(count_message)) {
        return reject("MISSION_COUNT transmission failed before submission was recorded");
    }
    result.submitted_at_ms = epoch_ms();
    result.lifecycle.push_back({
        {"state", "SUBMITTED"},
        {"timestamp_ms", result.submitted_at_ms},
        {"evidence", "sendto accepted MISSION_COUNT for transmission; remote receipt is not inferred"}
    });

    std::set<std::uint16_t> sent_sequences;
    for (std::size_t requested = 0; requested < mission_items.size(); ++requested) {
        const auto message = wait_for_message({
            MAVLINK_MSG_ID_MISSION_REQUEST_INT,
            MAVLINK_MSG_ID_MISSION_REQUEST,
            MAVLINK_MSG_ID_MISSION_ACK,
        }, response_started_at_ns);
        if (!message) return unknown("Mission upload acknowledgement/request timed out after submission");
        if (message->mission_type != MAV_MISSION_TYPE_MISSION) {
            return unknown("Mission upload response has an unexpected mission type");
        }
        if (message->message_id == MAVLINK_MSG_ID_MISSION_ACK) {
            return message->acknowledgement == MAV_MISSION_ACCEPTED
                ? unknown("Controller acknowledged before requesting the complete mission")
                : reject("Controller rejected the mission upload");
        }
        if (message->sequence >= mission_items.size() ||
            !sent_sequences.insert(message->sequence).second) {
            return unknown("Controller requested an invalid or duplicate mission item");
        }
        auto item_message = make_waypoint_message(mission_items[message->sequence]);
        response_started_at_ns = monotonic_ns();
        if (!send_message(item_message)) {
            return unknown("Mission item transmission failed after mission submission");
        }
    }

    const auto acknowledgement = wait_for_message(
        {MAVLINK_MSG_ID_MISSION_ACK}, response_started_at_ns);
    if (!acknowledgement) {
        return unknown("Mission upload acknowledgement was not received");
    }
    if (acknowledgement->mission_type != MAV_MISSION_TYPE_MISSION) {
        return unknown("Mission upload acknowledgement has an unexpected mission type");
    }
    if (acknowledgement->acknowledgement != MAV_MISSION_ACCEPTED) {
        result.lifecycle.push_back({
            {"state", "FAILED"},
            {"timestamp_ms", epoch_ms()},
            {"evidence", "ArduPilot returned a mission rejection acknowledgement"}
        });
        return reject("Controller rejected the uploaded mission");
    }
    result.upload_acknowledged = true;
    result.upload_ack = {
        {"message", "MISSION_ACK"},
        {"source_system", acknowledgement->system_id},
        {"source_component", acknowledgement->component_id},
        {"type", acknowledgement->acknowledgement},
        {"mission_type", acknowledgement->mission_type}
    };
    result.acknowledged_at_ms = epoch_ms();
    result.lifecycle.push_back({
        {"state", "ACKNOWLEDGED"},
        {"timestamp_ms", result.acknowledged_at_ms},
        {"evidence", "MAV_MISSION_ACCEPTED"}
    });

    if (config_.before_mission_readback_check) {
        const auto isolation = config_.before_mission_readback_check();
        result.isolation_before_readback = isolation.to_json();
        if (!isolation.verified) {
            return unknown(
                "Runtime network isolation was not verified before mission read-back: " +
                isolation.reason);
        }
    }

    mavlink_message_t list_message{};
    mavlink_msg_mission_request_list_pack(
        255, 190, &list_message, config_.expected_system_id,
        config_.expected_component_id, MAV_MISSION_TYPE_MISSION);
    const auto list_request_started_at_ns = monotonic_ns();
    if (!send_message(list_message)) {
        return unknown("Mission read-back request could not be transmitted");
    }
    const auto readback_count = wait_for_message({
        MAVLINK_MSG_ID_MISSION_COUNT, MAVLINK_MSG_ID_MISSION_ACK},
        list_request_started_at_ns);
    if (!readback_count) return unknown("Mission read-back count timed out");
    if (readback_count->message_id == MAVLINK_MSG_ID_MISSION_ACK) {
        if (readback_count->mission_type != MAV_MISSION_TYPE_MISSION) {
            return unknown("Mission read-back acknowledgement has an unexpected mission type");
        }
        return unknown("Controller acknowledged neither mission count nor read-back");
    }
    if (readback_count->mission_type != MAV_MISSION_TYPE_MISSION) {
        return unknown("Mission read-back count has an unexpected mission type");
    }
    result.readback_item_count = readback_count->count;
    if (readback_count->count != mission_items.size()) {
        result.item_comparisons.push_back({
            {"kind", "item_count"},
            {"expected", mission_items.size()},
            {"actual", readback_count->count},
            {"matched", false}
        });
        result.lifecycle.push_back({
            {"state", "FAILED"},
            {"timestamp_ms", epoch_ms()},
            {"evidence", "Read-back mission item count differs from the intended mission"}
        });
        return reject("Read-back mission item count differs from the intended mission");
    }

    for (std::size_t index = 0; index < mission_items.size(); ++index) {
        mavlink_message_t request{};
        mavlink_msg_mission_request_int_pack(
            255, 190, &request, config_.expected_system_id,
            config_.expected_component_id, static_cast<std::uint16_t>(index),
            MAV_MISSION_TYPE_MISSION);
        const auto item_request_started_at_ns = monotonic_ns();
        if (!send_message(request)) {
            return unknown("Mission read-back item request could not be transmitted");
        }
        const auto item = wait_for_message({
            MAVLINK_MSG_ID_MISSION_ITEM_INT, MAVLINK_MSG_ID_MISSION_ACK},
            item_request_started_at_ns);
        if (!item) return unknown("Mission read-back item timed out");
        if (item->message_id != MAVLINK_MSG_ID_MISSION_ITEM_INT) {
            if (item->mission_type != MAV_MISSION_TYPE_MISSION) {
                return unknown("Mission read-back acknowledgement has an unexpected mission type");
            }
            return unknown("Controller did not return a mission item during read-back");
        }
        if (item->mission_type != MAV_MISSION_TYPE_MISSION) {
            return unknown("Mission read-back item has an unexpected mission type");
        }
        if (item->sequence != index) {
            return unknown("Mission read-back item response sequence " +
                           std::to_string(item->sequence) +
                           " does not match the outstanding request sequence " +
                           std::to_string(index));
        }
        mavlink_mission_item_int_t actual{};
        actual.seq = item->sequence;
        actual.frame = item->frame;
        actual.command = item->command;
        actual.x = item->x;
        actual.y = item->y;
        actual.z = item->z;
        actual.param1 = item->param1;
        actual.param2 = item->param2;
        actual.param3 = item->param3;
        actual.param4 = item->yaw;
        actual.current = item->current;
        actual.autocontinue = item->autocontinue;
        actual.mission_type = item->mission_type;
        if (index == ARDUPILOT_HOME_SEQUENCE) {
            auto comparison = home_position_comparison(actual, home_reference);
            if (!home_item_structure_is_valid(actual)) {
                result.item_comparisons.push_back(std::move(comparison));
                result.lifecycle.push_back({
                    {"state", "FAILED"},
                    {"timestamp_ms", epoch_ms()},
                    {"evidence", "ArduPilot sequence 0 did not return a valid home item"}
                });
                return reject("ArduPilot sequence 0 did not return a valid home item");
            }
            const bool home_matched = comparison.at("matched").is_boolean() &&
                                      comparison.at("matched").get<bool>();
            result.item_comparisons.push_back(std::move(comparison));
            if (!home_matched) {
                result.lifecycle.push_back({
                    {"state", "FAILED"},
                    {"timestamp_ms", epoch_ms()},
                    {"evidence", "Stored home item differs from the pre-upload HOME_POSITION reference"}
                });
                return reject("Stored home item differs from the pre-upload HOME_POSITION reference");
            }
            continue;
        }
        const auto& intended = mission_items[index];
        const auto mismatch = mission_item_mismatch(actual, intended);
        json comparison{
            {"kind", "mission_item"},
            {"sequence", index},
            {"expected", mission_item_json(intended)},
            {"actual", mission_item_json(actual)},
            {"matched", mismatch.empty()},
            {"mismatch", mismatch.empty() ? json(nullptr) : json(mismatch)},
            {"normalizations", json::array()}
        };
        if (mismatch.empty()) {
            if (actual.frame != intended.frame) {
                comparison["normalizations"].push_back(
                    "GLOBAL_INT normalized to equivalent GLOBAL frame");
            }
        }
        result.item_comparisons.push_back(std::move(comparison));
        if (!mismatch.empty()) {
            result.lifecycle.push_back({
                {"state", "FAILED"},
                {"timestamp_ms", epoch_ms()},
                {"evidence", "Mission read-back item " + std::to_string(index) +
                             " differs in " + mismatch}
            });
            return reject("Mission read-back item " + std::to_string(index) +
                          " differs in " + mismatch);
        }
    }

    return unknown(mission_provenance_unknown_reason(home_reference));
}

layer4::AdapterError ArduPilotAdapter::make_error(
    layer4::AdapterErrorCode code,
    std::string message,
    const std::string& command_id,
    const layer4::ExecutionId& execution_id,
    std::optional<layer4::ExecutionState> state
) {
    return layer4::AdapterError{code, std::move(message), command_id, execution_id, state, json::object()};
}

json ArduPilotAdapter::canonical_payload(const cfr_validator::TrajectoryCommandSequence& trajectory) {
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
            {"origin", {
                {"latitude", trajectory.velocity_frame.origin_latitude},
                {"longitude", trajectory.velocity_frame.origin_longitude}
            }}
        }},
        {"constraints", constraints},
        {"generation_status", static_cast<int>(trajectory.generation_status)},
        {"points", points}
    };
}

ArduPilotAdapter::ArduPilotAdapter(std::shared_ptr<IArduPilotTransport> transport, ArduPilotAdapterConfig config)
    : transport_(std::move(transport)), config_(std::move(config)) {
    if (!transport_) {
        transport_ = std::make_shared<FakeArduPilotTransport>(config_);
    }
}

layer4::ConnectionResult ArduPilotAdapter::connect() {
    std::lock_guard lock(state_mutex_);
    if (connected_ || transport_->is_connected() || !prepared_payloads_.empty()) {
        mark_active_executions_unknown("Connection was replaced while the execution outcome was unresolved");
        prepared_payloads_.clear();
        transport_->disconnect();
    }
    connected_ = false;
    if (!config_.connection_succeeds) {
        return {false, make_error(layer4::AdapterErrorCode::CONNECTION_FAILED, "ArduPilot connection failure was configured")};
    }
    connected_ = transport_->connect();
    if (!connected_) {
        return {false, make_error(layer4::AdapterErrorCode::CONNECTION_FAILED, "Unable to establish ArduPilot transport connection")};
    }
    return {true, std::nullopt};
}

layer4::CapabilityReport ArduPilotAdapter::get_capabilities() const {
    layer4::CapabilityReport report;
    bool generic_trajectory_supported = false;
    static constexpr std::array<const char*, 5> tcs_intents = {
        "ALTITUDE_CHANGE", "WAYPOINT_NAVIGATION", "FORMATION_CHANGE", "HOLD_LOITER", "ABORT_RTL"
    };
    for (const auto* intent_value : tcs_intents) {
        const std::string intent(intent_value);
        const bool configured = std::find(config_.supported_intents.begin(), config_.supported_intents.end(), intent) !=
                                config_.supported_intents.end();
        const bool supported = configured && transport_->supports_intent(intent);
        generic_trajectory_supported = generic_trajectory_supported || supported;
        report.declarations.push_back({
            layer4::CapabilityKind::TRAJECTORY_OPERATION,
            intent,
            supported ? layer4::CapabilitySupport::SUPPORTED : layer4::CapabilitySupport::UNSUPPORTED,
            supported ? std::vector<std::string>{}
                      : std::vector<std::string>{configured ? "Transport does not implement command dispatch"
                                                          : "Intent is not enabled in adapter configuration"}
        });
    }
    for (const auto& frame : config_.supported_velocity_frames) {
        report.declarations.push_back({
            layer4::CapabilityKind::VELOCITY_FRAME, frame,
            generic_trajectory_supported ? layer4::CapabilitySupport::SUPPORTED
                                         : layer4::CapabilitySupport::UNSUPPORTED,
            generic_trajectory_supported ? std::vector<std::string>{}
                : std::vector<std::string>{"No generic trajectory dispatch is implemented by this transport"}
        });
    }
    for (const auto& altitude_ref : config_.supported_altitude_references) {
        report.declarations.push_back({
            layer4::CapabilityKind::ALTITUDE_REFERENCE, altitude_ref,
            generic_trajectory_supported ? layer4::CapabilitySupport::SUPPORTED
                                         : layer4::CapabilitySupport::UNSUPPORTED,
            generic_trajectory_supported ? std::vector<std::string>{}
                : std::vector<std::string>{"No generic trajectory dispatch is implemented by this transport"}
        });
    }
    for (const auto& semantics : config_.supported_heading_semantics) {
        report.declarations.push_back({
            layer4::CapabilityKind::HEADING_SEMANTICS, semantics,
            generic_trajectory_supported ? layer4::CapabilitySupport::SUPPORTED
                                         : layer4::CapabilitySupport::UNSUPPORTED,
            generic_trajectory_supported ? std::vector<std::string>{}
                : std::vector<std::string>{"No generic trajectory dispatch is implemented by this transport"}
        });
    }
    const bool cancellation_supported = transport_->supports_cancellation();
    report.declarations.push_back({layer4::CapabilityKind::CANCELLATION, "CANCEL_ACTIVE_EXECUTION",
                                   cancellation_supported ? layer4::CapabilitySupport::SUPPORTED : layer4::CapabilitySupport::UNSUPPORTED,
                                   cancellation_supported ? std::vector<std::string>{} : std::vector<std::string>{"Transport does not implement command cancellation"}});
    report.declarations.push_back({
        layer4::CapabilityKind::EXECUTION_STATUS, "QUERYABLE",
        generic_trajectory_supported ? layer4::CapabilitySupport::SUPPORTED
                                     : layer4::CapabilitySupport::UNSUPPORTED,
        generic_trajectory_supported ? std::vector<std::string>{}
            : std::vector<std::string>{"The transport cannot create executions through the generic interface"}
    });
    report.declarations.push_back({layer4::CapabilityKind::VEHICLE_STATE, "AVAILABLE_ACCEPTABLE", layer4::CapabilitySupport::SUPPORTED, {}});
    return report;
}

layer4::VehicleState ArduPilotAdapter::get_vehicle_state() const {
    std::lock_guard lock(state_mutex_);
    return get_vehicle_state_unlocked();
}

layer4::VehicleState ArduPilotAdapter::get_vehicle_state_unlocked() const {
    if (!connected_) {
        return {layer4::VehicleAvailability::UNAVAILABLE, layer4::VehicleReadiness::UNKNOWN, logical_time_ms_, "Adapter is disconnected"};
    }
    const auto telemetry = transport_->get_telemetry();
    if (!telemetry.connected) {
        return {layer4::VehicleAvailability::UNAVAILABLE, layer4::VehicleReadiness::UNKNOWN,
                telemetry.observed_at_ms, telemetry.reason};
    }
    if (!telemetry.vehicle_identified || !telemetry.heartbeat_fresh) {
        return {layer4::VehicleAvailability::UNKNOWN, layer4::VehicleReadiness::UNKNOWN,
                telemetry.observed_at_ms, telemetry.reason};
    }
    if (!telemetry.position_fresh || !telemetry.altitude_fresh || !telemetry.heading_fresh ||
        !telemetry.mode_fresh || !telemetry.armed_valid || !telemetry.mode_valid) {
        return {layer4::VehicleAvailability::AVAILABLE, layer4::VehicleReadiness::UNACCEPTABLE,
                telemetry.observed_at_ms, telemetry.reason};
    }
    return {layer4::VehicleAvailability::AVAILABLE, config_.vehicle_state.readiness,
            telemetry.observed_at_ms, "Required ArduPilot telemetry is fresh"};
}

std::optional<layer4::AdapterError> ArduPilotAdapter::require_capability(
    layer4::CapabilityKind kind,
    const std::string& value,
    const std::string& command_id
) const {
    const auto support = get_capabilities().support_for(kind, value);
    if (support == layer4::CapabilitySupport::UNSUPPORTED) {
        return make_error(layer4::AdapterErrorCode::UNSUPPORTED_CAPABILITY, "Required capability is unsupported: " + value, command_id);
    }
    if (support == layer4::CapabilitySupport::UNKNOWN) {
        return make_error(layer4::AdapterErrorCode::CAPABILITY_UNKNOWN, "Required capability is unknown: " + value, command_id);
    }
    return std::nullopt;
}

std::optional<layer4::AdapterError> ArduPilotAdapter::validate_for_preparation(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms
) const {
    if (auto error = validate_tcs_contract(trajectory, current_time_ms)) {
        return error;
    }
    if (!transport_->supports_intent(trajectory.intent)) {
        return make_error(layer4::AdapterErrorCode::UNSUPPORTED_CAPABILITY, "Controller does not support requested intent: " + trajectory.intent, trajectory.command_id);
    }
    for (const auto& point : trajectory.points) {
        const auto reference = point.altitude_reference == cfr_validator::AltitudeReferenceFrame::AGL ? "AGL" : "AMSL";
        if (auto error = require_capability(layer4::CapabilityKind::ALTITUDE_REFERENCE, reference, trajectory.command_id)) {
            return error;
        }
    }
    if (!connected_ || !transport_->is_connected()) {
        return make_error(layer4::AdapterErrorCode::CONNECTION_FAILED, "ArduPilot transport is not connected", trajectory.command_id);
    }
    if (!transport_->is_telemetry_fresh(current_time_ms)) {
        return make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED, "Telemetry is stale or unavailable", trajectory.command_id);
    }
    if (config_.require_vehicle_state) {
        const auto state = get_vehicle_state_unlocked();
        if (state.availability != layer4::VehicleAvailability::AVAILABLE ||
            state.readiness == layer4::VehicleReadiness::UNKNOWN) {
            return make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                              "Vehicle state is unavailable or unknown", trajectory.command_id);
        }
        if (state.readiness != layer4::VehicleReadiness::ACCEPTABLE) {
            return make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                              "Vehicle state is not suitable for execution", trajectory.command_id);
        }
    }
    return std::nullopt;
}

std::optional<layer4::AdapterError> ArduPilotAdapter::validate_tcs_contract(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms
) const {
    try {
        trajectory.validate(trajectory.generated_at_ms);
    } catch (const std::exception& exception) {
        layer4::AdapterErrorCode code = layer4::AdapterErrorCode::INVALID_TCS;
        if (trajectory.contract_version != "2.0") {
            code = layer4::AdapterErrorCode::UNSUPPORTED_VERSION;
        } else if (trajectory.velocity_frame.identifier != "WGS84_LOCAL_NED_FIXED") {
            code = layer4::AdapterErrorCode::FRAME_MISMATCH;
        }
        return make_error(code, exception.what(), trajectory.command_id);
    }
    if (trajectory.generated_at_ms > current_time_ms) {
        return make_error(layer4::AdapterErrorCode::INVALID_TCS,
                          "TCS generation time is in the future", trajectory.command_id);
    }
    if (current_time_ms >= trajectory.valid_until_ms) {
        return make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                          "TCS has expired", trajectory.command_id);
    }
    return std::nullopt;
}

layer4::PrepareResult ArduPilotAdapter::prepare(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms
) {
    const auto requested_trajectory = trajectory;
    std::lock_guard lock(state_mutex_);
    logical_time_ms_ = std::max(logical_time_ms_, current_time_ms);
    const auto effective_time_ms = logical_time_ms_;
    const IdentityKey key{requested_trajectory.command_id, requested_trajectory.sequence_id};
    const auto payload = canonical_payload(requested_trajectory);
    if (auto existing = prepared_payloads_.find(key); existing != prepared_payloads_.end()) {
        if (existing->second.payload != payload) {
            return {false, requested_trajectory.command_id, requested_trajectory.sequence_id,
                    make_error(layer4::AdapterErrorCode::IDENTITY_CONFLICT,
                               "Command and sequence identity already belongs to a different TCS",
                               requested_trajectory.command_id)};
        }
        if (auto error = validate_for_preparation(requested_trajectory, effective_time_ms)) {
            return {false, requested_trajectory.command_id, requested_trajectory.sequence_id, std::move(error)};
        }
        return {true, requested_trajectory.command_id, requested_trajectory.sequence_id, std::nullopt};
    }
    if (auto error = validate_for_preparation(requested_trajectory, effective_time_ms)) {
        return {false, requested_trajectory.command_id, requested_trajectory.sequence_id, std::move(error)};
    }
    prepared_payloads_.emplace(key, PreparedRecord{payload, requested_trajectory});
    return {true, requested_trajectory.command_id, requested_trajectory.sequence_id, std::nullopt};
}

layer4::ExecutionResult ArduPilotAdapter::execute(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms
) {
    const auto requested_trajectory = trajectory;
    std::lock_guard lock(state_mutex_);
    logical_time_ms_ = std::max(logical_time_ms_, current_time_ms);
    const auto effective_time_ms = logical_time_ms_;
    const IdentityKey key{requested_trajectory.command_id, requested_trajectory.sequence_id};
    const auto payload = canonical_payload(requested_trajectory);
    if (auto existing = identities_.find(key); existing != identities_.end()) {
        const auto& record = executions_.at(existing->second);
        if (record.payload != payload) {
            auto error = make_error(layer4::AdapterErrorCode::IDENTITY_CONFLICT,
                                    "Command and sequence identity already belongs to a different execution payload",
                                    requested_trajectory.command_id, existing->second, record.status.state);
            return {false, existing->second, requested_trajectory.command_id, requested_trajectory.sequence_id, record.status.state, std::move(error)};
        }
        return {record.status.state != layer4::ExecutionState::FAILED && record.status.state != layer4::ExecutionState::REJECTED,
                existing->second, requested_trajectory.command_id, requested_trajectory.sequence_id, record.status.state, record.status.error};
    }

    const auto prepared = prepared_payloads_.find(key);
    if (prepared != prepared_payloads_.end() && prepared->second.payload != payload) {
        auto error = make_error(layer4::AdapterErrorCode::IDENTITY_CONFLICT,
                                "Command and sequence identity already belongs to a different prepared TCS",
                                requested_trajectory.command_id);
        return {false, {}, requested_trajectory.command_id, requested_trajectory.sequence_id,
                layer4::ExecutionState::REJECTED, std::move(error)};
    }

    if (auto error = validate_tcs_contract(requested_trajectory, effective_time_ms)) {
        return {false, {}, requested_trajectory.command_id, requested_trajectory.sequence_id,
                layer4::ExecutionState::REJECTED, std::move(error)};
    }
    if (!connected_ || !transport_->is_connected()) {
        mark_active_executions_unknown("Transport was unavailable while an execution outcome could be active");
    }
    if (auto error = validate_for_preparation(requested_trajectory, effective_time_ms)) {
        return {false, {}, requested_trajectory.command_id, requested_trajectory.sequence_id, layer4::ExecutionState::REJECTED, std::move(error)};
    }

    if (prepared == prepared_payloads_.end()) {
        auto error = make_error(layer4::AdapterErrorCode::PRECONDITION_FAILED,
                                "Trajectory must be prepared with the same payload before execution",
                                requested_trajectory.command_id);
        return {false, {}, requested_trajectory.command_id, requested_trajectory.sequence_id, layer4::ExecutionState::REJECTED, std::move(error)};
    }
    const layer4::ExecutionId execution_id = config_.execution_id_prefix + "-" + std::to_string(next_execution_number_++);
    layer4::ExecutionStatus status{execution_id, requested_trajectory.command_id, requested_trajectory.sequence_id,
                                  layer4::ExecutionState::SUBMITTED, logical_time_ms_, std::nullopt};
    if (!transport_->send_command(prepared->second.trajectory, execution_id, effective_time_ms)) {
        status.state = layer4::ExecutionState::FAILED;
        status.error = make_error(layer4::AdapterErrorCode::COMMAND_REJECTED,
                                  "ArduPilot transport rejected the command",
                                  requested_trajectory.command_id,
                                  execution_id,
                                  status.state);
    }

    executions_.emplace(execution_id, ExecutionRecord{payload, status});
    identities_.emplace(key, execution_id);
        return {status.state != layer4::ExecutionState::FAILED, execution_id, requested_trajectory.command_id,
            requested_trajectory.sequence_id, status.state, status.error};
}

layer4::ExecutionStatusResult ArduPilotAdapter::get_execution_status(const layer4::ExecutionId& execution_id) const {
    std::lock_guard lock(state_mutex_);
    const auto* record = find_record(execution_id);
    if (!record) {
        return {std::nullopt, make_error(layer4::AdapterErrorCode::EXECUTION_NOT_FOUND,
                                         "Execution identifier was not found", {}, execution_id)};
    }
    auto status = record->status;
    if (status.state == layer4::ExecutionState::UNKNOWN) {
        return {std::move(status), std::nullopt};
    }
    if (is_active(status.state)) {
        const auto telemetry = transport_->get_telemetry();
        const bool evidence_missing = !connected_ || !transport_->is_connected() ||
            !telemetry.connected || !telemetry.vehicle_identified ||
            !telemetry.heartbeat_fresh || !telemetry.position_fresh ||
            !telemetry.altitude_fresh || !telemetry.heading_fresh ||
            !telemetry.mode_fresh || !telemetry.armed_valid || !telemetry.mode_valid;
        if (evidence_missing) {
            status.state = layer4::ExecutionState::UNKNOWN;
            status.updated_at_ms = logical_time_ms_;
            status.error = make_error(layer4::AdapterErrorCode::EXECUTION_UNKNOWN,
                                      "Required vehicle communication evidence is stale or unavailable; execution status remains uncertain",
                                      status.command_id, execution_id, status.state);
            auto* mutable_record = const_cast<ExecutionRecord*>(record);
            mutable_record->status = status;
        }
    }
    return {std::move(status), std::nullopt};
}

layer4::CancelResult ArduPilotAdapter::cancel(const layer4::ExecutionId& execution_id) {
    std::lock_guard lock(state_mutex_);
    auto* record = find_record(execution_id);
    if (!record) {
        return {false, execution_id, layer4::ExecutionState::UNKNOWN,
                make_error(layer4::AdapterErrorCode::EXECUTION_NOT_FOUND,
                           "Execution identifier was not found", {}, execution_id)};
    }
    const auto current = record->status.state;
    if (!is_active(current)) {
        return {false, execution_id, current,
                make_error(layer4::AdapterErrorCode::CANCELLATION_FAILED,
                           "Only an active execution can be cancelled", record->status.command_id,
                           execution_id, current)};
    }
    if (!config_.cancellation_supported) {
        return {false, execution_id, current,
                make_error(layer4::AdapterErrorCode::CANCELLATION_FAILED, "Cancellation is not supported by this adapter configuration", record->status.command_id, execution_id, current)};
    }
    if (!transport_->cancel_command(execution_id)) {
        return {false, execution_id, current,
                make_error(layer4::AdapterErrorCode::CANCELLATION_FAILED, "Controller did not confirm cancellation", record->status.command_id, execution_id, current)};
    }
    record->status.state = layer4::ExecutionState::CANCELLED;
    record->status.updated_at_ms = logical_time_ms_;
    return {true, execution_id, layer4::ExecutionState::CANCELLED, std::nullopt};
}

layer4::DisconnectResult ArduPilotAdapter::disconnect() {
    std::lock_guard lock(state_mutex_);
    mark_active_executions_unknown("Adapter disconnected while the execution outcome was unresolved");
    connected_ = false;
    prepared_payloads_.clear();
    transport_->disconnect();
    return {true, std::nullopt};
}

MissionUploadResult ArduPilotAdapter::upload_validated_mission(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms
) {
    MissionUploadResult rejected;
    rejected.upload_id = trajectory.command_id + ":" + trajectory.sequence_id;
    if (auto error = validate_tcs_contract(trajectory, current_time_ms)) {
        rejected.reason = error->message;
        return rejected;
    }

    std::shared_ptr<MavlinkArduPilotTransport> mavlink_transport;
    {
        std::lock_guard lock(state_mutex_);
        if (!connected_ || !transport_->is_connected()) {
            rejected.reason = "Adapter is not connected";
            return rejected;
        }
        mavlink_transport = std::dynamic_pointer_cast<MavlinkArduPilotTransport>(transport_);
    }
    if (!mavlink_transport) {
        rejected.reason = "Mission upload is available only through the dedicated MAVLink transport";
        return rejected;
    }
    return mavlink_transport->upload_mission(
        trajectory, rejected.upload_id, current_time_ms);
}

MissionVerificationResult ArduPilotAdapter::verify_stored_mission(
    const cfr_validator::TrajectoryCommandSequence& trajectory,
    std::uint64_t current_time_ms
) {
    MissionVerificationResult rejected;
    rejected.verification_id = trajectory.command_id + ":" + trajectory.sequence_id;
    rejected.expected_item_count = trajectory.points.size();
    try {
        trajectory.validate(trajectory.generated_at_ms);
    } catch (const std::exception& error) {
        rejected.reason = std::string("TCS validation failed: ") + error.what();
        return rejected;
    }

    std::shared_ptr<MavlinkArduPilotTransport> mavlink_transport;
    {
        std::lock_guard lock(state_mutex_);
        if (!connected_ || !transport_->is_connected()) {
            rejected.outcome = MissionUploadOutcome::UNKNOWN;
            rejected.reason = "Adapter is not connected for read-back verification";
            return rejected;
        }
        mavlink_transport = std::dynamic_pointer_cast<MavlinkArduPilotTransport>(transport_);
    }
    if (!mavlink_transport) {
        rejected.reason = "Read-back verification requires the dedicated MAVLink transport";
        return rejected;
    }
    return mavlink_transport->verify_stored_mission(
        trajectory, rejected.verification_id, current_time_ms);
}

void ArduPilotAdapter::mark_active_executions_unknown(const std::string& reason) {
    for (auto& [execution_id, record] : executions_) {
        if (!is_active(record.status.state)) continue;
        record.status.state = layer4::ExecutionState::UNKNOWN;
        record.status.updated_at_ms = logical_time_ms_;
        record.status.error = make_error(layer4::AdapterErrorCode::EXECUTION_UNKNOWN,
                                         reason, record.status.command_id,
                                         execution_id, record.status.state);
    }
}

bool ArduPilotAdapter::acknowledge_execution(const layer4::ExecutionId& execution_id, std::uint64_t current_time_ms) {
    std::lock_guard lock(state_mutex_);
    logical_time_ms_ = std::max(logical_time_ms_, current_time_ms);
    auto* record = find_record(execution_id);
    if (!record) return false;
    if (record->status.state != layer4::ExecutionState::SUBMITTED) return false;
    if (!transport_->acknowledge_command(execution_id, logical_time_ms_)) return false;
    record->status.state = layer4::ExecutionState::ACKNOWLEDGED;
    record->status.updated_at_ms = logical_time_ms_;
    return true;
}

bool ArduPilotAdapter::complete_execution(const layer4::ExecutionId& execution_id, std::uint64_t current_time_ms) {
    std::lock_guard lock(state_mutex_);
    logical_time_ms_ = std::max(logical_time_ms_, current_time_ms);
    auto* record = find_record(execution_id);
    if (!record) return false;
    if (record->status.state != layer4::ExecutionState::ACKNOWLEDGED &&
        record->status.state != layer4::ExecutionState::EXECUTING) return false;
    if (!transport_->complete_command(execution_id, logical_time_ms_)) return false;
    record->status.state = layer4::ExecutionState::COMPLETED;
    record->status.updated_at_ms = logical_time_ms_;
    return true;
}

ArduPilotAdapter::ExecutionRecord* ArduPilotAdapter::find_record(const layer4::ExecutionId& execution_id) {
    auto found = executions_.find(execution_id);
    return found == executions_.end() ? nullptr : &found->second;
}

const ArduPilotAdapter::ExecutionRecord* ArduPilotAdapter::find_record(const layer4::ExecutionId& execution_id) const {
    const auto found = executions_.find(execution_id);
    return found == executions_.end() ? nullptr : &found->second;
}

} // namespace cfr_validator::ardupilot
