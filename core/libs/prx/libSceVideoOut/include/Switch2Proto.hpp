// Nintendo Switch 2 Pro Controller (Pro Controller 2) over Bluetooth LE: the protocol, as much of it as the controller needs to be a game controller.
//
// Ported from nxkit (https://github.com/okokupo/nxkit), MIT License, Copyright (c) 2026 seedds, at commit 93b49ba2ec65a4a53329fd36fec546b304a78a01
// (branch sw2-wake-20261210): dm/host/switch2_proto.h (identifiers, report and advertisement parsing, command framing, the identity block, stick calibration,
// rumble coding) and dm/host/stick_deadzone.h (the round stick dead zone). nxkit's file names the community reverse engineering the protocol comes from.
// Pure C++ so a host test checks it anywhere (tests/Switch2Proto.cpp); Pro2Ble.mm is the CoreBluetooth transport that uses it.
//
// Left out on purpose, as the controller is one game controller here: the Joy-Con 2 pairing, gestures, side reports and console command channel, the pairing
// (bonding) and factory shipping mode commands, the gyro (the virtual controller cannot carry motion), the mouse sensor and the back paddle sequencer.
#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_SWITCH2PROTO_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_SWITCH2PROTO_HPP

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace Pad::Pro2 {

inline constexpr std::uint16_t CompanyId = 0x0553;   // Nintendo's Bluetooth company id, first two bytes of the manufacturer data
inline constexpr std::uint16_t VendorId = 0x057E;    // Nintendo's USB vendor id
inline constexpr std::uint16_t ProProductId = 0x2069;   // the Pro Controller 2 (a Joy-Con 2 is 0x2067 left, 0x2066 right)

// GATT characteristics of the proprietary service (not standard HID). Every write is Write Without Response.
inline constexpr char InputUuid[] = "AB7DE9BE-89FE-49AD-828F-118F09DF7FD2";    // notifications: 63-byte input reports
inline constexpr char CommandUuid[] = "649D4AC9-8EB7-4E6C-AF44-1EA54FE5F005";  // commands
inline constexpr char ReplyUuid[] = "C765A961-D9D8-4D36-A20A-5315B111836A";    // command replies (notifications)
inline constexpr char VibrationUuid[] = "CC483F51-9258-427D-A939-630C31F72B05";   // vibration

inline constexpr std::uint8_t CommandMemory = 0x02, CommandLeds = 0x09, CommandFeature = 0x0C;
inline constexpr std::uint8_t SubMemoryRead = 0x04, SubLedsSet = 0x07, SubFeatureSet = 0x02, SubFeatureEnable = 0x04;
// Features to switch on: buttons, sticks, motion, battery current and the magnetometer (the mask the console uses)
inline constexpr std::uint8_t Features = 0x01 | 0x02 | 0x04 | 0x20 | 0x80;
inline constexpr std::uint32_t AddressInfo = 0x00013000u, AddressStick1 = 0x00013080u, AddressStick2 = 0x000130C0u;
inline constexpr std::uint32_t AddressUserStick1 = 0x001FC042u, AddressUserStick2 = 0x001FC062u;
inline constexpr std::size_t StickParameters = 0x28;   // each stick's factory block: its stick parameters, then its calibration (9 bytes)
inline constexpr std::size_t StickBlock = StickParameters + 9;

// Raw button bits (32-bit little endian at report offset 4; the top three bits are always set). A and B are the controller's own letters.
inline constexpr std::uint32_t RawY = 0x1, RawX = 0x2, RawB = 0x4, RawA = 0x8, RawR = 0x40, RawZR = 0x80, RawMinus = 0x100, RawPlus = 0x200,
    RawRStick = 0x400, RawLStick = 0x800, RawHome = 0x1000, RawCapture = 0x2000, RawC = 0x4000,
    RawDown = 0x10000, RawUp = 0x20000, RawRight = 0x40000, RawLeft = 0x80000, RawL = 0x400000, RawZL = 0x800000, RawGR = 0x1000000, RawGL = 0x2000000;

// The controller's buttons as one mask. The face buttons are named by position (south, east, west, north): the controller prints B, A, Y, X there.
enum class Button : std::uint32_t {
    None = 0,
    South = 1u << 0, East = 1u << 1, West = 1u << 2, North = 1u << 3,
    L = 1u << 4, R = 1u << 5, ZL = 1u << 6, ZR = 1u << 7,
    Minus = 1u << 8, Plus = 1u << 9, L3 = 1u << 10, R3 = 1u << 11,
    Home = 1u << 12, Capture = 1u << 13, C = 1u << 14,
    Up = 1u << 15, Right = 1u << 16, Down = 1u << 17, Left = 1u << 18,
    GL = 1u << 19, GR = 1u << 20   // the two back buttons
};
constexpr Button operator|(Button a, Button b) { return static_cast<Button>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b)); }
constexpr Button& operator|=(Button& a, Button b) { a = a | b; return a; }
constexpr bool Has(Button buttons, Button button) { return (static_cast<std::uint32_t>(buttons) & static_cast<std::uint32_t>(button)) != 0; }

