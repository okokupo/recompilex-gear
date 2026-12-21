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

inline constexpr std::uint16_t CompanyId = 0x0553;
inline constexpr std::uint16_t VendorId = 0x057E;
inline constexpr std::uint16_t ProProductId = 0x2069;

inline constexpr char InputUuid[] = "AB7DE9BE-89FE-49AD-828F-118F09DF7FD2";
inline constexpr char CommandUuid[] = "649D4AC9-8EB7-4E6C-AF44-1EA54FE5F005";
inline constexpr char ReplyUuid[] = "C765A961-D9D8-4D36-A20A-5315B111836A";
inline constexpr char VibrationUuid[] = "CC483F51-9258-427D-A939-630C31F72B05";

inline constexpr std::uint8_t CommandMemory = 0x02, CommandLeds = 0x09, CommandFeature = 0x0C;
inline constexpr std::uint8_t SubMemoryRead = 0x04, SubLedsSet = 0x07, SubFeatureSet = 0x02, SubFeatureEnable = 0x04;
inline constexpr std::uint8_t Features = 0x01 | 0x02 | 0x04 | 0x20 | 0x80;
inline constexpr std::uint32_t AddressInfo = 0x00013000u, AddressStick1 = 0x00013080u, AddressStick2 = 0x000130C0u;
inline constexpr std::uint32_t AddressUserStick1 = 0x001FC042u, AddressUserStick2 = 0x001FC062u;
inline constexpr std::size_t StickParameters = 0x28;
inline constexpr std::size_t StickBlock = StickParameters + 9;

inline constexpr std::uint32_t RawY = 0x1, RawX = 0x2, RawB = 0x4, RawA = 0x8, RawR = 0x40, RawZR = 0x80, RawMinus = 0x100, RawPlus = 0x200,
    RawRStick = 0x400, RawLStick = 0x800, RawHome = 0x1000, RawCapture = 0x2000, RawC = 0x4000,
    RawDown = 0x10000, RawUp = 0x20000, RawRight = 0x40000, RawLeft = 0x80000, RawL = 0x400000, RawZL = 0x800000, RawGR = 0x1000000, RawGL = 0x2000000;

enum class Button : std::uint32_t {
    None = 0,
    South = 1u << 0, East = 1u << 1, West = 1u << 2, North = 1u << 3,
    L = 1u << 4, R = 1u << 5, ZL = 1u << 6, ZR = 1u << 7,
    Minus = 1u << 8, Plus = 1u << 9, L3 = 1u << 10, R3 = 1u << 11,
    Home = 1u << 12, Capture = 1u << 13, C = 1u << 14,
    Up = 1u << 15, Right = 1u << 16, Down = 1u << 17, Left = 1u << 18,
    GL = 1u << 19, GR = 1u << 20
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
    std::uint16_t lx = 0, ly = 0, rx = 0, ry = 0;
    std::uint16_t batteryMv = 0;
};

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

inline std::size_t Command(std::uint8_t* out, std::size_t cap, std::uint8_t cmd, std::uint8_t sub, const std::uint8_t* payload, std::size_t n) {
    if (!out || (!payload && n) || n > 0xFF || cap < 8 + n) return 0;
    out[0] = cmd; out[1] = 0x91; out[2] = 0x01; out[3] = sub; out[4] = 0; out[5] = static_cast<std::uint8_t>(n); out[6] = out[7] = 0;
    if (n) std::memcpy(out + 8, payload, n);
    return 8 + n;
}
inline void MemoryPayload(std::uint8_t out[8], std::uint8_t len, std::uint32_t addr) {
    out[0] = len; out[1] = 0x7E; out[2] = out[3] = 0;
    out[4] = static_cast<std::uint8_t>(addr); out[5] = static_cast<std::uint8_t>(addr >> 8);
    out[6] = static_cast<std::uint8_t>(addr >> 16); out[7] = static_cast<std::uint8_t>(addr >> 24);
}
inline constexpr std::size_t ReplyData = 16;
inline bool IsReply(const std::uint8_t* d, std::size_t n, std::uint8_t cmd) { return d && n >= 8 && d[0] == cmd && (d[1] == 1 || d[1] == 2); }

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
enum class AdvertUse : std::uint8_t { Ignore, Take };
inline AdvertUse UseOf(const Advert& a) { return a.pairing ? AdvertUse::Take : AdvertUse::Ignore; }

inline bool ParseInfo(const std::uint8_t* d, std::size_t n, std::uint16_t* vid, std::uint16_t* pid, char serial[15]) {
    if (!d || !vid || !pid || !serial || n < 0x16) return false;
    *vid = U16(d + 18); *pid = U16(d + 20);
    std::memcpy(serial, d + 2, 14);
    serial[14] = 0;
    for (int i = 0; i < 14; i++) if (serial[i] < 0x20 || serial[i] > 0x7e) serial[i] = '?';
    return true;
}

