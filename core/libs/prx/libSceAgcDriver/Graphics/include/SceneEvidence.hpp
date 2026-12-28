#pragma once

#include "prx/libSceAgcDriver/Graphics/include/SnapshotPixels.hpp"
#include "prx/libSceAgcDriver/Execution/include/AspectFit.hpp"
#include <algorithm>
#include <mutex>
#include <utility>

namespace AgcDriver::Graphics::SnapshotDiagnostic {

struct Activity {
    Word recorder = 0, serial = 0, completedRecorder = 0, completed = 0;
    Word meshRecorder = 0, meshSerial = 0, meshDoneRecorder = 0, meshDone = 0;
    Word target = 0, targetRecorder = 0, targetSerial = 0, dispatchRecorder = 0, dispatchSerial = 0;
    Word blitRecorder = 0, blitThrough = 0, targetVaSerial = 0;
    int targetVaDoneAtRecord = -1;
    unsigned targetWidth = 0, targetHeight = 0, partialMask = 0;
    Word draws = 0, dispatches = 0, meshes = 0, program = 0;
    unsigned x = 0, y = 0, z = 0;
};
inline Activity activity{};
inline std::mutex activityMutex;
inline std::atomic<Word> latestFlip{0}, lastMeshSubmitFlip{0}, lastMeshDoneFlip{0};
struct DrawHint {
    Word recorder = 0, serial = 0, address = 0;
    unsigned width = 0, height = 0;
    bool done = false;
};
inline std::array<DrawHint, 16> recentTargets{};
inline unsigned targetCursor = 0;
inline Activity CurrentActivity(Word recorder = 0, Word through = 0, Word address = 0, unsigned width = 0, unsigned height = 0) {
    std::lock_guard lock(activityMutex);
    Activity snapshot = activity;
    snapshot.blitRecorder = recorder;
    snapshot.blitThrough = through;
    if (address && width && height) {
        for (const auto& hint : recentTargets) {
            if (hint.recorder != recorder || hint.serial > through || hint.address != address || hint.width != width || hint.height != height) continue;
            if (hint.serial > snapshot.targetVaSerial) {
                snapshot.targetVaSerial = hint.serial;
                snapshot.targetVaDoneAtRecord = hint.done ? 1 : 0;
            }
        }
    }
    return snapshot;
}
inline void Submitted(Word recorder, Word serial, bool mesh, unsigned draws, unsigned dispatches, Word program, unsigned x, unsigned y, unsigned z, Word target, unsigned w, unsigned h, unsigned mask) {
    if (!Enabled() || (!mesh && !draws && !dispatches)) return;
    std::lock_guard lock(activityMutex);
    activity.recorder = recorder;
    activity.serial = serial;
    activity.draws += draws;
    if (draws) {
        recentTargets[targetCursor++ % recentTargets.size()] = {recorder, serial, target, w, h};
        activity.targetRecorder = recorder;
        activity.targetSerial = serial;
        activity.target = target;
        activity.targetWidth = w;
        activity.targetHeight = h;
        activity.partialMask = mask;
    }
    activity.dispatches += dispatches;
    if (dispatches) {
        activity.dispatchRecorder = recorder;
        activity.dispatchSerial = serial;
        activity.program = program;
        activity.x = x;
        activity.y = y;
        activity.z = z;
    }
    if (mesh) {
        ++activity.meshes;
        activity.meshRecorder = recorder;
        activity.meshSerial = serial;
        lastMeshSubmitFlip = latestFlip.load();
    }
}
inline void Completed(Word recorder, Word serial, bool mesh) {
    if (!Enabled()) return;
    std::lock_guard lock(activityMutex);
    for (auto& hint : recentTargets) {
        if (hint.recorder == recorder && hint.serial == serial) hint.done = true;
    }
    activity.completedRecorder = recorder;
    activity.completed = serial;
    if (mesh) {
        activity.meshDoneRecorder = recorder;
        activity.meshDone = serial;
        lastMeshDoneFlip = latestFlip.load();
    }
}
inline void Summary() noexcept {
    if (!Enabled()) return;
    const auto a = CurrentActivity();
    Note(Event::Scene, "end lastFlip=%llu meshSubmit=%llu:%llu flipAtSubmit=%llu meshComplete=%llu:%llu flipAtComplete=%llu draws=%llu dispatches=%llu meshBatches=%llu",
         latestFlip.load(), a.meshRecorder, a.meshSerial, lastMeshSubmitFlip.load(), a.meshDoneRecorder, a.meshDone, lastMeshDoneFlip.load(), a.draws, a.dispatches, a.meshes);
}

inline constexpr unsigned GridCount = 5 + 7 * 5;
inline constexpr unsigned SideStride = 256;
inline constexpr unsigned GridBytes = 2 * SideStride;
inline constexpr unsigned MaxFull = 32u << 20;
inline auto Grid(unsigned width, unsigned height, AspectFitRect box, unsigned layer, unsigned offset) {
    std::array<VkBufferImageCopy, GridCount> regions{};
    const auto corners = Locations(width, height, layer, offset);
    std::copy(corners.begin(), corners.end(), regions.begin());
    for (unsigned n = 5; n < GridCount; ++n) {
        auto& point = regions[n];
        point = regions.front();
        point.bufferOffset = offset + 4u * n;
        point.imageOffset.x = box.x + static_cast<int>((2u * ((n - 5) % 7) + 1u) * box.width / 14u);
        point.imageOffset.y = box.y + static_cast<int>((2u * ((n - 5) / 7) + 1u) * box.height / 10u);
    }
    return regions;
}

struct Survey {
    Word nonzero = 0, samples = 0, hash = 0xcbf29ce484222325ull;
    unsigned maximum = 0, minX = ~0u, minY = ~0u, maxX = 0, maxY = 0, white = 0, alphaMin = 255, alphaMax = 0;
    void Add(unsigned x, unsigned y, unsigned pixel, bool ten) noexcept {
        const auto bits = ten ? 10u : 8u;
        const auto mask = (1u << bits) - 1;
        const unsigned r = pixel & mask, g = (pixel >> bits) & mask, b = (pixel >> (bits * 2)) & mask;
        const auto alpha = ten ? (pixel >> 30) * 85u : pixel >> 24;
        alphaMin = std::min(alphaMin, alpha);
        alphaMax = std::max(alphaMax, alpha);
        ++samples;
        hash = (hash ^ pixel) * 0x100000001b3ull;
        if ((r | g | b) == 0) return;
        if (std::min({r, g, b}) * 10u >= 9u * mask) ++white;
        maximum = std::max({maximum, r, g, b});
        ++nonzero;
        minX = std::min(minX, x);
        minY = std::min(minY, y);
        maxX = std::max(maxX, x);
        maxY = std::max(maxY, y);
    }
    int Level() const { return !samples ? -1 : nonzero == 0 ? 0 : white * 4 >= samples * 3 ? 2 : 1; }
    void Print(Word frame, const char* area) const {
        Note(Event::Survey, "stats frame=%llu area=%s samples=%llu nonzeroRGB=%llu max=%u bbox=%d,%d,%d,%d hash=%016llx white=%u alpha=%u:%u", frame, area, samples, nonzero, maximum,
             nonzero ? int(minX) : -1, nonzero ? int(minY) : -1, nonzero ? int(maxX) : -1, nonzero ? int(maxY) : -1, hash, white, alphaMin, alphaMax);
    }
};

struct Selection {
    unsigned triggers = 0;
    bool full = false;
};
struct Selector {
    bool firstBlit = true, firstDraw = true;
    unsigned submits = 3, completions = 3, switches = 4, seconds = 8, rises = 2, falls = 2;
    Word previousKey = 0, tick = 0, observed = 0;
    int level = -1, sourceLevel = -1;
    unsigned rgbEdges = 4, periodicOrRgb = 8;
    Word lastMetadata = 0;
    bool Take(unsigned trigger) {
        if (trigger & (1u | 2u | 4u | 8u | 16u | 64u | 128u)) return true;
        if (!trigger || !periodicOrRgb) return false;
        if (!(trigger & 32u) && (trigger & 0xf00u)) {
            if (!rgbEdges) return false;
            --rgbEdges;
        }
        --periodicOrRgb;
        return true;
    }
    Selection Choose(Word now, bool blit, bool draw, Word key, Activity a) {
        Selection select;
        if (blit && firstBlit) { firstBlit = false; select.triggers |= 1; }
        if (draw && firstDraw) { firstDraw = false; select.triggers |= 2; select.full = true; }
        if (a.meshSerial && submits) { --submits; select.triggers |= 4; }
        if (a.meshDone && completions) {
            select.full |= completions == 3;
            --completions;
            select.triggers |= 8;
        }
        if (previousKey && key != previousKey && switches) { --switches; select.triggers |= 16; }
        previousKey = key;
        if (!tick) tick = now;
        if (seconds && now >= tick + 1000000) { tick = now; --seconds; select.triggers |= 32; }
        return select;
    }
    unsigned Transition(Word frame, int next, int source = -1) {
        if (frame <= observed) return 0;
        observed = frame;
        const auto before = std::exchange(level, next);
        const auto priorSource = std::exchange(sourceLevel, source);
        if (before >= 0 && before != 2 && next == 2 && rises) { --rises; return 64; }
        if (before == 2 && next >= 0 && next != 2 && falls) { --falls; return 128; }
        if (rgbEdges) {
            unsigned edges = 0;
            if (priorSource == 0 && source > 0) edges |= 0x100;
            if (priorSource > 0 && source == 0) edges |= 0x200;
            if (before == 0 && next > 0) edges |= 0x400;
            if (before > 0 && next == 0) edges |= 0x800;
            if (edges) return edges;
        }
        return 0;
    }
};

inline bool ScenePixels() {
    static const bool enabled = [] {
        const auto* value = std::getenv("RX_SCENE_PIXELS");
        return !value || std::strcmp(value, "0") != 0;
    }();
    return enabled;
}

struct SceneProbe {
    bool metadataOnly = false;
    Word frame = 0, time = 0, address = 0, dcc = 0, generation = 0, pixelFormat = 0, version = 0;
    unsigned index = 0, slot = 0, width = 0, height = 0, sourceWidth = 0, sourceHeight = 0, layer = 0, usage = 0, mode = 0;
    int pending = -1, refresh = -1, present = VK_NOT_READY;
    float nits = 0;
    bool ten = false;
    unsigned fullFinal = 0, fullSource = 0;
    const char* pass = "unknown";
    const char* reason = "not-copyable";
    VkFormat source = VK_FORMAT_UNDEFINED, finalImage = VK_FORMAT_UNDEFINED;
    AspectFitRect box{};
    Activity activity{};
    Selection selection{};
    static unsigned Load(std::span<const std::byte> data, std::size_t at) {
        unsigned value;
        std::memcpy(&value, data.data() + at, 4);
        return value;
    }
    void Report(std::span<const std::byte> bytes, Selector& selector, Activity& previous) const noexcept {
        if (!metadataOnly && bytes.size() < GridBytes) return;
        Survey src, finalGrid, contentGrid;
        for (unsigned i = 0; !metadataOnly && i < GridCount; ++i) {
            if (source != VK_FORMAT_UNDEFINED) src.Add(i, 0, Load(bytes, i * 4), ten);
            if (finalImage != VK_FORMAT_UNDEFINED) {
                const auto pixel = Load(bytes, SideStride + i * 4);
                finalGrid.Add(i, 0, pixel, false);
                if (i >= 5) contentGrid.Add(i, 0, pixel, false);
            }
        }
        const auto trigger = selection.triggers | (metadataOnly ? 0u : selector.Transition(frame, contentGrid.Level(), src.Level()));
        const bool periodic = metadataOnly && (frame % 60u == 0u || (time >= selector.lastMetadata && time - selector.lastMetadata >= 10000000u));
        if (!selector.Take(trigger) && !periodic) return;
        if (metadataOnly) selector.lastMetadata = std::max(time, selector.lastMetadata);
        Note(Event::Scene, "scene frame=%llu trigger=%x transition=%s pass=%s recorded_us=%llu slot=%u image=%u present=%d rect=%d,%d,%u,%u recorder=%llu serial=%llu done=%llu:%llu meshSubmit=%llu:%llu meshComplete=%llu:%llu",
             frame, trigger, metadataOnly ? "unobserved" : trigger & 64 ? "to-white" : trigger & 128 ? "from-white" : trigger & 0xf00 ? "grid-rgb" : "none", pass, time, slot, index, present, box.x, box.y, box.width, box.height,
             activity.recorder, activity.serial, activity.completedRecorder, activity.completed, activity.meshRecorder, activity.meshSerial, activity.meshDoneRecorder, activity.meshDone);
        if (metadataOnly) {
            Note(Event::Scene, "source frame=%llu va=%llx gen=%llu format=%d size=%ux%u status=metadata-only finalFormat=%d",
                 frame, address, generation, int(source), sourceWidth, sourceHeight, int(finalImage));
        } else {
            Note(Event::Scene, "source frame=%llu va=%llx dcc=%llx gen=%llu version=%llu format=%d usage=%x layer=%u pixelFormat=%llx mode=%x nits=%.2f pending=%d refresh=%d size=%ux%u status=%s finalFormat=%d gridCenterRaw=%08x:%08x",
                 frame, address, dcc, generation, version, int(source), usage, layer, pixelFormat, mode, double(nits), pending, refresh, sourceWidth, sourceHeight, reason, int(finalImage),
                 src.samples ? Load(bytes, 0) : 0u, finalGrid.samples ? Load(bytes, SideStride) : 0u);
        }
        if (activity.draws >= previous.draws && activity.dispatches >= previous.dispatches && activity.meshes >= previous.meshes) {
            Note(Event::Scene, "work frame=%llu drawDelta=%llu dispatchDelta=%llu meshBatchDelta=%llu prog=%llx xyz=%u,%u,%u target0=%llx dimensions=%ux%u partialMask=%x targetBatch=%llu:%llu dispatchBatch=%llu:%llu blitThrough=%llu:%llu targetVaSerial=%llu targetVaDoneAtRecord=%d", frame,
                 activity.draws - previous.draws, activity.dispatches - previous.dispatches, activity.meshes - previous.meshes, activity.program, activity.x, activity.y, activity.z, activity.target, activity.targetWidth, activity.targetHeight, activity.partialMask,
                 activity.targetRecorder, activity.targetSerial, activity.dispatchRecorder, activity.dispatchSerial, activity.blitRecorder, activity.blitThrough, activity.targetVaSerial, activity.targetVaDoneAtRecord);
            previous = activity;
        }
        if (metadataOnly) return;
        src.Print(frame, "source-grid");
        finalGrid.Print(frame, "final-grid");
        if (fullFinal && bytes.size() >= GridBytes + fullFinal) {
            Survey all, content;
            for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x) {
                const unsigned pixel = Load(bytes, GridBytes + 4u * (y * width + x));
                all.Add(x, y, pixel, false);
                if (x - unsigned(box.x) < box.width && y - unsigned(box.y) < box.height) content.Add(x, y, pixel, false);
            }
            all.Print(frame, "final-full");
            content.Print(frame, "final-content");
        }
        if (fullSource && bytes.size() >= GridBytes + fullFinal + fullSource) {
            Survey sourceAll;
            for (unsigned y = 0; y < sourceHeight; ++y) for (unsigned x = 0; x < sourceWidth; ++x)
                sourceAll.Add(x, y, Load(bytes, GridBytes + fullFinal + 4u * (y * sourceWidth + x)), ten);
            sourceAll.Print(frame, "source-full");
        }
    }
};

}
