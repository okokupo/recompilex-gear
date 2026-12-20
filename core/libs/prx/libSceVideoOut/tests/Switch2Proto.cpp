// Switch 2 Pro Controller protocol (Switch2Proto.hpp) on the host: the reports, advertisements, replies and calibration blocks nxkit recorded from real
// controllers (nxkit dm/host/tests/t_switch2.c, MIT, Copyright (c) 2026 seedds) with their expected values, the frame and rumble coding, and the state the
// virtual game controller shows for them.
#include "prx/libSceVideoOut/include/Switch2Proto.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>

namespace {

using namespace Pad::Pro2;

int checks = 0;

void Require(bool condition, const char* message) {
    ++checks;
    if (condition) return;
    std::fprintf(stderr, "switch2_proto: %s\n", message);
    std::exit(1);
}

std::size_t Unhex(const char* h, std::uint8_t* out) {
    std::size_t n = 0;
    for (; h[0] && h[1]; h += 2) {
        unsigned v = 0;
        if (std::sscanf(h, "%2x", &v) != 1) std::exit(2);
        out[n++] = static_cast<std::uint8_t>(v);
    }
    return n;
}

bool Near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }

Report ReportWith(std::uint32_t rawButtons, std::uint16_t lx, std::uint16_t ly, std::uint16_t rx, std::uint16_t ry) {
    std::array<std::uint8_t, 63> b{};
    b.fill(0);
    std::memcpy(b.data() + 4, &rawButtons, 4);
    const std::uint32_t a = static_cast<std::uint32_t>(lx) | static_cast<std::uint32_t>(ly) << 12;
    const std::uint32_t c = static_cast<std::uint32_t>(rx) | static_cast<std::uint32_t>(ry) << 12;
    for (int i = 0; i < 3; i++) {
        b[static_cast<std::size_t>(10 + i)] = static_cast<std::uint8_t>(a >> (8 * i));
        b[static_cast<std::size_t>(13 + i)] = static_cast<std::uint8_t>(c >> (8 * i));
    }
    Report r;
    Require(ParseReport(b.data(), b.size(), &r), "a 63-byte report parses");
    return r;
}

// PadInput's reading of a trigger axis: 0..32767 clamped, scaled to 0..255
int TriggerValue(std::int16_t axis) {
    const int value = axis < 0 ? 0 : static_cast<int>(axis);
    return (value * 255 + 16383) / 32767;
}

void RecordedReports() {
    std::uint8_t b[128];
    std::size_t n;
    Report r;
    // The first report of a left Joy-Con 2 (stick at rest; nothing pressed): the same 63-byte report a Pro Controller 2 sends
    n = Unhex("b3240000000000e0ff0f14d882fff77f000000000000000000edff12ffd6fda70d0015080000000000012ee30200fdff000000000000000000000000000000", b);
    Require(n == 63 && ParseReport(b, n, &r), "a recorded 63-byte report parses");
    Require(r.buttons == 0xE0000000u, "the top three button bits are always set");
    Require(r.lx == 2068 && r.ly == 2093 && r.rx == 2047 && r.ry == 2047, "the sticks come out of the three 12-bit pairs");
    Require(r.batteryMv == U16(b + 0x1F) && r.batteryMv > 3000 && r.batteryMv < 4400, "the battery voltage sits at 0x1F");
    Require(r.clockMs == 0x24b3u, "the clock is the first four bytes");
    Require(!ParseReport(b, 0x3B, &r) && !ParseReport(b, 0x60, &r) && !ParseReport(nullptr, 63, &r), "too short, too long and no buffer parse as nothing");
    Require(ParseReport(b, 0x3C, &r) && ParseReport(b, 0x50, &r), "0x3C and 0x50 bytes are the accepted ends");
    Require(!ParseReport(b, 0, &r) && !ParseReport(b, 1, &r) && !ParseReport(b, 0x51, &r), "0, 1 and 0x51 bytes are not reports");
    Require(!ParseReport(b, 63, nullptr), "no report to fill");
    // With the d-pad's Down pressed (a left Joy-Con 2)
    n = Unhex("48520000000001e0ff0f13e882fff77f000000000000000000b1ff5bfef1fda70d00110800000000000116a9b300fdff8d005d0aef0bf0ffefffe7ff000000", b);
    Require(ParseReport(b, n, &r) && Has(ButtonsOf(r.buttons), Button::Down) && !Has(ButtonsOf(r.buttons), Button::Up), "the d-pad's Down reads as Down");
    Require(r.clockMs == 0x5248u, "the second report's clock");
    // With A pressed: the sticks in their slots
    n = Unhex("722e0000080000e0ff0ffff77ff2a77d000000000000000000a000160002ff880d002608000000000001af628a00fdff000000000000000000000000000000", b);
    Require(ParseReport(b, n, &r) && r.buttons == (0xE0000000u | RawA) && r.rx == 2034 && r.ry == 2010 && r.lx == 2047 && r.ly == 2047, "a recorded report with A");
    Require(ButtonsOf(r.buttons) == Button::East, "the controller's A is the east button");
}

