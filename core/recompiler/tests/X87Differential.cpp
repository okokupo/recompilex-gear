#include "rx/X87.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#if !defined(__x86_64__)

int main() { return 77; }

#else

using rx::GuestContext;
using rx::X87Value;

namespace {

struct Rng {
    std::uint64_t state = 0x9E3779B97F4A7C15ull;
    std::uint64_t Next() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    }
    unsigned Bits(unsigned count) { return static_cast<unsigned>(Next() >> (64 - count)); }
};

constexpr std::uint16_t StatusMask = 0x7FFF;

std::uint16_t gControl = 0x037F;

void Reset(std::uint16_t control) {
    __asm__ volatile("fninit");
    gControl = control;
    __asm__ volatile("fldcw %0" :: "m"(gControl));
    __asm__ volatile("fnclex");
}

std::uint16_t Status() {
    std::uint16_t status;
    __asm__ volatile("fnstsw %0" : "=m"(status));
    return status;
}

std::uint64_t Flags() {
    std::uint64_t value;
    __asm__ volatile("pushfq\n\tpopq %q0" : "=r"(value) : : "flags");
    return value;
}

void Push(const X87Value& value) {
    std::uint8_t bytes[16];
    rx::x87detail::Save(bytes, value);
    __asm__ volatile("fldt %0" :: "m"(*reinterpret_cast<std::uint8_t(*)[10]>(bytes)) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
}

X87Value Pop() {
    std::uint8_t bytes[16];
    __asm__ volatile("fstpt %0" : "=m"(*reinterpret_cast<std::uint8_t(*)[10]>(bytes)) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
    return rx::x87detail::Load(bytes);
}

#define X87_OPERATION(first, second) __asm__ volatile(".byte " #first ", " #second : : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "flags")

struct Tally {
    std::uint64_t value = 0;
    std::uint64_t status = 0;
    std::uint64_t shown = 0;
};

int gFailed = 0;

void Print(const char* label, std::uint16_t control, const X87Value& a, const X87Value& b, const X87Value& hardware, std::uint16_t hardwareStatus,
           const X87Value& emulated, std::uint16_t emulatedStatus) {
    std::fprintf(stderr, "%s cw=%04x a=%04x:%016llx b=%04x:%016llx hw=%04x:%016llx sw=%04x rx=%04x:%016llx sw=%04x\n", label, control, a.signExp,
        static_cast<unsigned long long>(a.significand), b.signExp, static_cast<unsigned long long>(b.significand), hardware.signExp,
        static_cast<unsigned long long>(hardware.significand), hardwareStatus, emulated.signExp, static_cast<unsigned long long>(emulated.significand), emulatedStatus);
}

bool Check(Tally& tally, const char* label, std::uint16_t control, const X87Value& a, const X87Value& b, const X87Value& hardware, std::uint16_t hardwareStatus,
           const X87Value& emulated, std::uint16_t emulatedStatus) {
    const bool value = hardware.signExp == emulated.signExp && hardware.significand == emulated.significand;
    const bool status = (hardwareStatus & StatusMask) == (emulatedStatus & StatusMask);
    tally.value += !value;
    tally.status += !status;
    if ((!value || !status) && tally.shown < 6) {
        ++tally.shown;
        Print(label, control, a, b, hardware, hardwareStatus, emulated, emulatedStatus);
    }
    return value && status;
}

X87Value Random(Rng& rng) {
    X87Value value{};
    value.signExp = static_cast<std::uint16_t>(rng.Bits(1) << 15);
    const unsigned kind = rng.Bits(7);
    if (kind < 3) {
        value.significand = 0;
        return value;
    }
    if (kind < 6) {
        value.signExp = static_cast<std::uint16_t>(value.signExp | 0x7FFF);
        value.significand = 1ull << 63;
        return value;
    }
    if (kind < 11) {
        value.signExp = static_cast<std::uint16_t>(value.signExp | 0x7FFF);
        std::uint64_t significand = rng.Next() | (1ull << 63);
        if (rng.Bits(1)) significand |= 1ull << 61;
        if ((significand << 1) == 0) significand |= 3;
        value.significand = significand;
        return value;
    }
    unsigned field;
    const unsigned range = rng.Bits(8);
    if (range < 45) field = rng.Bits(15) & 0x7FFE;
    else if (range < 72) field = rng.Bits(8);
    else field = 0x7FFE - rng.Bits(9);
    value.signExp = static_cast<std::uint16_t>(value.signExp | field);
    std::uint64_t significand = rng.Next() | (1ull << 63);
    const unsigned shape = rng.Bits(4);
    if (shape == 0) significand = (1ull << 63) | (significand & 0xFF);
    else if (shape == 1) significand = (1ull << 63) | ((1ull << 63) - 1) | ((1ull << rng.Bits(6)) - 1);

    if (field == 0) significand &= ~(1ull << 63);
    value.significand = significand;
    return value;
}

void SetStack(GuestContext& context, std::uint16_t control, const X87Value& a, const X87Value& b) {
    context = GuestContext{};
    context.x87Control = control;
    context.x87Tag = 0xFFFF;
    rx::X87Push(&context, a);
    rx::X87Push(&context, b);
}

void Arithmetic(long iterations) {
    Rng rng;
    struct Form { const char* name; std::uint8_t row; std::uint8_t column; rx::X87Operation operation; bool reverse; };
    constexpr Form forms[] = {{"add", 0xDE, 0xC1, rx::X87Operation::Add, false}, {"sub", 0xDE, 0xE9, rx::X87Operation::Sub, false}, {"subr", 0xDE, 0xE1, rx::X87Operation::Sub, true},
        {"mul", 0xDE, 0xC9, rx::X87Operation::Mul, false}, {"div", 0xDE, 0xF9, rx::X87Operation::Div, false}, {"divr", 0xDE, 0xF1, rx::X87Operation::Div, true}};
    constexpr unsigned count = sizeof forms / sizeof *forms;
    Tally tally[count];
    for (long iteration = 0; iteration < iterations; ++iteration) {
        for (unsigned index = 0; index < 16; ++index) {
            const std::uint16_t control = static_cast<std::uint16_t>(0x037F | ((index >> 2) << 10) | ((index & 3) << 8));
            X87Value a = Random(rng);
            X87Value b = Random(rng);
            const unsigned twist = rng.Bits(4);
            if (twist == 0) b = a;
            else if (twist == 1) b = {static_cast<std::uint16_t>(a.signExp ^ 0x8000), a.significand};
            for (unsigned op = 0; op < count; ++op) {
                Reset(control);
                Push(a);
                Push(b);
                switch (op) {
                case 0: X87_OPERATION(0xDE, 0xC1); break;
                case 1: X87_OPERATION(0xDE, 0xE9); break;
                case 2: X87_OPERATION(0xDE, 0xE1); break;
                case 3: X87_OPERATION(0xDE, 0xC9); break;
                case 4: X87_OPERATION(0xDE, 0xF9); break;
                default: X87_OPERATION(0xDE, 0xF1); break;
                }
                const std::uint16_t hardwareStatus = Status();
                const X87Value hardware = Pop();
                GuestContext context;
                SetStack(context, control, a, b);
                rx::X87Compute(&context, forms[op].operation, forms[op].reverse ? rx::X87St(&context, 0) : rx::X87St(&context, 1), forms[op].reverse ? rx::X87St(&context, 1) : rx::X87St(&context, 0), 1, true);
                if (!Check(tally[op], forms[op].name, control, a, b, hardware, hardwareStatus, rx::X87St(&context, 0), context.x87Status)) gFailed = 1;
            }
        }
    }
    for (unsigned op = 0; op < count; ++op) std::printf("%s value=%llu status=%llu\n", forms[op].name, (unsigned long long)tally[op].value, (unsigned long long)tally[op].status);
}

std::uint64_t RandomFloat(Rng& rng, unsigned width) {
    std::uint64_t bits = rng.Next();
    const unsigned kind = rng.Bits(4);
    if (width == 32) bits &= 0xFFFFFFFFull;
    const unsigned shift = width == 32 ? 23 : 52;
    if (kind == 0) bits &= (1ull << (width - 1)) - 1;
    else if (kind == 1) bits = (bits & ((1ull << (width - 1)) - 1)) | ((1ull << (width - 1 - shift)) - 2ull << shift);
    return bits;
}

void Conversions(long iterations) {
    Rng rng;
    Tally from32, from64, to32, to64, fromInt, toInt, toIntRounded, compare;
    for (long iteration = 0; iteration < iterations; ++iteration) {
        for (unsigned index = 0; index < 16; ++index) {
            const std::uint16_t control = static_cast<std::uint16_t>(0x037F | ((index >> 2) << 10) | ((index & 3) << 8));
            const std::uint32_t f32 = static_cast<std::uint32_t>(RandomFloat(rng, 32));
            const std::uint64_t f64 = RandomFloat(rng, 64);
            const std::int64_t integer = static_cast<std::int64_t>(rng.Next() >> rng.Bits(6));
            Reset(control);
            __asm__ volatile("flds %0" :: "m"(f32) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
            const X87Value hardware32 = Pop();
            GuestContext context;
            context = GuestContext{};
            context.x87Control = control;
            context.x87Tag = 0xFFFF;
            context = GuestContext{};
            context.x87Control = control;
            context.x87Tag = 0xFFFF;
            const X87Value emulated32 = rx::X87FromF32(&context, f32);
            const std::uint16_t emulated32Status = context.x87Status;
            const X87Value zero{};
            if (!Check(from32, "f32->f80", control, {0, f32}, zero, hardware32, Status(), emulated32, emulated32Status & 0x7F)) gFailed = 1;
            Reset(control);
            __asm__ volatile("fldl %0" :: "m"(f64) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
            const X87Value hardware64 = Pop();
            context = GuestContext{};
            context.x87Control = control;
            const X87Value emulated64 = rx::X87FromF64(&context, f64);
            const std::uint16_t emulated64Status = context.x87Status;
            if (!Check(from64, "f64->f80", control, {0, f64}, zero, hardware64, Status(), emulated64, emulated64Status & 0x7F)) gFailed = 1;
            Reset(control);
            __asm__ volatile("fildq %0" :: "m"(integer) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
            const X87Value hardwareInt = Pop();
            const std::uint16_t hardwareIntStatus = Status();
            if (!Check(fromInt, "i64->f80", control, {0, static_cast<std::uint64_t>(integer)}, zero, hardwareInt, hardwareIntStatus, rx::X87FromInt(integer), 0)) gFailed = 1;
            const X87Value a = Random(rng);
            Reset(control);
            Push(a);
            std::uint32_t hardwareTo32;
            __asm__ volatile("fstps %0" : "=m"(hardwareTo32) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
            std::uint16_t hardwareStatus = Status();
            context = GuestContext{};
            context.x87Control = control;
            context.x87Tag = 0xFFFF;
            rx::X87Push(&context, a);
            X87Value emulated{0, rx::X87ToFloat<32>(&context, rx::X87St(&context, 0))};
            rx::X87Pop(&context);
            if (!Check(to32, "f80->f32", control, a, zero, {0, hardwareTo32}, hardwareStatus, emulated, context.x87Status)) gFailed = 1;
            Reset(control);
            Push(a);
            std::uint64_t hardwareTo64;
            __asm__ volatile("fstpl %0" : "=m"(hardwareTo64) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
            hardwareStatus = Status();
            context = GuestContext{};
            context.x87Control = control;
            context.x87Tag = 0xFFFF;
            rx::X87Push(&context, a);
            emulated = {0, rx::X87ToFloat<64>(&context, rx::X87St(&context, 0))};
            rx::X87Pop(&context);
            if (!Check(to64, "f80->f64", control, a, zero, {0, hardwareTo64}, hardwareStatus, emulated, context.x87Status)) gFailed = 1;
            Reset(control);
            Push(a);
            std::int64_t hardwareInteger;
            __asm__ volatile("fisttpq %0" : "=m"(hardwareInteger) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
            hardwareStatus = Status();
            context = GuestContext{};
            context.x87Control = control;
            context.x87Tag = 0xFFFF;
            rx::X87Push(&context, a);
            emulated = {0, rx::X87ToInteger(&context, 64, true)};
            rx::X87Pop(&context);
            if (!Check(toInt, "fisttpq", control, a, zero, {0, static_cast<std::uint64_t>(hardwareInteger)}, hardwareStatus, emulated, context.x87Status)) gFailed = 1;
            Reset(control);
            Push(a);
            __asm__ volatile("fistpq %0" : "=m"(hardwareInteger) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
            hardwareStatus = Status();
            context = GuestContext{};
            context.x87Control = control;
            context.x87Tag = 0xFFFF;
            rx::X87Push(&context, a);
            emulated = {0, rx::X87ToInteger(&context, 64, false)};
            rx::X87Pop(&context);
            if (!Check(toIntRounded, "fistpq", control, a, zero, {0, static_cast<std::uint64_t>(hardwareInteger)}, hardwareStatus, emulated, context.x87Status)) gFailed = 1;
            const X87Value b = Random(rng);
            Reset(control);
            Push(a);
            Push(b);
            X87_OPERATION(0xDB, 0xE9);
            const std::uint64_t eflags = Flags() & 0x45;
            hardwareStatus = Status();
            Pop();
            Pop();
            SetStack(context, control, a, b);
            const rx::X87Condition compared = rx::X87CompareEflags(&context, rx::X87Operand(&context, 0), rx::X87Operand(&context, 1));
            const unsigned emulatedFlags = (compared.zf ? 0x40u : 0u) | (compared.pf ? 0x4u : 0u) | (compared.cf ? 0x1u : 0u);
            Tally& into = compare;
            if ((eflags != emulatedFlags || (hardwareStatus & 0x3F) != (context.x87Status & 0x3F)) && into.shown < 4) {
                ++into.shown;
                Print("fucomi", control, a, b, {0, eflags}, hardwareStatus, {0, emulatedFlags}, context.x87Status);
            }
            into.value += eflags != emulatedFlags;
            into.status += (hardwareStatus & 0x3F) != (context.x87Status & 0x3F);
            if (eflags != emulatedFlags || (hardwareStatus & 0x3F) != (context.x87Status & 0x3F)) gFailed = 1;
        }
    }
    std::printf("f32->f80 value=%llu status=%llu | f64->f80 value=%llu status=%llu | i64->f80 value=%llu status=%llu\n", (unsigned long long)from32.value,
        (unsigned long long)from32.status, (unsigned long long)from64.value, (unsigned long long)from64.status, (unsigned long long)fromInt.value, (unsigned long long)fromInt.status);
    std::printf("f80->f32 value=%llu status=%llu | f80->f64 value=%llu status=%llu | fisttpq value=%llu status=%llu | fistpq value=%llu status=%llu | fucomi value=%llu status=%llu\n",
        (unsigned long long)to32.value, (unsigned long long)to32.status, (unsigned long long)to64.value, (unsigned long long)to64.status, (unsigned long long)toInt.value,
        (unsigned long long)toInt.status, (unsigned long long)toIntRounded.value, (unsigned long long)toIntRounded.status, (unsigned long long)compare.value, (unsigned long long)compare.status);
    if (from32.value + from32.status + from64.value + from64.status + fromInt.value + fromInt.status + to32.value + to32.status + to64.value + to64.status +
        toInt.value + toInt.status + toIntRounded.value + toIntRounded.status + compare.value + compare.status != 0) {
        gFailed = 1;
    }
}

}

std::uint16_t Tags() {
    std::uint8_t environment[28];
    __asm__ volatile("fnstenv %0" : "=m"(*reinterpret_cast<std::uint8_t(*)[28]>(environment)) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
    std::uint16_t tags;
    std::memcpy(&tags, environment + 8, 2);
    return tags;
}

void Integers(long iterations) {
    Rng rng;
    Tally store[3][3];
    std::uint64_t loadMismatch = 0;
    std::uint64_t memory80Mismatch = 0;
    const unsigned widths[3] = {16, 32, 64};
    for (long iteration = 0; iteration < iterations; ++iteration) {
        const std::uint16_t control = static_cast<std::uint16_t>(0x037F | (rng.Bits(2) << 10));
        const std::int64_t integer = static_cast<std::int64_t>(rng.Next() >> rng.Bits(6));
        for (unsigned w = 0; w < 3; ++w) {
            std::int64_t value = w == 0 ? static_cast<std::int16_t>(integer) : w == 1 ? static_cast<std::int32_t>(integer) : integer;
            void* pointer = &value;
            Reset(control);
            if (w == 0) __asm__ volatile(".byte 0xdf, 0x00" :: "a"(pointer) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "memory");
            if (w == 1) __asm__ volatile(".byte 0xdb, 0x00" :: "a"(pointer) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "memory");
            if (w == 2) { std::int64_t copy = value; __asm__ volatile("fildq %0" :: "m"(copy) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)"); }
            const X87Value hardware = Pop();
            const X87Value expected = rx::X87FromInt(static_cast<std::int64_t>(w == 0 ? static_cast<std::int16_t>(value) : w == 1 ? static_cast<std::int32_t>(value) : value));
            if (hardware.signExp != expected.signExp || hardware.significand != expected.significand) { ++loadMismatch; gFailed = 1; }
        }
        for (unsigned w = 0; w < 3; ++w) {
            const X87Value a = Random(rng);
            for (unsigned form = 0; form < (w == 2 ? 2u : 3u); ++form) {
                std::int64_t out = 0;
                void* pointer = &out;
                Reset(control);
                Push(a);
                if (w == 0) {
                    if (form == 0) __asm__ volatile(".byte 0xdf, 0x08" :: "a"(pointer) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "memory");
                    if (form == 1) __asm__ volatile(".byte 0xdf, 0x18" :: "a"(pointer) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "memory");
                    if (form == 2) __asm__ volatile(".byte 0xdf, 0x10" :: "a"(pointer) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "memory");
                }
                if (w == 1 && form == 0) __asm__ volatile("fisttpl %0" : "=m"(out) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "memory");
                if (w == 1 && form == 1) __asm__ volatile("fistpl %0" : "=m"(out) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "memory");
                if (w == 1 && form == 2) __asm__ volatile("fistl %0" : "=m"(out) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "memory");
                if (w == 2 && form == 0) __asm__ volatile("fisttpq %0" : "=m"(out) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "memory");
                if (w == 2 && form == 1) __asm__ volatile("fistpq %0" : "=m"(out) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "memory");
                const std::uint16_t hardwareStatus = Status();
                GuestContext context = GuestContext{};
                context.x87Control = control;
                context.x87Tag = 0xFFFF;
                rx::X87Push(&context, a);
                std::uint64_t emulated = rx::X87ToInteger(&context, widths[w], form == 0);
                if (form != 2) rx::X87Pop(&context);
                const std::uint64_t mask = widths[w] == 64 ? ~0ull : (1ull << widths[w]) - 1;
                const std::uint64_t stored = static_cast<std::uint64_t>(out) & mask;
                emulated &= mask;
                char label[32];
                std::snprintf(label, sizeof label, "fist%s m%u", form == 0 ? "tp" : w == 2 ? "p" : form == 1 ? "p" : "", widths[w]);
                if (!Check(store[w][form], label, control, a, {}, {0, stored}, hardwareStatus, {0, emulated}, context.x87Status)) gFailed = 1;
            }
        }
        const X87Value a = Random(rng);
        Reset(control);
        Push(a);
        std::uint8_t bytes[16];
        __asm__ volatile("fstpt %0" : "=m"(*reinterpret_cast<std::uint8_t(*)[10]>(bytes)) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
        const std::uint16_t hardwareStatus = Status();
        GuestContext context = GuestContext{};
        context.x87Control = control;
        context.x87Tag = 0xFFFF;
        rx::X87Push(&context, a);
        rx::X87ClearCondition1(&context);
        rx::X87Pop(&context);
        const X87Value back = rx::x87detail::Load(bytes);
        if (back.signExp != a.signExp || back.significand != a.significand || (hardwareStatus & StatusMask) != (context.x87Status & StatusMask)) {
            ++memory80Mismatch;
            gFailed = 1;
        }
    }
    std::uint64_t storeMismatch = 0;
    for (unsigned w = 0; w < 3; ++w) for (unsigned form = 0; form < 3; ++form) storeMismatch += store[w][form].value + store[w][form].status;
    std::printf("fild m16/m32/m64 mismatches=%llu | fist fistp fisttp m16/m32/m64 mismatches=%llu | fstp m80 mismatches=%llu (%ld cases each)\n", (unsigned long long)loadMismatch,
        (unsigned long long)storeMismatch, (unsigned long long)memory80Mismatch, iterations);
    if (loadMismatch + storeMismatch + memory80Mismatch != 0) gFailed = 1;
}

#define OP_POP(KIND, INDEX) switch (KIND) { \
    case 0: OP8(0xDE, 0xC0); break; case 1: OP8(0xDE, 0xE8); break; case 2: OP8(0xDE, 0xE0); break; \
    case 3: OP8(0xDE, 0xC8); break; case 4: OP8(0xDE, 0xF8); break; default: OP8(0xDE, 0xF0); break; }
#define OP_REG(KIND, INDEX) switch (KIND) { \
    case 0: OP8(0xD8, 0xC0); break; case 1: OP8(0xD8, 0xC8); break; case 2: OP8(0xD8, 0xE0); break; case 3: OP8(0xD8, 0xE8); break; \
    case 4: OP8(0xD8, 0xF0); break; case 5: OP8(0xD8, 0xF8); break; case 6: OP8(0xDC, 0xC0); break; case 7: OP8(0xDC, 0xC8); break; \
    case 8: OP8(0xDC, 0xE8); break; case 9: OP8(0xDC, 0xE0); break; case 10: OP8(0xDC, 0xF8); break; default: OP8(0xDC, 0xF0); break; }
#define OP2F(ROW, COL) __asm__ volatile("pushq %0\n\tpopfq\n\t.byte " #ROW ", " #COL : : "r"(eflags) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "flags", "memory")
#define OP8F(ROW, BASE) switch (index) { \
    case 0: OP2F(ROW, BASE + 0); break; case 1: OP2F(ROW, BASE + 1); break; case 2: OP2F(ROW, BASE + 2); break; case 3: OP2F(ROW, BASE + 3); break; \
    case 4: OP2F(ROW, BASE + 4); break; case 5: OP2F(ROW, BASE + 5); break; case 6: OP2F(ROW, BASE + 6); break; default: OP2F(ROW, BASE + 7); break; }
#define OP_CMOV(CONDITION, INDEX) switch (CONDITION) { \
    case 0: OP8F(0xDA, 0xC0); break; case 1: OP8F(0xDA, 0xC8); break; case 2: OP8F(0xDA, 0xD0); break; case 3: OP8F(0xDA, 0xD8); break; \
    case 4: OP8F(0xDB, 0xC0); break; case 5: OP8F(0xDB, 0xC8); break; case 6: OP8F(0xDB, 0xD0); break; default: OP8F(0xDB, 0xD8); break; }
#define OP2(ROW, COL) __asm__ volatile(".byte " #ROW ", " #COL : : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)", "flags")
#define OP8(ROW, BASE) switch (index) { \
    case 0: OP2(ROW, BASE + 0); break; case 1: OP2(ROW, BASE + 1); break; case 2: OP2(ROW, BASE + 2); break; case 3: OP2(ROW, BASE + 3); break; \
    case 4: OP2(ROW, BASE + 4); break; case 5: OP2(ROW, BASE + 5); break; case 6: OP2(ROW, BASE + 6); break; default: OP2(ROW, BASE + 7); break; }

void Sequences(long programs) {
    Rng rng;
    std::uint64_t mismatched = 0;
    std::uint64_t executed = 0;
    std::uint64_t faults = 0;
    std::uint64_t cleanMismatches = 0;
    std::uint64_t tagDiverged = 0;
    bool programFault = false;
    static const rx::X87Operation popOperation[6] = {rx::X87Operation::Add, rx::X87Operation::Sub, rx::X87Operation::Sub, rx::X87Operation::Mul, rx::X87Operation::Div, rx::X87Operation::Div};
    static const bool popReverse[6] = {false, false, true, false, false, true};
    static const rx::X87Operation registerOperation[12] = {rx::X87Operation::Add, rx::X87Operation::Mul, rx::X87Operation::Sub, rx::X87Operation::Sub, rx::X87Operation::Div, rx::X87Operation::Div,
                                                           rx::X87Operation::Add, rx::X87Operation::Mul, rx::X87Operation::Sub, rx::X87Operation::Sub, rx::X87Operation::Div, rx::X87Operation::Div};
    static const bool registerReverse[12] = {false, false, false, true, false, true, false, false, false, true, false, true};
    for (long program = 0; program < programs; ++program) {
        const std::uint16_t control = static_cast<std::uint16_t>(0x037F | (rng.Bits(2) << 10));
        Reset(control);
        GuestContext context = GuestContext{};
        context.x87Control = control;
        context.x87Tag = 0xFFFF;
        int depth = 0;
        std::uint64_t eflags = 0x202;
        const unsigned steps = 2 + rng.Bits(5);
        bool broken = false;
        char history[256] = {0};
        X87Value pre0{}, pre1{};
        std::uint16_t preStatus = 0, preTag = 0xFFFF;
        unsigned preTop = 0;
        programFault = false;
        for (unsigned step = 0; step < steps && !broken; ++step) {
            unsigned choice = rng.Bits(5);
            if (depth >= 8 && (choice < 8 || choice == 31) && rng.Bits(2) != 0) choice = 8 + rng.Bits(3);
            if (depth < 2 && choice != 12 && choice != 13 && choice != 8 && rng.Bits(2) != 0) choice = 0;
            const unsigned index = depth >= 2 && rng.Bits(2) != 0 ? 1 + rng.Bits(3) % static_cast<unsigned>(depth - 1) : rng.Bits(3);
            const auto operand = [&](unsigned which) { return rx::X87Operand(&context, which); };
            if (choice >= 14 && choice < 26) { pre0 = rx::X87St(&context, 0); pre1 = rx::X87St(&context, index); preStatus = context.x87Status; preTag = context.x87Tag; preTop = context.x87Top; }
            std::snprintf(history + std::strlen(history), sizeof history - std::strlen(history) - 1, "[%u/%u d%d]", choice, index, depth);
            if (choice < 8 || choice == 31) {
                const X87Value value = Random(rng);
                Push(value);
                rx::X87Push(&context, value);
                depth = depth < 8 ? depth + 1 : 8;
            } else if (choice == 8) {
                OP8(0xDD, 0xD8);
                if (index == 0) { rx::X87ClearCondition1(&context); rx::X87Pop(&context); }
                else { rx::X87Store(&context, index, operand(0)); rx::X87Pop(&context); }
                depth = depth > 0 ? depth - 1 : 0;
            } else if (choice == 9) {
                OP8(0xD9, 0xC8);
                rx::X87Exchange(&context, index);
            } else if (choice == 10) {
                OP8(0xD9, 0xC0);
                rx::X87Push(&context, operand(index));
                depth = depth < 8 ? depth + 1 : 8;
            } else if (choice == 11) {
                OP8(0xDD, 0xD0);
                rx::X87Store(&context, index, operand(0));
            } else if (choice == 12) {
                OP2(0xD9, 0xE0);
                rx::X87Sign<false>(&context);
            } else if (choice == 13) {
                OP2(0xD9, 0xE1);
                rx::X87Sign<true>(&context);
            } else if (choice < 20) {
                const unsigned kind = (choice - 14) % 6;
                OP_POP(kind, index);
                rx::X87Compute(&context, popOperation[kind], popReverse[kind] ? operand(0) : operand(index), popReverse[kind] ? operand(index) : operand(0), index, true);
                depth = depth > 0 ? depth - 1 : 0;
            } else if (choice < 26) {
                const unsigned kind = (choice - 20) % 12;
                OP_REG(kind, index);
                const unsigned destination = kind < 6 ? 0u : index;
                rx::X87Compute(&context, registerOperation[kind], registerReverse[kind] ? (kind < 6 ? operand(index) : operand(0)) : operand(destination),
                    registerReverse[kind] ? operand(destination) : (kind < 6 ? operand(index) : operand(0)), destination, false);
            } else if (choice == 26 || choice == 27) {
                const unsigned which = rng.Bits(2);
                if (choice == 27) {
                    OP2(0xDE, 0xD9);
                    rx::X87CompareStatus(&context, true, operand(0), operand(1));
                    rx::X87Pop(&context);
                    rx::X87Pop(&context);
                    depth = depth > 1 ? depth - 2 : 0;
                } else if (which == 0 || which == 1) {
                    if (which == 0) OP8(0xDB, 0xE8)
                    else OP8(0xDF, 0xE8)
                    const rx::X87Condition compared = rx::X87CompareEflags(&context, operand(0), operand(index));
                    const std::uint64_t eflagsNow = Flags() & 0x45;
                    const unsigned expected = (compared.zf ? 0x40u : 0u) | (compared.pf ? 0x4u : 0u) | (compared.cf ? 0x1u : 0u);
                    if (eflagsNow != expected) ++mismatched;
                    if (which == 1) { rx::X87Pop(&context); depth = depth > 0 ? depth - 1 : 0; }
                } else {
                    if (which == 2) OP8(0xDD, 0xE0)
                    else OP8(0xD8, 0xD8)
                    rx::X87CompareStatus(&context, which == 3, operand(0), operand(index));
                    if (which == 3) { rx::X87Pop(&context); depth = depth > 0 ? depth - 1 : 0; }
                }
            } else if (choice == 28 || choice == 29) {
                const unsigned condition = rng.Bits(3);
                eflags = (eflags & ~0x45ull) | (rng.Bits(2) == 0 ? 0x40 : 0) | (rng.Bits(1) ? 0x04 : 0) | (rng.Bits(1) ? 0x01 : 0);
                OP_CMOV(condition, index);
                const bool carry = (eflags & 1) != 0;
                const bool parity = (eflags & 4) != 0;
                const bool zero = (eflags & 0x40) != 0;
                const bool taken = condition % 8 == 0 ? carry : condition == 1 ? zero : condition == 2 ? carry || zero : condition == 3 ? parity : condition == 4 ? !carry : condition == 5 ? !zero : condition == 6 ? !(carry || zero) : !parity;
                const rx::X87Value source = operand(index);
                rx::X87Operand(&context, 0);
                if (taken) rx::X87Copy(&context, 0, source);
            }
            ++executed;
            const std::uint16_t hardwareStatus = Status();
            const std::uint16_t hardwareTags = Tags();
            const bool fault = ((hardwareStatus | context.x87Status) & 0x40) != 0;
            const std::uint16_t mask = fault ? static_cast<std::uint16_t>(StatusMask & ~0x4500) : StatusMask;
            faults += fault;
            programFault = programFault || fault;
            if ((hardwareStatus & mask) != (context.x87Status & mask)) {
                if (cleanMismatches < 6 && !programFault && !fault) {
                    std::fprintf(stderr, "CLEAN program=%ld step=%u choice=%u index=%u depth=%d | hw=%04x rx=%04x | tag hw=%04x rx=%04x top=%u | pre st0=%04x:%016llx st%u=%04x:%016llx prestatus=%04x pretag=%04x pretop=%u | %s\n", program, step, choice, index, depth, hardwareStatus, context.x87Status, hardwareTags, context.x87Tag, context.x87Top,
                        pre0.signExp, (unsigned long long)pre0.significand, index, pre1.signExp, (unsigned long long)pre1.significand, preStatus, preTag, preTop, history);
                    for (unsigned slot = 0; slot < 3; ++slot) { const X87Value v = rx::X87St(&context, slot); std::fprintf(stderr, "   st%u=%04x:%016llx", slot, v.signExp, (unsigned long long)v.significand); }
                    std::fprintf(stderr, "\n");
                }
                ++mismatched;
                if (!programFault) ++cleanMismatches;
                broken = true;
            }
        }
        const std::uint16_t tag = Tags();
        std::uint8_t image[512] alignas(16);
        __asm__ volatile("fxsave64 %0" : "=m"(*reinterpret_cast<std::uint8_t(*)[512]>(image)) : : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
        __asm__ volatile("fninit");
        if (tag != context.x87Tag) {
            if (mismatched < 10) std::fprintf(stderr, "sequence program=%ld tag word hw=%04x rx=%04x\n", program, tag, context.x87Tag);
            ++mismatched;
            if (!programFault) ++cleanMismatches;
        }
        for (unsigned physical = 0; physical < 8; ++physical) {
            if (((context.x87Tag >> (2 * physical)) & 3) == 3) continue;
            const X87Value hardware = rx::x87detail::Load(image + 32 + 16 * ((physical - context.x87Top) & 7u));
            const X87Value emulated = rx::x87detail::Load(context.x87[physical]);
            if (hardware.signExp != emulated.signExp || hardware.significand != emulated.significand) {
                if (mismatched < 10) std::fprintf(stderr, "sequence program=%ld top=%u tag=%04x/%04x register R%u hw=%04x:%016llx rx=%04x:%016llx\n", program, context.x87Top, tag, context.x87Tag, physical, hardware.signExp,
                    static_cast<unsigned long long>(hardware.significand), emulated.signExp, static_cast<unsigned long long>(emulated.significand));
                ++mismatched;
                if (!programFault) ++cleanMismatches;
            }
        }
    }
    std::printf("sequences=%ld steps=%llu stack-faults=%llu mismatches=%llu (in programs without a stack fault: %llu)\n", programs, static_cast<unsigned long long>(executed),
        static_cast<unsigned long long>(faults), static_cast<unsigned long long>(mismatched), static_cast<unsigned long long>(cleanMismatches));
    if (cleanMismatches != 0) gFailed = 1;
}

int main(int argc, char** argv) {
    const long iterations = argc > 1 ? std::atol(argv[1]) : 6250;
    Arithmetic(iterations);
    Conversions(iterations);
    Integers(iterations);
    Sequences(iterations * 4);
    std::printf("result=%s\n", gFailed == 0 ? "PASS" : "FAIL");
    return gFailed == 0 ? 0 : 1;
}

#endif
