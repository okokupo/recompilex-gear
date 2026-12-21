// Nintendo Switch 2 Pro Controller (Pro Controller 2) over Bluetooth LE, as an SDL virtual game controller (Pro2Ble.hpp says what it does;
// Switch2Proto.hpp is the protocol).
//
// Ported from nxkit (https://github.com/okokupo/nxkit), MIT License, Copyright (c) 2026 seedds, at commit 93b49ba2ec65a4a53329fd36fec546b304a78a01
// (branch sw2-wake-20261210): dm/host/pad_switch2_apple.m, the CoreBluetooth transport (the scan and its manufacturer-data gate, the connection watch
// that asks again on each of a controller's advertisements, the command queue with one command in flight, the handshake: identity read, both sticks'
// calibration, the two feature commands; the input reports; the player lights written once a second as the link's keep-alive; the rumble packets), and
// dm/host/switch2_proto.h (in Switch2Proto.hpp).
//
// What is not ported, as this is one game controller and not nxkit: the Joy-Con 2 pairing, gestures and console command channel; the pairing (bonding)
// toward a host address: iOS has no API for this device's address, and a controller bonded toward a made-up one never reconnected (nxkit's notes of
// 2026-12-10), so a controller is used as it comes in pairing mode and needs Sync again next launch; the factory shipping mode commands; motion.
//
// Different from nxkit: the client runs on its own serial queue, not the main queue (PadInput pumps SDL's events on the main thread, and the virtual
// controller's setters take SDL's joystick lock from here). The timeouts nxkit spreads with dispatch_after are checked by the transport's one timer, so
// that Pro2BleStop leaves no block of this code behind for the queue to run after the library is gone. The rumble the game asks for reaches the
// controller through the virtual controller's rumble callback, which only stores it (it runs under SDL's joystick lock) for the timer to send.
#import <Foundation/Foundation.h>
#import <CoreBluetooth/CoreBluetooth.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "SDL_gamecontroller.h"
#include "SDL_joystick.h"
#include "prx/libc/include/general/LogMacros.hpp"
#include "prx/libSceVideoOut/include/Pro2Ble.hpp"
#include "prx/libSceVideoOut/include/Switch2Proto.hpp"

// The virtual controller's layout in Switch2Proto.hpp is SDL's own button and axis order
static_assert(SDL_CONTROLLER_BUTTON_MISC1 == 15 && SDL_CONTROLLER_BUTTON_PADDLE4 == 19, "the virtual controller declares buttons A to paddle 4");
static_assert(SDL_CONTROLLER_AXIS_TRIGGERRIGHT == 5 && SDL_CONTROLLER_AXIS_MAX == 6, "the virtual controller declares six axes");
static_assert(SDL_JOYSTICK_AXIS_MIN == Pad::Pro2::AxisMin && SDL_JOYSTICK_AXIS_MAX == Pad::Pro2::AxisMax, "SDL's axis range");

#define PRO2_LOG(...) APS5_LOG_OUT("[pro2] " __VA_ARGS__)
#define PRO2_TEXT(msg) APS5_LOG_CHARS_OUT("[pro2] " msg)

@class Pro2Central;
@class Pro2Session;

namespace {

using namespace Pad::Pro2;
using Pad::Pro2::VirtualAxis;
using Pad::Pro2::VirtualButton;

constexpr std::uint64_t NsPerSecond = 1000000000ull;
constexpr std::uint64_t AskAgainGapNs = NsPerSecond / 2;          // at most twice a second
constexpr std::uint64_t RetryDelayNs = 3 * NsPerSecond;           // a controller that failed to connect is not tried again at every advertisement
constexpr std::uint64_t ConnectGiveUpNs = 8 * NsPerSecond;        // 8 s after its last advertisement a pending request is given up...
constexpr std::uint64_t ConnectTooLongNs = 10 * NsPerSecond;      // ...or after 10 s
constexpr std::uint64_t CommandTimeoutNs = 2 * NsPerSecond;
constexpr std::uint64_t HandshakeTimeoutNs = 20 * NsPerSecond;
constexpr std::uint64_t LedIntervalNs = 1 * NsPerSecond;          // the link drops after about ten seconds without a write from the host
constexpr std::uint64_t RumbleHoldNs = 2500ull * 1000000ull;      // PadInput asks for 2 s of rumble at a time and asks again while the title rumbles
constexpr double TickSeconds = 0.015;                             // one packet carries three 5 ms rumble slots

std::uint64_t NowNs() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

double Seconds(std::uint64_t ns) { return static_cast<double>(ns) / 1e9; }

// The SDL virtual game controller a connected Pro Controller 2 is shown as. Attached, detached and pushed to on the transport's queue only; the rumble
// callback comes from whichever thread PadInput calls SDL_GameControllerRumble on
struct VirtualPad {
    static constexpr const char* Name = "Nintendo Switch 2 Pro Controller";
    std::atomic<std::uint16_t> rumbleLow{0}, rumbleHigh{0};
    std::atomic<std::uint64_t> rumbleUntilNs{0};   // 0: the game wants no rumble
    SDL_JoystickID instanceId = -1;
    SDL_JoystickID lastInstanceId = -1;
    SDL_Joystick* joystick = nullptr;
    VirtualState pushed;   // what the virtual controller last received, so only changes are written
    std::uint8_t vibrationSequence = 0;
    int silenceLeft = 0;   // the silent packets still to end a buzz with (a write without response can be lost)