void AllZeroAndButtons() {
    std::array<std::uint8_t, 63> zero{};
    Report r;
    Require(ParseReport(zero.data(), zero.size(), &r), "an all-zero report parses");
    Require(r.clockMs == 0 && r.buttons == 0 && r.lx == 0 && r.ly == 0 && r.rx == 0 && r.ry == 0 && r.batteryMv == 0, "an all-zero report reads as all zero");
    Require(ButtonsOf(0) == Button::None && ButtonsOf(0xE0000000u) == Button::None, "the three always-set bits press nothing");

    struct Bit { std::uint32_t raw; Button button; VirtualButton virtualButton; };
    constexpr Bit bits[] = {
        {RawB, Button::South, VirtualButton::A}, {RawA, Button::East, VirtualButton::B}, {RawY, Button::West, VirtualButton::X}, {RawX, Button::North, VirtualButton::Y},
        {RawL, Button::L, VirtualButton::LeftShoulder}, {RawR, Button::R, VirtualButton::RightShoulder},
        {RawZL, Button::ZL, VirtualButton::Count}, {RawZR, Button::ZR, VirtualButton::Count},
        {RawMinus, Button::Minus, VirtualButton::Back}, {RawPlus, Button::Plus, VirtualButton::Start},
        {RawLStick, Button::L3, VirtualButton::LeftStick}, {RawRStick, Button::R3, VirtualButton::RightStick},
        {RawHome, Button::Home, VirtualButton::Guide}, {RawCapture, Button::Capture, VirtualButton::Misc1},
        {RawUp, Button::Up, VirtualButton::DPadUp}, {RawRight, Button::Right, VirtualButton::DPadRight},
        {RawDown, Button::Down, VirtualButton::DPadDown}, {RawLeft, Button::Left, VirtualButton::DPadLeft},
        {RawGL, Button::GL, VirtualButton::Paddle1}, {RawGR, Button::GR, VirtualButton::Paddle2},
    };
    std::uint32_t covered = 0xE0000000u | RawC;
    for (const auto& bit : bits) {
        covered |= bit.raw;
        const Report single = ReportWith(bit.raw | 0xE0000000u, 2048, 2048, 2048, 2048);
        Require(single.buttons == (bit.raw | 0xE0000000u), "a single button survives the report");
        const Button buttons = ButtonsOf(single.buttons);
        Require(buttons == bit.button, "one raw bit is exactly one button");
        const Cal* cal = nullptr;
        const VirtualState v = VirtualStateOf(buttons, SticksOf(single, cal, cal));
        unsigned pressed = 0;
        for (std::size_t i = 0; i < static_cast<std::size_t>(VirtualButton::Count); ++i) pressed += v.buttons[i];
        if (bit.virtualButton == VirtualButton::Count) {
            Require(pressed == 0, "a trigger presses no virtual button");
            Require(TriggerValue(v.axes[static_cast<std::size_t>(bit.raw == RawZL ? VirtualAxis::LeftTrigger : VirtualAxis::RightTrigger)]) == 255,
                "a pressed trigger reads 255");
            Require(TriggerValue(v.axes[static_cast<std::size_t>(bit.raw == RawZL ? VirtualAxis::RightTrigger : VirtualAxis::LeftTrigger)]) == 0,
                "the other trigger stays 0");
        } else {
            Require(pressed == 1 && v.buttons[static_cast<std::size_t>(bit.virtualButton)] == 1, "one button presses exactly its own virtual button");
        }
        Require(TriggerValue(v.axes[static_cast<std::size_t>(VirtualAxis::LeftTrigger)]) == (bit.raw == RawZL ? 255 : 0) &&
            TriggerValue(v.axes[static_cast<std::size_t>(VirtualAxis::RightTrigger)]) == (bit.raw == RawZR ? 255 : 0), "the triggers follow ZL and ZR only");
    }
    // The bits not covered are the Joy-Con 2 rail buttons (SR/SL) and the three nxkit leaves undefined
    constexpr std::uint32_t rails = 0x10u | 0x20u | 0x100000u | 0x200000u, undefined = 0x1C008000u;
    Require((covered | rails | undefined) == 0xFFFFFFFFu, "every raw bit that is not a Joy-Con rail button is covered");
    const Report c = ReportWith(RawC | 0xE0000000u, 2048, 2048, 2048, 2048);
    Require(ButtonsOf(c.buttons) == Button::C, "the C button reads as C");
    const Cal* cal = nullptr;
    const VirtualState cv = VirtualStateOf(ButtonsOf(c.buttons), SticksOf(c, cal, cal));
    unsigned pressed = 0;
    for (std::uint8_t button : cv.buttons) pressed += button;
    Require(pressed == 0, "the C button reaches no virtual button");

    // Several buttons at once
    const Report many = ReportWith(0xE0000000u | RawA | RawB | RawZR | RawL | RawUp | RawGL, 2048, 2048, 2048, 2048);
    const Button manyButtons = ButtonsOf(many.buttons);
    Require(Has(manyButtons, Button::South) && Has(manyButtons, Button::East) && Has(manyButtons, Button::ZR) && Has(manyButtons, Button::L) &&
        Has(manyButtons, Button::Up) && Has(manyButtons, Button::GL) && !Has(manyButtons, Button::Plus) && !Has(manyButtons, Button::ZL), "several buttons at once");
    const VirtualState mv = VirtualStateOf(manyButtons, SticksOf(many, cal, cal));
    Require(mv.buttons[static_cast<std::size_t>(VirtualButton::A)] && mv.buttons[static_cast<std::size_t>(VirtualButton::B)] &&
        mv.buttons[static_cast<std::size_t>(VirtualButton::LeftShoulder)] && mv.buttons[static_cast<std::size_t>(VirtualButton::DPadUp)] &&
        mv.buttons[static_cast<std::size_t>(VirtualButton::Paddle1)], "several virtual buttons pressed together");
    Require(TriggerValue(mv.axes[static_cast<std::size_t>(VirtualAxis::RightTrigger)]) == 255 && TriggerValue(mv.axes[static_cast<std::size_t>(VirtualAxis::LeftTrigger)]) == 0,
        "only the pressed trigger reads");
    const Report all = ReportWith(0xFFFFFFFFu, 4095, 4095, 4095, 4095);
    const VirtualState av = VirtualStateOf(ButtonsOf(all.buttons), SticksOf(all, cal, cal));
    for (std::size_t i = 0; i < static_cast<std::size_t>(VirtualButton::Count) - 2; ++i) Require(av.buttons[i] == 1, "every button pressed at once lights its virtual button");
    Require(av.buttons[static_cast<std::size_t>(VirtualButton::Paddle3)] == 0 && av.buttons[static_cast<std::size_t>(VirtualButton::Paddle4)] == 0, "the controller has two back buttons, not four");
}

