#include "cfr_validator/validator.hpp"

#include <string>
#include <vector>

namespace cfr_validator {

bool constraints_equivalent(
    const std::vector<ConstraintSpec>& lhs,
    const std::vector<ConstraintSpec>& rhs
) {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        if (lhs[i].constraint_id != rhs[i].constraint_id ||
            lhs[i].description != rhs[i].description ||
            lhs[i].type != rhs[i].type ||
            lhs[i].parameters != rhs[i].parameters) {
            return false;
        }
    }
    return true;
}

bool RefinementEngine::semantically_equivalent(
    const CommandFlightRepresentation& original,
    const CommandFlightRepresentation& candidate
) {
    return original.command_id == candidate.command_id &&
           original.intent == candidate.intent &&
           original.parameters == candidate.parameters &&
           constraints_equivalent(original.constraints, candidate.constraints) &&
           original.mission_phase == candidate.mission_phase &&
           original.schema_version == candidate.schema_version;
}

std::optional<CommandFlightRepresentation> RefinementEngine::refine(
    const CommandFlightRepresentation& original,
    const AircraftState& state,
    std::uint32_t max_iterations
) {
    (void)state;
    if (max_iterations == 0) {
        return std::nullopt;
    }

    CommandFlightRepresentation refined = original;
    for (std::uint32_t i = 0; i < max_iterations; ++i) {
        if (semantically_equivalent(original, refined)) {
            return refined;
        }
        if (refined.command_id != original.command_id ||
            refined.intent != original.intent ||
            refined.parameters != original.parameters ||
            !constraints_equivalent(refined.constraints, original.constraints)) {
            return std::nullopt;
        }
        break;
    }

    return refined;
}

} // namespace cfr_validator
