#include "cfr_validator/flight_controller_adapter.hpp"

#include <type_traits>

namespace cfr_validator::layer4 {

CapabilitySupport CapabilityReport::support_for(CapabilityKind kind, const std::string& value) const noexcept {
    const CapabilityDeclaration* match = nullptr;
    for (const auto& declaration : declarations) {
        if (declaration.kind != kind || declaration.value != value) continue;
        if (match) return CapabilitySupport::UNKNOWN;
        match = &declaration;
    }
    return match ? match->support : CapabilitySupport::UNKNOWN;
}

static_assert(std::is_abstract_v<IFlightControllerAdapter>);

} // namespace cfr_validator::layer4