void StickAxes() {
    const Cal* cal = nullptr;   // the typical centre and travel: 2048, 1200 each way
    constexpr std::uint16_t center = 2048, up = center + 1200, down = center - 1200;
    const auto state = [&](std::uint16_t lx, std::uint16_t ly, std::uint16_t rx, std::uint16_t ry) {
        const Report r = ReportWith(0xE0000000u, lx, ly, rx, ry);
        return VirtualStateOf(Button::None, SticksOf(r, cal, cal));
    };
    constexpr std::size_t lx = static_cast<std::size_t>(VirtualAxis::LeftX), ly = static_cast<std::size_t>(VirtualAxis::LeftY);
    constexpr std::size_t rx = static_cast<std::size_t>(VirtualAxis::RightX), ry = static_cast<std::size_t>(VirtualAxis::RightY);
    const VirtualState rest = state(center, center, center, center);
    Require(rest.axes[lx] == 0 && rest.axes[ly] == 0 && rest.axes[rx] == 0 && rest.axes[ry] == 0, "the centre reads 0 on all four axes");
    const VirtualState right = state(up, center, center, center);
    Require(right.axes[lx] == AxisMax && right.axes[ly] == 0 && right.axes[rx] == 0, "the left stick to the right is +32767 on leftx");
    const VirtualState left = state(down, center, center, center);
    Require(left.axes[lx] == -AxisMax && left.axes[ly] == 0, "the left stick to the left is -32767 on leftx");
    const VirtualState upState = state(center, up, center, center);
    Require(upState.axes[lx] == 0 && upState.axes[ly] == -AxisMax, "the left stick pushed up is -32767 on lefty (SDL's y points down)");
    const VirtualState downState = state(center, down, center, center);
    Require(downState.axes[ly] == AxisMax, "the left stick pulled down is +32767 on lefty");
    const VirtualState rightStick = state(center, center, up, down);
    Require(rightStick.axes[rx] == AxisMax && rightStick.axes[ry] == AxisMax && rightStick.axes[lx] == 0, "the right stick's x and y follow the same convention");
    const VirtualState corner = state(up, up, down, up);
    Require(corner.axes[lx] == AxisMax && corner.axes[ly] == -AxisMax && corner.axes[rx] == -AxisMax && corner.axes[ry] == -AxisMax, "a corner reaches full travel on both axes");
    const VirtualState past = state(4095, 4095, 0, 0);
    Require(past.axes[lx] == AxisMax && past.axes[ly] == -AxisMax && past.axes[rx] == -AxisMax && past.axes[ry] == AxisMax, "past the travel clamps to the range");
    // The 12-bit boundary values: 0 and 4095 never leave -32768..32767
    const VirtualState edges = state(0, 4095, 4095, 0);
    for (std::int16_t axis : edges.axes) Require(axis >= AxisMin && axis <= AxisMax, "every axis stays in Sint16 range");
    // The rest offset of a real stick (60 counts) reads 0: the round dead zone
    const VirtualState off = state(center + 60, center - 60, center + 41, center);
    Require(off.axes[lx] == 0 && off.axes[ly] == 0 && off.axes[rx] == 0 && off.axes[ry] == 0, "a stick resting 41 to 60 counts off its centre reads 0");
    // Just past the 10 % dead zone (120 counts) the output starts near 0 and keeps the angle
    const VirtualState edge = state(center + 121, center, center + 200, center + 60);
    Require(edge.axes[lx] > 0 && edge.axes[lx] < 100, "the output grows from 0 at the dead zone's edge");
    Require(edge.axes[rx] > 0 && edge.axes[ry] < 0 && Near(static_cast<float>(-edge.axes[ry]) / static_cast<float>(edge.axes[rx]), 0.3f, 0.002f),
        "the round dead zone keeps the smaller axis in proportion");
}