    static int SDLCALL Rumble(void* userdata, Uint16 low, Uint16 high) {
        auto* pad = static_cast<VirtualPad*>(userdata);
        pad->rumbleLow.store(low);
        pad->rumbleHigh.store(high);
        pad->rumbleUntilNs.store(low || high ? NowNs() + RumbleHoldNs : 0);
        return 0;
    }

    // Device indexes move as other controllers come and go (PadInput pumps SDL on another thread): the virtual controller is found again by
    // its instance id before it is opened or detached
    static int DeviceIndexFor(SDL_JoystickID wanted) {
        if (wanted < 0) return -1;
        const int count = SDL_NumJoysticks();
        for (int i = 0; i < count; ++i) {
            if (SDL_JoystickIsVirtual(i) == SDL_TRUE && SDL_JoystickGetDeviceInstanceID(i) == wanted) return i;
        }
        return -1;
    }

    bool Attach() {
        SDL_VirtualJoystickDesc desc{};
        desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
        desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
        desc.naxes = static_cast<Uint16>(VirtualAxis::Count);
        desc.nbuttons = static_cast<Uint16>(VirtualButton::Count);
        desc.vendor_id = VendorId;
        desc.product_id = ProProductId;
        desc.name = Name;
        desc.userdata = this;
        desc.Rumble = &VirtualPad::Rumble;
        const int attached = SDL_JoystickAttachVirtualEx(&desc);
        if (attached < 0) {
            APS5_LOG_ERR("[pro2] could not attach the virtual game controller: %s", SDL_GetError());
            return false;
        }
        PRO2_LOG("the virtual game controller is device %d (%s): SDL %s it as a game controller", attached, SDL_JoystickNameForIndex(attached) ?: "?",
            SDL_IsGameController(attached) == SDL_TRUE ? "takes" : "does not take");
        instanceId = SDL_JoystickGetDeviceInstanceID(attached);
        if (instanceId < 0 || DeviceIndexFor(instanceId) < 0) {
            APS5_LOG_ERR("[pro2] the attached virtual game controller cannot be found again: %s", SDL_GetError());
            Detach();
            return false;
        }
        // The transport's own reference: PadInput opens the controller too when SDL tells it the device was added, and either side may go first
        const int index = DeviceIndexFor(instanceId);
        joystick = index >= 0 ? SDL_JoystickOpen(index) : nullptr;
        if (joystick == nullptr || SDL_JoystickInstanceID(joystick) != instanceId) {
            APS5_LOG_ERR("[pro2] could not open the virtual game controller: %s", SDL_GetError());
            Detach();
            return false;
        }
        const VirtualState rest;
        for (std::size_t i = 0; i < static_cast<std::size_t>(VirtualAxis::Count); ++i) SDL_JoystickSetVirtualAxis(joystick, static_cast<int>(i), rest.axes[i]);
        pushed = rest;
        return true;
    }

    void Detach() {
        if (joystick != nullptr) {
            SDL_JoystickClose(joystick);
            joystick = nullptr;
        }
        const int index = DeviceIndexFor(instanceId);
        if (index >= 0) SDL_JoystickDetachVirtual(index);   // SDL then tells PadInput the controller is gone, and it closes its own reference
        lastInstanceId = instanceId;
        instanceId = -1;
        rumbleUntilNs.store(0);
    }

    bool Attached() const { return joystick != nullptr; }

