#include "cfr_validator/geographic_no_fly.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace cfr_validator;
using SteadyClock = std::chrono::steady_clock;

struct Workload {
    std::string name;
    std::size_t zones;
    std::size_t polygon_vertices;
    std::size_t trajectory_segments;
};

std::pair<double, double> offset_coordinate(double east_m, double north_m) {
    constexpr double radius_m = 6371008.8;
    constexpr double radians = 3.14159265358979323846 / 180.0;
    constexpr double origin_lat = 37.0;
    const double latitude = origin_lat + north_m / (radius_m * radians);
    const double longitude = -122.0 + east_m /
        (radius_m * std::cos(origin_lat * radians) * radians);
    return {latitude, longitude};
}

std::vector<TrajectoryPointCommand> make_trajectory(std::size_t segments) {
    std::vector<TrajectoryPointCommand> points;
    points.reserve(segments + 1);
    for (std::size_t i = 0; i <= segments; ++i) {
        const double east = -100.0 + 200.0 * static_cast<double>(i) /
            static_cast<double>(segments);
        const auto [latitude, longitude] = offset_coordinate(east, 0.0);
        TrajectoryPointCommand point;
        point.position = {latitude, longitude};
        point.altitude = 150.0;
        point.altitude_reference = AltitudeReferenceFrame::AMSL;
        points.push_back(point);
    }
    return points;
}

std::vector<GeographicNoFlyZone> make_zones(
    std::size_t count,
    std::size_t polygon_vertices
) {
    std::vector<GeographicNoFlyZone> zones;
    zones.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        GeographicNoFlyZone zone;
        zone.name = "benchmark-" + std::to_string(i);
        zone.min_altitude_amsl_m = 100.0;
        zone.max_altitude_amsl_m = 200.0;
        const double east = count == 1 ? 0.0 :
            -80.0 + 160.0 * static_cast<double>(i) /
                static_cast<double>(count - 1);
        const auto [latitude, longitude] = offset_coordinate(east, 0.0);
        if (polygon_vertices == 0) {
            zone.shape = GeographicNoFlyZone::Shape::CIRCLE;
            zone.center_latitude = latitude;
            zone.center_longitude = longitude;
            zone.radius_m = 2.0;
        } else {
            zone.shape = GeographicNoFlyZone::Shape::POLYGON;
            for (std::size_t vertex = 0; vertex < polygon_vertices; ++vertex) {
                const double angle = 2.0 * 3.14159265358979323846 *
                    static_cast<double>(vertex) / static_cast<double>(polygon_vertices);
                zone.vertices_lat_lon.push_back(offset_coordinate(
                    east + 10.0 * std::cos(angle), 10.0 * std::sin(angle)));
            }
        }
        zones.push_back(std::move(zone));
    }
    return zones;
}

} // namespace

int main(int argc, char** argv) {
    std::size_t samples = 200;
    if (argc > 1) samples = static_cast<std::size_t>(std::stoul(argv[1]));
    if (samples == 0) {
        std::cerr << "sample count must be positive\n";
        return 2;
    }
    const std::vector<Workload> workloads{
        {"one_circle", 1, 0, 1},
        {"many_circles", 100, 0, 1},
        {"one_polygon_4", 1, 4, 1},
        {"one_polygon_16", 1, 16, 1},
        {"one_polygon_64", 1, 64, 1},
        {"one_polygon_256", 1, 256, 1},
        {"many_polygons", 10, 64, 1},
        {"many_trajectory_segments", 1, 0, 500}
    };
    std::cout << "workload,sample,latency_ns,decision,zone_count,polygon_vertices,trajectory_segments\n";
    for (const auto& workload : workloads) {
        const auto zones = make_zones(workload.zones, workload.polygon_vertices);
        const auto trajectory = make_trajectory(workload.trajectory_segments);
        for (std::size_t sample = 0; sample < samples; ++sample) {
            const auto start = SteadyClock::now();
            bool conflict = false;
            for (const auto& zone : zones) {
                const auto decision = geographic_safety::check(zone, trajectory);
                if (decision != geographic_safety::Result::CLEAR) conflict = true;
            }
            const auto stop = SteadyClock::now();
            const auto latency = std::chrono::duration_cast<std::chrono::nanoseconds>(
                stop - start).count();
            std::cout << workload.name << ',' << sample << ',' << latency << ','
                      << (conflict ? "CONFLICT" : "CLEAR") << ',' << workload.zones
                      << ',' << workload.polygon_vertices << ','
                      << workload.trajectory_segments << '\n';
        }
    }
}
