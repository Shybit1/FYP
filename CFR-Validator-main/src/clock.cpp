#include "cfr_validator/clock.hpp"
#include <chrono>

namespace cfr_validator {

std::uint64_t SystemClock::now_ms() const {
    auto duration = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
}

std::shared_ptr<Clock> make_system_clock() {
    return std::make_shared<SystemClock>();
}

std::shared_ptr<Clock> make_test_clock(std::uint64_t initial_ms) {
    return std::make_shared<TestClock>(initial_ms);
}

} // namespace cfr_validator
