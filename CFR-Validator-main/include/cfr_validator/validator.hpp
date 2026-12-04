/**
 * @file validator.hpp
 * @brief Main CFR validation orchestrator (Layer 2)
 */

#pragma once

#include "types.hpp"
#include "clock.hpp"
#include <memory>
#include <variant>
#include <optional>
#include <nlohmann/json.hpp>

namespace cfr_validator {

class AircraftStateValidator {
public:
    struct ValidationOutcome {
        bool ok = false;
        std::string reason;
    };

    static ValidationOutcome validate(const AircraftState& state);
};

class Simulator {
public:
    static std::pair<bool, std::string> check_feasibility(
        const CommandFlightRepresentation& cfr,
        const AircraftState& state,
        const AircraftModel& model
    );
    static std::vector<TrajectoryPoint> simulate(
        const CommandFlightRepresentation& cfr,
        const AircraftState& state,
        const AircraftModel& model,
        std::uint32_t horizon_s,
        std::uint32_t step_s
    );
};

class ConstraintEngine {
public:
    static ConstraintResult evaluate(
        const ConstraintSpec& spec,
        const AircraftState& state,
        const CommandFlightRepresentation& cfr,
        const EnvironmentModel* environment = nullptr
    );
};

class RefinementEngine {
public:
    static bool semantically_equivalent(
        const CommandFlightRepresentation& original,
        const CommandFlightRepresentation& candidate
    );
    static std::optional<CommandFlightRepresentation> refine(
        const CommandFlightRepresentation& original,
        const AircraftState& state,
        std::uint32_t max_iterations
    );
};

class VMPBuilder {
public:
    static ValidatedMissionPlan build(
        const CommandFlightRepresentation& original_cfr,
        const CommandFlightRepresentation& validated_cfr,
        const AircraftState& state,
        const std::vector<ConstraintResult>& constraint_results,
        std::uint64_t created_at_ms,
        std::uint64_t ttl_ms
    );
};

class AuditLogger {
public:
    struct Entry {
        std::uint64_t timestamp_ms = 0;
        std::string command_id;
        std::string result;
        std::string reason_code;
        std::string failed_stage;
    };

    void record(
        std::uint64_t timestamp_ms,
        const std::string& command_id,
        const std::string& result,
        const std::string& reason_code,
        const std::string& failed_stage
    );

    const std::vector<Entry>& entries() const;

private:
    std::vector<Entry> entries_;
};

struct EnvironmentModel;

/**
 * @brief Main CFR Validator - orchestrates full validation pipeline
 * 
 * Invariant: No VMP is emitted unless candidate has passed EVERY mandatory check.
 * Thread-safe: Each validation request is independently executable.
 */
class CFRValidator {
public:
    CFRValidator(
        const Layer2Config& config,
        std::shared_ptr<const AircraftModel> aircraft_model,
        std::shared_ptr<const EnvironmentModel> env_model,
        std::shared_ptr<Clock> clock = nullptr,
        std::shared_ptr<AuditLogger> logger = nullptr
    );
    
    ~CFRValidator();
    
    /**
     * @brief Validate a Command Flight Representation
     * 
     * Pipeline:
     * 1. CFR schema validation
     * 2. Confidence gate
     * 3. Semantic completeness
     * 4. Aircraft state validation & freshness
     * 5. Aircraft model validation
     * 6. Environment validation
     * 7. Fast-forward simulation
     * 8. Constraint evaluation
     * 9. Iterative refinement (if needed)
     * 10. Final validation
     * 11. VMP or rejection production
     * 
     * @return Variant<ValidatedMissionPlan | ValidationRejection>
     */
    std::variant<ValidatedMissionPlan, ValidationRejection> validate(
        const CommandFlightRepresentation& cfr,
        const AircraftState& state
    );

    std::variant<ValidatedMissionPlan, ValidationRejection> validate_json(
        const json& document,
        const AircraftState& state
    );
    
private:
    Layer2Config config_;
    std::shared_ptr<const AircraftModel> aircraft_model_;
    std::shared_ptr<const EnvironmentModel> env_model_;
    std::shared_ptr<Clock> clock_;
    std::shared_ptr<AuditLogger> logger_;
    
    std::unique_ptr<AircraftStateValidator> state_validator_;
    std::unique_ptr<Simulator> simulator_;
    std::unique_ptr<ConstraintEngine> constraint_engine_;
    std::unique_ptr<RefinementEngine> refinement_engine_;
    std::unique_ptr<VMPBuilder> vmp_builder_;
    
    struct ValidationContext {
        CommandFlightRepresentation cfr;
        CommandFlightRepresentation refined_cfr;
        AircraftState state;
        std::vector<ConstraintResult> constraint_results;
        std::vector<RefinementIteration> refinement_history;
        std::vector<TrajectoryPoint> predicted_trajectory;
        std::uint64_t validation_start_time_ms;
    };
    
    // Validation pipeline stages
    std::optional<ValidationRejection> validate_cfr_schema(const CommandFlightRepresentation& cfr);
    std::optional<ValidationRejection> validate_confidence_gate(const CommandFlightRepresentation& cfr);
    std::optional<ValidationRejection> validate_semantic_completeness(const CommandFlightRepresentation& cfr);
    std::optional<ValidationRejection> validate_aircraft_state(const AircraftState& state);
    std::optional<ValidationRejection> validate_state_freshness(const AircraftState& state);
    std::optional<ValidationRejection> validate_aircraft_model(const CommandFlightRepresentation& cfr);
    std::optional<ValidationRejection> validate_environment(const CommandFlightRepresentation& cfr);
    
    std::optional<ValidationRejection> run_simulation_and_constraints(ValidationContext& context);
    std::optional<ValidationRejection> run_refinement_loop(ValidationContext& context);
    std::optional<ValidationRejection> final_validation(const ValidationContext& context);
    
    void log_validation_start(const CommandFlightRepresentation& cfr);
    void log_validation_decision(const ValidationContext& context, const ValidatedMissionPlan* vmp, const ValidationRejection* rejection);
};

} // namespace cfr_validator