inline constexpr std::uint16_t U16(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] | static_cast<std::uint16_t>(p[1]) << 8); }
inline constexpr std::uint32_t U32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 | static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}
inline constexpr std::int16_t S16(const std::uint8_t* p) { return static_cast<std::int16_t>(U16(p)); }

struct Report {
    std::uint32_t clockMs = 0, buttons = 0;
    std::uint16_t lx = 0, ly = 0, rx = 0, ry = 0;   // the sticks, 12-bit raw counts
    std::uint16_t batteryMv = 0;
};

// A 63-byte input notification (the same characteristic also carries longer audio packets; the length tells them apart). Anything shorter than 0x3C or
// longer than 0x50 is not an input report: nothing is read from it.
inline bool ParseReport(const std::uint8_t* d, std::size_t n, Report* r) {
    if (!d || !r) return false;
    *r = Report{};
    if (n < 0x3C || n > 0x50) return false;
    r->clockMs = U32(d);
    r->buttons = U32(d + 4);
    const std::uint32_t a = static_cast<std::uint32_t>(d[10]) | static_cast<std::uint32_t>(d[11]) << 8 | static_cast<std::uint32_t>(d[12]) << 16;
    const std::uint32_t b = static_cast<std::uint32_t>(d[13]) | static_cast<std::uint32_t>(d[14]) << 8 | static_cast<std::uint32_t>(d[15]) << 16;
    r->lx = static_cast<std::uint16_t>(a & 0xFFF); r->ly = static_cast<std::uint16_t>(a >> 12);
    r->rx = static_cast<std::uint16_t>(b & 0xFFF); r->ry = static_cast<std::uint16_t>(b >> 12);
    r->batteryMv = U16(d + 0x1F);
    return true;
}

// The report's buttons as a Button mask
constexpr Button ButtonsOf(std::uint32_t raw) {
    Button m = Button::None;
    if (raw & RawB) m |= Button::South;
    if (raw & RawA) m |= Button::East;
    if (raw & RawY) m |= Button::West;
    if (raw & RawX) m |= Button::North;
    if (raw & RawL) m |= Button::L;
    if (raw & RawR) m |= Button::R;
    if (raw & RawZL) m |= Button::ZL;
    if (raw & RawZR) m |= Button::ZR;
    if (raw & RawMinus) m |= Button::Minus;
    if (raw & RawPlus) m |= Button::Plus;
    if (raw & RawLStick) m |= Button::L3;
    if (raw & RawRStick) m |= Button::R3;
    if (raw & RawHome) m |= Button::Home;
    if (raw & RawCapture) m |= Button::Capture;
    if (raw & RawC) m |= Button::C;
    if (raw & RawUp) m |= Button::Up;
    if (raw & RawRight) m |= Button::Right;
    if (raw & RawDown) m |= Button::Down;
    if (raw & RawLeft) m |= Button::Left;
    if (raw & RawGL) m |= Button::GL;
    if (raw & RawGR) m |= Button::GR;
    return m;
}