    void Push(const VirtualState& state) {
        if (joystick == nullptr) return;
        for (std::size_t i = 0; i < static_cast<std::size_t>(VirtualAxis::Count); ++i) {
            if (state.axes[i] == pushed.axes[i]) continue;
            pushed.axes[i] = state.axes[i];
            SDL_JoystickSetVirtualAxis(joystick, static_cast<int>(i), state.axes[i]);
        }
        for (std::size_t i = 0; i < static_cast<std::size_t>(VirtualButton::Count); ++i) {
            if (state.buttons[i] == pushed.buttons[i]) continue;
            pushed.buttons[i] = state.buttons[i];
            SDL_JoystickSetVirtualButton(joystick, static_cast<int>(i), state.buttons[i]);
        }
    }
};

// Everything C++ one connection keeps; the session owns it through a pointer
struct Link {
    Cal cal[2];
    VirtualPad pad;
    char serial[15] = {};
    std::uint64_t bornNs = 0, askedNs = 0, seenNs = 0, connectedNs = 0, pendingSinceNs = 0, lastLedNs = 0, reports = 0;
    std::uint64_t attempts = 0;
    int player = 0;   // the player light: how many controllers were in use when this one joined
    bool closing = false;   // given up while connecting
    bool closed = false;
    bool handshaken = false;   // in use as the virtual game controller
    bool replyNotified = false;
    Link* retiredNext = nullptr;
};
Link* g_retired = nullptr;

bool PadHandleGone(const Link* link) {
    return link->pad.lastInstanceId < 0 || SDL_JoystickFromInstanceID(link->pad.lastInstanceId) == nullptr;
}

bool ReleaseRetiredLinks(bool all) {
    Link** at = &g_retired;
    while (*at != nullptr) {
        Link* link = *at;
        if (all || PadHandleGone(link)) {
            *at = link->retiredNext;
            delete link;
        } else {
            at = &link->retiredNext;
        }
    }
    return g_retired == nullptr;
}

dispatch_queue_t TransportQueue() {
    static dispatch_queue_t queue = dispatch_queue_create("recompilex.pro2ble", DISPATCH_QUEUE_SERIAL);
    return queue;
}

// The one client. Start and stop (Pro2Ble.hpp) replace it; both live until the library does
CBCentralManager* g_central = nil;
Pro2Central* g_delegate = nil;

}   // namespace

@interface Pro2Command : NSObject
@property (nonatomic) std::uint8_t cmd, sub;
@property (nonatomic, copy) NSData* payload;
@property (nonatomic, copy) void (^done)(NSData*);
@end

@implementation Pro2Command
@end

// The one Bluetooth client: the scan, the sessions and the timer they are checked by (its implementation is at the end of the file)
@interface Pro2Central : NSObject <CBCentralManagerDelegate>
- (void)start;
- (void)stop;
- (NSUInteger)inUseCount;
- (void)sessionClosed:(Pro2Session*)session;
@end

// One controller that was asked for. Everything here runs on the transport's queue
@interface Pro2Session : NSObject <CBPeripheralDelegate>
@property (nonatomic, strong) CBPeripheral* peripheral;
@property (nonatomic, readonly) BOOL inUse;
- (instancetype)initWithPeripheral:(CBPeripheral*)p;
// Its advertisement while its connection is still pending: the first request stays pending and iOS does not repeat it, so it is asked for again
- (void)askedAgain:(CBCentralManager*)c;
- (void)connected;
- (void)failed:(NSError*)e;
- (void)lost:(NSError*)e;
- (void)tick;   // the transport's timer, every 15 ms
// The transport stops: its virtual controller goes at once, and nothing this link still says is acted on
- (void)stop;
@end

@interface Pro2Session ()
- (void)beginHandshake;
- (void)readMemory:(std::uint8_t)len at:(std::uint32_t)addr done:(void (^)(NSData*))done;
- (void)readCalibration:(int)slot done:(void (^)(void))done;
- (void)enableFeatures;
- (void)attach;
- (void)fail:(NSString*)why;
- (void)send:(std::uint8_t)cmd sub:(std::uint8_t)sub payload:(const std::uint8_t*)payload len:(std::size_t)len done:(void (^)(NSData*))done;
- (void)pump;
- (void)commandTimedOut;
- (void)writeLeds;
- (void)report:(NSData*)d;
- (void)rumble:(std::uint64_t)now;
- (void)teardown;
- (void)retireLink;
@end

// The controller is gone or let go: its virtual game controller with it. Runs once per session
static void Pro2SessionClosed(Pro2Session* s) {
    [s teardown];
    [s retireLink];
    [g_delegate sessionClosed:s];
}

@implementation Pro2Session {
    CBCharacteristic* _wr;
    CBCharacteristic* _rsp;
    CBCharacteristic* _inp;
    CBCharacteristic* _vib;
    NSMutableArray<Pro2Command*>* _queue;   // one command in flight: the controller has one reply channel
    BOOL _pending;
    std::uint8_t _pendingCmd;
    void (^_cb)(NSData*);
    Link* _link;
}

- (BOOL)inUse { return _link->handshaken ? YES : NO; }

- (instancetype)initWithPeripheral:(CBPeripheral*)p {
    if ((self = [super init])) {
        _peripheral = p;
        p.delegate = self;
        _queue = [NSMutableArray new];
        _link = new Link{};
        _link->bornNs = _link->askedNs = _link->seenNs = NowNs();
        _link->attempts = 1;
    }
    return self;
}

- (void)dealloc {
    if (_link == nullptr) return;
    if (_link->pad.Attached()) _link->pad.Detach();   // stop and teardown do this; only a session that somehow outlived them gets here
    delete _link;
    _link = nullptr;
}
- (void)retireLink {
    if (_link == nullptr) return;
    if (_link->pad.Attached()) _link->pad.Detach();
    _link->retiredNext = g_retired;
    g_retired = _link;
    _link = nullptr;
}

