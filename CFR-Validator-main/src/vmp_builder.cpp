#include "cfr_validator/validator.hpp"

#include <sstream>
#include <string>
#include <vector>

namespace cfr_validator {

ValidatedMissionPlan VMPBuilder::build(
    const CommandFlightRepresentation& original_cfr,
    const CommandFlightRepresentation& validated_cfr,
    const AircraftState& state,
    const std::vector<ConstraintResult>& constraint_results,
    std::uint64_t created_at_ms,
    std::uint64_t ttl_ms
) {
    ValidatedMissionPlan vmp;
    vmp.status = "VALIDATED";
    std::ostringstream oss;
    oss << "vmp-" << created_at_ms;
    vmp.vmp_id = oss.str();
    vmp.command_id = original_cfr.command_id;
    vmp.schema_version = original_cfr.schema_version;
    vmp.original_cfr = original_cfr;
    vmp.validated_cfr = validated_cfr;
    vmp.constraint_results = constraint_results;
    vmp.aircraft_state_timestamp_ms = state.timestamp_ms;
    vmp.vmp_created_at_ms = created_at_ms;
    vmp.vmp_expires_at_ms = created_at_ms + ttl_ms;
    return vmp;
}

} // namespace cfr_validator