// Command frame: cmd, 0x91, transport 0x01 (Bluetooth), subcommand, 0, payload length, 0, 0, payload. Returns the frame length, 0 when it does not fit.
inline std::size_t Command(std::uint8_t* out, std::size_t cap, std::uint8_t cmd, std::uint8_t sub, const std::uint8_t* payload, std::size_t n) {
    if (!out || (!payload && n) || n > 0xFF || cap < 8 + n) return 0;
    out[0] = cmd; out[1] = 0x91; out[2] = 0x01; out[3] = sub; out[4] = 0; out[5] = static_cast<std::uint8_t>(n); out[6] = out[7] = 0;
    if (n) std::memcpy(out + 8, payload, n);
    return 8 + n;
}
// Memory read payload: length, 0x7E, 0, 0, address (little endian). The reply is the 8-byte frame header, the same 8 bytes echoed, then the data.
inline void MemoryPayload(std::uint8_t out[8], std::uint8_t len, std::uint32_t addr) {
    out[0] = len; out[1] = 0x7E; out[2] = out[3] = 0;
    out[4] = static_cast<std::uint8_t>(addr); out[5] = static_cast<std::uint8_t>(addr >> 8);
    out[6] = static_cast<std::uint8_t>(addr >> 16); out[7] = static_cast<std::uint8_t>(addr >> 24);
}
inline constexpr std::size_t ReplyData = 16;   // offset of the data in a memory-read reply
// A command reply is for command cmd when it starts with it and byte 1 is 1 (done) or 2 (status)
inline bool IsReply(const std::uint8_t* d, std::size_t n, std::uint8_t cmd) { return d && n >= 8 && d[0] == cmd && (d[1] == 1 || d[1] == 2); }

// Advertisement (manufacturer data after the two company-id bytes): vendor id at 3, product id at 5; six bytes from offset 10 are the host the controller
// wakes toward (little endian), all zero in pairing mode (Sync held until the player lights sweep)
struct Advert {
    std::uint16_t vid = 0, pid = 0;
    bool pairing = false;
    std::uint8_t host[6] = {};
};
inline bool ParseAdvert(const std::uint8_t* d, std::size_t n, Advert* a) {
    if (!d || !a) return false;
    *a = Advert{};
    if (n < 16) return false;
    a->vid = U16(d + 3); a->pid = U16(d + 5);
    a->pairing = true;
    for (int i = 10; i < 16; i++) {
        a->host[static_cast<std::size_t>(i - 10)] = d[static_cast<std::size_t>(i)];
        if (d[static_cast<std::size_t>(i)]) a->pairing = false;
    }
    return a->vid == VendorId && (a->pid == ProProductId || a->pid == 0x2067 || a->pid == 0x2066);
}
// What the host does with an advertisement. host: this host's Bluetooth address (little endian), NULL when it cannot be known (iOS has no API for it).
// In pairing mode the controller is used without pairing (Take), as nothing can bond it to an address this host does not have; a wake toward another host
// (a nearby Switch 2) is left alone, and nothing is written to it.
enum class AdvertUse : std::uint8_t { Ignore, Take };
inline AdvertUse UseOf(const Advert& a) { return a.pairing ? AdvertUse::Take : AdvertUse::Ignore; }

// The controller info block (0x40 bytes at AddressInfo): serial at 2 (14 characters), vendor id at 18, product id at 20
inline bool ParseInfo(const std::uint8_t* d, std::size_t n, std::uint16_t* vid, std::uint16_t* pid, char serial[15]) {
    if (!d || !vid || !pid || !serial || n < 0x16) return false;
    *vid = U16(d + 18); *pid = U16(d + 20);
    std::memcpy(serial, d + 2, 14);
    serial[14] = 0;
    for (int i = 0; i < 14; i++) if (serial[i] < 0x20 || serial[i] > 0x7e) serial[i] = '?';
    return true;
}