- (void)askedAgain:(CBCentralManager*)c {
    if (_link->closing || _peripheral.state == CBPeripheralStateConnected) return;
    _link->seenNs = NowNs();
    if (_link->seenNs - _link->askedNs < AskAgainGapNs) return;
    _link->askedNs = _link->seenNs;
    _link->attempts++;
    if (_link->attempts % 20 == 0) PRO2_LOG("Pro Controller 2: still connecting, %llu request(s) over %.1f s", static_cast<unsigned long long>(_link->attempts), Seconds(_link->seenNs - _link->bornNs));
    [c connectPeripheral:_peripheral options:nil];
}

- (void)connected {
    _link->connectedNs = NowNs();
    PRO2_LOG("Pro Controller 2: connected on request %llu, %.1f s after it was first asked for; reading its identity and stick calibration", static_cast<unsigned long long>(_link->attempts),
        Seconds(_link->connectedNs - _link->bornNs));
    [_peripheral discoverServices:nil];
}

- (void)failed:(NSError*)e {
    // Inside its pairing window this is not the end: its next advertisement asks again; the timer gives up when they stop
    PRO2_LOG("Pro Controller 2: connect failed (%s %ld): %s", e.domain.UTF8String ?: "?", static_cast<long>(e.code), e.localizedDescription.UTF8String ?: "unknown");
}

- (void)lost:(NSError*)e {
    if (_link->closing) return;
    const double after = Seconds(NowNs() - _link->bornNs);
    if (e) PRO2_LOG("Pro Controller 2 disconnected: %s (code %ld, %.1f s after it was first asked for)%s", e.localizedDescription.UTF8String ?: "unknown", static_cast<long>(e.code), after,
        _link->handshaken ? ", it was in use" : ", it never completed its handshake");
    else PRO2_LOG("Pro Controller 2 disconnected (%.1f s after it was first asked for)%s", after, _link->handshaken ? ", it was in use" : ", it never completed its handshake");
    if (_link->handshaken) PRO2_TEXT("the Pro Controller 2's virtual game controller is detached; press a button on the controller right away to pair it again, or hold its Sync button");
    if (_peripheral.state != CBPeripheralStateDisconnected) [g_central cancelPeripheralConnection:_peripheral];
    Pro2SessionClosed(self);
}

- (void)teardown {
    if (_link->closed) return;
    _link->closed = true;
    if (_link->pad.Attached()) {
        _link->pad.Detach();
        PRO2_TEXT("the Pro Controller 2's virtual game controller is detached");
    }
}

- (void)stop {
    _peripheral.delegate = nil;
    _pending = NO;
    _cb = nil;
    [_queue removeAllObjects];
    Pro2SessionClosed(self);
}

// ---- commands: one in flight (the controller has one reply channel) ----
- (void)send:(std::uint8_t)cmd sub:(std::uint8_t)sub payload:(const std::uint8_t*)payload len:(std::size_t)len done:(void (^)(NSData*))done {
    Pro2Command* c = [Pro2Command new];
    c.cmd = cmd;
    c.sub = sub;
    c.payload = [NSData dataWithBytes:payload length:len];
    c.done = done;
    [_queue addObject:c];
    [self pump];
}

- (void)pump {
    if (_pending || _queue.count == 0 || _wr == nil || _link->closed) return;   // a closed session writes nothing more
    Pro2Command* c = _queue.firstObject;
    [_queue removeObjectAtIndex:0];
    std::uint8_t frame[8 + 255];
    const std::size_t n = Pad::Pro2::Command(frame, sizeof frame, c.cmd, c.sub, static_cast<const std::uint8_t*>(c.payload.bytes), static_cast<std::size_t>(c.payload.length));
    if (!n) {
        if (c.done) c.done(nil);
        [self pump];
        return;
    }
    _pending = YES;
    _pendingCmd = c.cmd;
    _cb = c.done;
    _link->pendingSinceNs = NowNs();
    [_peripheral writeValue:[NSData dataWithBytes:frame length:n] forCharacteristic:_wr type:CBCharacteristicWriteWithoutResponse];
}

- (void)commandTimedOut {
    _pending = NO;
    _link->pendingSinceNs = 0;
    const std::uint8_t timedOut = _pendingCmd;
    void (^done)(NSData*) = _cb;
    _cb = nil;
    PRO2_LOG("Pro Controller 2: command 0x%02x timed out", timedOut);
    if (done) done(nil);
    [self pump];
}

- (void)readMemory:(std::uint8_t)len at:(std::uint32_t)addr done:(void (^)(NSData*))done {
    std::uint8_t payload[8];
    Pad::Pro2::MemoryPayload(payload, len, addr);
    [self send:Pad::Pro2::CommandMemory sub:Pad::Pro2::SubMemoryRead payload:payload len:8 done:^(NSData* r) {
        const std::uint8_t* b = static_cast<const std::uint8_t*>(r.bytes);
        done(r.length >= Pad::Pro2::ReplyData + len && b[8] == len ? [r subdataWithRange:NSMakeRange(Pad::Pro2::ReplyData, len)] : nil);
    }];
}

