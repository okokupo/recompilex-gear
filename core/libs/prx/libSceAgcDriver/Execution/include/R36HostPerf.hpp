#pragma once
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string_view>
#include <thread>
#include <time.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace AgcDriver::R36HostPerf {
using Kind = DriverDetail::DrawPipeline::CommitKind;
using Us = std::uint64_t;
constexpr auto Kinds = static_cast<std::size_t>(Kind::Count);
using Names = std::array<const char*, Kinds>;
constexpr Us Period = 5'000'000;
constexpr Us NoCpu = ~Us{0};

#ifdef R36_DISABLE_HOST_TIMING
constexpr bool DefaultEnabled = false;
#else
constexpr bool DefaultEnabled = true;
#endif

struct Clock {
    static Us Now() noexcept {
        using namespace std::chrono;
        return static_cast<Us>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
    }
    static Us Cpu() noexcept {
#if (defined(__APPLE__) || defined(__linux__)) && defined(CLOCK_THREAD_CPUTIME_ID)
        const int saved = errno;
        timespec t{};
        const int rc = ::clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
        errno = saved;
        if (rc == 0) return static_cast<Us>(t.tv_sec) * 1'000'000 + static_cast<Us>(t.tv_nsec) / 1000;
#endif
        return NoCpu;
    }
};

struct Part {
    Us n{}, sum{}, peak{};
    void Add(Us duration) noexcept {
        ++n;
        sum += duration;
        if (duration > peak) peak = duration;
    }
};

struct Window {
    std::array<Part, Kinds> kinds{};
    Part ready{}, empty{}, gap{}, skipped{}, stop{};
    Us errors{};
};

struct Line {
    char data[2048];
    char* p = data;
    void Text(std::string_view text) noexcept {
        if (text.size() <= static_cast<std::size_t>(data + sizeof(data) - p)) {
            std::memcpy(p, text.data(), text.size());
            p += text.size();
        } else p = data + sizeof(data);
    }
    void Number(Us value) noexcept { p = std::to_chars(p, data + sizeof(data), value).ptr; }
    void Field(std::string_view name, Us value) noexcept { Text(name); Number(value); }
    void Bucket(std::string_view name, const Part& part) noexcept {
        if (!part.n) return;
        Text(" "); Text(name); Field("=", part.n); Field("/", part.sum); Field("/", part.peak);
    }
    void Send() noexcept {
        if (p == data + sizeof(data)) return;
        *p++ = '\n';
        const int saved = errno;
#ifdef _WIN32
        const auto written = ::_write(2, data, static_cast<unsigned>(p - data));
#else
        const auto written = ::write(STDERR_FILENO, data, static_cast<std::size_t>(p - data));
#endif
        (void)written;
        errno = saved;
    }
};

struct Log {
    static void Emit(const Names& names, const Window& w, Us seq, Us first, Us end, Us cpu, bool final) noexcept {
        Line line;
        line.Field("[r36-host] tid=", std::hash<std::thread::id>{}(std::this_thread::get_id()));
        line.Field(" seq=", seq); line.Field(" first_us=", first); line.Field(" end_us=", end);
        line.Field(" wall_us=", end - first); line.Field(" final=", final); line.Field(" errors=", w.errors);
        if (cpu != NoCpu) line.Field(" cpu_us=", cpu);
        line.Text(" fmt=n/sum_us/max_us");
        line.Bucket("ready", w.ready); line.Bucket("empty", w.empty); line.Bucket("gap", w.gap);
        line.Bucket("skipped", w.skipped); line.Bucket("stop", w.stop);
        for (std::size_t i = 0; i < Kinds; ++i) line.Bucket(names[i], w.kinds[i]);
        line.Send();
    }
};

template<class Time = Clock, class Sink = Log>
class Meter {
    const Names& names;
    const bool enabled;
    Window w{};
    Us first{}, cursor{}, cpu{}, seq{};

    void Mark(Part& part) noexcept {
        const Us now = Time::Now();
        part.Add(now - cursor);
        cursor = now;
    }
    void Report(bool final) noexcept {
        const Us next = Time::Cpu();
        const Us dt = cpu != NoCpu && next != NoCpu && next >= cpu ? next - cpu : NoCpu;
        Sink::Emit(names, w, ++seq, first, cursor, dt, final);
        w = {};
        first = cursor;
        cpu = next;
    }
public:
    explicit Meter(const Names& labels, bool on = DefaultEnabled) noexcept : names(labels), enabled(on) {
        if (enabled) { first = cursor = Time::Now(); cpu = Time::Cpu(); }
    }
    void BeforeTake() noexcept { if (enabled) Mark(w.gap); }
    void Taken(bool wasEmpty) noexcept { if (enabled) Mark(wasEmpty ? w.empty : w.ready); }
    void Finished(Kind kind, bool invoked, bool error) noexcept {
        if (!enabled) return;
        Mark(invoked ? w.kinds[static_cast<std::size_t>(kind)] : w.skipped);
        if (error) ++w.errors;
    }
    void Retired() noexcept {
        if (enabled && cursor - first >= Period) {
            Mark(w.gap);
            Report(false);
        }
    }
    void Stopped() noexcept {
        if (enabled) { Mark(w.stop); Report(true); }
    }
};
} // namespace AgcDriver::R36HostPerf