// ---- Stick calibration ----
struct Cal {
    float cx = 2048, cy = 2048, maxx = 1200, maxy = 1200, minx = 1200, miny = 1200;
    int valid = 0;
    float dead = 0;   // the stick's own dead zone in raw counts, 0 when unknown
};
inline Cal DefaultCal() { return Cal{}; }
inline bool BlankCal(const std::uint8_t* d, std::size_t n) { return !d || n < 3 || (d[0] == 0xFF && d[1] == 0xFF && d[2] == 0xFF); }
// Stick calibration (0x0B bytes): centre, maximum and minimum travel, each a packed 12-bit pair
inline bool ParseCal(const std::uint8_t* d, std::size_t n, Cal* c) {
    if (!d || !c || n < 9 || BlankCal(d, n)) return false;
    const std::uint32_t p = static_cast<std::uint32_t>(d[0]) | static_cast<std::uint32_t>(d[1]) << 8 | static_cast<std::uint32_t>(d[2]) << 16;
    const std::uint32_t q = static_cast<std::uint32_t>(d[3]) | static_cast<std::uint32_t>(d[4]) << 8 | static_cast<std::uint32_t>(d[5]) << 16;
    const std::uint32_t r = static_cast<std::uint32_t>(d[6]) | static_cast<std::uint32_t>(d[7]) << 8 | static_cast<std::uint32_t>(d[8]) << 16;
    c->cx = static_cast<float>(p & 0xFFF); c->cy = static_cast<float>(p >> 12);
    c->maxx = static_cast<float>(q & 0xFFF); c->maxy = static_cast<float>(q >> 12);   // travel above and below the centre, not absolute positions
    c->minx = static_cast<float>(r & 0xFFF); c->miny = static_cast<float>(r >> 12);
    c->valid = c->maxx > 100 && c->maxy > 100 && c->minx > 100 && c->miny > 100;
    return c->valid != 0;
}
// Stick parameters (StickParameters bytes before each stick's calibration): a format byte, then 13 packed 12-bit pairs, x and y, the model's stick
// constants. The third pair is taken as the dead zone: about 10 % of the nominal travel on a Pro Controller 2. Returns the dead zone in raw counts,
// 0 for a block that is blank, too short or not of that shape.
inline float ParametersDeadZone(const std::uint8_t* d, std::size_t n) {
    if (!d || n < StickParameters || d[0] == 0xFF) return 0;
    const std::uint8_t* t = d + 1 + 3 * 2;   // the third pair
    const std::uint32_t p = static_cast<std::uint32_t>(t[0]) | static_cast<std::uint32_t>(t[1]) << 8 | static_cast<std::uint32_t>(t[2]) << 16;
    const std::uint32_t x = p & 0xFFF, y = p >> 12;
    if (x != y || x == 0 || x == 0xFFF) return 0;   // the pairs of these values hold the same x and y
    return static_cast<float>(x);
}
// One stick's calibration from its factory block and its user calibration (0x0B bytes, blank unless the stick was calibrated on a console; either may be
// NULL): the user's centre and travel when set, else the factory's, and the dead zone from the parameters either way. Returns 2 for the user's
// calibration, 1 for the factory's, 0 for none (c keeps the typical travel, DefaultCal, and any dead zone read).
inline int CalFromFlash(const std::uint8_t* block, std::size_t n, const std::uint8_t* user, std::size_t un, Cal* c) {
    *c = DefaultCal();
    Cal t;
    if (block && n >= StickParameters) c->dead = ParametersDeadZone(block, n);
    const float dead = c->dead;
    if (user && ParseCal(user, un, &t)) { *c = t; c->dead = dead; return 2; }
    if (block && n >= StickBlock && ParseCal(block + StickParameters, n - StickParameters, &t)) { *c = t; c->dead = dead; return 1; }
    return 0;
}
// The share of the travel a stick's dead zone takes when the stick has none of its own (none read, or one outside DeadZoneMin..DeadZoneMax)
inline constexpr float DeadZoneShare = 0.10f, DeadZoneMin = 0.03f, DeadZoneMax = 0.25f;
// The stick's own dead zone as a share of its mean travel, 0 when it has none to trust
inline float OwnDeadZoneShare(const Cal* c) {
    const float travel = (c->maxx + c->minx + c->maxy + c->miny) / 4, share = travel > 0 ? c->dead / travel : 0;
    return share >= DeadZoneMin && share <= DeadZoneMax ? share : 0;
}
inline float DeadZoneShareOf(const Cal* c) { const float own = OwnDeadZoneShare(c); return own > 0 ? own : DeadZoneShare; }
inline float DefaultDeadZone(const Cal* c) {
    Cal d;
    if (!c || !c->valid) { d = DefaultCal(); if (c) d.dead = c->dead; c = &d; }
    return DeadZoneShareOf(c);
}
// Radial dead zone on normalized axes: inside dz reads centered; outside dz the remaining travel is rescaled to start at 0 while preserving angle, and
// each axis is clamped to -1..1
inline void ApplyRoundDeadZone(float x, float y, float dz, float* ox, float* oy) {
    if (dz <= 0.f) {
        *ox = std::fmax(-1.f, std::fmin(1.f, x));
        *oy = std::fmax(-1.f, std::fmin(1.f, y));
        return;
    }
    if (dz >= 1.f) { *ox = *oy = 0.f; return; }
    const float r = std::hypot(x, y);
    if (r <= dz) { *ox = *oy = 0.f; return; }
    const float k = (r - dz) / ((1.f - dz) * r);
    *ox = std::fmax(-1.f, std::fmin(1.f, x * k));
    *oy = std::fmax(-1.f, std::fmin(1.f, y * k));
}
// A stick in -1..1 (x right, y up): each axis over its travel on that side of the centre, then a round dead zone (the stick's own, or DefaultDeadZone).
// A stick that comes to rest a little off its centre reads 0, and the output grows from 0 at the dead zone's edge.
inline void ApplyCal(const Cal* c, std::uint16_t rawx, std::uint16_t rawy, float dead, float* x, float* y) {
    Cal d;
    if (!c || !c->valid) { d = DefaultCal(); if (c) d.dead = c->dead; c = &d; }
    const float sx = static_cast<float>(rawx) - c->cx, sy = static_cast<float>(rawy) - c->cy;
    const float tx = sx >= 0 ? c->maxx : c->minx, ty = sy >= 0 ? c->maxy : c->miny;
    const float nx = tx > 0 ? sx / tx : 0, ny = ty > 0 ? sy / ty : 0;
    ApplyRoundDeadZone(nx, ny, dead, x, y);
}
inline void ApplyCal(const Cal* c, std::uint16_t rawx, std::uint16_t rawy, float* x, float* y) { ApplyCal(c, rawx, rawy, DefaultDeadZone(c), x, y); }

