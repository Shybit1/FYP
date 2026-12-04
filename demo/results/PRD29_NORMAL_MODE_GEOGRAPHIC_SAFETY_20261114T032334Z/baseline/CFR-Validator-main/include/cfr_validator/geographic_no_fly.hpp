#pragma once

#include "trajectory_generator.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace cfr_validator {
namespace geographic_safety {

inline bool valid_latlon(double lat, double lon) {
    return std::isfinite(lat) && std::isfinite(lon) &&
           std::abs(lat) <= 90 && std::abs(lon) <= 180;
}

inline double wrapped_delta(double a, double b) {
    return std::remainder(a - b, 360.0);
}

struct XY {
    double x;
    double y;
};

inline XY project(double lat, double lon, double origin_lat, double origin_lon) {
    constexpr double radius_m = 6371008.8;
    constexpr double radians = 3.14159265358979323846 / 180.0;
    return {
        radius_m * wrapped_delta(lon, origin_lon) * radians * std::cos(origin_lat * radians),
        radius_m * (lat - origin_lat) * radians
    };
}

inline double dist2(XY a, XY b) {
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
}

inline double segment_distance2(XY p, XY a, XY b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double denominator = dx * dx + dy * dy;
    const double t = denominator == 0
        ? 0
        : std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / denominator, 0.0, 1.0);
    return dist2(p, {a.x + t * dx, a.y + t * dy});
}

inline double cross(XY a, XY b, XY c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

inline bool intersect(XY a, XY b, XY c, XY d) {
    constexpr double epsilon = 1e-7;
    if (segment_distance2(a, c, d) <= epsilon * epsilon ||
        segment_distance2(b, c, d) <= epsilon * epsilon ||
        segment_distance2(c, a, b) <= epsilon * epsilon ||
        segment_distance2(d, a, b) <= epsilon * epsilon) {
        return true;
    }
    const double ab_c = cross(a, b, c);
    const double ab_d = cross(a, b, d);
    const double cd_a = cross(c, d, a);
    const double cd_b = cross(c, d, b);
    return ((ab_c > 0 && ab_d < 0) || (ab_c < 0 && ab_d > 0)) &&
           ((cd_a > 0 && cd_b < 0) || (cd_a < 0 && cd_b > 0));
}

inline bool inside(XY point, const std::vector<XY>& polygon) {
    bool result = false;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        if (segment_distance2(point, polygon[j], polygon[i]) <= 1e-14) return true;
        if ((polygon[i].y > point.y) != (polygon[j].y > point.y)) {
            const double x = polygon[i].x +
                (point.y - polygon[i].y) * (polygon[j].x - polygon[i].x) /
                (polygon[j].y - polygon[i].y);
            if (point.x < x) result = !result;
        }
    }
    return result;
}

using Interval = std::pair<double, double>;

inline void add_interval(std::vector<Interval>& intervals, double low, double high) {
    if (high < 0.0 || low > 1.0 || low > high) return;
    low = std::clamp(low, 0.0, 1.0);
    high = std::clamp(high, 0.0, 1.0);
    if (low <= high) intervals.emplace_back(low, high);
}

inline std::vector<Interval> quadratic_leq(
    double a,
    double b,
    double c,
    double boundary_tolerance = 1e-12
) {
    std::vector<Interval> result;
    constexpr double epsilon = 1e-12;
    if (a <= epsilon) {
        if (std::abs(b) <= epsilon) {
            if (c <= boundary_tolerance) add_interval(result, 0.0, 1.0);
        } else {
            const double root = -c / b;
            if (b > 0.0 && c <= boundary_tolerance) add_interval(result, 0.0, root);
            if (b < 0.0 && c + b <= boundary_tolerance) add_interval(result, root, 1.0);
        }
        return result;
    }
    double discriminant = b * b - 4.0 * a * c;
    const double discriminant_tolerance = 4.0 * a * boundary_tolerance +
        16.0 * std::numeric_limits<double>::epsilon() *
            std::max({1.0, b * b, std::abs(4.0 * a * c)});
    if (discriminant < -discriminant_tolerance) {
        if (c <= 0.0) add_interval(result, 0.0, 1.0);
        return result;
    }
    discriminant = std::max(0.0, discriminant);
    const double root = std::sqrt(discriminant);
    add_interval(result, (-b - root) / (2.0 * a), (-b + root) / (2.0 * a));
    return result;
}

inline std::vector<Interval> merge_intervals(std::vector<Interval> intervals) {
    std::sort(intervals.begin(), intervals.end());
    std::vector<Interval> merged;
    for (const auto& interval : intervals) {
        if (merged.empty() || interval.first > merged.back().second + 1e-12) {
            merged.push_back(interval);
        } else {
            merged.back().second = std::max(merged.back().second, interval.second);
        }
    }
    return merged;
}

