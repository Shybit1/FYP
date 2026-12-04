#pragma once

#include "cfr_validator/ardupilot/ardupilot_adapter.hpp"

#include <filesystem>
#include <string>

namespace cfr_validator::ardupilot {

struct CanonicalAircraftStateInput {
    AircraftState state;
    int vehicle_type = 0;
    std::string source_host;
    int source_port = 0;
};

nlohmann::json canonical_state_from_telemetry(const TelemetrySnapshot& telemetry);
CanonicalAircraftStateInput parse_canonical_state(const nlohmann::json& document);
CanonicalAircraftStateInput read_canonical_state_file(const std::filesystem::path& path);

} // namespace cfr_validator::ardupilot