inline constexpr std::int32_t StickMax = 32767;
// The two sticks of a report in -StickMax..StickMax (x right, y up), each with its calibration
struct Sticks {
    std::int32_t x[2] = {0, 0}, y[2] = {0, 0};
};
inline Sticks SticksOf(const Report& r, const Cal* left, const Cal* right) {
    Sticks s;
    const Cal* cal[2] = {left, right};
    const std::uint16_t raw[2][2] = {{r.lx, r.ly}, {r.rx, r.ry}};
    for (int i = 0; i < 2; i++) {
        const Cal* c = cal[static_cast<std::size_t>(i)];
        float x, y;
        ApplyCal(c, raw[i][0], raw[i][1], DefaultDeadZone(c), &x, &y);
        s.x[static_cast<std::size_t>(i)] = static_cast<std::int32_t>(std::lrintf(x * static_cast<float>(StickMax)));
        s.y[static_cast<std::size_t>(i)] = static_cast<std::int32_t>(std::lrintf(y * static_cast<float>(StickMax)));
    }
    return s;
}

// Player LED patterns of the console for players 1..8
// ---- The state of the virtual game controller the controller is shown as ----
// Buttons and axes in SDL's order (SDL_CONTROLLER_BUTTON_*, SDL_CONTROLLER_AXIS_*): the virtual device declares exactly these, and SDL's own mapping for a
// virtual device gives its i-th declared button and axis SDL's i-th button and axis. Pro2Ble.mm checks SDL's constants against these values.
enum class VirtualButton : std::size_t {
    A = 0, B, X, Y, Back, Guide, Start, LeftStick, RightStick, LeftShoulder, RightShoulder, DPadUp, DPadDown, DPadLeft, DPadRight, Misc1,
    Paddle1, Paddle2, Paddle3, Paddle4, Count
};
enum class VirtualAxis : std::size_t { LeftX = 0, LeftY, RightX, RightY, LeftTrigger, RightTrigger, Count };
inline constexpr std::int16_t AxisMin = -32768, AxisMax = 32767;
struct VirtualState {
    std::int16_t axes[static_cast<std::size_t>(VirtualAxis::Count)] = {0, 0, 0, 0, AxisMin, AxisMin};
    std::uint8_t buttons[static_cast<std::size_t>(VirtualButton::Count)] = {};
};
// The controller's buttons and sticks as the virtual controller's state. By SDL's convention for a controller with Xbox-layout letters the face buttons
// are taken by position (A south, B east, X west, Y north), which puts the controller's B on Cross, its A on Circle, its Y on Square and its X on Triangle
// after PadInput's default mapping. The triggers are digital: SDL wants a trigger axis to span the whole range, minimum at rest. y is down in SDL and up
// in Sticks. The C (GameChat) button has no SDL button and is left out.
inline VirtualState VirtualStateOf(Button b, const Sticks& s) {
    VirtualState v;
    const auto axis = [](std::int32_t value) {
        const auto clamped = value < AxisMin ? static_cast<std::int32_t>(AxisMin) : value > AxisMax ? static_cast<std::int32_t>(AxisMax) : value;
        return static_cast<std::int16_t>(clamped);
    };
    const auto press = [&v, b](VirtualButton target, Button bit) { v.buttons[static_cast<std::size_t>(target)] = Has(b, bit) ? 1 : 0; };
    press(VirtualButton::A, Button::South); press(VirtualButton::B, Button::East); press(VirtualButton::X, Button::West); press(VirtualButton::Y, Button::North);
    press(VirtualButton::Back, Button::Minus); press(VirtualButton::Guide, Button::Home); press(VirtualButton::Start, Button::Plus);
    press(VirtualButton::LeftStick, Button::L3); press(VirtualButton::RightStick, Button::R3);
    press(VirtualButton::LeftShoulder, Button::L); press(VirtualButton::RightShoulder, Button::R);
    press(VirtualButton::DPadUp, Button::Up); press(VirtualButton::DPadDown, Button::Down);
    press(VirtualButton::DPadLeft, Button::Left); press(VirtualButton::DPadRight, Button::Right);
    press(VirtualButton::Misc1, Button::Capture);   // SDL names the Switch Pro controller's capture button as misc1's example
    press(VirtualButton::Paddle1, Button::GL); press(VirtualButton::Paddle2, Button::GR);
    const std::size_t lx = static_cast<std::size_t>(VirtualAxis::LeftX), ly = static_cast<std::size_t>(VirtualAxis::LeftY);
    const std::size_t rx = static_cast<std::size_t>(VirtualAxis::RightX), ry = static_cast<std::size_t>(VirtualAxis::RightY);
    v.axes[lx] = axis(s.x[0]); v.axes[ly] = axis(-s.y[0]); v.axes[rx] = axis(s.x[1]); v.axes[ry] = axis(-s.y[1]);
    v.axes[static_cast<std::size_t>(VirtualAxis::LeftTrigger)] = Has(b, Button::ZL) ? AxisMax : AxisMin;
    v.axes[static_cast<std::size_t>(VirtualAxis::RightTrigger)] = Has(b, Button::ZR) ? AxisMax : AxisMin;
    return v;
}

