/**
 * @file types.hpp
 * @brief Core type definitions and schema structures for Layer 2 Validator
 * 
 * Defines all fundamental types, enumerations, and data structures used throughout
 * the Layer 2 validation pipeline.
 */

#pragma once

#include <nlohmann/json.hpp>
#include <cstdint>
#include <string>
#include <vector>
#include <optional>
#include <stdexcept>
#include <cmath>
#include <map>
#include <utility>

using json = nlohmann::json;

namespace cfr_validator {

using Float = double;

inline bool is_finite(Float value) {
    return std::isfinite(value);
}

inline void validate_finite(Float value, const std::string& field_name) {
    if (!is_finite(value)) {
        throw std::invalid_argument(
            "Non-finite value for field: " + field_name
        );
    }
}

enum class MissionPhase {
    PREFLIGHT, TAKEOFF, CLIMB, CRUISE, DESCENT, LANDING, LOITER, EMERGENCY, UNKNOWN
};

enum class ConstraintType { HARD, SOFT };
enum class ValidationStatus { APPROVED, REJECTED, NEEDS_REFINEMENT };
enum class ConstraintStatus { PASS, FAIL, UNKNOWN };
enum class AltitudeReference { AGL, AMSL, UNKNOWN };
enum class GeofenceType { POLYGON, CORRIDOR, CIRCLE };
enum class GeofenceAction { PROHIBIT, RESTRICT, REQUIRE };
enum class RefinementStatus { SUCCESS, NO_VALID_REFINEMENT, CYCLE_DETECTED, ITERATION_LIMIT };

struct ValidationContextDescriptor {
    std::uint64_t observed_at_ms = 0;
    std::uint64_t freshness_limit_ms = 0;
    bool fresh = false;
};

struct Position {
    Float latitude, longitude, altitude;
    void validate() const;
};

struct Velocity {
    Float east, north, down;
    Float ground_speed() const { return std::sqrt(east*east + north*north); }
    Float total_speed() const { return std::sqrt(east*east + north*north + down*down); }
    void validate() const;
};

struct Point2D { Float x, y; };
struct LineSegment { Point2D start, end; };
struct Polygon { std::vector<Point2D> vertices; bool is_valid() const { return vertices.size() >= 3; } };

enum class FieldAvailability { AVAILABLE, UNAVAILABLE, NOT_APPLICABLE };

struct CanonicalFieldEvidence {
    FieldAvailability availability = FieldAvailability::UNAVAILABLE;
    std::optional<Float> value;
    std::string unit;
    std::string reference;
    std::string source_id;
    std::uint64_t observed_at_ms = 0;
    std::uint64_t freshness_limit_ms = 0;
    std::string reason;
    json provenance = json::object();
};

struct AircraftState {
    Position position;
    Velocity velocity;
    Float heading, altitude_amsl, vertical_velocity;
    std::optional<Float> pitch, roll, airspeed, altitude_agl;
    std::optional<Float> fuel_remaining_percent, energy_state;
    bool is_valid, position_valid, velocity_valid, airspeed_valid;
    std::uint64_t timestamp_ms;
    bool canonical_v2 = false;
    std::map<std::string, CanonicalFieldEvidence> field_evidence;
    void validate() const;
};

struct ConstraintSpec {
    std::string constraint_id, description;
    ConstraintType type;
    json parameters;
    void validate() const;
};

struct CommandFlightRepresentation {
    std::string schema_version, command_id, intent, layer1_notes;
    MissionPhase mission_phase;
    json parameters;
    std::vector<ConstraintSpec> constraints;
    Float confidence;
    bool clarification_needed;
    void validate() const;
};

// Geographic restrictions use AMSL metres; AGL requires a terrain model and is
// intentionally unsupported here. A zero-length altitude interval is valid.
struct GeographicNoFlyZone {
    std::string name;
    enum class Shape { CIRCLE, POLYGON } shape = Shape::CIRCLE;
    double center_latitude = 0.0, center_longitude = 0.0;
    double radius_m = 0.0;
    std::vector<std::pair<double, double>> vertices_lat_lon;
    double min_altitude_amsl_m = 0.0, max_altitude_amsl_m = 0.0;
    double margin_m = 0.0;
};

struct EnvironmentModel {
    std::vector<std::string> no_fly_zones;
    std::vector<GeographicNoFlyZone> geographic_no_fly_zones;
    bool allow_simulation = true;
    bool has_geographic_context = false;
    bool contains_no_fly_zone(const std::string& name) const;
    void validate() const;
};

struct ConstraintResult {
    std::string constraint_id, message;
    ConstraintStatus status;
    Float actual_value, limit_value, margin;
    std::uint32_t worst_time_s;
    bool passed() const { return status == ConstraintStatus::PASS; }
};

struct RefinementIteration {
    std::uint32_t iteration_number;
    json candidate_before, candidate_after;
    std::vector<ConstraintResult> violations_before, violations_after;
    std::string modification_description;
};

struct TrajectoryPoint {
    std::uint32_t time_s;
    Position position;
    std::optional<Float> altitude_agl, airspeed, fuel_remaining_percent;
    Float altitude_amsl, ground_speed, heading, vertical_velocity, load_factor;
};

struct ValidatedMissionPlan {
    std::string status = "VALIDATED";
    std::string vmp_id, command_id, schema_version;
    std::string aircraft_model_version, environment_version, config_version;
    CommandFlightRepresentation original_cfr, validated_cfr;
    std::vector<TrajectoryPoint> predicted_trajectory;
    std::vector<ConstraintResult> constraint_results;
    std::vector<RefinementIteration> refinement_history;
    std::uint64_t aircraft_state_timestamp_ms, vmp_created_at_ms, vmp_expires_at_ms;
    bool is_expired(std::uint64_t current_time_ms) const { return current_time_ms >= vmp_expires_at_ms; }
};

struct ValidationRejection {
    std::string status = "REJECTED";
    std::string command_id, reason_code, reason_text, failed_stage, audit_log_id;
    std::uint64_t rejected_at_ms;
    std::vector<ConstraintResult> violated_constraints;
    std::vector<RefinementIteration> refinement_history;
    std::uint32_t refinement_iterations_attempted;
    json failed_field, context;
};

struct AircraftModel {
    std::string model_id, model_version;
    Float stall_speed_ms, max_airspeed_ms, cruise_speed_ms;
    Float service_ceiling_ft, min_safe_altitude_ft_agl;
    Float max_positive_load_factor_g, max_negative_load_factor_g;
    Float max_climb_rate_ft_s, max_descent_rate_ft_s, max_turn_rate_deg_s, max_turn_radius_ft;
    Float fuel_capacity_liters, max_endurance_hours, fuel_consumption_lph;
    bool has_control_model, is_complete;
    void validate_for_constraints(const std::vector<ConstraintSpec>& active_constraints) const;
};

struct Layer2Config {
    Float confidence_threshold, stall_speed_margin_factor, minimum_safe_altitude_ft_agl, max_positive_load_factor_g;
    std::uint32_t max_state_age_ms, simulation_horizon_s, simulation_step_s;
    std::uint32_t max_refinement_iterations, vmp_ttl_s;
    void validate() const;
};

} // namespace cfr_validator
