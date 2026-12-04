/**
 * @file clock.hpp
 * @brief Time interface for Layer 2 Validator
 */

#pragma once

#include <cstdint>
#include <memory>

namespace cfr_validator {

class Clock {
public:
    virtual ~Clock() = default;
    virtual std::uint64_t now_ms() const = 0;
    virtual std::uint64_t now_s() const { return now_ms() / 1000; }
};

class SystemClock final : public Clock {
public:
    std::uint64_t now_ms() const override;
};

class TestClock final : public Clock {
public:
    explicit TestClock(std::uint64_t initial_ms = 0) : current_time_ms_(initial_ms) {}
    std::uint64_t now_ms() const override { return current_time_ms_; }
    void set_time(std::uint64_t time_ms) { current_time_ms_ = time_ms; }
    void advance(std::uint64_t delta_ms) { current_time_ms_ += delta_ms; }
private:
    std::uint64_t current_time_ms_;
};

std::shared_ptr<Clock> make_system_clock();
std::shared_ptr<Clock> make_test_clock(std::uint64_t initial_ms = 0);

} // namespace cfr_validator