inline constexpr std::uint8_t LedPattern[8] = {0x01, 0x03, 0x07, 0x0F, 0x09, 0x05, 0x0D, 0x06};

// ---- Vibration ----
// The report is a zero byte, then a 16-byte block per actuator (the Pro Controller 2's second block is its right grip): 0x40 | the number of samples
// (1 to 3) << 4 | a 4-bit sequence, then that many five-byte samples, played in turn. A sample is two bands, low then high, each a 10-bit frequency code
// and a 10-bit amplitude, 40 bits little endian. The frequency code is logarithmic, 96 steps an octave with code 333 at 110 Hz; the amplitude is linear,
// 1023 at full.
struct Haptic {
    std::uint16_t lowHz = 0, lowAmp = 0, highHz = 0, highAmp = 0;   // *_Hz: the frequency code (FrequencyCode), *_Amp: 0..1023
};
inline void PackHaptic(const Haptic& v, std::uint8_t out[5]) {
    const std::uint64_t x = static_cast<std::uint64_t>(v.lowHz & 0x3FF) | static_cast<std::uint64_t>(v.lowAmp & 0x3FF) << 10 |
        static_cast<std::uint64_t>(v.highHz & 0x3FF) << 20 | static_cast<std::uint64_t>(v.highAmp & 0x3FF) << 30;
    for (int i = 0; i < 5; i++) out[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(x >> (8 * i));
}
inline float FrequencyHz(std::uint16_t code) { return 110.f * std::exp2((static_cast<float>(code) - 333.f) / 96.f); }
// Hz to code as the console rounds it: the hertz clamped to 9.935..16034, the code truncated, then of it and the next one the one whose frequency is nearer
inline std::uint16_t FrequencyCode(float hz) {
    if (!(hz >= 9.935f)) hz = 9.935f;
    if (hz > 16034.f) hz = 16034.f;
    int c = static_cast<int>(96.f * std::log2(hz) - 318.0105285644531f);
    if (c > 0x3FE) return static_cast<std::uint16_t>(c > 0x3FF ? 0x3FF : c);
    if (c < 0) c = 0;
    return static_cast<std::uint16_t>(std::fabs(FrequencyHz(static_cast<std::uint16_t>(c + 1)) - hz) < std::fabs(FrequencyHz(static_cast<std::uint16_t>(c)) - hz) ? c + 1 : c);
}
// 0..1 to 0..1023 the same way: truncated, then the nearer of it and the next
inline std::uint16_t AmplitudeCode(float a) {
    if (!(a > 0.f)) a = 0.f;
    if (a > 1.f) a = 1.f;
    const int c = static_cast<int>(a * 1023.f);
    if (c > 0x3FE) return 0x3FF;
    return static_cast<std::uint16_t>(std::fabs(static_cast<float>(c + 1) / 1023.f - a) < std::fabs(static_cast<float>(c) / 1023.f - a) ? c + 1 : c);
}
// The console's total-strength limit for one sample: both bands scaled by 0.98, or so that they add up to 0.98 when they add up to more than 1
inline void CapRumble(float* low, float* high) {
    const float sum = *low + *high, k = sum > 1.f ? 0.98f / sum : 0.98f;
    *low *= k; *high *= k;
}
// A game's vibration (amplitudes 0..1, frequencies in Hz) as a sample, coded as the console codes it
inline Haptic HapticFrom(float ampLow, float freqLow, float ampHigh, float freqHigh) {
    return Haptic{FrequencyCode(freqLow), AmplitudeCode(ampLow), FrequencyCode(freqHigh), AmplitudeCode(ampHigh)};
}
inline bool HapticOn(const Haptic& v) { return v.lowAmp != 0 || v.highAmp != 0; }
// One packet: three samples per block, both actuators. out has room for 33 bytes
inline std::size_t RumblePacket3(std::uint8_t out[33], const Haptic first[3], const Haptic second[3], std::uint8_t seq) {
    std::size_t o = 0;
    out[o++] = 0x00;
    for (int blk = 0; blk < 2; blk++) {
        out[o++] = static_cast<std::uint8_t>(0x40 | 3 << 4 | (seq & 0x0F));
        for (int i = 0; i < 3; i++) {
            PackHaptic(blk ? second[static_cast<std::size_t>(i)] : first[static_cast<std::size_t>(i)], out + o);
            o += 5;
        }
    }
    return o;
}
// A game's low and high band (each 0..1, as SDL_GameControllerRumble gives them) as one packet: both grips play the same sample in each of the three
// slots, the low band at 160 Hz and the high band at 320 Hz, under the console's cap
inline std::size_t RumblePacket(std::uint8_t out[33], float low, float high, std::uint8_t seq) {
    float lo = low, hi = high;
    CapRumble(&lo, &hi);
    const Haptic a = Haptic{FrequencyCode(160.f), AmplitudeCode(lo), FrequencyCode(320.f), AmplitudeCode(hi)};
    const Haptic three[3] = {a, a, a};
    return RumblePacket3(out, three, three, seq);
}
inline std::size_t SilentRumblePacket(std::uint8_t out[33], std::uint8_t seq) {
    const Haptic a{};
    const Haptic first[3] = {a, a, a}, second[3] = {a, a, a};
    return RumblePacket3(out, first, second, seq);
}

}

#endif