// The stick's factory block (its parameters and calibration), then the user's calibration
- (void)readCalibration:(int)slot done:(void (^)(void))done {
    __weak Pro2Session* w = self;
    const std::uint32_t user = slot ? Pad::Pro2::AddressUserStick2 : Pad::Pro2::AddressUserStick1, factory = slot ? Pad::Pro2::AddressStick2 : Pad::Pro2::AddressStick1;
    [self readMemory:static_cast<std::uint8_t>(Pad::Pro2::StickBlock) at:factory done:^(NSData* f) {
        Pro2Session* s = w;
        if (!s) return;
        [s readMemory:0x0B at:user done:^(NSData* u) {
            Pro2Session* t = w;
            if (!t) return;
            Pad::Pro2::Cal* c = &t->_link->cal[static_cast<std::size_t>(slot)];
            const int from = Pad::Pro2::CalFromFlash(f.length ? static_cast<const std::uint8_t*>(f.bytes) : nullptr, static_cast<std::size_t>(f.length),
                u.length ? static_cast<const std::uint8_t*>(u.bytes) : nullptr, static_cast<std::size_t>(u.length), c);
            PRO2_LOG("Pro Controller 2: stick %d calibration from the %s, dead zone %.1f %% of its travel", slot, from == 2 ? "user's" : from ? "factory's" : "typical values",
                static_cast<double>(Pad::Pro2::DeadZoneShareOf(c)) * 100.0);
            done();
        }];
    }];
}

// The controller info block says whose it is
- (void)beginHandshake {
    __weak Pro2Session* w = self;
    [self readMemory:0x40 at:Pad::Pro2::AddressInfo done:^(NSData* info) {
        Pro2Session* s = w;
        if (!s) return;
        std::uint16_t vid = 0, pid = 0;
        char serial[15] = {};
        if (!info || !Pad::Pro2::ParseInfo(static_cast<const std::uint8_t*>(info.bytes), static_cast<std::size_t>(info.length), &vid, &pid, serial) ||
            vid != Pad::Pro2::VendorId || pid != Pad::Pro2::ProProductId) {
            [s fail:[NSString stringWithFormat:@"identifies as %04x:%04x, not a Pro Controller 2 (057e:2069)", vid, pid]];
            return;
        }
        std::memcpy(s->_link->serial, serial, sizeof s->_link->serial);
        [s readCalibration:0 done:^{
            Pro2Session* a = w;
            if (!a) return;
            [a readCalibration:1 done:^{
                Pro2Session* b = w;
                if (!b) return;
                [b enableFeatures];
            }];
        }];
    }];
}

// Features on, as the console sets them: buttons, sticks, motion, battery and magnetometer reports
- (void)enableFeatures {
    __weak Pro2Session* w = self;
    std::uint8_t payload[4] = {Pad::Pro2::Features, 0, 0, 0};
    [self send:Pad::Pro2::CommandFeature sub:Pad::Pro2::SubFeatureSet payload:payload len:4 done:^(NSData* r1) {
        (void)r1;
        Pro2Session* s = w;
        if (!s) return;
        std::uint8_t on[4] = {Pad::Pro2::Features, 0, 0, 0};
        [s send:Pad::Pro2::CommandFeature sub:Pad::Pro2::SubFeatureEnable payload:on len:4 done:^(NSData* r2) {
            Pro2Session* t = w;
            if (!t) return;
            if (!r2) {
                [t fail:@"enabling the features was refused"];
                return;
            }
            [t attach];
        }];
    }];
}

// The handshake is done: the controller becomes the virtual game controller, its input reports start, and its player light marks it as in use
- (void)attach {
    _link->player = static_cast<int>([g_delegate inUseCount]);
    if (!_link->pad.Attach()) {
        [self fail:@"could not attach the virtual game controller"];
        return;
    }
    _link->handshaken = true;
    PRO2_LOG("Pro Controller 2 %.14s: in use as an SDL game controller%s", _link->serial, _vib ? " (vibration on)" : " (no vibration characteristic on this link: no rumble)");
    [self writeLeds];
    _link->lastLedNs = NowNs();
    [_peripheral setNotifyValue:YES forCharacteristic:_inp];
}

// The player lights, as the console lights player 1..8; also the link's keep-alive (nxkit: the link drops after about ten seconds without a write)
- (void)writeLeds {
    if (_wr == nil || _link->closing) return;
    std::uint8_t pattern[4] = {Pad::Pro2::LedPattern[static_cast<std::size_t>(_link->player & 7)], 0, 0, 0};
    std::uint8_t frame[12];
    const std::size_t n = Pad::Pro2::Command(frame, sizeof frame, Pad::Pro2::CommandLeds, Pad::Pro2::SubLedsSet, pattern, 4);
    if (n && [_peripheral canSendWriteWithoutResponse]) {
        [_peripheral writeValue:[NSData dataWithBytes:frame length:n] forCharacteristic:_wr type:CBCharacteristicWriteWithoutResponse];
    }
}

