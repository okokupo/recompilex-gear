#include "rx/Bridge.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>
#if !defined(_WIN32)
#include <unistd.h>
#endif

struct Pair {
    std::int64_t a;
    std::int64_t b;
};

template <>
struct rx::GuestAggregate<Pair> {
    static constexpr rx::ArgumentClass parts[2] = {rx::ArgumentClass::Integer, rx::ArgumentClass::Integer};
};

namespace {

constexpr std::uint64_t ReturnSentinel = 0x5245544e52455421ull;

int failures = 0;

void Check(bool condition, const char* what) {
    if (!condition) {
        ++failures;
        std::printf("FAIL %s\n", what);
    }
}

struct NonDefault {
    explicit NonDefault(int) {}
    NonDefault(const NonDefault& other) : value(other.value + 1) {}
    NonDefault& operator=(const NonDefault&) = default;
    ~NonDefault() = default;
    int value = 0;
};

struct Shutdown {};

struct LoggedText {
    std::string text;
    bool captured = false;
};

class LogCapture {
public:
    LogCapture() {
#if !defined(_WIN32)
        file_ = std::tmpfile();
        std::fflush(stderr);
        saved_ = ::dup(2);
        if (file_ != nullptr && saved_ >= 0) ::dup2(::fileno(file_), 2);
#endif
    }
    ~LogCapture() {
#if !defined(_WIN32)
        std::fflush(stderr);
        if (saved_ >= 0) {
            ::dup2(saved_, 2);
            ::close(saved_);
        }
        if (file_ != nullptr) std::fclose(file_);
#endif
    }
    LoggedText Take() {
        LoggedText result;
#if !defined(_WIN32)
        if (file_ == nullptr || saved_ < 0) return result;
        std::fflush(stderr);
        std::rewind(file_);
        char buffer[4096];
        while (const std::size_t read = std::fread(buffer, 1, sizeof(buffer), file_)) result.text.append(buffer, read);
        std::rewind(file_);
        (void)::ftruncate(::fileno(file_), 0);
        result.captured = true;
#endif
        return result;
    }
private:
    FILE* file_ = nullptr;
    int saved_ = -1;
};

std::size_t Count(const std::string& text, std::string_view needle) {
    std::size_t count = 0;
    for (std::size_t position = text.find(needle); position != std::string::npos; position = text.find(needle, position + needle.size())) ++count;
    return count;
}

struct Invocation {
    rx::GuestContext context{};
    std::uint64_t top = 0;
    bool stackRestored = false;
};

template <auto Function>
Invocation Invoke(std::uint64_t argument = 0) {
    Invocation invocation;
    std::vector<std::uint8_t> stack(4096);
    invocation.top = (reinterpret_cast<std::uint64_t>(stack.data()) + stack.size()) & ~0xFull;
    invocation.context.gpr[rx::Rsp] = invocation.top - 8;
    rx::Store<std::uint64_t>(invocation.context.gpr[rx::Rsp], ReturnSentinel);
    invocation.context.gpr[rx::Rdi] = argument;
    rx::Bridge<Function>(&invocation.context);
    invocation.stackRestored = invocation.context.gpr[rx::Rsp] == invocation.top;
    return invocation;
}

}

