#include "cfr_validator/ardupilot/canonical_state_handoff.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>

using nlohmann::json;
using cfr_validator::ardupilot::MavlinkHeadingReference;
using cfr_validator::ardupilot::TelemetrySnapshot;

namespace {

struct CapturedMessage {
    double receive_monotonic_s = 0.0;
    int system_id = 0;
    int component_id = 0;
    json fields;
};

std::uint64_t steady_now_ms() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::uint64_t replay_timestamp_ms(const CapturedMessage& message, double latest_capture_s,
                                 std::uint64_t replay_now_ms) {
    const auto age_ms = static_cast<std::uint64_t>(std::llround(
        std::max(0.0, latest_capture_s - message.receive_monotonic_s) * 1000.0));
    return replay_now_ms >= age_ms ? replay_now_ms - age_ms : 0;
}

bool finite_number(const json& fields, const char* key) {
    if (!fields.contains(key) || !fields.at(key).is_number()) return false;
    return std::isfinite(fields.at(key).get<double>());
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: recorded_canonical_state_replay <captured-jsonl>\n";
        return 2;
    }

    std::ifstream input(argv[1]);
    if (!input) {
        std::cerr << "cannot open captured JSONL: " << argv[1] << '\n';
        return 2;
    }

    std::map<std::string, CapturedMessage> latest;
    double latest_capture_s = 0.0;
    std::uint64_t records = 0;
    std::uint64_t input_records = 0;
    std::uint64_t malformed_records = 0;
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty()) continue;
        ++input_records;
        const auto row = json::parse(line, nullptr, false);
        if (row.is_discarded()) {
            ++malformed_records;
            continue;
        }
        const auto type = row.at("message_type").get<std::string>();
        CapturedMessage message{
            row.at("receive_monotonic_s").get<double>(),
            row.at("source_system").get<int>(),
            row.at("source_component").get<int>(),
            row.at("fields")
        };
        latest_capture_s = std::max(latest_capture_s, message.receive_monotonic_s);
        latest[type] = std::move(message);
        ++records;
    }

    const auto find = [&latest](const std::string& type) -> const CapturedMessage* {
        const auto item = latest.find(type);
        return item == latest.end() ? nullptr : &item->second;
    };
    const auto* heartbeat = find("HEARTBEAT");
    const auto* position = find("GLOBAL_POSITION_INT");
    const auto* gps = find("GPS_RAW_INT");
    const auto* attitude = find("ATTITUDE");
    const auto* estimator = find("EKF_STATUS_REPORT");
    if (!heartbeat || !position || !gps || !attitude || !estimator) {
        std::cerr << "capture lacks one or more required observation message types\n";
        return 2;
    }

    const auto replay_now_ms = steady_now_ms();
    TelemetrySnapshot telemetry;
    telemetry.connected = true;
    telemetry.vehicle_identified = heartbeat->system_id == 1 && heartbeat->component_id == 1 &&
        heartbeat->fields.value("type", 0) == 2 && heartbeat->fields.value("autopilot", 0) == 3;
    telemetry.system_id = static_cast<std::uint8_t>(heartbeat->system_id);
    telemetry.component_id = static_cast<std::uint8_t>(heartbeat->component_id);
    telemetry.vehicle_type = static_cast<std::uint8_t>(heartbeat->fields.value("type", 0));
    telemetry.autopilot_id = static_cast<std::uint8_t>(heartbeat->fields.value("autopilot", 0));
    telemetry.source_host = "127.0.0.1";
    telemetry.source_port = 5760;
    telemetry.heartbeat_received_at_ms = replay_timestamp_ms(*heartbeat, latest_capture_s, replay_now_ms);
    telemetry.observed_at_ms = replay_now_ms;
    telemetry.heartbeat_fresh = true;
    telemetry.armed_valid = true;
    telemetry.armed = (heartbeat->fields.value("base_mode", 0) & 128) != 0;

    const auto latitude_raw = position->fields.at("lat").get<std::int32_t>();
    const auto longitude_raw = position->fields.at("lon").get<std::int32_t>();
    const auto altitude_raw = position->fields.at("alt").get<std::int32_t>();
    const auto relative_altitude_raw = position->fields.at("relative_alt").get<std::int32_t>();
    telemetry.latitude_deg = static_cast<double>(latitude_raw) / 1.0e7;
    telemetry.longitude_deg = static_cast<double>(longitude_raw) / 1.0e7;
    telemetry.altitude_amsl_m = static_cast<double>(altitude_raw) / 1000.0;
    telemetry.altitude_above_home_m = static_cast<double>(relative_altitude_raw) / 1000.0;
    telemetry.velocity_north_mps = position->fields.at("vx").get<double>() / 100.0;
    telemetry.velocity_east_mps = position->fields.at("vy").get<double>() / 100.0;
    telemetry.velocity_down_mps = position->fields.at("vz").get<double>() / 100.0;
    telemetry.has_position = true;
    telemetry.has_altitude = true;
    telemetry.position_fresh = true;
    telemetry.altitude_fresh = true;
    telemetry.altitude_reference = cfr_validator::ardupilot::MavlinkAltitudeReference::AMSL;
    telemetry.position_received_at_ms = replay_timestamp_ms(*position, latest_capture_s, replay_now_ms);
    telemetry.altitude_received_at_ms = telemetry.position_received_at_ms;

    const auto compass_heading = position->fields.at("hdg").get<std::uint16_t>();
    if (compass_heading != std::numeric_limits<std::uint16_t>::max() && compass_heading < 36000U) {
        telemetry.heading_deg = static_cast<double>(compass_heading) / 100.0;
        telemetry.has_heading = true;
        telemetry.heading_fresh = true;
        telemetry.heading_reference = MavlinkHeadingReference::COMPASS;
        telemetry.heading_received_at_ms = telemetry.position_received_at_ms;
    }

    telemetry.gps_fix_type = static_cast<std::uint8_t>(gps->fields.value("fix_type", 0));
    telemetry.gps_satellites_visible = static_cast<std::uint8_t>(gps->fields.value("satellites_visible", 0));
    telemetry.gps_latitude_deg = gps->fields.at("lat").get<double>() / 1.0e7;
    telemetry.gps_longitude_deg = gps->fields.at("lon").get<double>() / 1.0e7;
    telemetry.gps_altitude_amsl_m = gps->fields.at("alt").get<double>() / 1000.0;
    telemetry.gps_received_at_ms = replay_timestamp_ms(*gps, latest_capture_s, replay_now_ms);
    telemetry.gps1_received_at_ms = telemetry.gps_received_at_ms;
    telemetry.has_gps = true;
    telemetry.gps_fresh = true;
    telemetry.gps1_fix_valid = telemetry.gps_fix_type >= 3 &&
        (*telemetry.gps_latitude_deg != 0.0 || *telemetry.gps_longitude_deg != 0.0);
    const auto gps_yaw = gps->fields.value("yaw", 0);
    telemetry.gps1_heading_valid = gps_yaw >= 1 && gps_yaw <= 36000;
    telemetry.gps1_heading_eligible = telemetry.gps1_fix_valid && telemetry.gps1_heading_valid;

    constexpr double radians_to_degrees = 180.0 / 3.14159265358979323846;
    telemetry.roll_deg = attitude->fields.at("roll").get<double>() * radians_to_degrees;
    telemetry.pitch_deg = attitude->fields.at("pitch").get<double>() * radians_to_degrees;
    telemetry.has_attitude = true;
    telemetry.attitude_fresh = true;
    telemetry.attitude_received_at_ms = replay_timestamp_ms(*attitude, latest_capture_s, replay_now_ms);

    telemetry.has_estimator_status = true;
    telemetry.estimator_status_format = cfr_validator::ardupilot::EstimatorTelemetryFormat::EKF_STATUS_REPORT;
    telemetry.estimator_status_flags = static_cast<std::uint16_t>(estimator->fields.value("flags", 0));
    telemetry.estimator_status_received_at_ms = replay_timestamp_ms(*estimator, latest_capture_s, replay_now_ms);
    telemetry.estimator_status_fresh = true;
    telemetry.estimator_status_valid = true;
    for (const auto* key : {"velocity_variance", "pos_horiz_variance", "pos_vert_variance",
                            "compass_variance", "terrain_alt_variance", "airspeed_variance"}) {
        telemetry.estimator_status_valid = telemetry.estimator_status_valid && finite_number(estimator->fields, key);
    }

    json last_observation_age_ms = json::object();
    for (const auto* type : {"GLOBAL_POSITION_INT", "GPS_RAW_INT", "ATTITUDE", "EKF_STATUS_REPORT"}) {
        const auto* message = find(type);
        last_observation_age_ms[type] = static_cast<std::uint64_t>(std::llround(
            std::max(0.0, latest_capture_s - message->receive_monotonic_s) * 1000.0));
    }

    json result{
        {"capture_records", records},
        {"capture_input_records", input_records},
        {"malformed_records_rejected", malformed_records},
        {"replay_clock", "capture-relative monotonic values rebased to this process; original capture samples were taken before blocking recv_match"},
        {"source_endpoint", "127.0.0.1:5760 (configured TCP observer endpoint; not a per-record source address)"},
        {"armed", telemetry.armed},
        {"position_available", telemetry.has_position},
        {"altitude_amsl_m", *telemetry.altitude_amsl_m},
        {"altitude_above_home_m", *telemetry.altitude_above_home_m},
        {"altitude_agl_available", telemetry.altitude_agl_m.has_value()},
        {"ned_velocity_available", telemetry.velocity_north_mps.has_value() && telemetry.velocity_east_mps.has_value() && telemetry.velocity_down_mps.has_value()},
        {"compass_heading_available", telemetry.has_heading},
        {"gps_fix_type", telemetry.gps_fix_type},
        {"gps_fix_valid", telemetry.gps1_fix_valid},
        {"gps_yaw_raw", gps_yaw},
        {"gps_true_heading_valid", telemetry.gps1_heading_eligible},
        {"attitude_representation", "ATTITUDE Euler roll/pitch radians converted to degrees; yaw not part of canonical state"},
        {"estimator_flags", telemetry.estimator_status_flags},
        {"estimator_values_valid", telemetry.estimator_status_valid},
        {"last_observation_age_at_capture_end_ms", std::move(last_observation_age_ms)},
        {"canonical_state_ready", false},
        {"commands_issued", false}
    };

    try {
        const auto canonical = cfr_validator::ardupilot::canonical_state_from_telemetry(telemetry);
        result["canonical_state_ready"] = true;
        result["canonical_state"] = canonical;
    } catch (const std::exception& error) {
        result["canonical_rejection_reason"] = error.what();
    }
    std::cout << result.dump(2) << '\n';
    return result.value("canonical_state_ready", false) ? 1 : 0;
}