void Advertisements() {
    std::uint8_t b[64];
    std::size_t n;
    Advert a;
    // As captured from a right Joy-Con 2 in pairing mode (Sync held): payload after the company id
    n = Unhex("0100037e0566200001000000000000000f00000000000000", b);
    Require(ParseAdvert(b, n, &a) && a.vid == VendorId && a.pid == 0x2066 && a.pairing, "a recorded pairing advertisement parses");
    // The same with the Pro Controller 2's product id
    n = Unhex("0100037e0569200001000000000000000f00000000000000", b);
    Require(ParseAdvert(b, n, &a) && a.pid == ProProductId && a.pairing, "a Pro Controller 2 pairing advertisement parses");
    Require(UseOf(a) == AdvertUse::Take, "a controller in pairing mode is taken");
    Require(a.host[0] == 0 && a.host[5] == 0, "pairing mode names no host");
    // A wake toward a host (the six bytes from offset 10): not pairing mode, left alone
    n = Unhex("0100037e0569200001002f20b1f389c80f00000000000000", b);
    Require(ParseAdvert(b, n, &a) && !a.pairing && a.host[0] == 0x2f && a.host[5] == 0xc8, "a wake advertisement names its host");
    Require(UseOf(a) == AdvertUse::Ignore, "a controller waking for some host is left alone");
    n = Unhex("0100037e0567200001000000000000000f00000000000000", b);
    Require(ParseAdvert(b, n, &a) && a.pid == 0x2067, "a left Joy-Con 2's advertisement parses (the transport then skips it)");
    // Not a Switch 2 controller: a wrong vendor id, a short block, no block
    n = Unhex("0100037e0566200001000000000000000f00000000000000", b);
    b[3] = 0x7f;
    Require(!ParseAdvert(b, n, &a), "a wrong vendor id is not a Switch 2 controller");
    Require(!ParseAdvert(b, 15, &a) && !ParseAdvert(b, 0, &a) && !ParseAdvert(nullptr, 20, &a), "a block under 16 bytes is nothing");
    Require(!ParseAdvert(b, n, nullptr), "no advertisement to fill");
    b[3] = 0x7e;
    n = Unhex("0100037e0578200001000000000000000f00000000000000", b);
    Require(!ParseAdvert(b, n, &a), "a product id that is not a Switch 2 controller's is refused");
    Require(ParseAdvert(b, 16, &a) == false, "16 bytes is the least a block needs, and this one is a Switch 2 only with a known product id");
    // The company id sits before the block
    Require(U16(b + 3) == VendorId && CompanyId == 0x0553, "the vendor id sits at 3 in the block after the company id");
    // A block of exactly 16 bytes with the Pro's ids parses
    n = Unhex("0100037e0569200001000000000000000", b);
    Require(n == 16 && ParseAdvert(b, n, &a) && a.pid == ProProductId, "a 16-byte block parses");
}

