#pragma once

#include "clock.hpp"
#include "types.hpp"

#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>
#include <map>
#include <cstdint>

namespace cfr_validator {

class AuditLogger;

enum class AltitudeReferenceFrame { INVALID, AGL, AMSL };

struct HorizontalPosition {
    double latitude = 0.0;
    double longitude = 0.0;
};

struct ReferencedPosition {
    double latitude = 0.0;
    double longitude = 0.0;
    double altitude = 0.0;
    AltitudeReferenceFrame altitude_reference = AltitudeReferenceFrame::INVALID;
};

struct FixedLocalNedFrame {
    // WGS84 local tangent NED basis, fixed at the first TCS horizontal point.
    std::string identifier = "WGS84_LOCAL_NED_FIXED";
    double origin_latitude = 0.0;
    double origin_longitude = 0.0;
};

enum class GenerationStatus { GENERATED, GENERATION_FAILED };

inline constexpr std::uint32_t MAX_TRAJECTORY_HORIZON_S = 300;

struct Layer3Config {
    std::uint32_t max_trajectory_horizon_s = MAX_TRAJECTORY_HORIZON_S;
    std::uint32_t trajectory_step_s = 1;
    double max_climb_rate_ms = 5.0;
    double max_descent_rate_ms = 5.0;
    double default_cruise_speed_ms = 10.0;
    void validate() const;
};

struct TargetResolutionContext {
    std::optional<ReferencedPosition> home;
    std::optional<ReferencedPosition> base;
    std::optional<ReferencedPosition> rally;
    std::optional<ReferencedPosition> landing;
    std::map<std::string, ReferencedPosition> named_targets;

    std::optional<ReferencedPosition> resolve_target(const std::string& kind, const std::string& name) const {
        const std::string normalized_kind = kind;
        const std::string normalized_name = name;
        if (normalized_kind == "HOME" && home) return home;
        if (normalized_kind == "BASE" && base) return base;
        if (normalized_kind == "RALLY" && rally) return rally;
        if (normalized_kind == "LANDING" && landing) return landing;
        if (named_targets.count(normalized_kind + ":" + normalized_name)) return named_targets.at(normalized_kind + ":" + normalized_name);
        if (named_targets.count(normalized_name)) return named_targets.at(normalized_name);
        return std::nullopt;
    }
};

struct L3TargetRef {
    std::string kind;
    std::string name;
    std::optional<ReferencedPosition> geometry;
};

struct L3Constraint {
    std::string constraint_id;
    std::string kind;
    std::string op;
    json operand = json::object();
};

struct L3Mission {
    std::string command_id;
    std::string schema_version;
    std::string intent;
    json mission_parameters = json::object();
    std::vector<L3TargetRef> resolved_targets;
    std::vector<L3Constraint> constraints;
    std::uint64_t valid_until_ms = 0;
};

struct TrajectoryCommandSequence;

struct GenerationFailure {
    std::string command_id;
    std::string reason_code;
    std::string failed_stage;
    std::string reason_text;
};

class L2ToL3Adapter {
public:
    static std::variant<L3Mission, GenerationFailure> adapt(
        const ValidatedMissionPlan& vmp,
        const TargetResolutionContext& targets
    );
};

struct TrajectoryPointCommand {
    // v2.0 uses horizontal position only, referenced metres for altitude, and
    // fixed-frame ENDown m/s. Heading is absolute vehicle yaw clockwise from
    // true north in [0, 360); current intents preserve initial yaw.
    HorizontalPosition position{};
    double altitude = 0.0;
    AltitudeReferenceFrame altitude_reference = AltitudeReferenceFrame::INVALID;
    Velocity velocity{};
    double heading = 0.0;
    std::int64_t time_from_start_s = 0;
};

struct TrajectoryCommandSequence {
    // generated_at_ms and valid_until_ms are Unix epoch milliseconds.
    std::string contract_version = "2.0";
    std::string command_id;
    std::string sequence_id;
    std::uint64_t generated_at_ms = 0;
    std::uint64_t valid_until_ms = 0;
    std::string intent;
    json parameters;
    FixedLocalNedFrame velocity_frame;
    std::vector<ConstraintSpec> constraints;
    GenerationStatus generation_status = GenerationStatus::GENERATED;
    std::vector<TrajectoryPointCommand> points;

    void validate(std::uint64_t current_time_ms) const;
};

using GenerationResult = std::variant<TrajectoryCommandSequence, GenerationFailure>;

struct FlightControllerCapabilities;
struct ExecutionResult;

class TrajectoryGenerator {
public:
    TrajectoryGenerator(
        Layer3Config config,
        std::shared_ptr<const EnvironmentModel> environment,
        std::shared_ptr<Clock> clock = nullptr,
        std::shared_ptr<AuditLogger> logger = nullptr
    );

    GenerationResult generate(
        const ValidatedMissionPlan& vmp,
        const AircraftState& state,
        const TargetResolutionContext& targets = {}
    ) const;

    static std::variant<L3Mission, GenerationFailure> adapt_vmp_to_l3(
        const ValidatedMissionPlan& vmp,
        const TargetResolutionContext& targets
    ) {
        return L2ToL3Adapter::adapt(vmp, targets);
    }

private:
    Layer3Config config_;
    std::shared_ptr<const EnvironmentModel> environment_;
    std::shared_ptr<Clock> clock_;
    std::shared_ptr<AuditLogger> logger_;

    GenerationResult failure(
        const std::string& command_id,
        const std::string& reason_code,
        const std::string& failed_stage,
        const std::string& reason_text
    ) const;
};

class FlightControllerAdapter {
public:
    virtual ~FlightControllerAdapter() = default;
    virtual ExecutionResult submit(const TrajectoryCommandSequence& sequence, std::uint64_t current_time_ms) = 0;
    virtual const FlightControllerCapabilities& capabilities() const = 0;
};

enum class ExecutionState {
    RECEIVED,
    VALIDATED,
    DISPATCHED,
    ACKNOWLEDGED,
    EXECUTING,
    COMPLETED,
    REJECTED,
    FAILED,
    ABORTED,
    TIMEOUT
};

enum class ContractErrorCategory {
    NONE,
    INVALID_CONTRACT,
    UNSUPPORTED_VERSION,
    INVALID_TRAJECTORY,
    EXPIRED_COMMAND,
    UNSUPPORTED_INTENT,
    UNSUPPORTED_CAPABILITY,
    INVALID_COORDINATE,
    INVALID_UNIT,
    INVALID_PARAMETER,
    COMMUNICATION_FAILURE,
    EXECUTION_TIMEOUT,
    CONTROLLER_REJECTION,
    CONTROLLER_FAILURE,
    TELEMETRY_FAILURE
};

struct FlightControllerCapabilities {
    std::vector<std::string> supported_intents;
    std::vector<AltitudeReferenceFrame> supported_altitude_references;
    std::vector<std::string> supported_velocity_frames;
};

struct ExecutionResult {
    std::string command_id;
    std::string sequence_id;
    ExecutionState state = ExecutionState::REJECTED;
    std::uint64_t timestamp_ms = 0;
    ContractErrorCategory error = ContractErrorCategory::NONE;
    std::string reason;
    std::vector<ExecutionState> state_history;
};

class MockFlightControllerAdapter final : public FlightControllerAdapter {
public:
    explicit MockFlightControllerAdapter(FlightControllerCapabilities capabilities);

    ExecutionResult submit(const TrajectoryCommandSequence& sequence, std::uint64_t current_time_ms) override;
    const FlightControllerCapabilities& capabilities() const override;

private:
    FlightControllerCapabilities capabilities_;
};

} // namespace cfr_validator
