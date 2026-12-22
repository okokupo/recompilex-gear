#include "rx/Bridge.hpp"

#include <cstdint>
#include <cstdio>

namespace {

constexpr std::uint64_t GuestBase = 0x200000000ull;
constexpr std::uint64_t TranslatedAddress = GuestBase + 0x1000;
constexpr std::uint64_t UntranslatedAddress = GuestBase + 0x2000;

int calls = 0;

void Translated(rx::GuestContext* context) {
    ++calls;
    context->gpr[rx::Rax] = context->gpr[rx::IntegerArgumentRegisters[0]] * 10 + context->gpr[rx::IntegerArgumentRegisters[1]];
}

rx::GuestFunction Lookup(std::uint64_t address) {
    return address == TranslatedAddress ? &Translated : nullptr;
}

int failures = 0;

void Check(bool condition, const char* what) {
    if (!condition) {
        ++failures;
        std::printf("FAIL %s\n", what);
    }
}

}

int main() {
    rx::RegisterGuestModule(&Lookup, &GuestBase);
    using Fn = int (*)(int, int);
    const Fn translated = rx::GuestCallable<Fn>(TranslatedAddress);
    Check(translated != nullptr && reinterpret_cast<std::uint64_t>(translated) != TranslatedAddress, "a translated guest address is wrapped as a thunk");
    if (translated != nullptr && reinterpret_cast<std::uint64_t>(translated) != TranslatedAddress) {
        Check(translated(4, 2) == 42 && calls == 1, "the thunk of a translated guest address reaches the guest function with its arguments and returns its result");
    }
    const Fn untranslated = rx::GuestCallable<Fn>(UntranslatedAddress);
    Check(untranslated != nullptr && reinterpret_cast<std::uint64_t>(untranslated) != UntranslatedAddress, "a guest address with no translation is wrapped as a thunk and not passed through");
    const Fn again = rx::GuestCallable<Fn>(UntranslatedAddress);
    Check(reinterpret_cast<std::uint64_t>(again) == reinterpret_cast<std::uint64_t>(untranslated), "the same untranslated guest address keeps its thunk");
    using FloatFn = double (*)(double);
    const FloatFn floating = rx::GuestCallable<FloatFn>(UntranslatedAddress);
    Check(floating != nullptr && reinterpret_cast<std::uint64_t>(floating) != UntranslatedAddress, "a guest address with a floating-point signature is wrapped as a thunk too");

    if (failures == 0) std::printf("rx_guest_pointer_thunk: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
