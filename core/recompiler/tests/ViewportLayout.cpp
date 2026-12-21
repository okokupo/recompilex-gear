#include "../player/DisplayMode.hpp"
#include "../player/ViewportLayout.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace rx::player;

static int checks = 0;
static int failures = 0;

static void Check(bool condition, const char* what) {
    ++checks;
    if (!condition) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failures;
    }
}

static bool Near(double left, double right) {
    return std::fabs(left - right) < 1e-9;
}

static bool NearSize(ViewportSize size, double width, double height) {
    return Near(size.width, width) && Near(size.height, height);
}

static bool NearOffset(ViewportOffset offset, double x, double y) {
    return Near(offset.x, x) && Near(offset.y, y);
}

static bool Centred(const ViewportLayout& layout, ViewportSize screen) {
    return Near(layout.picture.x + layout.picture.width / 2, screen.width / 2) && Near(layout.picture.y + layout.picture.height / 2, screen.height / 2);
}

static bool EdgesWithinScreen(const ViewportLayout& layout, ViewportSize screen) {
    return layout.picture.x >= -1e-9 && layout.picture.y >= -1e-9 && layout.picture.x + layout.picture.width <= screen.width + 1e-9 &&
        layout.picture.y + layout.picture.height <= screen.height + 1e-9;
}