inline std::vector<Interval> circle_intervals(XY start, XY end, XY center, double radius) {
    const XY direction{end.x - start.x, end.y - start.y};
    const XY offset{start.x - center.x, start.y - center.y};
    return quadratic_leq(
        direction.x * direction.x + direction.y * direction.y,
        2.0 * (offset.x * direction.x + offset.y * direction.y),
        offset.x * offset.x + offset.y * offset.y - radius * radius,
        1e-7);
}

inline std::vector<Interval> capsule_intervals(XY start, XY end, XY a, XY b, double radius) {
    std::vector<Interval> result;
    const XY route{end.x - start.x, end.y - start.y};
    const XY edge{b.x - a.x, b.y - a.y};
    const double edge_length2 = edge.x * edge.x + edge.y * edge.y;
    if (edge_length2 <= 1e-20) return circle_intervals(start, end, a, radius);
    const double projection_start =
        ((start.x - a.x) * edge.x + (start.y - a.y) * edge.y) / edge_length2;
    const double projection_rate = (route.x * edge.x + route.y * edge.y) / edge_length2;
    std::vector<double> cuts{0.0, 1.0};
    if (std::abs(projection_rate) > 1e-15) {
        for (const double bound : {0.0, 1.0}) {
            const double t = (bound - projection_start) / projection_rate;
            if (t > 0.0 && t < 1.0) cuts.push_back(t);
        }
    }
    std::sort(cuts.begin(), cuts.end());
    for (std::size_t i = 1; i < cuts.size(); ++i) {
        const double low = cuts[i - 1];
        const double high = cuts[i];
        const double mid = (low + high) / 2.0;
        const double projection = projection_start + projection_rate * mid;
        std::vector<Interval> part;
        if (projection <= 0.0) {
            part = circle_intervals(start, end, a, radius);
        } else if (projection >= 1.0) {
            part = circle_intervals(start, end, b, radius);
        } else {
            const double cross_start = edge.x * (start.y - a.y) - edge.y * (start.x - a.x);
            const double cross_rate = edge.x * route.y - edge.y * route.x;
            part = quadratic_leq(
                cross_rate * cross_rate,
                2.0 * cross_start * cross_rate,
                cross_start * cross_start - radius * radius * edge_length2,
                1e-7 * edge_length2);
        }
        for (const auto& interval : part) {
            const double clipped_low = std::max(low, interval.first);
            const double clipped_high = std::min(high, interval.second);
            if (clipped_low <= clipped_high) result.emplace_back(clipped_low, clipped_high);
        }
    }
    return merge_intervals(std::move(result));
}

inline std::vector<Interval> polygon_intervals(
    XY start,
    XY end,
    const std::vector<XY>& polygon,
    double margin
) {
    std::vector<Interval> result;
    const XY route{end.x - start.x, end.y - start.y};
    const double route_length2 = route.x * route.x + route.y * route.y;
    std::vector<double> cuts{0.0, 1.0};
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const XY a = polygon[i];
        const XY b = polygon[(i + 1) % polygon.size()];
        const XY edge{b.x - a.x, b.y - a.y};
        const double denominator = route.x * edge.y - route.y * edge.x;
        const XY offset{a.x - start.x, a.y - start.y};
        if (std::abs(denominator) > 1e-12) {
            const double t = (offset.x * edge.y - offset.y * edge.x) / denominator;
            const double u = (offset.x * route.y - offset.y * route.x) / denominator;
            if (t >= 0.0 && t <= 1.0 && u >= 0.0 && u <= 1.0) cuts.push_back(t);
        } else if (std::abs(cross(start, end, a)) <= 1e-9) {
            if (route_length2 > 1e-20) {
                for (const XY vertex : {a, b}) {
                    const double t = ((vertex.x - start.x) * route.x +
                                      (vertex.y - start.y) * route.y) / route_length2;
                    if (t >= 0.0 && t <= 1.0) cuts.push_back(t);
                }
            }
        }
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double a, double b) {
        return std::abs(a - b) <= 1e-12;
    }), cuts.end());
    for (const double t : cuts) {
        if (inside({start.x + t * route.x, start.y + t * route.y}, polygon)) {
            result.emplace_back(t, t);
        }
    }
    for (std::size_t i = 1; i < cuts.size(); ++i) {
        const double low = cuts[i - 1];
        const double high = cuts[i];
        const double mid = (low + high) / 2.0;
        if (inside({start.x + mid * route.x, start.y + mid * route.y}, polygon)) {
            result.emplace_back(low, high);
        }
    }
    if (margin > 0.0) {
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            auto buffered = capsule_intervals(
                start, end, polygon[i], polygon[(i + 1) % polygon.size()], margin);
            result.insert(result.end(), buffered.begin(), buffered.end());
        }
    }
    return merge_intervals(std::move(result));
}

inline std::vector<Interval> altitude_intervals(
    double start,
    double end,
    double minimum,
    double maximum
) {
    std::vector<Interval> result;
    const double delta = end - start;
    if (std::abs(delta) <= 1e-15) {
        if (start >= minimum && start <= maximum) add_interval(result, 0.0, 1.0);
        return result;
    }
    const double first = (minimum - start) / delta;
    const double second = (maximum - start) / delta;
    add_interval(result, std::min(first, second), std::max(first, second));
    return result;
}

