#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace RxDrawable {
using Word = unsigned long long;

inline Word ticket() noexcept {
    static const bool enabled = [] {
        const char* text = std::getenv("RX_METAL_PRESENT");
        return text && std::strcmp(text, "1") == 0;
    }();
    static std::atomic<Word> sequence{0};
    return enabled ? 1 + sequence.fetch_add(1, std::memory_order_relaxed) : 0;
}

struct Row { Word stream, seq, ns; };
struct Batch {
    Row rows[24]{};
    unsigned count=0;
    Word first=0;
};

inline void record(std::uintptr_t key, Word seq, double seconds) noexcept {
    static std::atomic_flag busy = ATOMIC_FLAG_INIT;
    static std::atomic<unsigned> lost{0};
    static Batch pending{};
    static std::uintptr_t previous=0;
    static Word stream=0, batch=0;
    if (busy.test_and_set(std::memory_order_acquire)) {
        lost.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (!stream || previous!=key) { previous=key; ++stream; }
    const Word now = static_cast<Word>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    const Word ns = seconds>0 && seconds<1.8e10 ? static_cast<Word>(seconds*1.0e9) : 0;
    if (!pending.count) pending.first=now;
    pending.rows[pending.count++]={stream,seq,ns};
    if (pending.count<24 && now-pending.first<2000) {
        busy.clear(std::memory_order_release);
        return;
    }
    const Batch ready=pending;
    pending.count=0;
    const unsigned missing=lost.exchange(0, std::memory_order_relaxed);
    const Word number=++batch;
    busy.clear(std::memory_order_release);
    char text[1664];
    unsigned used=0;
    for (unsigned i=0; i<ready.count; ++i) {
        const Row& r=ready.rows[i];
        int written=std::snprintf(text+used,sizeof(text)-used," %llu:%llu:%llu",r.stream,r.seq,r.ns);
        if (written<=0 || static_cast<unsigned>(written)>=sizeof(text)-used) return;
        used+=static_cast<unsigned>(written);
    }
    std::fprintf(stderr,"[rx-drawable] batch=%llu lost=%u n=%u%s\n",number,missing,ready.count,text);
}
}