// An input report: the virtual controller takes the buttons and both sticks
- (void)report:(NSData*)d {
    if (!_link->handshaken) return;
    Pad::Pro2::Report r;
    if (!Pad::Pro2::ParseReport(static_cast<const std::uint8_t*>(d.bytes), static_cast<std::size_t>(d.length), &r)) return;
    _link->reports++;
    const Pad::Pro2::Sticks sticks = Pad::Pro2::SticksOf(r, &_link->cal[0], &_link->cal[1]);
    _link->pad.Push(Pad::Pro2::VirtualStateOf(Pad::Pro2::ButtonsOf(r.buttons), sticks));
}

// Every 15 ms: the timeouts; while in use the player light once a second, and the rumble, one packet of three 5 ms slots while the game wants it,
// then three of silence
- (void)tick {
    const std::uint64_t now = NowNs();
    if (_peripheral.state != CBPeripheralStateConnected) {
        if (_link->closing) return;
        if (now - _link->seenNs > ConnectGiveUpNs || now - _link->bornNs > ConnectTooLongNs) {
            _link->closing = true;
            PRO2_LOG("Pro Controller 2: connecting given up, %llu request(s) over %.1f s, its last advertisement %.1f s ago", static_cast<unsigned long long>(_link->attempts),
                Seconds(now - _link->bornNs), Seconds(now - _link->seenNs));
            [g_central cancelPeripheralConnection:_peripheral];
            Pro2SessionClosed(self);
        }
        return;
    }
    if (_pending && now - _link->pendingSinceNs >= CommandTimeoutNs) [self commandTimedOut];
    if (!_link->handshaken) {
        if (now - _link->connectedNs >= HandshakeTimeoutNs) [self fail:@"handshake timed out"];
        return;
    }
    if (now - _link->lastLedNs >= LedIntervalNs) {
        _link->lastLedNs = now;
        [self writeLeds];
    }
    [self rumble:now];
}

- (void)rumble:(std::uint64_t)now {
    if (_vib == nil) return;
    const std::uint16_t low = _link->pad.rumbleLow.load(), high = _link->pad.rumbleHigh.load();
    const std::uint64_t until = _link->pad.rumbleUntilNs.load();
    std::uint8_t packet[33];
    std::size_t n;
    if (until != 0 && now < until && (low || high)) {
        _link->pad.silenceLeft = 3;
        n = Pad::Pro2::RumblePacket(packet, static_cast<float>(low) / 65535.f, static_cast<float>(high) / 65535.f, _link->pad.vibrationSequence++);
    } else {
        if (_link->pad.silenceLeft <= 0) return;
        _link->pad.silenceLeft--;
        n = Pad::Pro2::SilentRumblePacket(packet, _link->pad.vibrationSequence++);
    }
    if (![_peripheral canSendWriteWithoutResponse]) return;   // the link's queue is full: this packet is not handed over
    [_peripheral writeValue:[NSData dataWithBytes:packet length:n] forCharacteristic:_vib type:CBCharacteristicWriteWithoutResponse];
}

- (void)fail:(NSString*)why {
    PRO2_LOG("Pro Controller 2: %s", why.UTF8String);
    [g_central cancelPeripheralConnection:_peripheral];   // the link ends on its own; the session goes now
    Pro2SessionClosed(self);
}

// ---- CBPeripheralDelegate ----
- (void)peripheral:(CBPeripheral*)p didDiscoverServices:(NSError*)e {
    if (_link->closed) return;
    if (e) {
        [self fail:[NSString stringWithFormat:@"service discovery: %@", e.localizedDescription]];
        return;
    }
    for (CBService* s in p.services) [p discoverCharacteristics:nil forService:s];
}

- (void)peripheral:(CBPeripheral*)p didDiscoverCharacteristicsForService:(CBService*)s error:(NSError*)e {
    if (_link->closed) return;
    if (e) {
        [self fail:[NSString stringWithFormat:@"characteristic discovery: %@", e.localizedDescription]];
        return;
    }
    CBUUID* wr = [CBUUID UUIDWithString:[NSString stringWithUTF8String:Pad::Pro2::CommandUuid]];
    CBUUID* rs = [CBUUID UUIDWithString:[NSString stringWithUTF8String:Pad::Pro2::ReplyUuid]];
    CBUUID* in = [CBUUID UUIDWithString:[NSString stringWithUTF8String:Pad::Pro2::InputUuid]];
    CBUUID* vb = [CBUUID UUIDWithString:[NSString stringWithUTF8String:Pad::Pro2::VibrationUuid]];
    for (CBCharacteristic* c in s.characteristics) {
        if ([c.UUID isEqual:wr]) _wr = c;
        else if ([c.UUID isEqual:rs]) _rsp = c;
        else if ([c.UUID isEqual:in]) _inp = c;
        else if ([c.UUID isEqual:vb]) _vib = c;
    }
    if (_wr && _rsp && _inp && !_link->handshaken && !_link->replyNotified) [p setNotifyValue:YES forCharacteristic:_rsp];
}

