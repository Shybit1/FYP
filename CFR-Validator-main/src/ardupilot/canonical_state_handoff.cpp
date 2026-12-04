#include "cfr_validator/ardupilot/canonical_state_handoff.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <limits>
#include <optional>
#include <stdexcept>

namespace cfr_validator::ardupilot {
namespace {

using Clock = std::chrono::steady_clock;
constexpr std::uint8_t expected_arducopter_type = 2;
constexpr std::uint8_t expected_ardupilot_autopilot = 3;
constexpr std::uint64_t telemetry_freshness_limit_ms = 3000;
constexpr std::uint64_t max_snapshot_skew_ms = 1000;

std::uint64_t monotonic_ms() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            Clock::now().time_since_epoch()).count());
}

std::uint64_t epoch_ms() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

std::uint64_t source_age_ms(std::uint64_t received_at_ms, std::uint64_t sampled_at_ms) {
    if (received_at_ms == 0 || received_at_ms > sampled_at_ms) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return sampled_at_ms - received_at_ms;
}

void validate_true_heading_source(const TelemetrySnapshot& telemetry) {
    if (!telemetry.true_heading_deg ||
        !std::isfinite(*telemetry.true_heading_deg) ||
        *telemetry.true_heading_deg < 0.0 ||
        *telemetry.true_heading_deg >= 360.0 ||
        !telemetry.true_heading_fresh ||
        telemetry.true_heading_reference != MavlinkHeadingReference::TRUE_NORTH) {
        throw std::runtime_error("canonical state requires a fresh TRUE_NORTH GPS heading");
    }

    if (telemetry.true_heading_message == "GPS_RAW_INT") {
        if (!telemetry.gps1_heading_eligible ||
            telemetry.true_heading_received_at_ms != telemetry.gps1_true_heading_received_at_ms) {
            throw std::runtime_error("selected GPS1 heading identity or timestamp is invalid");
        }
    } else if (telemetry.true_heading_message == "GPS2_RAW") {
        if (!telemetry.gps2_heading_eligible ||
            telemetry.true_heading_received_at_ms != telemetry.gps2_true_heading_received_at_ms) {
            throw std::runtime_error("selected GPS2 heading identity or timestamp is invalid");
        }
    } else {
        throw std::runtime_error("canonical true-north heading provenance must be GPS_RAW_INT or GPS2_RAW yaw");
    }
}

} // namespace

