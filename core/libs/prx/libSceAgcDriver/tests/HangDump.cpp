#include "prx/libSceAgcDriver/Graphics/include/HangDump.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <string_view>

namespace {

int failures = 0;

void Require(bool condition, const std::string& what) {
    if (condition) return;
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", what.c_str());
}

std::filesystem::path scratch;

std::filesystem::path ScratchDirectory() {
    const auto base = std::filesystem::temp_directory_path() / ("agc-hang-dump-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code error;
    if (!std::filesystem::create_directory(base, error)) throw std::runtime_error("could not create private scratch directory");
    return base;
}

std::string ReadAll(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

std::string Logged() {
    std::FILE* file = std::tmpfile();
    Require(file != nullptr, "the test could open a temporary file");
    if (file == nullptr) return {};
    ::AgcDriver::HangDump::WriteRecent(file);
    std::fflush(file);
    std::rewind(file);
    std::string text;
    char buffer[4096];
    while (const std::size_t size = std::fread(buffer, 1, sizeof(buffer), file)) text.append(buffer, size);
    std::fclose(file);
    return text;
}

bool HasLine(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

void ShaCase() {
    Require(::AgcDriver::HangDump::Sha256Hex(std::span<const std::uint8_t>{}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 of the empty input");
    const std::uint8_t abc[] = {'a', 'b', 'c'};
    Require(::AgcDriver::HangDump::Sha256Hex(std::span<const std::uint8_t>(abc, 3)) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 of abc");
    const std::string million(1'000'000, 'a');
    Require(::AgcDriver::HangDump::Sha256Hex(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(million.data()), million.size())) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "sha256 of a million a's (many blocks)");
    const std::uint32_t words[] = {0x636261u};
    Require(::AgcDriver::HangDump::Sha256Hex(std::span<const std::uint32_t>(words, 1)) == "dc1114cd074914bd872cc1f9a23ec910ea2203bc79779ab2e17da25782a624fc", "sha256 of one word as four bytes");
}

void RootCase() {
    Require(::getenv("APS5_HANG_DUMP_DIR") == nullptr, "the root case starts without APS5_HANG_DUMP_DIR");
    Require(::AgcDriver::HangDump::RootDirectory({}).empty(), "no cache directory names no root");
    Require(::AgcDriver::HangDump::RootDirectory("/data/Documents/RecompileX/ShaderCache/PPSA23372") == std::filesystem::path("/data/Documents/RecompileX/PPSA23372"), "the game directory beside the ShaderCache directory");
    Require(::AgcDriver::HangDump::RootDirectory("/ShaderCache").empty(), "a cache directory without a game component names no root");
}

void OverrideCase() {
    Require(::AgcDriver::HangDump::RootDirectory("/data/Documents/RecompileX/ShaderCache/PPSA23372") == std::filesystem::path("/tmp/hang-here"), "APS5_HANG_DUMP_DIR replaces the derived directory");
}

namespace E = AgcDriver::DispatchEvidence;
namespace R = AgcDriver::SubmitRing;
struct Entry { unsigned constantID, offset, size; };
struct Info { unsigned mapEntryCount; const Entry* pMapEntries; unsigned dataSize; const void* pData; };

E::Pipeline Build(E::Words changed = {}, unsigned value = 37) {
    const Entry entry{9, 4, 4};
    const unsigned data[]{999, value};
    const Info info{1, &entry, sizeof(data), data};
    return E::Built(0x1122, 0x3344, 5, 6, changed, 0x8000, &info);
}

void WriteCase() {
    R::ResetForTest();
    scratch = ScratchDirectory();
    AgcDriver::HangDump::SetCacheDirectoryProvider([] { return scratch / "RecompileX" / "ShaderCache" / "Game"; });
    const auto id = R::ComposeId(2, 9);
    const auto previous = R::Record(R::Tag::Resource, 1, "resource");
    R::MarkDone(previous, R::How::Fence);
    std::uint64_t generation = 0;
    {
        unsigned words[]{0x07230203, 1, 10}, transformed[]{0x07230203, 1, 20}, guest[]{1234};
        const auto one = Build(), two = Build(transformed, 43);
        generation = one.generation;
        Require(generation && two.generation == generation + 1, "distinct generations");
        E::Source input(words, 0x1000, 0x987, guest);
        R::Dispatch d{8, 8, 2, 0x1000, 0x500, false};
        d.evidence = E::Bind(one, words, d.program, 4, 40, 5, 6, words);
        d.evidence.ordinal = 1;
        const auto seq = R::RecordBatch(id, {&d, 1}, 1, "done");
        R::NoteResult(seq, 0);
        R::MarkDone(seq, R::How::Timeline);
        auto again = E::Bind(one, words, d.program, 4, 40, 5, 6, words);
        Require(again.pipeline.module && again.pipeline.module == d.evidence.pipeline.module && again.code == d.evidence.code, "recipe reuse shares immutable bytes");
        guest[0] = 9876;
        R::Dispatch pair[]{d, {24, 1, 1, 0x1000, 0x500, true}};
        pair[1].evidence = E::Bind(two, words, d.program, 7, 70, 5, 6, words);
        pair[1].evidence.ordinal = 2;
        pair[1].evidence.argument = 0x123;
        const auto failed = R::RecordBatch(id + 1, pair, 2, "failed");
        R::NoteResult(failed, -4);
        R::NoteLost();
        words[2] = transformed[2] = guest[0] = 0;
    }
    Require(R::Record(R::Tag::Resource, 2, "late") == 0, "late traffic cannot replace loss evidence");
    const auto log = Logged();
    Require(HasLine(log, "4 file(s), 32 bytes"), "one pair of files per generation: " + log);
    const auto root = scratch / "RecompileX" / "Game" / "gpu-hang";
    std::error_code ec;
    std::filesystem::path directory;
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) directory = entry.path();
    Require(!directory.empty(), "one directory in the game data root");
    if (directory.empty()) return;
    const auto manifest = ReadAll(directory / "manifest.txt");
    Require(HasLine(manifest, "seq=3 batch=2:10") && HasLine(manifest, "result=-4 returned=1 done=0") && HasLine(manifest, "seq=2 batch=2:9") && HasLine(manifest, "result=0 returned=1 done=1"), "failed and retired batches");
    Require(HasLine(manifest, "ordinal=2") && HasLine(manifest, "args=0x123 prog=0x1000 pipe=0x500 key=0000000000000987 variant=0000000000000007 specialization=0000000000000046 module=00000000000011220000000000003344"), "actual binding");
    for (unsigned i = 0; i < 2; ++i) {
        const auto prefix = std::to_string(i + 1) + "-g" + std::to_string(generation + i);
        const unsigned spv[]{0x07230203, 1, (i ? 20u : 10u) ^ 0x8000};
        const unsigned code = i ? 9876 : 1234;
        Require(ReadAll(directory / (prefix + ".spv")) == std::string(reinterpret_cast<const char*>(spv), sizeof(spv)), "actual keyed module bytes");
        Require(ReadAll(directory / (prefix + ".guest.bin")) == std::string(reinterpret_cast<const char*>(&code), sizeof(code)), "guest bytes");
        Require(HasLine(manifest, prefix + ".spv 12 " + AgcDriver::HangDump::Sha256Hex(std::span(spv))), "manifest digest");
        Require(HasLine(manifest, "prefix=" + prefix + " specs=1 9:" + (i ? "43" : "37")), "final specialization");
    }
    AgcDriver::HangDump::SetCacheDirectoryProvider(nullptr);
}

void BoundsCase() {
    R::ResetForTest();
    auto p = Build();
    const unsigned words[]{1, 2, 3};
    E::Source outer(words, 17, 18, words);
    const auto bind = [&] { return E::Bind(p, words, 17, 10, 11, 5, 6, words); };
    {
        E::Source unrelated(&p, 17, 19, words);
        Require(!bind().code, "do not attribute another shader's guest code");
    }
    Require(bind().code && bind().key == 18, "nested source restored");
    Require(!E::Bind(p, words, 17, 1, 2, 3, 4, words).pipeline.module, "mismatched source rejected");
    Require(!E::Bind(p, words, 17, 1, 2, 5, 6, {}).pipeline.module, "no fabricated bytes");
    {
        std::lock_guard held(R::Get().mutex);
        std::lock_guard busy(E::recent[p.generation % E::recent.size()].mutex);
        std::thread reader([&] {
            Require(HasLine(Logged(), "ring busy"), "ring busy is not eviction");
            const auto missed = bind();
            Require(!missed.pipeline.module && std::string_view(missed.status) == "busy", "no wait for capture hint");
        });
        reader.join();
    }
    std::weak_ptr<const E::Blob> weak;
    {
        R::Dispatch batch[5]{};
        batch[0].evidence = bind();
        weak = batch[0].evidence.pipeline.module;
        R::RecordBatch(1, batch, 5, "overflow");
    }
    Require(!weak.expired() && R::Get().entries[0].dispatchTotal == 5 && R::Get().entries[0].dispatchCount == R::DispatchSlots, "ring pins retained slots, counts truncation");
    for (unsigned i = 0; i < R::Capacity; ++i) R::Record(R::Tag::Resource, i, "wrap");
    Require(weak.expired() && !E::translated.used && !E::guest.used, "non-compute overwrite retires both copies");
    std::vector<unsigned> huge(E::MaxShader / 4 + 1, 7);
    auto tooLarge = Build(huge);
    Require(tooLarge.changed && !tooLarge.module && !E::Bind(tooLarge, words, 17, 1, 2, 5, 6, words).pipeline.module, "never substitute untranslated bytes");
    Require(!E::Save(E::translated, huge, E::MaxShader) && !E::Save(E::guest, huge, E::MaxGuest), "per-blob cap");
    huge.pop_back();
    std::vector<E::Copy> held;
    for (unsigned i = 0; i < 10; ++i) {
        auto copy = E::Save(E::translated, huge, E::MaxShader);
        if (copy) held.push_back(copy);
    }
    Require(!held.empty() && held.size() * E::MaxShader <= E::translated.limit && E::translated.used <= E::translated.limit && !E::Save(E::translated, huge, E::MaxShader), "aggregate cap");
    held.clear();
    Require(!E::translated.used, "all charges released");
    R::ResetForTest();
    scratch = ScratchDirectory();
    AgcDriver::HangDump::SetCacheDirectoryProvider([] { return scratch / "ShaderCache" / "Game"; });
    for (unsigned i = 0; i < 17; ++i) {
        R::Dispatch d{1, 2, 3, 42, 9, false};
        d.evidence = E::Bind(Build(), words, 42, i, 0, 5, 6, words);
        R::RecordBatch(i, {&d, 1}, 1, "cap");
    }
    R::Dispatch missing{};
    missing.evidence = E::Bind(tooLarge, words, 42, 99, 0, 5, 6, words);
    R::RecordBatch(99, {&missing, 1}, 1, "missing");
    R::NoteLost();
    Require(HasLine(Logged(), "16 file(s), 192 bytes"), "missing body does not consume a file slot");
    std::string manifest;
    for (const auto& item : std::filesystem::recursive_directory_iterator(scratch)) {
        if (item.path().filename() == "manifest.txt") manifest = ReadAll(item.path());
    }
    Require(HasLine(manifest, "seq=1 batch=0:0") && HasLine(manifest, "prefix=limit") && HasLine(manifest, "spv=limit-or-allocation guest=unavailable prefix=none"), "metadata survives both limits");
    AgcDriver::HangDump::SetCacheDirectoryProvider(nullptr);
}

void NoneCase() {
    ::AgcDriver::SubmitRing::ResetForTest();
    ::AgcDriver::HangDump::SetCacheDirectoryProvider(nullptr);
    std::string log = Logged();
    Require(HasLine(log, "the submit ring names no recent compute dispatch"), "no dispatches: " + log);
    const ::AgcDriver::SubmitRing::Dispatch dispatches[1] = {{1, 1, 1, 0x15b322300, 0x61b918500, false}};
    const auto batch = ::AgcDriver::SubmitRing::Record(::AgcDriver::SubmitRing::Tag::Recorder, ::AgcDriver::SubmitRing::ComposeId(1, 1), "batch=1:1 disp=1");
    ::AgcDriver::SubmitRing::NoteDispatches(batch, dispatches);
    log = Logged();
    Require(HasLine(log, "seq=1 batch=1:1") && HasLine(log, "prefix=no-directory"), "metadata without writable storage");
    Require(HasLine(log, "[gpu] hang-dump skipped: no game data directory (set APS5_HANG_DUMP_DIR)"), "a dispatch without a known directory is reported, not written: " + log);
    ::AgcDriver::HangDump::SetCacheDirectoryProvider([]() -> std::filesystem::path { return std::filesystem::path("/proc/nonexistent-game-dir/ShaderCache/Game"); });
    log = Logged();
    Require(HasLine(log, "[gpu] hang-dump skipped: cannot create "), "a directory that cannot be created is reported: " + log);
    ::AgcDriver::HangDump::SetCacheDirectoryProvider(nullptr);
}

void OffCase() {
    Require(!Build().generation && !E::constants.used, "disabled capture allocates no bytes");
    ::AgcDriver::SubmitRing::ResetForTest();
    scratch = ScratchDirectory();
    ::AgcDriver::HangDump::SetCacheDirectoryProvider([]() -> std::filesystem::path { return scratch / "RecompileX" / "ShaderCache" / "PPSA23372"; });
    const ::AgcDriver::SubmitRing::Dispatch dispatches[1] = {{1, 1, 1, 0x15b322300, 0x61b918500, false}};
    ::AgcDriver::SubmitRing::NoteDispatches(::AgcDriver::SubmitRing::Record(::AgcDriver::SubmitRing::Tag::Recorder, ::AgcDriver::SubmitRing::ComposeId(1, 1), "batch=1:1 disp=1"), dispatches);
    const std::string log = Logged();
    Require(log.empty(), "a switched-off dump writes no line: " + log);
    Require(!std::filesystem::exists(scratch / "RecompileX"), "a switched-off dump writes no file");
    ::AgcDriver::HangDump::SetCacheDirectoryProvider(nullptr);
}

}

int main(int argc, char** argv) {
    const std::string_view choice = argc > 1 ? argv[1] : "sha";
    if (choice == "sha") {
        ShaCase();
    } else if (choice == "root") {
        RootCase();
    } else if (choice == "override") {
        OverrideCase();
    } else if (choice == "write") {
        WriteCase();
    } else if (choice == "bounds") {
        BoundsCase();
    } else if (choice == "none") {
        NoneCase();
    } else if (choice == "off") {
#if defined(_WIN32)
        _putenv_s("APS5_NO_HANG_DUMP", "1");
#else
        ::setenv("APS5_NO_HANG_DUMP", "1", 1);
#endif
        OffCase();
    } else {
        std::fprintf(stderr, "usage: %s [sha|root|override|write|bounds|none|off] [--keep]\n", argv[0]);
        return 2;
    }
    std::error_code error;
    if (!scratch.empty() && !(argc == 3 && std::string_view(argv[2]) == "--keep")) std::filesystem::remove_all(scratch, error);
    if (failures != 0) {
        std::fprintf(stderr, "RESULT FAIL hang-dump case=%.*s failures=%d\n", static_cast<int>(choice.size()), choice.data(), failures);
        return 1;
    }
    std::printf("RESULT PASS hang-dump case=%.*s\n", static_cast<int>(choice.size()), choice.data());
    return 0;
}
