#pragma once

#include <algorithm>

namespace rx::player::gear {

struct Point {
    double x;
    double y;
};

struct Rect {
    double x;
    double y;
    double width;
    double height;
};

inline double Middle(double origin, double extent) {
    return origin + extent * 0.5;
}

inline double FractionToAxis(double fraction, double origin, double extent) {
    return extent > 0 ? origin + std::clamp(fraction, 0.0, 1.0) * extent : Middle(origin, extent);
}

inline double AxisToFraction(double coordinate, double origin, double extent) {
    return extent > 0 ? std::clamp((coordinate - origin) / extent, 0.0, 1.0) : 0.5;
}

inline double ClampAxis(double coordinate, double origin, double extent) {
    return extent > 0 ? std::clamp(coordinate, origin, origin + extent) : Middle(origin, extent);
}

inline Rect FeasibleRect(Rect bounds, double top, double left, double bottom, double right, double radius) {
    return {bounds.x + left + radius, bounds.y + top + radius, bounds.width - left - right - 2 * radius,
        bounds.height - top - bottom - 2 * radius};
}

inline Point CentreOf(Rect rect, Point fraction) {
    return {FractionToAxis(fraction.x, rect.x, rect.width), FractionToAxis(fraction.y, rect.y, rect.height)};
}

inline Point FractionOf(Rect rect, Point centre) {
    return {AxisToFraction(centre.x, rect.x, rect.width), AxisToFraction(centre.y, rect.y, rect.height)};
}

inline Point ClampedCentre(Rect rect, Point centre) {
    return {ClampAxis(centre.x, rect.x, rect.width), ClampAxis(centre.y, rect.y, rect.height)};
}

constexpr Point TopCentre{0.5, 0.0};

inline bool InsideCircle(Point point, Point centre, double radius) {
    const double dx = point.x - centre.x;
    const double dy = point.y - centre.y;
    return radius > 0 && dx * dx + dy * dy <= radius * radius;
}

}
