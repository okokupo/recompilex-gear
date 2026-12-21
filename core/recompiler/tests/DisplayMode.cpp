#include "../player/DisplayMode.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace rx::player;

static int failures = 0;

static void Check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failures;
    }
}

static bool Near(double left, double right) {
    return std::fabs(left - right) < 1e-9;
}

int main() {
    const double width = 951;
    const double height = 669;
    const double contained = width / GuestAspect;

    const DisplayScale fit = ComputeDisplayScale(DisplayMode::Fit, 2.0, width, height);
    Check(Near(fit.x, 1) && Near(fit.y, 1), "fit keeps the letterboxed picture");

    const DisplayScale fill = ComputeDisplayScale(DisplayMode::Fill, 1.0, width, height);
    Check(Near(fill.x, height / contained) && Near(fill.y, fill.x), "fill scales evenly until the bars are gone");
    Check(Near(contained * fill.y, height) && width * fill.x >= width, "fill covers the screen and crops the sides");

    const DisplayScale stretch = ComputeDisplayScale(DisplayMode::Stretch, 1.0, width, height);
    Check(Near(stretch.x, 1) && Near(contained * stretch.y, height), "stretch fills the height and keeps the width");

    const DisplayScale tall = ComputeDisplayScale(DisplayMode::Fill, 1.0, 669, 951);
    Check(Near(tall.x, tall.y) && Near(669 / GuestAspect * tall.y, 951), "fill on a portrait screen scales evenly until the height is covered");
    const DisplayScale tallStretch = ComputeDisplayScale(DisplayMode::Stretch, 1.0, 669, 951);
    Check(Near(tallStretch.x, 1) && Near(669 / GuestAspect * tallStretch.y, 951), "stretch on a portrait screen fills the height");

    const DisplayScale wide = ComputeDisplayScale(DisplayMode::Stretch, 1.0, 2400, 1000);
    Check(Near(wide.y, 1) && Near(1000 * GuestAspect * wide.x, 2400), "stretch on a wider screen fills the width");

    const DisplayScale exact = ComputeDisplayScale(DisplayMode::Fill, 1.0, 1920, 1080);
    Check(Near(exact.x, 1) && Near(exact.y, 1), "fill on a 16:9 screen changes nothing");

    Check(Near(ComputeDisplayScale(DisplayMode::Zoom, 1.5, width, height).x, 1.5), "zoom uses the saved level");
    Check(Near(ComputeDisplayScale(DisplayMode::Zoom, 9.0, width, height).x, MaximumZoom), "zoom stops at its maximum");
    Check(Near(ComputeDisplayScale(DisplayMode::Zoom, 0.2, width, height).x, MinimumZoom), "zoom never shrinks below the minimum");
    Check(Near(ComputeDisplayScale(DisplayMode::Zoom, std::nan(""), width, height).x, DefaultZoom), "a missing zoom level means fit");

    Check(Near(StepZoom(DisplayMode::Fit, 1.0, width, height, 1), 1.1), "zooming in from fit adds one step");
    Check(Near(StepZoom(DisplayMode::Fill, 1.0, width, height, 1), 1.3), "zooming in from fill starts at the fill level");
    Check(Near(StepZoom(DisplayMode::Fill, 1.0, width, height, -1), 1.2), "zooming out from fill starts at the fill level");
    Check(Near(StepZoom(DisplayMode::Zoom, 1.5, width, height, -1), 1.4), "zooming out takes one step");
    Check(Near(StepZoom(DisplayMode::Zoom, 1.0, width, height, -1), 0.9), "zooming out from fit takes one step");
    Check(Near(StepZoom(DisplayMode::Zoom, MinimumZoom, width, height, -1), MinimumZoom), "zooming out stops at the minimum");
    Check(Near(StepZoom(DisplayMode::Zoom, MaximumZoom, width, height, 1), MaximumZoom), "zooming in stops at the maximum");

    Check(ParseDisplayMode("fill") == DisplayMode::Fill && ParseDisplayMode("stretch") == DisplayMode::Stretch && ParseDisplayMode("zoom") == DisplayMode::Zoom,
        "saved modes are read back");
    Check(ParseDisplayMode("") == DisplayMode::Fit && ParseDisplayMode("other") == DisplayMode::Fit, "an unknown saved mode means fit");
    Check(DisplayModeName(DisplayMode::Stretch) == "stretch" && DisplayModeName(DisplayMode::Fit) == "fit", "modes are saved by name");

    const DisplayScale empty = ComputeDisplayScale(DisplayMode::Fill, 1.0, 0, 0);
    Check(Near(empty.x, 1) && Near(empty.y, 1), "an empty window is left alone");

    if (failures == 0) std::printf("ok   display modes\n");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