extern "C" {

int guard_ok(int value) {
    return value + 1;
}

int guard_int(int value) {
    if (value != 0) throw std::runtime_error("guard detail");
    return 42;
}

unsigned guard_unsigned() {
    throw std::invalid_argument("guard unsigned");
}

void* guard_pointer() {
    throw std::out_of_range("guard pointer");
}

bool guard_bool() {
    throw std::system_error(ENOMEM, std::generic_category(), "guard bool");
}

double guard_double() {
    throw std::length_error("guard double");
}

Pair guard_pair() {
    throw std::runtime_error("guard pair");
}

void guard_void(int value) {
    if (value != 0) throw std::logic_error("guard void");
}

std::string guard_string() {
    throw std::runtime_error("guard string");
}

NonDefault guard_nondefault() {
    throw std::runtime_error("guard nondefault");
}

void guard_shutdown() {
    throw Shutdown{};
}

}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    LogCapture capture;

    const auto ok = Invoke<&guard_ok>(41);
    Check(ok.context.gpr[rx::Rax] == 42 && ok.stackRestored, "success path returns the value and restores the stack");
    Check(capture.Take().text.empty(), "success path writes no log");

    const auto failed = Invoke<&guard_int>(1);
    Check(failed.stackRestored, "failed int export restores the stack");
    Check(failed.context.gpr[rx::Rax] == ~std::uint64_t{0}, "signed int failure value is -1");
    const auto intLog = capture.Take();
    Check(intLog.captured && Count(intLog.text, "rx: export ") == 1 && intLog.text.find("guard_int") != std::string::npos, "int failure is logged once with the export name");
    Check(intLog.text.find("guard detail") != std::string::npos, "int failure log carries what()");
    Check(intLog.text.find("occurrence 1)") != std::string::npos, "first occurrence is reported");

    Check(Invoke<&guard_unsigned>().context.gpr[rx::Rax] == 0, "unsigned failure value is 0");
    Check(Invoke<&guard_pointer>().context.gpr[rx::Rax] == 0, "pointer failure value is null");
    Check(Invoke<&guard_bool>().context.gpr[rx::Rax] == 0, "bool failure value is false");
    const auto real = Invoke<&guard_double>();
    Check(rx::ContextVector(&real.context, 0).lo == 0, "double failure value is 0");
    const auto pair = Invoke<&guard_pair>();
    Check(pair.context.gpr[rx::Rax] == 0 && pair.context.gpr[rx::Rdx] == 0, "aggregate failure value is zero filled");
    std::printf("F1\n");
    const auto empty = Invoke<&guard_void>(1);
    std::printf("F2\n");
    Check(empty.stackRestored, "void failure returns to the guest and restores the stack");
    const auto voidLog = capture.Take();
    std::printf("F3 %zu\n", voidLog.text.size());
    Check(voidLog.text.find("guard_void") != std::string::npos, "void failure is logged");

    std::printf("step G\n");
    {
        std::vector<std::uint8_t> stack(4096);
        alignas(16) std::uint8_t hidden[256]{};
        rx::GuestContext context{};
        const std::uint64_t top = (reinterpret_cast<std::uint64_t>(stack.data()) + stack.size()) & ~0xFull;
        context.gpr[rx::Rsp] = top - 8;
        rx::Store<std::uint64_t>(context.gpr[rx::Rsp], ReturnSentinel);
        context.gpr[rx::Rdi] = reinterpret_cast<std::uint64_t>(hidden);
        rx::Bridge<&guard_string>(&context);
        const auto* text = reinterpret_cast<const std::string*>(hidden);
        Check(context.gpr[rx::Rax] == reinterpret_cast<std::uint64_t>(hidden) && text->empty(), "indirect failure value is a default constructed object");
        text->~basic_string();
    }

    std::printf("step H\n");
    bool propagated = false;
    try {
        (void)Invoke<&guard_nondefault>();
    } catch (const std::runtime_error&) {
        propagated = true;
    }
    Check(propagated, "a return type without a failure value keeps the exception");

    std::printf("step I\n");
    bool shutdown = false;
    try {
        rx::GuestContext context{};
        std::vector<std::uint8_t> stack(4096);
        context.gpr[rx::Rsp] = ((reinterpret_cast<std::uint64_t>(stack.data()) + stack.size()) & ~0xFull) - 8;
        rx::Bridge<&guard_shutdown>(&context);
    } catch (const Shutdown&) {
        shutdown = true;
    }
    Check(shutdown, "an exception outside std::exception passes through");
    (void)capture.Take();

    std::printf("step J\n");
    for (int index = 0; index < 1000; ++index) (void)Invoke<&guard_int>(1);
    const auto limited = capture.Take();
    Check(Count(limited.text, "rx: export guard_int failed with") == 3, "1000 repeats of the same failure log only occurrences 10, 100 and 1000");
    Check(limited.text.find("occurrence 1000)") != std::string::npos, "the limited log carries the total occurrence count");

    if (failures == 0) std::printf("rx_export_guard: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