void CommandsAndReplies() {
    std::uint8_t f[64];
    std::uint8_t p[8];
    MemoryPayload(p, 0x40, AddressInfo);
    Require(p[0] == 0x40 && p[1] == 0x7E && p[4] == 0x00 && p[5] == 0x30 && p[6] == 0x01 && p[7] == 0, "a memory read payload names its length and address");
    Require(Command(f, sizeof f, CommandMemory, SubMemoryRead, p, 8) == 16 && f[0] == 0x02 && f[1] == 0x91 && f[2] == 0x01 && f[3] == 0x04 && f[5] == 8 && f[8] == 0x40,
        "a command frame carries the console's header");
    Require(Command(f, 7, 1, 1, nullptr, 0) == 0 && Command(f, 8, 1, 1, nullptr, 0) == 8, "a frame that does not fit is not written");
    Require(Command(nullptr, 64, 1, 1, nullptr, 0) == 0, "no buffer, no frame");
    std::uint8_t big[8 + 255], payload[255];
    std::memset(payload, 0x5A, sizeof payload);
    std::memset(big, 0, sizeof big);
    Require(Command(f, 8, 1, 1, nullptr, 0xFF + 1) == 0 && Command(f, sizeof f, 1, 1, nullptr, 255) == 0 && Command(big, sizeof big, 1, 1, nullptr, 255) == 0,
        "no payload with a length: no frame");
    Require(Command(big, sizeof big, 1, 1, payload, 255) == 8 + 255 && big[5] == 255 && big[8] == 0x5A && big[262] == 0x5A, "a 255-byte payload fits a 263-byte frame");
    Require(Command(big, 262, 1, 1, payload, 255) == 0, "one byte short is no frame");
    Require(Command(big, sizeof big, 1, 1, nullptr, 0) == 8, "no payload and no length is an 8-byte frame");
    std::uint8_t rep[] = {0x0c, 0x01, 0x01, 0x04, 0x10, 0x78, 0, 0, 0, 0, 0, 0};
    Require(IsReply(rep, sizeof rep, 0x0c) && !IsReply(rep, sizeof rep, 0x09) && !IsReply(rep, 7, 0x0c), "a reply is for the command it starts with, and needs 8 bytes");
    rep[1] = 3;
    Require(!IsReply(rep, sizeof rep, 0x0c), "byte 1 must be 1 or 2");
    rep[1] = 2;
    Require(IsReply(rep, sizeof rep, 0x0c), "a status reply counts");
    Require(!IsReply(nullptr, 8, 0x0c), "no reply data is no reply");
    // The feature and LED commands, as nxkit frames them
    const std::uint8_t feat[4] = {Features, 0, 0, 0};
    Require(Features == 0xA7, "the feature mask is the console's");
    Require(Command(f, sizeof f, CommandFeature, SubFeatureSet, feat, 4) == 12 && f[0] == 0x0C && f[3] == 0x02 && f[5] == 4 && f[8] == 0xA7, "the feature set frame");
    Require(Command(f, sizeof f, CommandFeature, SubFeatureEnable, feat, 4) == 12 && f[3] == 0x04, "the feature enable frame");
    const std::uint8_t leds[4] = {LedPattern[0], 0, 0, 0};
    Require(Command(f, sizeof f, CommandLeds, SubLedsSet, leds, 4) == 12 && f[0] == 0x09 && f[3] == 0x07 && f[8] == 0x01, "the LED frame for player 1");
    Require(LedPattern[1] == 0x03 && LedPattern[7] == 0x06 && LedPattern[0] != LedPattern[7], "the console's player LED patterns");
    Require(AddressInfo == 0x13000u && AddressStick1 == 0x13080u && AddressStick2 == 0x130C0u, "the calibration addresses");
}

void Identity() {
    // The info block of a right Joy-Con 2 (after the reply's 16 header bytes): serial at 2, ids at 18 and 20; here with the Pro Controller 2's id
    std::uint8_t b[64];
    std::size_t n = Unhex("0100484357353130303432333437323400007e0569200108023232", b);
    std::uint16_t vid = 0, pid = 0;
    char serial[15];
    Require(ParseInfo(b, n, &vid, &pid, serial) && vid == VendorId && pid == ProProductId, "the identity block gives Nintendo's vendor id and the Pro Controller 2's product id");
    Require(std::strncmp(serial, "HCW", 3) == 0 && std::strlen(serial) == 14, "the serial is 14 characters");
    Require(!ParseInfo(b, 10, &vid, &pid, serial), "a block under 0x16 bytes is no identity");
    Require(!ParseInfo(nullptr, 0x40, &vid, &pid, serial) && !ParseInfo(b, 0x40, nullptr, &pid, serial) && !ParseInfo(b, 0x40, &vid, nullptr, serial) &&
        !ParseInfo(b, 0x40, &vid, &pid, nullptr), "every out parameter is needed");
    std::memset(b, 0xA5, sizeof b);
    Require(ParseInfo(b, 0x16, &vid, &pid, serial) && serial[0] == '?' && serial[14] == 0, "bytes outside printable ASCII read as ?");
    Require(ParseInfo(b, 0x16, &vid, &pid, serial), "0x16 bytes is the least");
}

