#include "cfr_validator/json_boundary.hpp"

#include <algorithm>
#include <set>

namespace cfr_validator {
namespace {

ValidationRejection reject(const std::string& code, const std::string& text, const std::string& command_id = "") {
    ValidationRejection value;
    value.reason_code = code;
    value.reason_text = text;
    value.failed_stage = "schema_validation";
    value.command_id = command_id;
    return value;
}

void require_keys(const json& object, const std::set<std::string>& required, const std::set<std::string>& allowed) {
    if (!object.is_object()) throw std::invalid_argument("Expected JSON object");
    for (const auto& key : required) if (!object.contains(key)) throw std::invalid_argument("Missing required field: " + key);
    for (const auto& item : object.items()) if (!allowed.contains(item.key())) throw std::invalid_argument("Unknown field: " + item.key());
}

void validate_quantity(const json& value, const std::set<std::string>& units, const std::string& field) {
    require_keys(value, {"value", "unit"}, {"value", "unit"});
    if (!value["value"].is_number() || !std::isfinite(value["value"].get<double>())) throw std::invalid_argument("Invalid numeric quantity: " + field);
    if (!value["unit"].is_string() || !units.contains(value["unit"].get<std::string>())) throw std::invalid_argument("Invalid unit for " + field);
}

void validate_altitude(const json& value, const std::string& field) {
    require_keys(value, {"value", "unit", "reference_frame"}, {"value", "unit", "reference_frame"});
    if (!value["value"].is_number() || !std::isfinite(value["value"].get<double>())) throw std::invalid_argument("Invalid numeric quantity: " + field);
    if (!value["unit"].is_string() || (value["unit"] != "METERS" && value["unit"] != "FEET")) throw std::invalid_argument("Invalid altitude unit");
    if (!value["reference_frame"].is_string() || (value["reference_frame"] != "AGL" && value["reference_frame"] != "AMSL")) throw std::invalid_argument("Invalid altitude reference frame");
}

} // namespace

std::variant<CommandFlightRepresentation, ValidationRejection> deserialize_canonical_cfr(const json& document) {
    std::string command_id;
    try {
        require_keys(document, {"schema_version", "command_id", "intent", "parameters", "constraints"}, {"schema_version", "command_id", "intent", "parameters", "constraints"});
        command_id = document["command_id"].is_string() ? document["command_id"].get<std::string>() : "";
        if (document["schema_version"] != "1.0") throw std::invalid_argument("Unsupported CFR schema version");
        if (command_id.empty() || !document["intent"].is_string()) throw std::invalid_argument("Invalid command identity");
        const std::string intent = document["intent"].get<std::string>();
        const std::set<std::string> intents{"ALTITUDE_CHANGE", "WAYPOINT_NAVIGATION", "FORMATION_CHANGE", "HOLD_LOITER", "ABORT_RTL"};
        if (!intents.contains(intent)) throw std::invalid_argument("Unsupported CFR intent");
        const auto& parameters = document["parameters"];
        if (!parameters.is_object()) throw std::invalid_argument("CFR parameters must be an object");

        if (intent == "ALTITUDE_CHANGE") {
            require_keys(parameters, {"direction", "target_altitude"}, {"direction", "target_altitude"});
            if (parameters["direction"] != "UP" && parameters["direction"] != "DOWN") throw std::invalid_argument("Invalid altitude direction");
            validate_altitude(parameters["target_altitude"], "target_altitude");
        } else if (intent == "WAYPOINT_NAVIGATION") {
            require_keys(parameters, {"target"}, {"target"});
            require_keys(parameters["target"], {"kind", "name"}, {"kind", "name"});
            const std::set<std::string> kinds{"WAYPOINT", "SECTOR", "ZONE", "POINT", "HOME", "BASE", "RALLY", "LANDING"};
            if (!kinds.contains(parameters["target"]["kind"].get<std::string>()) || !parameters["target"]["name"].is_string() || parameters["target"]["name"].get<std::string>().empty()) throw std::invalid_argument("Invalid navigation target");
        } else if (intent == "FORMATION_CHANGE") {
            require_keys(parameters, {"formation"}, {"formation"});
            require_keys(parameters["formation"], {"type"}, {"type"});
            if (!parameters["formation"]["type"].is_string() || parameters["formation"]["type"].get<std::string>().empty()) throw std::invalid_argument("Invalid formation type");
        } else if (intent == "HOLD_LOITER") {
            require_keys(parameters, {"mode", "hold_position", "duration"}, {"mode", "hold_position", "duration", "altitude"});
            if (parameters["mode"] != "HOLD" && parameters["mode"] != "LOITER") throw std::invalid_argument("Invalid hold mode");
            if (parameters["hold_position"] != true) throw std::invalid_argument("hold_position must be true");
            validate_quantity(parameters["duration"], {"SECONDS", "MINUTES", "HOURS"}, "duration");
            if (parameters["duration"]["value"].get<double>() <= 0.0) throw std::invalid_argument("Hold duration must be positive");
            if (parameters.contains("altitude")) validate_altitude(parameters["altitude"], "altitude");
        } else {
            require_keys(parameters, {"action"}, {"action"});
            if (parameters["action"] != "RTL") throw std::invalid_argument("ABORT_RTL action must be RTL");
        }

        std::vector<ConstraintSpec> constraints;
        for (const auto& item : document["constraints"]) {
            require_keys(item, {"constraint_id", "kind", "operator", "operand"}, {"constraint_id", "kind", "operator", "operand"});
            const std::string kind = item["kind"].get<std::string>();
            const std::string operator_name = item["operator"].get<std::string>();
            const std::set<std::string> kinds{"MAX_SPEED", "MIN_SPEED", "MAX_ALTITUDE", "MIN_ALTITUDE", "NO_FLY_ZONE"};
            if (!kinds.contains(kind)) throw std::invalid_argument("Unsupported constraint kind");
            const bool speed = kind == "MAX_SPEED" || kind == "MIN_SPEED";
            const bool altitude = kind == "MAX_ALTITUDE" || kind == "MIN_ALTITUDE";
            const std::string expected = kind == "MAX_SPEED" || kind == "MAX_ALTITUDE" ? "LE" : kind == "MIN_SPEED" || kind == "MIN_ALTITUDE" ? "GE" : "EXCLUDES";
            if (operator_name != expected) throw std::invalid_argument("Invalid constraint operator");
            if (speed) validate_quantity(item["operand"], {"KMH", "MPH", "MPS", "KNOTS"}, "constraint operand");
            if (altitude) validate_altitude(item["operand"], "constraint operand");
            if (kind == "NO_FLY_ZONE") {
                require_keys(item["operand"], {"kind", "name"}, {"kind", "name"});
                if (item["operand"]["kind"] != "ZONE" || !item["operand"]["name"].is_string()) throw std::invalid_argument("Invalid no-fly zone operand");
            }
            ConstraintSpec spec;
            spec.constraint_id = item["constraint_id"].get<std::string>();
            spec.description = kind;
            spec.type = ConstraintType::HARD;
            spec.parameters = { {"kind", kind}, {"operator", operator_name}, {"operand", item["operand"]} };
            constraints.push_back(spec);
        }

        CommandFlightRepresentation cfr;
        cfr.schema_version = "1.0";
        cfr.command_id = command_id;
        cfr.intent = intent;
        cfr.parameters = parameters;
        cfr.constraints = constraints;
        cfr.confidence = 1.0;
        cfr.clarification_needed = false;
        return cfr;
    } catch (const std::exception& exception) {
        return reject("SCHEMA_FAILURE", exception.what(), command_id);
    }
}

json serialize_canonical_cfr(const CommandFlightRepresentation& cfr) {
    json document = {
        {"schema_version", "1.0"},
        {"command_id", cfr.command_id},
        {"intent", cfr.intent},
        {"parameters", cfr.parameters},
        {"constraints", json::array()}
    };
    for (const auto& constraint : cfr.constraints) {
        const auto& parameters = constraint.parameters;
        const std::string kind = parameters.at("kind").get<std::string>();
        json operand = parameters.at("operand");
        document["constraints"].push_back({
            {"constraint_id", constraint.constraint_id},
            {"kind", kind},
            {"operator", parameters.at("operator")},
            {"operand", operand}
        });
    }
    return document;
}

std::vector<GeographicNoFlyZone> parse_geographic_no_fly_zones(const json& document) {
    require_keys(document, {"geographic_no_fly_zones"}, {"geographic_no_fly_zones"});
    const auto& zones = document.at("geographic_no_fly_zones");
    if (!zones.is_array()) throw std::invalid_argument("geographic_no_fly_zones must be an array");

    std::vector<GeographicNoFlyZone> result;
    std::set<std::string> names;
    for (const auto& item : zones) {
        require_keys(item,
            {"name", "shape", "coordinate_reference", "min_altitude_amsl_m",
             "max_altitude_amsl_m", "margin_m"},
            {"name", "shape", "coordinate_reference", "min_altitude_amsl_m",
             "max_altitude_amsl_m", "margin_m", "center_latitude_deg",
             "center_longitude_deg", "radius_m", "vertices_lat_lon_deg"});
        if (!item["name"].is_string() || item["name"].get<std::string>().empty() ||
            !names.insert(item["name"].get<std::string>()).second) {
            throw std::invalid_argument("Geographic zone names must be nonempty and unique");
        }
        if (item["coordinate_reference"] != "WGS84") {
            throw std::invalid_argument("Unsupported geographic zone coordinate_reference; expected WGS84");
        }
        const auto finite_number = [](const json& value, const std::string& field) {
            if (!value.is_number() || !std::isfinite(value.get<double>())) {
                throw std::invalid_argument("Invalid finite numeric value for geographic zone " + field);
            }
            return value.get<double>();
        };
        GeographicNoFlyZone zone;
        zone.name = item["name"].get<std::string>();
        const auto shape = item["shape"].get<std::string>();
        if (shape == "CIRCLE") {
            require_keys(item,
                {"name", "shape", "coordinate_reference", "min_altitude_amsl_m",
                 "max_altitude_amsl_m", "margin_m", "center_latitude_deg",
                 "center_longitude_deg", "radius_m"},
                {"name", "shape", "coordinate_reference", "min_altitude_amsl_m",
                 "max_altitude_amsl_m", "margin_m", "center_latitude_deg",
                 "center_longitude_deg", "radius_m"});
            zone.shape = GeographicNoFlyZone::Shape::CIRCLE;
            zone.center_latitude = finite_number(item["center_latitude_deg"], "center_latitude_deg");
            zone.center_longitude = finite_number(item["center_longitude_deg"], "center_longitude_deg");
            zone.radius_m = finite_number(item["radius_m"], "radius_m");
            if (zone.center_latitude < -90.0 || zone.center_latitude > 90.0 ||
                zone.center_longitude < -180.0 || zone.center_longitude > 180.0 ||
                zone.radius_m < 0.0) {
                throw std::invalid_argument("Geographic circle coordinates or radius are out of range");
            }
        } else if (shape == "POLYGON") {
            require_keys(item,
                {"name", "shape", "coordinate_reference", "min_altitude_amsl_m",
                 "max_altitude_amsl_m", "margin_m", "vertices_lat_lon_deg"},
                {"name", "shape", "coordinate_reference", "min_altitude_amsl_m",
                 "max_altitude_amsl_m", "margin_m", "vertices_lat_lon_deg"});
            if (!item["vertices_lat_lon_deg"].is_array() ||
                item["vertices_lat_lon_deg"].size() < 3) {
                throw std::invalid_argument("Geographic polygon requires at least three [latitude, longitude] vertices");
            }
            zone.shape = GeographicNoFlyZone::Shape::POLYGON;
            for (const auto& vertex : item["vertices_lat_lon_deg"]) {
                if (!vertex.is_array() || vertex.size() != 2) {
                    throw std::invalid_argument("Geographic polygon vertices must be [latitude, longitude]");
                }
                const double latitude = finite_number(vertex[0], "vertex latitude");
                const double longitude = finite_number(vertex[1], "vertex longitude");
                if (latitude < -90.0 || latitude > 90.0 ||
                    longitude < -180.0 || longitude > 180.0) {
                    throw std::invalid_argument("Geographic polygon vertex is out of range");
                }
                zone.vertices_lat_lon.emplace_back(latitude, longitude);
            }
        } else {
            throw std::invalid_argument("Unsupported geographic zone shape; expected CIRCLE or POLYGON");
        }
        zone.min_altitude_amsl_m = finite_number(item["min_altitude_amsl_m"], "min_altitude_amsl_m");
        zone.max_altitude_amsl_m = finite_number(item["max_altitude_amsl_m"], "max_altitude_amsl_m");
        zone.margin_m = finite_number(item["margin_m"], "margin_m");
        if (zone.min_altitude_amsl_m > zone.max_altitude_amsl_m || zone.margin_m < 0.0) {
            throw std::invalid_argument("Geographic zone altitude bounds or margin are invalid");
        }
        result.push_back(std::move(zone));
    }
    return result;
}

std::variant<ValidatedMissionPlan, ValidationRejection> validate_canonical_cfr_json(
    const json& document,
    const AircraftState& state,
    const Layer2Config& config,
    std::shared_ptr<const AircraftModel> aircraft_model,
    std::shared_ptr<const EnvironmentModel> environment,
    std::shared_ptr<Clock> clock,
    std::shared_ptr<AuditLogger> logger
) {
    auto parsed = deserialize_canonical_cfr(document);
    if (std::holds_alternative<ValidationRejection>(parsed)) return std::get<ValidationRejection>(parsed);
    return CFRValidator(config, std::move(aircraft_model), std::move(environment), std::move(clock), std::move(logger)).validate(std::get<CommandFlightRepresentation>(parsed), state);
}

} // namespace cfr_validator