- (void)peripheral:(CBPeripheral*)p didUpdateNotificationStateForCharacteristic:(CBCharacteristic*)c error:(NSError*)e {
    if (_link->closed) return;
    if (e) {
        [self fail:[NSString stringWithFormat:@"notifications: %@", e.localizedDescription]];
        return;
    }
    if (c == _rsp && !_link->handshaken && !_link->replyNotified) {
        _link->replyNotified = true;
        [self beginHandshake];
    }
}

- (void)peripheral:(CBPeripheral*)p didUpdateValueForCharacteristic:(CBCharacteristic*)c error:(NSError*)e {
    if (e || c.value.length == 0 || _link->closed) return;
    if (c == _inp) {
        [self report:c.value];
        return;
    }
    if (c == _rsp && _pending && Pad::Pro2::IsReply(static_cast<const std::uint8_t*>(c.value.bytes), static_cast<std::size_t>(c.value.length), _pendingCmd)) {
        _pending = NO;
        _link->pendingSinceNs = 0;
        void (^done)(NSData*) = _cb;
        _cb = nil;
        if (done) done(c.value);
        [self pump];
    }
}

- (void)peripheral:(CBPeripheral*)p didModifyServices:(NSArray<CBService*>*)invalidated {
    (void)invalidated;
    [self fail:@"the controller reset the link"];
}
@end

@interface Pro2Central ()
- (void)startTick;
- (void)stopTick;
- (void)tick;
@end

@implementation Pro2Central {
    NSMutableDictionary<NSUUID*, Pro2Session*>* _sessions;
    NSMutableDictionary<NSUUID*, NSNumber*>* _tried;   // a controller whose connection failed is not tried again at every advertisement
    NSMutableSet<NSUUID*>* _told;                       // a controller waking for another host is logged once
    dispatch_source_t _tick;
}

- (NSUInteger)inUseCount {
    NSUInteger n = 0;
    for (Pro2Session* s in _sessions.allValues) if (s.inUse) n++;
    return n;
}

- (void)start {
    if (g_central != nil) return;
    if ([NSBundle.mainBundle objectForInfoDictionaryKey:@"NSBluetoothAlwaysUsageDescription"] == nil) {
        PRO2_TEXT("Switch 2 Pro Controller support is off: this app's Info.plist has no NSBluetoothAlwaysUsageDescription (without it the system ends the app at its first scan)");
        return;
    }
    _sessions = [NSMutableDictionary new];
    _tried = [NSMutableDictionary new];
    _told = [NSMutableSet new];
    // Creating the client is what the system answers with its Bluetooth permission prompt, once per app
    g_central = [[CBCentralManager alloc] initWithDelegate:self queue:TransportQueue() options:nil];
    PRO2_TEXT("Switch 2 Pro Controller support is on (RX_PRO2_BLE=0 turns it off): the system may ask once for the Bluetooth permission");
}

- (void)stop {
    [self stopTick];
    if (g_central == nil) return;
    [g_central stopScan];
    NSArray<Pro2Session*>* held = _sessions.allValues;
    [_sessions removeAllObjects];   // no callback of this client reaches a session from here
    unsigned inUse = 0, connecting = 0;
    for (Pro2Session* s in held) {
        if (s.inUse) inUse++;
        else connecting++;
        [s stop];
        [g_central cancelPeripheralConnection:s.peripheral];
    }
    ReleaseRetiredLinks(true);
    g_central.delegate = nil;
    g_central = nil;
    PRO2_LOG("Switch 2 Pro Controller support stopped: the scan is stopped and %u controller%s let go (%u in use, %u still connecting)", inUse + connecting, inUse + connecting == 1 ? "" : "s",
        inUse, connecting);
}

- (void)sessionClosed:(Pro2Session*)session {
    [_sessions removeObjectForKey:session.peripheral.identifier];
    _tried[session.peripheral.identifier] = @(NowNs());
    if (_sessions.count == 0 && g_retired == nullptr) [self stopTick];
}

- (void)startTick {
    if (_tick != nil) return;
    _tick = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, TransportQueue());
    dispatch_source_set_timer(_tick, dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(TickSeconds * NSEC_PER_SEC)), static_cast<uint64_t>(TickSeconds * NSEC_PER_SEC),
        static_cast<uint64_t>(0.001 * NSEC_PER_SEC));
    __weak Pro2Central* w = self;
    dispatch_source_set_event_handler(_tick, ^{
        Pro2Central* c = w;
        if (c) [c tick];
    });
    dispatch_resume(_tick);
}

- (void)stopTick {
    if (_tick == nil) return;
    dispatch_source_cancel(_tick);   // on this serial queue nothing of the handler runs after this returns
    _tick = nil;
}

