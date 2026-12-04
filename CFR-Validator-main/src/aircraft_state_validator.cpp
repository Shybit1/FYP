#include "cfr_validator/validator.hpp"

#include <limits>
#include <string>

namespace cfr_validator {

AircraftStateValidator::ValidationOutcome AircraftStateValidator::validate(const AircraftState& state) {
    ValidationOutcome outcome;
    outcome.ok = true;

    if (!state.is_valid) {
        outcome.ok = false;
        outcome.reason = "Aircraft state marked invalid";
        return outcome;
    }

    try {
        state.validate();
    } catch (const std::exception& ex) {
        outcome.ok = false;
        outcome.reason = ex.what();
        return outcome;
    }

    if (!state.position_valid && state.velocity_valid) {
        outcome.ok = false;
        outcome.reason = "Position and velocity validity flags are inconsistent";
        return outcome;
    }

    if (state.airspeed_valid && (!state.airspeed || *state.airspeed < 0.0)) {
        outcome.ok = false;
        outcome.reason = "Airspeed cannot be negative";
        return outcome;
    }

    if ((state.altitude_agl && !std::isfinite(*state.altitude_agl)) ||
        !std::isfinite(state.altitude_amsl)) {
        outcome.ok = false;
        outcome.reason = "Altitude values must be finite";
        return outcome;
    }

    return outcome;
}

} // namespace cfr_validator