int main() {
    const ViewportSize ipad{1374, 1032};
    const ViewportSize contained = ContainedSize(ipad.width, ipad.height);
    Check(NearSize(contained, 1374, 772.875), "a 16:9 picture is contained in the 13-inch iPad landscape screen");

    for (int step = 10; step <= 60; ++step) {
        const double zoom = step * 0.05;
        const DisplayScale scale = ComputeDisplayScale(DisplayMode::Zoom, zoom, ipad.width, ipad.height);
        const ViewportLayout layout = ComputeViewport(ipad, {}, ScaledSize(contained, scale), {});
        Check(Near(scale.x, zoom) && Near(scale.y, zoom), "every 5% zoom level is its own uniform scale");
        Check(NearSize({layout.picture.width, layout.picture.height}, contained.width * zoom, contained.height * zoom), "the picture follows the zoom level");
        Check(Centred(layout, ipad), "the default offset keeps the picture centred");
    }
    Check(Near(SnapZoom(0.517), 0.5) && Near(SnapZoom(0.523), 0.5), "odd levels are snapped to the 5% grid");

    const DisplayScale half = ComputeDisplayScale(DisplayMode::Zoom, 0.5, ipad.width, ipad.height);
    const ViewportSize small = ScaledSize(contained, half);
    Check(NearSize(small, 687, 386.4375), "50% halves the picture");
    const ViewportLayout atHalf = ComputeViewport(ipad, {}, small, {});
    Check(NearOffset(atHalf.slack, 343.5, 322.78125), "the slack is the room left on each side of the shrunken picture");
    Check(NearOffset(atHalf.shift, 0, 0) && Centred(atHalf, ipad), "a centred picture does not move");
    const ViewportLayout topLeft = ComputeViewport(ipad, {}, small, {-1, -1});
    Check(Near(topLeft.picture.x, 0) && Near(topLeft.picture.y, 0), "offset -1 puts the picture in the top left corner");
    const ViewportLayout topRight = ComputeViewport(ipad, {}, small, {1, -1});
    Check(Near(topRight.picture.x + topRight.picture.width, ipad.width) && Near(topRight.picture.y, 0), "offset +x -y puts the picture in the top right corner");
    const ViewportLayout bottomLeft = ComputeViewport(ipad, {}, small, {-1, 1});
    Check(Near(bottomLeft.picture.x, 0) && Near(bottomLeft.picture.y + bottomLeft.picture.height, ipad.height), "offset -x +y puts the picture in the bottom left corner");
    const ViewportLayout bottomRight = ComputeViewport(ipad, {}, small, {1, 1});
    Check(Near(bottomRight.picture.x + bottomRight.picture.width, ipad.width) && Near(bottomRight.picture.y + bottomRight.picture.height, ipad.height),
        "offset +1 +1 puts the picture in the bottom right corner");
    const ViewportLayout quarter = ComputeViewport(ipad, {}, small, {0.5, -0.25});
    Check(Near(quarter.picture.x, (ipad.width - small.width) * 0.75) && Near(quarter.picture.y, (ipad.height - small.height) * 0.375),
        "the offset is the normalized share of the feasible range");
    for (const ViewportOffset offset : {ViewportOffset{-1, -1}, {1, -1}, {-1, 1}, {1, 1}, {0.3, -0.7}, {0, 0}})
        Check(EdgesWithinScreen(ComputeViewport(ipad, {}, small, offset), ipad), "no picture edge crosses the screen edge");

    for (const double zoom : {0.5, 0.6, 0.7, 0.8, 0.9}) {
        const ViewportLayout layout = ComputeViewport(ipad, {}, ScaledSize(contained, ComputeDisplayScale(DisplayMode::Zoom, zoom, ipad.width, ipad.height)), {0.25, -0.5});
        Check(NearOffset(NormalizeOffset(layout.shift, layout.slack), 0.25, -0.5), "normalized offsets round trip through points at every small zoom level");
        Check(Near(DenormalizeOffset(NormalizeOffset(layout.shift, layout.slack), layout.slack).x, layout.shift.x), "points round trip through normalized offsets");
    }

    const ViewportSize other{2360, 1640};
    const ViewportSize otherContained = ContainedSize(other.width, other.height);
    const ViewportOffset saved{0.25, -1};
    const ViewportLayout before = ComputeViewport(ipad, {}, small, saved);
    const ViewportLayout after = ComputeViewport(other, {}, ScaledSize(otherContained, {0.5, 0.5}), saved);
    Check(NearOffset(NormalizeOffset(before.shift, before.slack), 0.25, -1) && NearOffset(NormalizeOffset(after.shift, after.slack), 0.25, -1),
        "the saved offset survives a change of screen size");
    Check(Near(before.picture.y, 0) && Near(after.picture.y, 0), "a picture pinned to the top stays pinned after the change");
    const ViewportLayout flipped = ComputeViewport(ipad, {}, small, saved);
    Check(NearOffset(flipped.shift, before.shift.x, before.shift.y) && NearOffset(NormalizeOffset(flipped.shift, flipped.slack), 0.25, -1),
        "a 180 degree turn keeps the same screen size, so the normalized offset is unchanged");
    const ViewportSize portrait{1032, 1374};
    const ViewportSize portraitContained = ContainedSize(portrait.width, portrait.height);
    const ViewportLayout rotated = ComputeViewport(portrait, {}, ScaledSize(portraitContained, {0.5, 0.5}), saved);
    Check(NearOffset(NormalizeOffset(rotated.shift, rotated.slack), 0.25, -1), "rotating to portrait keeps the normalized offset");
    Check(Near(rotated.picture.y, 0), "a picture pinned to the top is still at the top after rotating");

    const ViewportLayout clamped = ComputeViewport(ipad, {}, small, {2, -3});
    Check(NearOffset(clamped.shift, atHalf.slack.x, -atHalf.slack.y), "offsets beyond the range are clamped to the corners");
    Check(NearOffset(ClampOffset({2, -3}), 1, -1) && NearOffset(ClampOffset({-0.5, std::nan("")}), -0.5, 0), "a non-finite offset component means centred");
    Check(NearOffset(NormalizeOffset({1e6, -1e6}, atHalf.slack), 1, -1), "point shifts beyond the range normalize to the corners");
    Check(NearOffset(NormalizeOffset({50, 50}, {}), 0, 0) && NearOffset(NormalizeOffset({std::nan(""), 1}, {0, 5}), 0, 0.2), "no slack means a zero offset, without dividing by zero");

    const ViewportOffset pinned{1, 1};
    for (const DisplayMode mode : {DisplayMode::Fill, DisplayMode::Stretch}) {
        for (const double zoom : {0.5, 1.0, 2.0}) {
            const ViewportLayout layout = ComputeViewport(ipad, {}, ScaledSize(contained, ComputeDisplayScale(mode, zoom, ipad.width, ipad.height)), pinned);
            Check(NearOffset(layout.slack, 0, 0) && NearOffset(layout.shift, 0, 0), "fill and stretch leave no room, so the offset is forced to zero");
        }
    }
    const ViewportLayout enlarged = ComputeViewport(ipad, {}, ScaledSize(contained, ComputeDisplayScale(DisplayMode::Zoom, 1.34, ipad.width, ipad.height)), pinned);
    Check(NearOffset(enlarged.slack, 0, 0) && NearOffset(enlarged.shift, 0, 0) && Centred(enlarged, ipad), "a picture that covers the screen cannot move");
    const ViewportLayout fit = ComputeViewport(ipad, {}, contained, {1, 0});
    Check(Near(fit.slack.x, 0) && Near(fit.shift.x, 0) && Near(fit.picture.x, 0) && Near(fit.picture.width, ipad.width), "at 100% the picture spans the width, so it cannot move sideways");
    Check(Near(fit.picture.y, 129.5625), "at 100% the picture is centred in the letterbox bars, as before");
    const ViewportLayout fitCentred = ComputeViewport(ipad, {}, contained, {});
    Check(Near(fitCentred.picture.x, 0) && Near(fitCentred.picture.y, 129.5625) && NearSize({fitCentred.picture.width, fitCentred.picture.height}, 1374, 772.875),
        "a game without a saved offset shows the same picture as before");
    const ViewportLayout zoomedIn = ComputeViewport(ipad, {}, ScaledSize(contained, ComputeDisplayScale(DisplayMode::Zoom, 1.0, ipad.width, ipad.height)), {});
    Check(Near(zoomedIn.picture.y, fitCentred.picture.y) && Near(zoomedIn.picture.x, fitCentred.picture.x), "zoom 100% is the same as fit");

    const ViewportInsets safe{24, 0, 20, 0};
    const ViewportLayout safeHalf = ComputeViewport(ipad, safe, small, {});
    Check(Near(safeHalf.slack.y, (1032 - 44 - small.height) / 2) && Near(safeHalf.slack.x, 343.5), "the safe area shrinks the feasible range");
    Check(Near(safeHalf.bias.y, 2) && Near(safeHalf.picture.y + small.height / 2, 518), "offset 0 centres the picture in the safe area");
    const ViewportLayout safeTop = ComputeViewport(ipad, safe, small, {0, -1});
    const ViewportLayout safeBottom = ComputeViewport(ipad, safe, small, {0, 1});
    Check(Near(safeTop.picture.y, 24) && Near(safeBottom.picture.y + safeBottom.picture.height, 1012), "offset ±1 stops at the safe area edges");
    const ViewportLayout safeWide = ComputeViewport(ipad, {24, 24, 20, 24}, contained, {1, 0});
    Check(Near(safeWide.slack.x, 0) && Near(safeWide.bias.x, 0) && Near(safeWide.shift.x, 0) && Near(safeWide.picture.x, 0),
        "a picture wider than the safe area stays centred in the screen on that axis");

    Check(Near(SnapZoom(0.97), 0.95) && Near(SnapZoom(0.98), 1.0) && Near(SnapZoom(0.9775), 1.0) && Near(SnapZoom(0.9725), 0.95), "pinch results snap to the nearest 5%");
    Check(Near(SnapZoom(0.1), MinimumZoom) && Near(SnapZoom(5), MaximumZoom) && Near(SnapZoom(0.75), 0.75) && Near(SnapZoom(1), 1.0), "snapping stays inside the zoom range");
    Check(Near(SnapZoom(std::nan("")), DefaultZoom) && Near(SnapZoom(std::nan("")), 1.0), "a non-finite zoom snaps to 100%");
    Check(Near(ClampZoom(std::nan("")), DefaultZoom) && Near(ClampZoom(0.2), MinimumZoom) && Near(ClampZoom(5), MaximumZoom) && Near(ClampZoom(0.75), 0.75), "clamping keeps zoom inside 50–300%");
    for (const double saved : {1.0, 1.1, 1.5, 2.0, 3.0})
        Check(Near(ClampZoom(saved), saved), "a zoom saved by an older build reads back unchanged");

    Check(Near(StepZoom(DisplayMode::Zoom, 1.0, ipad.width, ipad.height, -1), 0.9) && Near(StepZoom(DisplayMode::Zoom, 0.6, ipad.width, ipad.height, -1), 0.5), "zooming out goes down to 50%");
    Check(Near(StepZoom(DisplayMode::Zoom, MinimumZoom, ipad.width, ipad.height, -1), MinimumZoom), "zooming out stops at 50%");
    Check(Near(StepZoom(DisplayMode::Zoom, 0.5, ipad.width, ipad.height, 1), 0.6) && Near(StepZoom(DisplayMode::Zoom, 0.55, ipad.width, ipad.height, 1), 0.6) &&
        Near(StepZoom(DisplayMode::Zoom, 0.55, ipad.width, ipad.height, -1), 0.5), "stepping from a pinched level lands on the 10% grid");
    Check(Near(StepZoom(DisplayMode::Fit, 1.0, ipad.width, ipad.height, 1), 1.1) && Near(StepZoom(DisplayMode::Fit, 1.0, ipad.width, ipad.height, -1), 0.9), "fit steps to 110% and 90%");
    Check(Near(StepZoom(DisplayMode::Fill, 1.0, ipad.width, ipad.height, -1), 1.3) && Near(StepZoom(DisplayMode::Zoom, MaximumZoom, ipad.width, ipad.height, 1), MaximumZoom),
        "the old fill and maximum steps are unchanged");

    const ViewportLayout empty = ComputeViewport({0, 0}, {}, small, pinned);
    Check(empty.picture.width == 0 && empty.picture.height == 0 && NearOffset(empty.shift, 0, 0) && NearOffset(empty.slack, 0, 0), "an empty screen yields a zero layout");
    const ViewportLayout noPicture = ComputeViewport(ipad, {}, {0, 0}, pinned);
    Check(Near(noPicture.picture.width, 0) && Near(noPicture.picture.height, 0) && NearOffset(noPicture.shift, 0, 0) && NearOffset(noPicture.slack, 0, 0),
        "a zero picture yields a zero layout without dividing by zero");
    const ViewportLayout nan = ComputeViewport({std::nan(""), 1032}, {}, small, pinned);
    Check(nan.picture.width == 0 && NearOffset(nan.shift, 0, 0), "a non-finite screen yields a zero layout");
    Check(!FiniteSize({std::nan(""), 10}) && !FiniteSize({10, 0}) && FiniteSize({10, 10}), "sizes are finite and positive");
    Check(NearSize(ScaledSize(contained, {std::nan(""), 1}), 0, 0) && NearSize(ScaledSize({0, 10}, {1, 1}), 0, 0), "a bad scale yields an empty picture");
    Check(NearSize(ContainedSize(0, 0), 0, 0) && NearSize(ContainedSize(1920, 1080), 1920, 1080) && NearSize(ContainedSize(669, 951), 669, 376.3125), "contained sizes match the fill math");

    if (failures == 0) std::printf("ok   viewport layout (%d checks)\n", checks);
    else std::printf("viewport layout: %d of %d checks failed\n", failures, checks);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