void Calibration() {
    std::uint8_t b[128];
    std::size_t n;
    Cal c;
    float x, y;
    // The right Joy-Con 2's factory calibration (first slot): centre 2095, 1999; travel 1175, 1225 up and 1181, 1129 down
    n = Unhex("2ff87c97944c9d9446ffff", b);
    Require(!BlankCal(b, n) && ParseCal(b, n, &c) && c.cx == 2095 && c.cy == 1999 && c.maxx == 1175 && c.maxy == 1225 && c.minx == 1181 && c.miny == 1129, "a recorded calibration parses");
    ApplyCal(&c, 3270, 1999, &x, &y);
    Require(x == 1.f && y == 0.f, "the full travel is 1");
    ApplyCal(&c, 2095 + 20, 1999 - 20, &x, &y);
    Require(x == 0.f && y == 0.f, "inside the dead zone reads 0");
    ApplyCal(&c, 2095 - 1181, 1999 + 2000, &x, &y);
    Require(x == -1.f && y == 1.f, "past the travel clamps");
    ApplyCal(nullptr, 2048, 2048, &x, &y);
    Require(x == 0.f && y == 0.f, "an uncached stick takes the typical centre");
    Require(!ParseCal(b, 8, &c) && !ParseCal(nullptr, 9, &c) && !ParseCal(b, 9, nullptr), "too short or missing calibration is refused");
    n = Unhex("ffffffffffffffffffffff", b);
    Cal blank = DefaultCal();
    Require(BlankCal(b, n) && !ParseCal(b, n, &blank) && !blank.valid, "a blank block is no calibration");
    Require(BlankCal(b, 2) && BlankCal(nullptr, 9), "no block, or under 3 bytes: no calibration");
    ApplyCal(&blank, 2048 + 1200, 2048, &x, &y);
    Require(x == 1.f, "an uncalibrated stick uses the typical travel");
    // The dead zone (nxkit issue #2245)
    const Cal r{2048, 2048, 1200, 1200, 1200, 1200, 1, 0};
    ApplyCal(&r, 2048 + 41, 2048, &x, &y);
    Require(x == 0.f && y == 0.f, "41 counts read 0");
    ApplyCal(&r, 2048 + 60, 2048 - 60, &x, &y);
    Require(x == 0.f && y == 0.f, "85 counts from the centre, inside the round dead zone");
    ApplyCal(&r, 2048 + 121, 2048, &x, &y);
    Require(x > 0.f && x < 0.002f && y == 0.f, "121 counts read almost 0");
    ApplyCal(&r, 2048 + 600, 2048, &x, &y);
    Require(Near(x, 0.4f / 0.9f, 1e-5f), "600 counts read 4/9");
    ApplyCal(&r, 2048 + 200, 2048 + 60, &x, &y);
    Require(x > 0.f && y > 0.f && Near(y / x, 0.3f, 1e-4f), "round: the small y stays in proportion");
    ApplyCal(&r, 2048 - 1200, 2048 + 1200, &x, &y);
    Require(x == -1.f && y == 1.f, "a corner still reaches full x and y");
    ApplyCal(&r, 2048, 2048, 0.f, &x, &y);
    Require(x == 0.f && y == 0.f, "no dead zone at the centre");
    // Stick parameters: a Pro Controller 2's first factory block: dead zone 160 counts, 10.3 % of its travel, its own
    n = Unhex("01add99a555665a0000aa0000ae2200ee2200e9aadd99aadd90aa5500aa5502ff6622ff6620affff" "b36783" "2e665e" "3a065f", b);
    Require(n == StickBlock && ParametersDeadZone(b, n) == 160.f, "the Pro Controller 2's stick parameters give a 160-count dead zone");
    Require(CalFromFlash(b, n, nullptr, 0, &c) == 1 && c.cx == 1971 && c.cy == 2102 && c.maxx == 1582 && c.maxy == 1510 && c.minx == 1594 && c.miny == 1520 && c.dead == 160.f,
        "a Pro Controller 2's factory calibration");
    Require(Near(OwnDeadZoneShare(&c), 160.f / 1551.5f, 1e-5f) && DeadZoneShareOf(&c) == OwnDeadZoneShare(&c), "its own dead zone share is trusted");
    ApplyCal(&c, 1971 + 150, 2102, &x, &y);
    Require(x == 0.f, "150 counts: inside its 160");
    ApplyCal(&c, 1971 + 170, 2102, &x, &y);
    Require(x > 0.f, "170 counts: past it");
    // A user calibration (magic skipped) replaces the centre and travel and keeps the dead zone; a blank one leaves the factory's
    std::uint8_t u[16];
    std::size_t un = Unhex("2ff87c97944c9d9446ffff", u);
    Require(CalFromFlash(b, n, u, un, &c) == 2 && c.cx == 2095 && c.maxx == 1175 && c.dead == 160.f, "the user's calibration wins and the dead zone stays");
    un = Unhex("ffffffffffffffffffffff", u);
    Require(CalFromFlash(b, n, u, un, &c) == 1 && c.cx == 1971 && c.dead == 160.f, "a blank user calibration leaves the factory's");
    // No block, a block without its calibration, or a value no dead zone could be: the default share
    Require(CalFromFlash(nullptr, 0, nullptr, 0, &c) == 0 && c.dead == 0 && !c.valid && DeadZoneShareOf(&c) == DeadZoneShare, "nothing read: the typical stick and the default share");
    Require(CalFromFlash(b, StickParameters, nullptr, 0, &c) == 0 && c.dead == 160.f && !c.valid, "parameters without the calibration: the dead zone only");
    Require(ParametersDeadZone(nullptr, 0) == 0.f && ParametersDeadZone(b, StickParameters - 1) == 0.f, "no parameters, no dead zone");
    std::memset(b, 0xFF, 64);
    Require(ParametersDeadZone(b, 64) == 0.f, "a blank parameter block gives no dead zone");
    Require(Near(DefaultDeadZone(nullptr), DeadZoneShare, 1e-7f), "the default dead zone is 10 %");
    // A dead zone outside 3 %..25 % of the travel is not trusted
    const Cal odd{2048, 2048, 1200, 1200, 1200, 1200, 1, 600.f};
    Require(OwnDeadZoneShare(&odd) == 0.f && DeadZoneShareOf(&odd) == DeadZoneShare, "a 50 % dead zone falls back to the default share");
    // The dead zone helpers on their own
    float ox = 9.f, oy = 9.f;
    ApplyRoundDeadZone(0.5f, 0.25f, 0.f, &ox, &oy);
    Require(ox == 0.5f && oy == 0.25f, "no dead zone passes the axes through");
    ApplyRoundDeadZone(2.f, -3.f, 0.f, &ox, &oy);
    Require(ox == 1.f && oy == -1.f, "each axis is clamped");
    ApplyRoundDeadZone(0.5f, 0.25f, 1.f, &ox, &oy);
    Require(ox == 0.f && oy == 0.f, "a whole dead zone reads 0");
    ApplyRoundDeadZone(0.5f, 0.f, 0.1f, &ox, &oy);
    Require(Near(ox, 0.4f / 0.9f, 1e-6f) && oy == 0.f, "outside the dead zone the travel is rescaled to start at 0");
    ApplyRoundDeadZone(0.05f, -0.05f, 0.1f, &ox, &oy);
    Require(ox == 0.f && oy == 0.f, "inside the round dead zone reads 0");
    // SticksOf with a real calibration: the right stick's centre
    Report rep;
    rep.rx = 1971; rep.ry = 2102;
    const Cal left = DefaultCal(), right{1971, 2102, 1582, 1510, 1594, 1520, 1, 160.f};
    const Sticks s = SticksOf(rep, &left, &right);
    Require(s.x[1] == 0 && s.y[1] == 0, "a stick at its calibrated centre reads 0");
    rep.rx = 1971 + 150; rep.ry = 2102;
    const Sticks inside = SticksOf(rep, &left, &right);
    Require(inside.x[1] == 0 && inside.y[1] == 0, "150 counts along x is inside the stick's 160-count dead zone");
    rep.rx = 1971 + 170; rep.ry = 2102;
    const Sticks outside = SticksOf(rep, &left, &right);
    Require(outside.x[1] > 0 && outside.x[1] < 2000 && outside.y[1] == 0, "170 counts along x is past it, reading a few percent");
    rep.rx = 1971; rep.ry = 2102 + 170;
    const Sticks up = SticksOf(rep, &left, &right);
    Require(up.y[1] > 0 && up.x[1] == 0, "170 counts along y is past it too (y up is positive in Sticks)");
}

