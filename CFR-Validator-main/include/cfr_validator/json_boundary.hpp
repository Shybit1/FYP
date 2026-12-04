#pragma once

#include "validator.hpp"

namespace cfr_validator {

std::variant<CommandFlightRepresentation, ValidationRejection> deserialize_canonical_cfr(const json& document);

json serialize_canonical_cfr(const CommandFlightRepresentation& cfr);

std::vector<GeographicNoFlyZone> parse_geographic_no_fly_zones(const json& document);

std::variant<ValidatedMissionPlan, ValidationRejection> validate_canonical_cfr_json(
    const json& document,
    const AircraftState& state,
    const Layer2Config& config,
    std::shared_ptr<const AircraftModel> aircraft_model,
    std::shared_ptr<const EnvironmentModel> environment,
    std::shared_ptr<Clock> clock = nullptr,
    std::shared_ptr<AuditLogger> logger = nullptr
);

} // namespace cfr_validator