nlohmann::json canonical_state_from_telemetry(const TelemetrySnapshot& telemetry) {
    const auto sampled_monotonic_ms = monotonic_ms();
    const auto sampled_epoch_ms = epoch_ms();

    if (!telemetry.vehicle_identified || telemetry.system_id != 1 ||
        telemetry.component_id != 1 ||
        telemetry.vehicle_type != expected_arducopter_type ||
        telemetry.autopilot_id != expected_ardupilot_autopilot ||
        telemetry.source_host != "127.0.0.1" ||
        telemetry.source_port == 0) {
        throw std::runtime_error("canonical state source identity is not the expected loopback ArduCopter");
    }
    validate_true_heading_source(telemetry);

    const auto field = [&](const std::string& name, std::optional<double> value,
                           std::uint64_t received_at_ms, const std::string& unit,
                           const std::string& reference, const std::string& message,
                           const std::string& source_field, bool required) {
        if (value && !std::isfinite(*value)) {
            throw std::runtime_error("canonical state contains a non-finite " + name);
        }
        const auto age_ms = source_age_ms(received_at_ms, sampled_monotonic_ms);
        const bool available = value && age_ms <= telemetry_freshness_limit_ms;
        if (required && !available) {
            throw std::runtime_error("canonical state requires fresh telemetry field " + name);
        }
        nlohmann::json record{
            {"status", available ? "AVAILABLE" : "UNAVAILABLE"},
            {"value", available ? nlohmann::json(*value) : nlohmann::json(nullptr)},
            {"unit", unit},
            {"reference", reference},
            {"source_id", std::to_string(telemetry.system_id) + ":" +
                              std::to_string(telemetry.component_id)},
            {"observed_at_epoch_ms", available
                ? nlohmann::json(sampled_epoch_ms - age_ms)
                : nlohmann::json(nullptr)},
            {"freshness_limit_ms", telemetry_freshness_limit_ms},
            {"provenance", {
                {"protocol", "MAVLink"},
                {"message", message},
                {"field", source_field}
            }}
        };
        if (available) {
            record["age_ms"] = age_ms;
        } else {
            record["reason"] = value ? "STALE_AT_SNAPSHOT"
                                     : "SOURCE_FIELD_NOT_PUBLISHED";
        }
        return record;
    };

    if (!telemetry.latitude_deg || !telemetry.longitude_deg ||
        !telemetry.altitude_amsl_m || !telemetry.velocity_north_mps ||
        !telemetry.velocity_east_mps || !telemetry.velocity_down_mps) {
        throw std::runtime_error(
            "canonical state is missing required position, altitude, or velocity telemetry");
    }

    nlohmann::json fields{
        {"latitude_deg", field("latitude_deg", telemetry.latitude_deg,
            telemetry.position_received_at_ms, "deg", "WGS84",
            "GLOBAL_POSITION_INT", "latitude_deg", true)},
        {"longitude_deg", field("longitude_deg", telemetry.longitude_deg,
            telemetry.position_received_at_ms, "deg", "WGS84",
            "GLOBAL_POSITION_INT", "longitude_deg", true)},
        {"altitude_amsl_m", field("altitude_amsl_m", telemetry.altitude_amsl_m,
            telemetry.altitude_received_at_ms, "m", "AMSL",
            "GLOBAL_POSITION_INT", "altitude_amsl_m", true)},
        {"altitude_agl_m", field("altitude_agl_m", telemetry.altitude_agl_m,
            telemetry.altitude_agl_received_at_ms, "m", "AGL",
            "ALTITUDE", "altitude_agl_m", false)},
        {"velocity_north_mps", field("velocity_north_mps", telemetry.velocity_north_mps,
            telemetry.position_received_at_ms, "m/s", "NED",
            "GLOBAL_POSITION_INT", "velocity_north_mps", true)},
        {"velocity_east_mps", field("velocity_east_mps", telemetry.velocity_east_mps,
            telemetry.position_received_at_ms, "m/s", "NED",
            "GLOBAL_POSITION_INT", "velocity_east_mps", true)},
        {"velocity_down_mps", field("velocity_down_mps", telemetry.velocity_down_mps,
            telemetry.position_received_at_ms, "m/s", "NED",
            "GLOBAL_POSITION_INT", "velocity_down_mps", true)},
        {"heading_deg_true_north", field("heading_deg_true_north",
            telemetry.true_heading_deg, telemetry.true_heading_received_at_ms,
            "deg", "TRUE_NORTH", telemetry.true_heading_message, "yaw", true)},
        {"pitch_deg", field("pitch_deg", telemetry.pitch_deg,
            telemetry.attitude_received_at_ms, "deg", "BODY_ATTITUDE",
            "ATTITUDE", "pitch_deg", false)},
        {"roll_deg", field("roll_deg", telemetry.roll_deg,
            telemetry.attitude_received_at_ms, "deg", "BODY_ATTITUDE",
            "ATTITUDE", "roll_deg", false)},
        {"airspeed_mps", field("airspeed_mps", telemetry.airspeed_mps,
            telemetry.airspeed_received_at_ms, "m/s", "AIRSPEED",
            "VFR_HUD", "airspeed_mps", false)},
        {"fuel_remaining_percent", field("fuel_remaining_percent",
            telemetry.fuel_remaining_percent, telemetry.fuel_remaining_received_at_ms,
            "%", "FUEL", "BATTERY_STATUS", "fuel_remaining_percent", false)},
        {"energy_state", field("energy_state", telemetry.energy_state,
            telemetry.energy_state_received_at_ms, "ratio", "BATTERY_ENERGY",
            "SYS_STATUS", "energy_state", false)}
    };

    std::uint64_t earliest_required_field_ms = sampled_epoch_ms;
    std::uint64_t latest_required_field_ms = 0;
    for (const auto* name : {"latitude_deg", "longitude_deg", "altitude_amsl_m",
                             "velocity_north_mps", "velocity_east_mps",
                             "velocity_down_mps", "heading_deg_true_north"}) {
        const auto observed_at =
            fields.at(name).at("observed_at_epoch_ms").get<std::uint64_t>();
        earliest_required_field_ms = std::min(earliest_required_field_ms, observed_at);
        latest_required_field_ms = std::max(latest_required_field_ms, observed_at);
    }
    if (latest_required_field_ms - earliest_required_field_ms > max_snapshot_skew_ms) {
        throw std::runtime_error("canonical state required telemetry exceeds the 1000 ms snapshot-skew limit");
    }

    const auto value_for = [&fields](const std::string& name) -> std::optional<double> {
        const auto& record = fields.at(name);
        if (record.at("status") != "AVAILABLE") return std::nullopt;
        return record.at("value").get<double>();
    };
    const auto latitude = *value_for("latitude_deg");
    const auto longitude = *value_for("longitude_deg");
    const auto altitude = *value_for("altitude_amsl_m");
    const auto north = *value_for("velocity_north_mps");
    const auto east = *value_for("velocity_east_mps");
    const auto down = *value_for("velocity_down_mps");
    const auto heading = *value_for("heading_deg_true_north");

    return {
        {"contract", "canonical_aircraft_state.v2"},
        {"planning_state", {
            {"contract", "planning_aircraft_state.v2"},
            {"source", {
                {"autopilot_id", telemetry.autopilot_id},
                {"system_id", telemetry.system_id},
                {"component_id", telemetry.component_id},
                {"vehicle_type", telemetry.vehicle_type},
                {"source_host", telemetry.source_host},
                {"source_port", telemetry.source_port}
            }},
            {"sampled_at_epoch_ms", sampled_epoch_ms},
            {"requirements", {
                "altitude_amsl_m", "heading_deg_true_north", "latitude_deg",
                "longitude_deg", "velocity_down_mps", "velocity_east_mps",
                "velocity_north_mps"
            }},
            {"max_snapshot_skew_ms", max_snapshot_skew_ms}
        }},
        {"state", {
            {"position", {
                {"latitude", latitude},
                {"longitude", longitude},
                {"altitude", altitude}
            }},
            {"velocity", {{"east", east}, {"north", north}, {"down", down}}},
            {"heading", heading},
            {"altitude_amsl", altitude},
            {"vertical_velocity", down},
            {"is_valid", true},
            {"position_valid", true},
            {"velocity_valid", true},
            {"airspeed_valid", value_for("airspeed_mps").has_value()},
            {"timestamp_ms", sampled_epoch_ms},
            {"pitch", value_for("pitch_deg")
                ? nlohmann::json(*value_for("pitch_deg")) : nlohmann::json(nullptr)},
            {"roll", value_for("roll_deg")
                ? nlohmann::json(*value_for("roll_deg")) : nlohmann::json(nullptr)},
            {"airspeed", value_for("airspeed_mps")
                ? nlohmann::json(*value_for("airspeed_mps")) : nlohmann::json(nullptr)},
            {"altitude_agl", value_for("altitude_agl_m")
                ? nlohmann::json(*value_for("altitude_agl_m")) : nlohmann::json(nullptr)},
            {"fuel_remaining_percent", value_for("fuel_remaining_percent")
                ? nlohmann::json(*value_for("fuel_remaining_percent")) : nlohmann::json(nullptr)},
            {"energy_state", value_for("energy_state")
                ? nlohmann::json(*value_for("energy_state")) : nlohmann::json(nullptr)}
        }},
        {"fields", std::move(fields)}
    };
}