void Rumble() {
    Require(FrequencyCode(110) == 333 && FrequencyCode(220) == 429 && FrequencyCode(160) == 385 && FrequencyCode(320) == 0x1E1, "the frequency code as the console rounds it");
    Require(FrequencyCode(1) == 0 && FrequencyCode(1e6f) == 1023 && FrequencyCode(std::numeric_limits<float>::quiet_NaN()) == 0 && Near(FrequencyHz(429), 220.f, 0.01f),
        "out of range and NaN clamp to the ends");
    Require(FrequencyCode(9.935f) == 0 && FrequencyCode(16034.f) == 1023 && FrequencyCode(-1.f) == 0 && FrequencyCode(1e9f) == 1023, "the clamped ends");
    Require(Near(FrequencyHz(333), 110.f, 0.01f) && Near(FrequencyHz(429), 220.f, 0.01f), "96 steps an octave, 333 at 110 Hz");
    Require(AmplitudeCode(0.25f) == 256 && AmplitudeCode(0.5f) == 511 && AmplitudeCode(0.0004f) == 0 && AmplitudeCode(0.0006f) == 1 && AmplitudeCode(2.f) == 1023 && AmplitudeCode(-1.f) == 0,
        "the amplitude code: truncated, then the nearer of it and the next");
    Require(AmplitudeCode(std::numeric_limits<float>::quiet_NaN()) == 0 && AmplitudeCode(0.f) == 0 && AmplitudeCode(1.f) == 1023, "NaN, 0 and 1");
    {
        const std::uint16_t c = FrequencyCode(482.6f);
        Require(std::fabs(FrequencyHz(c) - 482.6f) <= std::fabs(FrequencyHz(static_cast<std::uint16_t>(c + 1)) - 482.6f), "the nearer code is chosen");
    }
    const Haptic quiet = HapticFrom(0, 160, 0, 320);
    Require(!HapticOn(quiet) && quiet.lowHz == 385 && quiet.highHz == 481, "a quiet sample still names its frequencies");
    const Haptic full = HapticFrom(1, 160, 1, 320);
    Require(full.lowAmp == 1023 && full.highAmp == 1023 && HapticOn(full), "full amplitude is 1023");
    const Haptic wild = HapticFrom(5, 9000, -1, 0);
    Require(wild.lowAmp == 1023 && wild.lowHz == FrequencyCode(9000) && wild.highAmp == 0 && wild.highHz == 0, "out of range amplitudes clamp as the console codes them");
    const Haptic nan = HapticFrom(std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::quiet_NaN(), 0.25f, std::numeric_limits<float>::infinity());
    Require(nan.lowAmp == 0 && nan.lowHz == 0 && nan.highAmp == 256 && nan.highHz == 1023, "NaN and infinity as nxkit's test has them");
    // Packing: 40 bits little endian, low band first
    std::uint8_t packed[5];
    PackHaptic(Haptic{0x155, 0x2AA, 0x3CC, 0x3DD}, packed);
    const std::uint64_t want = 0x155ull | 0x2AAull << 10 | 0x3CCull << 20 | 0x3DDull << 30;
    std::uint64_t got = 0;
    for (int i = 0; i < 5; i++) got |= static_cast<std::uint64_t>(packed[static_cast<std::size_t>(i)]) << (8 * i);
    Require(got == want, "a sample packs its four 10-bit fields little endian");
    PackHaptic(Haptic{0x7FF, 0x7FF, 0x7FF, 0x7FF}, packed);
    Require(packed[0] == 0xFF && packed[1] == 0xFF && packed[2] == 0xFF && packed[3] == 0xFF && packed[4] == 0xFF, "each field is masked to 10 bits: 40 bits in all");
    // A packet of three samples per actuator: 33 bytes, the block header 0x40 | 3 << 4 | sequence
    std::uint8_t pk[33];
    const Haptic strong = HapticFrom(1, 160, 1, 320), soft = HapticFrom(0.25f, 160, 0, 320);
    const Haptic three[3] = {strong, soft, strong};
    Require(RumblePacket3(pk, three, three, 2) == 33 && pk[0] == 0x00 && pk[1] == 0x72 && pk[17] == 0x72, "a packet is 33 bytes with two block headers");
    PackHaptic(strong, packed);
    Require(std::memcmp(pk + 2, packed, 5) == 0, "the first sample follows the header");
    PackHaptic(soft, packed);
    Require(std::memcmp(pk + 7, packed, 5) == 0, "the second sample is the soft one");
    PackHaptic(strong, packed);
    Require(std::memcmp(pk + 12, packed, 5) == 0 && std::memcmp(pk + 18, packed, 5) == 0, "the third and the second actuator's first");
    Require(RumblePacket3(pk, three, three, 0x1F) == 33 && pk[1] == 0x7F, "the sequence is 4 bits");
    // The console's cap
    float lo = 0.8f, hi = 0.7f;
    CapRumble(&lo, &hi);
    Require(Near(lo + hi, 0.98f, 1e-5f) && Near(lo / hi, 0.8f / 0.7f, 1e-4f), "over 1: scaled to 0.98 together");
    lo = 0.5f; hi = 0.1f;
    CapRumble(&lo, &hi);
    Require(Near(lo, 0.49f, 1e-6f) && Near(hi, 0.098f, 1e-6f), "under 1: each scaled by 0.98");
    // The packets the transport sends
    Require(RumblePacket(pk, 1.f, 0.5f, 3) == 33 && pk[1] == 0x73 && pk[17] == 0x73, "a rumble packet names its sequence in both blocks");
    lo = 1.f; hi = 0.5f;
    CapRumble(&lo, &hi);
    const Haptic expected = HapticFrom(lo, 160.f, hi, 320.f);
    PackHaptic(expected, packed);
    Require(std::memcmp(pk + 2, packed, 5) == 0 && std::memcmp(pk + 18, packed, 5) == 0 && std::memcmp(pk + 28, packed, 5) == 0, "both grips play the low and high band under the cap");
    Require(SilentRumblePacket(pk, 7) == 33 && pk[1] == 0x77 && pk[2] == 0 && pk[6] == 0 && pk[18] == 0 && pk[22] == 0 && pk[32] == 0, "a silent packet is all zero samples");
    // A packet that ends a buzz is quiet
    const Haptic silent{};
    Require(!HapticOn(silent), "a zeroed sample is quiet");
}