enum class Result { CLEAR, CONFLICT, UNKNOWN };

inline Result check(
    const GeographicNoFlyZone& zone,
    const std::vector<TrajectoryPointCommand>& points
) {
    constexpr double max_projection_distance_m = 100000.0;
    if (points.empty() ||
        !std::isfinite(zone.min_altitude_amsl_m) ||
        !std::isfinite(zone.max_altitude_amsl_m) ||
        zone.min_altitude_amsl_m > zone.max_altitude_amsl_m ||
        !std::isfinite(zone.margin_m) || zone.margin_m < 0 ||
        zone.margin_m > max_projection_distance_m ||
        (zone.shape != GeographicNoFlyZone::Shape::CIRCLE &&
         zone.shape != GeographicNoFlyZone::Shape::POLYGON)) {
        return Result::UNKNOWN;
    }

    double origin_lat = zone.center_latitude;
    double origin_lon = zone.center_longitude;
    if (zone.shape == GeographicNoFlyZone::Shape::CIRCLE) {
        if (!valid_latlon(origin_lat, origin_lon) ||
            !std::isfinite(zone.radius_m) || zone.radius_m < 0 ||
            zone.radius_m > max_projection_distance_m - zone.margin_m) {
            return Result::UNKNOWN;
        }
    } else {
        if (zone.vertices_lat_lon.size() < 3) return Result::UNKNOWN;
        origin_lat = zone.vertices_lat_lon.front().first;
        origin_lon = zone.vertices_lat_lon.front().second;
        for (const auto& vertex : zone.vertices_lat_lon) {
            if (!valid_latlon(vertex.first, vertex.second)) return Result::UNKNOWN;
        }
    }
    if (std::abs(origin_lat) > 85) return Result::UNKNOWN;

    std::vector<XY> polygon;
    if (zone.shape == GeographicNoFlyZone::Shape::POLYGON) {
        polygon.reserve(zone.vertices_lat_lon.size());
        for (const auto& vertex : zone.vertices_lat_lon) {
            polygon.push_back(project(vertex.first, vertex.second, origin_lat, origin_lon));
            if (std::sqrt(dist2(polygon.back(), {0, 0})) + zone.margin_m >
                max_projection_distance_m) {
                return Result::UNKNOWN;
            }
        }
        double twice_area = 0.0;
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const XY a = polygon[i];
            const XY b = polygon[(i + 1) % polygon.size()];
            if (dist2(a, b) <= 1e-12) return Result::UNKNOWN;
            twice_area += a.x * b.y - b.x * a.y;
            for (std::size_t j = i + 1; j < polygon.size(); ++j) {
                if (j == i || j == (i + 1) % polygon.size() ||
                    i == (j + 1) % polygon.size()) continue;
                if (intersect(a, b, polygon[j], polygon[(j + 1) % polygon.size()])) {
                    return Result::UNKNOWN;
                }
            }
        }
        if (std::abs(twice_area) <= 1e-8) return Result::UNKNOWN;
    }

    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& a = points[i];
        const auto& b = points[i == 0 ? 0 : i - 1];
        if (a.altitude_reference != AltitudeReferenceFrame::AMSL ||
            b.altitude_reference != AltitudeReferenceFrame::AMSL ||
            !valid_latlon(a.position.latitude, a.position.longitude) ||
            !valid_latlon(b.position.latitude, b.position.longitude) ||
            !std::isfinite(a.altitude) || !std::isfinite(b.altitude)) {
            return Result::UNKNOWN;
        }

        const XY start = project(a.position.latitude, a.position.longitude, origin_lat, origin_lon);
        const XY end = project(b.position.latitude, b.position.longitude, origin_lat, origin_lon);
        const double max_distance2 = max_projection_distance_m * max_projection_distance_m;
        if (dist2(start, end) > max_distance2 ||
            dist2(start, {0, 0}) > max_distance2 ||
            dist2(end, {0, 0}) > max_distance2) {
            return Result::UNKNOWN;
        }

        std::vector<Interval> horizontal;
        if (zone.shape == GeographicNoFlyZone::Shape::CIRCLE) {
            const double radius = zone.radius_m + zone.margin_m;
            horizontal = circle_intervals(start, end, {0, 0}, radius);
        } else {
            horizontal = polygon_intervals(start, end, polygon, zone.margin_m);
        }
        const auto vertical = altitude_intervals(
            a.altitude, b.altitude,
            zone.min_altitude_amsl_m - zone.margin_m,
            zone.max_altitude_amsl_m + zone.margin_m);
        for (const auto& horizontal_interval : horizontal) {
            for (const auto& vertical_interval : vertical) {
                if (std::max(horizontal_interval.first, vertical_interval.first) <=
                    std::min(horizontal_interval.second, vertical_interval.second) + 1e-12) {
                    return Result::CONFLICT;
                }
            }
        }
    }
    return Result::CLEAR;
}

} // namespace geographic_safety
} // namespace cfr_validator
