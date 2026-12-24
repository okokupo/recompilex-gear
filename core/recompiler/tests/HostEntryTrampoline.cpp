#include "rx/Bridge.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

std::uint64_t rx_module_base = 0;

extern "C" rx::GuestFunction rx_lookup(std::uint64_t) { return nullptr; }

namespace {

constexpr std::uint64_t EntryAddress = 0x0000700000000000ull;
constexpr std::uint64_t ReturnMagic = 0x00007f5e5e5e5e5eull;

int failures = 0;

void Check(bool condition, const char* what) {
    if (!condition) {
        ++failures;
        std::printf("FAIL %s\n", what);
    }
}

struct Seen {
    std::uint64_t self = 0;
    std::uint32_t vtableImageOffset = 0;
    std::uint32_t layoutKey = 0;
    bool valid = false;
};

Seen seen;

void* Entry(void* self, std::uint32_t vtableImageOffset, std::uint32_t layoutKey) {
    seen = Seen{reinterpret_cast<std::uint64_t>(self), vtableImageOffset, layoutKey, true};
    return self;
}

bool EntryBool(void* self, std::uint64_t value) {
    static_cast<void>(self);
    return (value & 1) != 0;
}

std::uint32_t EntryTruncate(std::uint64_t value) {
    return static_cast<std::uint32_t>(value);
}

std::uint64_t EntryStack(std::uint64_t a, std::uint64_t b, std::uint64_t c, std::uint64_t d, std::uint64_t e, std::uint64_t f, std::uint64_t g, std::uint64_t h) {
    return a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7 + h * 8;
}

void EntryNothing(void* self) {
    static_cast<void>(self);
}

struct Call {
    rx::GuestContext context{};
    std::array<std::uint64_t, 64> stack{};

    Call() {
        context.mxcsr = 0x1F80;
        context.x87Control = 0x37F;
        context.gpr[rx::Rsp] = reinterpret_cast<std::uint64_t>(stack.data() + 32);
        stack[32] = ReturnMagic;
    }

    std::uint64_t Stack() const { return context.gpr[rx::Rsp]; }
};

[[maybe_unused]] const bool registered = [] {
    rx::RegisterHost(EntryAddress, &rx::Bridge<&Entry>);
    rx::RegisterHost(EntryAddress + 8, &rx::Bridge<&EntryBool>);
    rx::RegisterHost(EntryAddress + 16, &rx::Bridge<&EntryTruncate>);
    rx::RegisterHost(EntryAddress + 24, &rx::Bridge<&EntryStack>);
    rx::RegisterHost(EntryAddress + 32, &rx::Bridge<&EntryNothing>);
    return true;
}();

}

int main() {
    Check(rx::HostLookup(EntryAddress + 40) == nullptr, "an address with no registration is not host code");
    Check(rx::HostLookup(EntryAddress) != nullptr, "the registered entry address is host code");
    {
        Call call;
        constexpr std::uint64_t self = 0x88d2368ull;
        call.context.gpr[rx::Rdi] = self;
        call.context.gpr[rx::Rsi] = 0x75e6468ull;
        call.context.gpr[rx::Rdx] = 22;
        const std::uint64_t stack = call.Stack();
        rx::Dispatch(&call.context, 0x40dc8aull, EntryAddress);
        Check(seen.valid && seen.self == self && seen.vtableImageOffset == 0x75e6468 && seen.layoutKey == 22, "the entry takes (self, vtable image offset, layout key) in that order");
        Check(call.context.gpr[rx::Rax] == self, "the entry returns the object in rax");
        Check(call.Stack() == stack + 8, "the entry pops the return address");
    }
    for (const std::uint64_t value : {0ull, 1ull, 2ull, 3ull, 0xfffffffffffffffeull, 0xffffffffffffffffull}) {
        Call call;
        call.context.gpr[rx::Rsi] = value;
        call.context.gpr[rx::Rax] = 0xffffffffffffffffull;
        const std::uint64_t stack = call.Stack();
        rx::Dispatch(&call.context, 0x40dc8aull, EntryAddress + 8);
        Check(call.context.gpr[rx::Rax] == (value & 1), "a bool return reaches al as 0 or 1 and clears the rest of rax");
        Check(call.Stack() == stack + 8, "a bool entry pops the return address");
    }
    {
        Call call;
        call.context.gpr[rx::Rdi] = 0x1122334455667788ull;
        call.context.gpr[rx::Rax] = 0xffffffffffffffffull;
        const std::uint64_t stack = call.Stack();
        rx::Dispatch(&call.context, 0x40dc8aull, EntryAddress + 16);
        Check(call.context.gpr[rx::Rax] == 0x55667788ull, "a 32-bit return is zero-extended in rax");
        Check(call.Stack() == stack + 8, "a 32-bit entry pops the return address");
    }
    {
        Call call;
        call.context.gpr[rx::Rdi] = 1;
        call.context.gpr[rx::Rsi] = 2;
        call.context.gpr[rx::Rdx] = 3;
        call.context.gpr[rx::Rcx] = 4;
        call.context.gpr[rx::R8] = 5;
        call.context.gpr[rx::R9] = 6;
        call.stack[33] = 7;
        call.stack[34] = 8;
        const std::uint64_t stack = call.Stack();
        rx::Dispatch(&call.context, 0x40dc8aull, EntryAddress + 24);
        Check(call.context.gpr[rx::Rax] == 1 + 2 * 2 + 3 * 3 + 4 * 4 + 5 * 5 + 6 * 6 + 7 * 7 + 8 * 8, "stack arguments are read above the return address");
        Check(call.Stack() == stack + 8, "an entry with stack arguments pops only the return address");
    }
    {
        Call call;
        const std::uint64_t stack = call.Stack();
        rx::Dispatch(&call.context, 0x40dc8aull, EntryAddress + 32);
        Check(call.Stack() == stack + 8, "a void entry pops the return address");
    }
    if (failures == 0) std::printf("rx_host_entry_trampoline: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