- (void)tick {
    const bool noRetired = ReleaseRetiredLinks(false);
    if (_sessions.count == 0) {
        if (noRetired) [self stopTick];
        return;
    }
    for (Pro2Session* s in _sessions.allValues) [s tick];
}

// ---- CBCentralManagerDelegate ----
- (void)centralManagerDidUpdateState:(CBCentralManager*)c {
    if (c != g_central) return;   // a client the transport let go of: what it still reports changes nothing
    if (c.state == CBManagerStatePoweredOn) {
        // A controller in pairing mode advertises for a while: every advertisement counts
        [c scanForPeripheralsWithServices:nil options:@{CBCentralManagerScanOptionAllowDuplicatesKey: @YES}];
        PRO2_TEXT("scanning for a Pro Controller 2 in pairing mode: hold its Sync button until the player lights sweep; other controllers are not affected");
    } else if (c.state == CBManagerStateUnauthorized) {
        PRO2_TEXT("Bluetooth is not allowed for this app (Settings > Privacy & Security > Bluetooth): a Pro Controller 2 cannot connect until that is allowed; other controllers are not affected");
    } else if (c.state == CBManagerStatePoweredOff) {
        PRO2_TEXT("Bluetooth is off: a Pro Controller 2 connects once it is on");
    }
}

- (void)centralManager:(CBCentralManager*)c didDiscoverPeripheral:(CBPeripheral*)p advertisementData:(NSDictionary<NSString*, id>*)ad RSSI:(NSNumber*)rssi {
    if (c != g_central) return;
    NSData* d = ad[CBAdvertisementDataManufacturerDataKey];
    if (d.length < 18 || Pad::Pro2::U16(static_cast<const std::uint8_t*>(d.bytes)) != Pad::Pro2::CompanyId) return;
    Pad::Pro2::Advert a;
    if (!Pad::Pro2::ParseAdvert(static_cast<const std::uint8_t*>(d.bytes) + 2, static_cast<std::size_t>(d.length - 2), &a)) return;
    if (a.pid != Pad::Pro2::ProProductId) return;   // a Joy-Con 2 advertises the same way; it is not a Pro Controller 2
    Pro2Session* known = _sessions[p.identifier];   // asked for already and not connected: ask again, the same session keeps the controller
    if (known) {
        [known askedAgain:c];
        return;
    }
    if (Pad::Pro2::UseOf(a) != Pad::Pro2::AdvertUse::Take) {
        // Waking for some other host (a nearby Switch 2): nothing is written to it, and it is named once
        if (![_told containsObject:p.identifier]) {
            [_told addObject:p.identifier];
            PRO2_LOG("a Pro Controller 2 woke for host %02x:%02x:%02x:%02x:%02x:%02x: left alone (hold its Sync button to pair it with this device)", a.host[0], a.host[1], a.host[2],
                a.host[3], a.host[4], a.host[5]);
        }
        return;
    }
    NSNumber* tried = _tried[p.identifier];
    if (tried != nil && NowNs() - tried.unsignedLongLongValue < RetryDelayNs) return;
    Pro2Session* s = [[Pro2Session alloc] initWithPeripheral:p];
    _sessions[p.identifier] = s;
    [self startTick];
    PRO2_LOG("Pro Controller 2 in pairing mode (rssi %d): connecting", rssi.intValue);
    [c connectPeripheral:p options:nil];
}

- (void)centralManager:(CBCentralManager*)c didConnectPeripheral:(CBPeripheral*)p {
    if (c != g_central) return;
    Pro2Session* s = _sessions[p.identifier];
    if (s) [s connected];
    else {
        PRO2_LOG("Pro Controller 2: connected without a request of this client: let go again");
        [c cancelPeripheralConnection:p];
    }
}

- (void)centralManager:(CBCentralManager*)c didFailToConnectPeripheral:(CBPeripheral*)p error:(NSError*)e {
    if (c != g_central) return;
    Pro2Session* s = _sessions[p.identifier];
    if (s) [s failed:e];
    else PRO2_LOG("Pro Controller 2: connect failed: %s", e.localizedDescription.UTF8String ?: "unknown");
}

- (void)centralManager:(CBCentralManager*)c didDisconnectPeripheral:(CBPeripheral*)p error:(NSError*)e {
    if (c != g_central) return;
    Pro2Session* s = _sessions[p.identifier];
    if (s) [s lost:e];
}
@end

namespace Pad {

void Pro2BleStart() {
    if (!Pro2BleEnabled()) {
        PRO2_TEXT("Switch 2 Pro Controller support is off (RX_PRO2_BLE=0)");
        return;
    }
    dispatch_async(TransportQueue(), ^{
        if (g_delegate == nil) g_delegate = [[Pro2Central alloc] init];
        [g_delegate start];
    });
}

// PadInput's destructor calls this from the main thread, never from the transport's queue, so waiting on the queue here cannot wait on itself
void Pro2BleStop() {
    dispatch_sync(TransportQueue(), ^{
        [g_delegate stop];
        g_delegate = nil;
    });
}

}