void VirtualLayout() {
    Require(static_cast<std::size_t>(VirtualButton::Paddle4) == 19 && static_cast<std::size_t>(VirtualButton::Count) == 20, "20 virtual buttons: A to paddle 4");
    Require(static_cast<std::size_t>(VirtualAxis::RightTrigger) == 5 && static_cast<std::size_t>(VirtualAxis::Count) == 6, "6 virtual axes");
    const VirtualState rest;
    Require(rest.axes[static_cast<std::size_t>(VirtualAxis::LeftTrigger)] == AxisMin && rest.axes[static_cast<std::size_t>(VirtualAxis::RightTrigger)] == AxisMin,
        "the triggers start at rest, at the minimum");
    Require(TriggerValue(rest.axes[static_cast<std::size_t>(VirtualAxis::LeftTrigger)]) == 0 && TriggerValue(AxisMax) == 255, "a trigger reads 0 at rest and 255 at full");
    Require(AxisMin == -32768 && AxisMax == 32767, "SDL's axis range");
    unsigned pressed = 0;
    for (std::uint8_t button : rest.buttons) pressed += button;
    Require(pressed == 0, "no button pressed at rest");
    // The virtual state never leaves Sint16 whatever the sticks
    const Sticks extreme{{AxisMax, AxisMin}, {AxisMin, AxisMax}};
    const VirtualState v = VirtualStateOf(Button::None, extreme);
    Require(v.axes[static_cast<std::size_t>(VirtualAxis::LeftY)] == AxisMax && v.axes[static_cast<std::size_t>(VirtualAxis::RightY)] == -AxisMax,
        "a stick below -32767 is held at the minimum before the flip");
}

}

int main() {
    RecordedReports();
    AllZeroAndButtons();
    StickAxes();
    Advertisements();
    CommandsAndReplies();
    Identity();
    Calibration();
    Rumble();
    VirtualLayout();
    std::printf("switch2_proto: ok (%d checks)\n", checks);
    return 0;
}