CanonicalAircraftStateInput parse_canonical_state(const nlohmann::json& document) {
    const auto contract = document.value("contract", "");
    if (contract != "canonical_aircraft_state.v1" &&
        contract != "canonical_aircraft_state.v2") {
        throw std::invalid_argument("Unsupported canonical planning state contract");
    }
    const auto& state_json = document.at("state");
    CanonicalAircraftStateInput input;
    auto& value = input.state;
    const auto& position = state_json.at("position");
    const auto& velocity = state_json.at("velocity");
    value.position = {
        position.at("latitude").get<double>(),
        position.at("longitude").get<double>(),
        position.at("altitude").get<double>()
    };
    value.velocity = {
        velocity.at("east").get<double>(),
        velocity.at("north").get<double>(),
        velocity.at("down").get<double>()
    };
    value.heading = state_json.at("heading").get<double>();
    value.altitude_amsl = state_json.at("altitude_amsl").get<double>();
    value.vertical_velocity = state_json.at("vertical_velocity").get<double>();
    value.is_valid = state_json.at("is_valid").get<bool>();
    value.position_valid = state_json.at("position_valid").get<bool>();
    value.velocity_valid = state_json.at("velocity_valid").get<bool>();
    value.timestamp_ms = state_json.at("timestamp_ms").get<std::uint64_t>();
    if (contract == "canonical_aircraft_state.v1") {
        value.pitch = state_json.at("pitch").get<double>();
        value.roll = state_json.at("roll").get<double>();
        value.airspeed = state_json.at("airspeed").get<double>();
        value.altitude_agl = state_json.at("altitude_agl").get<double>();
        value.fuel_remaining_percent = state_json.at("fuel_remaining_percent").get<double>();
        value.energy_state = state_json.at("energy_state").get<double>();
        value.airspeed_valid = state_json.at("airspeed_valid").get<bool>();
    } else {
        value.canonical_v2 = true;
        const auto& planning = document.at("planning_state");
        const auto& source_identity = planning.at("source");
        if (source_identity.at("autopilot_id").get<int>() != expected_ardupilot_autopilot ||
            source_identity.at("system_id").get<int>() != 1 ||
            source_identity.at("component_id").get<int>() != 1) {
            throw std::invalid_argument("Canonical v2 source identity is not the configured SITL");
        }
        input.vehicle_type = source_identity.at("vehicle_type").get<int>();
        if (input.vehicle_type < 1 || input.vehicle_type > 255) {
            throw std::invalid_argument("Canonical v2 source vehicle type is invalid");
        }
        input.source_host = source_identity.at("source_host").get<std::string>();
        input.source_port = source_identity.at("source_port").get<int>();
        if (input.source_host != "127.0.0.1" ||
            input.source_port < 1 || input.source_port > 65535) {
            throw std::invalid_argument("Canonical v2 source endpoint is not a valid loopback peer");
        }

        const auto& fields = document.at("fields");
        const auto source_id = std::to_string(source_identity.at("system_id").get<int>()) + ":" +
                               std::to_string(source_identity.at("component_id").get<int>());
        for (auto it = fields.begin(); it != fields.end(); ++it) {
            const auto& record = it.value();
            CanonicalFieldEvidence evidence;
            const auto status = record.at("status").get<std::string>();
            if (status == "AVAILABLE") {
                evidence.availability = FieldAvailability::AVAILABLE;
                evidence.value = record.at("value").get<double>();
            } else if (status == "UNAVAILABLE") {
                evidence.availability = FieldAvailability::UNAVAILABLE;
            } else if (status == "NOT_APPLICABLE") {
                evidence.availability = FieldAvailability::NOT_APPLICABLE;
            } else {
                throw std::invalid_argument("Unknown canonical field availability: " + status);
            }
            if (!record.at("value").is_null() && status != "AVAILABLE") {
                throw std::invalid_argument("Unavailable canonical field must not carry a value");
            }
            if (record.contains("observed_at_epoch_ms") &&
                !record.at("observed_at_epoch_ms").is_null()) {
                evidence.observed_at_ms =
                    record.at("observed_at_epoch_ms").get<std::uint64_t>();
            }
            if (record.at("source_id").get<std::string>() != source_id) {
                throw std::invalid_argument("Canonical field source identity mismatch: " + it.key());
            }
            evidence.unit = record.at("unit").get<std::string>();
            evidence.reference = record.at("reference").get<std::string>();
            evidence.source_id = record.at("source_id").get<std::string>();
            evidence.freshness_limit_ms = record.at("freshness_limit_ms").get<std::uint64_t>();
            evidence.reason = record.value("reason", "");
            evidence.provenance = record.at("provenance");
            value.field_evidence.emplace(it.key(), std::move(evidence));
        }

        const auto available_value = [&](const std::string& name) -> std::optional<double> {
            const auto found = value.field_evidence.find(name);
            if (found == value.field_evidence.end() ||
                found->second.availability != FieldAvailability::AVAILABLE) {
                return std::nullopt;
            }
            return found->second.value;
        };
        value.pitch = available_value("pitch_deg");
        value.roll = available_value("roll_deg");
        value.airspeed = available_value("airspeed_mps");
        value.altitude_agl = available_value("altitude_agl_m");
        value.fuel_remaining_percent = available_value("fuel_remaining_percent");
        value.energy_state = available_value("energy_state");
        value.airspeed_valid = value.airspeed.has_value();

        const auto heading = value.field_evidence.find("heading_deg_true_north");
        if (heading == value.field_evidence.end() ||
            heading->second.availability != FieldAvailability::AVAILABLE ||
            heading->second.reference != "TRUE_NORTH" ||
            heading->second.provenance.value("protocol", "") != "MAVLink" ||
            heading->second.provenance.value("field", "") != "yaw" ||
            (heading->second.provenance.value("message", "") != "GPS_RAW_INT" &&
             heading->second.provenance.value("message", "") != "GPS2_RAW")) {
            throw std::invalid_argument(
                "Canonical true-north heading provenance must identify GPS_RAW_INT or GPS2_RAW yaw");
        }
    }
    value.validate();
    return input;
}

CanonicalAircraftStateInput read_canonical_state_file(const std::filesystem::path& path) {
    std::ifstream source(path);
    if (!source) {
        throw std::invalid_argument("Canonical planning state file could not be opened");
    }
    nlohmann::json document;
    source >> document;
    return parse_canonical_state(document);
}

} // namespace cfr_validator::ardupilot
