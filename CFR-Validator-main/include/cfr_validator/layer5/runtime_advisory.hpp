#pragma once

#include "cfr_validator/layer5/fault_recovery.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace cfr_validator::layer5 {

template <typename Assessment>
nlohmann::json run_advisory_safely(Assessment&& assessment) {
    try {
        return std::forward<Assessment>(assessment)();
    } catch (const std::exception& error) {
        return {
            {"schema", "layer5_advisory_assessment.v1"},
            {"status", "ERROR"},
            {"reason", std::string("Layer 5 advisory assessment failed: ") + error.what()}
        };
    } catch (...) {
        return {
            {"schema", "layer5_advisory_assessment.v1"},
            {"status", "ERROR"},
            {"reason", "Layer 5 advisory assessment failed with a non-standard exception"}
        };
    }
}

class FaultHistoryStorage {
public:
    virtual ~FaultHistoryStorage() = default;
    virtual void append(nlohmann::json record) = 0;
    virtual nlohmann::json snapshot() const = 0;
};

class BoundedInProcessFaultHistory final : public FaultHistoryStorage {
public:
    static constexpr std::size_t capacity = 256;

    void append(nlohmann::json record) override;
    nlohmann::json snapshot() const override;

private:
    std::deque<nlohmann::json> records_;
    std::uint64_t dropped_records_ = 0;
};

class RuntimeAdvisoryAdapter {
public:
    explicit RuntimeAdvisoryAdapter(
        std::unique_ptr<FaultHistoryStorage> history_storage = {}
    );

    nlohmann::json assess(
        const AircraftState& state,
        const nlohmann::json& canonical_document,
        std::uint64_t now_ms
    );

    nlohmann::json history() const;

private:
    FaultRecoveryMonitor monitor_;
    std::unique_ptr<FaultHistoryStorage> history_;
    std::uint64_t next_record_sequence_ = 1;
    std::optional<std::uint64_t> last_assessment_timestamp_ms_;
};

} // namespace cfr_validator::layer5
