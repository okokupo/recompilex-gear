#pragma once

#include "DisplayMode.hpp"

#include <algorithm>
#include <cmath>

namespace rx::player {

struct ViewportInsets {
    double top = 0;
    double left = 0;
    double bottom = 0;
    double right = 0;
};

struct ViewportSize {
    double width = 0;
    double height = 0;
};

struct ViewportOffset {
    double x = 0;
    double y = 0;
};

struct ViewportRect {
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
};

struct ViewportLayout {
    ViewportRect picture;
    ViewportOffset shift;
    ViewportOffset slack;
    ViewportOffset bias;
};

inline constexpr double ZoomSnapStep = 0.05;

inline bool FiniteSize(ViewportSize size) {
    return std::isfinite(size.width) && std::isfinite(size.height) && size.width > 0 && size.height > 0;
}

inline double NonNegative(double value) {
    return std::isfinite(value) && value > 0 ? value : 0.0;
}

inline double ClampUnit(double value) {
    if (!std::isfinite(value)) return 0.0;
    return std::clamp(value, -1.0, 1.0);
}

inline ViewportSize ContainedSize(double width, double height, double aspect = GuestAspect) {
    if (!(width > 0) || !(height > 0) || !(aspect > 0) || !std::isfinite(width) || !std::isfinite(height) || !std::isfinite(aspect)) return {};
    return {std::min(width, height * aspect), std::min(height, width / aspect)};
}

inline ViewportSize ScaledSize(ViewportSize size, DisplayScale scale) {
    if (!FiniteSize(size) || !FiniteSize({scale.x, scale.y})) return {};
    return {size.width * scale.x, size.height * scale.y};
}

inline ViewportOffset ClampOffset(ViewportOffset offset) {
    return {ClampUnit(offset.x), ClampUnit(offset.y)};
}

inline ViewportOffset DenormalizeOffset(ViewportOffset normalized, ViewportOffset slack) {
    const ViewportOffset bounded = ClampOffset(normalized);
    return {bounded.x * NonNegative(slack.x), bounded.y * NonNegative(slack.y)};
}

inline ViewportOffset NormalizeOffset(ViewportOffset shift, ViewportOffset slack) {
    const double x = NonNegative(slack.x);
    const double y = NonNegative(slack.y);
    return {x > 0 ? ClampUnit(shift.x / x) : 0.0, y > 0 ? ClampUnit(shift.y / y) : 0.0};
}

inline ViewportLayout ComputeViewport(ViewportSize screen, ViewportInsets insets, ViewportSize picture, ViewportOffset normalized) {
    ViewportLayout layout;
    if (!FiniteSize(screen) || !FiniteSize(picture)) return layout;
    const double top = NonNegative(insets.top);
    const double left = NonNegative(insets.left);
    const double bottom = NonNegative(insets.bottom);
    const double right = NonNegative(insets.right);
    const double roomX = std::max(0.0, screen.width - left - right - picture.width);
    const double roomY = std::max(0.0, screen.height - top - bottom - picture.height);
    layout.slack = {roomX / 2.0, roomY / 2.0};
    layout.bias = {roomX > 0 ? (left - right) / 2.0 : 0.0, roomY > 0 ? (top - bottom) / 2.0 : 0.0};
    const ViewportOffset scaled = DenormalizeOffset(normalized, layout.slack);
    layout.shift = {layout.bias.x + scaled.x, layout.bias.y + scaled.y};
    layout.picture = {screen.width / 2.0 + layout.shift.x - picture.width / 2.0, screen.height / 2.0 + layout.shift.y - picture.height / 2.0,
        picture.width, picture.height};
    return layout;
}

inline double SnapZoom(double zoom) {
    if (!std::isfinite(zoom)) return DefaultZoom;
    const double steps = std::round(zoom / ZoomSnapStep);
    return ClampZoom(std::round(steps * ZoomSnapStep * 100.0) / 100.0);
}

}