struct Cal {
    float cx = 2048, cy = 2048, maxx = 1200, maxy = 1200, minx = 1200, miny = 1200;
    int valid = 0;
    float dead = 0;
};
inline Cal DefaultCal() { return Cal{}; }
inline bool BlankCal(const std::uint8_t* d, std::size_t n) { return !d || n < 3 || (d[0] == 0xFF && d[1] == 0xFF && d[2] == 0xFF); }
inline bool ParseCal(const std::uint8_t* d, std::size_t n, Cal* c) {
    if (!d || !c || n < 9 || BlankCal(d, n)) return false;
    const std::uint32_t p = static_cast<std::uint32_t>(d[0]) | static_cast<std::uint32_t>(d[1]) << 8 | static_cast<std::uint32_t>(d[2]) << 16;
    const std::uint32_t q = static_cast<std::uint32_t>(d[3]) | static_cast<std::uint32_t>(d[4]) << 8 | static_cast<std::uint32_t>(d[5]) << 16;
    const std::uint32_t r = static_cast<std::uint32_t>(d[6]) | static_cast<std::uint32_t>(d[7]) << 8 | static_cast<std::uint32_t>(d[8]) << 16;
    c->cx = static_cast<float>(p & 0xFFF); c->cy = static_cast<float>(p >> 12);
    c->maxx = static_cast<float>(q & 0xFFF); c->maxy = static_cast<float>(q >> 12);
    c->minx = static_cast<float>(r & 0xFFF); c->miny = static_cast<float>(r >> 12);
    c->valid = c->maxx > 100 && c->maxy > 100 && c->minx > 100 && c->miny > 100;
    return c->valid != 0;
}
inline float ParametersDeadZone(const std::uint8_t* d, std::size_t n) {
    if (!d || n < StickParameters || d[0] == 0xFF) return 0;
    const std::uint8_t* t = d + 1 + 3 * 2;
    const std::uint32_t p = static_cast<std::uint32_t>(t[0]) | static_cast<std::uint32_t>(t[1]) << 8 | static_cast<std::uint32_t>(t[2]) << 16;
    const std::uint32_t x = p & 0xFFF, y = p >> 12;
    if (x != y || x == 0 || x == 0xFFF) return 0;
    return static_cast<float>(x);
}
inline int CalFromFlash(const std::uint8_t* block, std::size_t n, const std::uint8_t* user, std::size_t un, Cal* c) {
    *c = DefaultCal();
    Cal t;
    if (block && n >= StickParameters) c->dead = ParametersDeadZone(block, n);
    const float dead = c->dead;
    if (user && ParseCal(user, un, &t)) { *c = t; c->dead = dead; return 2; }
    if (block && n >= StickBlock && ParseCal(block + StickParameters, n - StickParameters, &t)) { *c = t; c->dead = dead; return 1; }
    return 0;
}
inline constexpr float DeadZoneShare = 0.10f, DeadZoneMin = 0.03f, DeadZoneMax = 0.25f;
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
    press(VirtualButton::Misc1, Button::Capture);
    press(VirtualButton::Paddle1, Button::GL); press(VirtualButton::Paddle2, Button::GR);
    const std::size_t lx = static_cast<std::size_t>(VirtualAxis::LeftX), ly = static_cast<std::size_t>(VirtualAxis::LeftY);
    const std::size_t rx = static_cast<std::size_t>(VirtualAxis::RightX), ry = static_cast<std::size_t>(VirtualAxis::RightY);
    v.axes[lx] = axis(s.x[0]); v.axes[ly] = axis(-s.y[0]); v.axes[rx] = axis(s.x[1]); v.axes[ry] = axis(-s.y[1]);
    v.axes[static_cast<std::size_t>(VirtualAxis::LeftTrigger)] = Has(b, Button::ZL) ? AxisMax : AxisMin;
    v.axes[static_cast<std::size_t>(VirtualAxis::RightTrigger)] = Has(b, Button::ZR) ? AxisMax : AxisMin;
    return v;
}

inline constexpr std::uint8_t LedPattern[8] = {0x01, 0x03, 0x07, 0x0F, 0x09, 0x05, 0x0D, 0x06};

struct Haptic {
    std::uint16_t lowHz = 0, lowAmp = 0, highHz = 0, highAmp = 0;
};
inline void PackHaptic(const Haptic& v, std::uint8_t out[5]) {
    const std::uint64_t x = static_cast<std::uint64_t>(v.lowHz & 0x3FF) | static_cast<std::uint64_t>(v.lowAmp & 0x3FF) << 10 |
        static_cast<std::uint64_t>(v.highHz & 0x3FF) << 20 | static_cast<std::uint64_t>(v.highAmp & 0x3FF) << 30;
    for (int i = 0; i < 5; i++) out[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(x >> (8 * i));
}
inline float FrequencyHz(std::uint16_t code) { return 110.f * std::exp2((static_cast<float>(code) - 333.f) / 96.f); }
inline std::uint16_t FrequencyCode(float hz) {
    if (!(hz >= 9.935f)) hz = 9.935f;
    if (hz > 16034.f) hz = 16034.f;
    int c = static_cast<int>(96.f * std::log2(hz) - 318.0105285644531f);
    if (c > 0x3FE) return static_cast<std::uint16_t>(c > 0x3FF ? 0x3FF : c);
    if (c < 0) c = 0;
    return static_cast<std::uint16_t>(std::fabs(FrequencyHz(static_cast<std::uint16_t>(c + 1)) - hz) < std::fabs(FrequencyHz(static_cast<std::uint16_t>(c)) - hz) ? c + 1 : c);
}
inline std::uint16_t AmplitudeCode(float a) {
    if (!(a > 0.f)) a = 0.f;
    if (a > 1.f) a = 1.f;
    const int c = static_cast<int>(a * 1023.f);
    if (c > 0x3FE) return 0x3FF;
    return static_cast<std::uint16_t>(std::fabs(static_cast<float>(c + 1) / 1023.f - a) < std::fabs(static_cast<float>(c) / 1023.f - a) ? c + 1 : c);
}
inline void CapRumble(float* low, float* high) {
    const float sum = *low + *high, k = sum > 1.f ? 0.98f / sum : 0.98f;
    *low *= k; *high *= k;
}
inline Haptic HapticFrom(float ampLow, float freqLow, float ampHigh, float freqHigh) {
    return Haptic{FrequencyCode(freqLow), AmplitudeCode(ampLow), FrequencyCode(freqHigh), AmplitudeCode(ampHigh)};
}
inline bool HapticOn(const Haptic& v) { return v.lowAmp != 0 || v.highAmp != 0; }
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
