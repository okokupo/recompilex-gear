#pragma once

#include <algorithm>
#include <cmath>
#include <string_view>

namespace rx::player {

enum class DisplayMode { Fit, Fill, Stretch, Zoom };

struct DisplayScale {
    double x = 1.0;
    double y = 1.0;
};

inline constexpr double GuestAspect = 16.0 / 9.0;
inline constexpr double DefaultZoom = 1.0;
inline constexpr double MinimumZoom = 0.5;
inline constexpr double MaximumZoom = 3.0;
inline constexpr double ZoomStep = 0.1;

inline DisplayMode ParseDisplayMode(std::string_view text) {
    if (text == "fill") return DisplayMode::Fill;
    if (text == "stretch") return DisplayMode::Stretch;
    if (text == "zoom") return DisplayMode::Zoom;
    return DisplayMode::Fit;
}

inline std::string_view DisplayModeName(DisplayMode mode) {
    switch (mode) {
    case DisplayMode::Fill: return "fill";
    case DisplayMode::Stretch: return "stretch";
    case DisplayMode::Zoom: return "zoom";
    default: return "fit";
    }
}

inline double ClampZoom(double zoom) {
    if (std::isnan(zoom)) return DefaultZoom;
    return std::clamp(zoom, MinimumZoom, MaximumZoom);
}

inline DisplayScale FillScale(double width, double height, double aspect = GuestAspect) {
    if (!(width > 0) || !(height > 0) || !(aspect > 0)) return {};
    const double containWidth = std::min(width, height * aspect);
    const double containHeight = std::min(height, width / aspect);
    return {width / containWidth, height / containHeight};
}

inline DisplayScale ComputeDisplayScale(DisplayMode mode, double zoom, double width, double height, double aspect = GuestAspect) {
    const DisplayScale fill = FillScale(width, height, aspect);
    switch (mode) {
    case DisplayMode::Fill: {
        const double scale = std::max(fill.x, fill.y);
        return {scale, scale};
    }
    case DisplayMode::Stretch: return fill;
    case DisplayMode::Zoom: {
        const double scale = ClampZoom(zoom);
        return {scale, scale};
    }
    default: return {};
    }
}

inline double StepZoom(DisplayMode mode, double zoom, double width, double height, int direction, double aspect = GuestAspect) {
    const DisplayScale current = ComputeDisplayScale(mode, zoom, width, height, aspect);
    const double start = std::max(current.x, current.y);
    const double steps = start / ZoomStep + (direction > 0 ? 1.0 : -1.0);
    const double rounded = direction > 0 ? static_cast<double>(static_cast<long long>(steps + 1e-6)) : static_cast<double>(static_cast<long long>(steps + 1.0 - 1e-6));
    return ClampZoom(rounded * ZoomStep);
}

}
