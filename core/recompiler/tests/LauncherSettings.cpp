// Host test for LauncherSettings.hpp: the key rules (each sample cites the library line it mirrors), then the model.
// Build and run: ./run_tests.sh (g++ -std=c++20 -O0 -Wall -Wextra -Werror, one target at a time).
#include "LauncherSettings.hpp"

#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

using namespace rx::launcher;

namespace {

int checks = 0;
int failures = 0;
#define CHECK(condition) \
    do { \
        ++checks; \
        if (!(condition)) { \
            ++failures; \
            std::printf("FAIL %d: %s\n", __LINE__, #condition); \
        } \
    } while (false)

struct Sample {
    SettingId id;
    const char* raw;        // as typed (or as read from a store)
    bool ok;
    const char* canonical;  // what the model stores when ok
};

const Sample kValid[]{
    // ANYPS5_LANGUAGE — SystemService.hpp:59-73, ENVIRONMENT.md:872
    {SettingId::Language, "0", true, "0"}, {SettingId::Language, "1", true, "1"}, {SettingId::Language, "30", true, "30"},
    {SettingId::Language, "21", true, "21"}, {SettingId::Language, "auto", true, "auto"}, {SettingId::Language, "AUTO", true, "auto"},
    {SettingId::Language, "Auto", true, "auto"}, {SettingId::Language, "01", true, "1"}, {SettingId::Language, "-0", true, "0"},
    {SettingId::Language, "", true, "1"}, {SettingId::Language, " 11 ", true, "11"},
    // ANYPS5_RUMBLE — PadRumbleIntensity.hpp:47-59, ENVIRONMENT.md:839
    {SettingId::Rumble, "0", true, "0"}, {SettingId::Rumble, "100", true, "100"}, {SettingId::Rumble, "50", true, "50"},
    {SettingId::Rumble, "007", true, "7"}, {SettingId::Rumble, "000", true, "0"}, {SettingId::Rumble, " 60 ", true, "60"},
    // ANYPS5_FPS_LIMIT — FrameLimit.hpp:21-50, ENVIRONMENT.md:134
    {SettingId::FpsLimit, "0", true, "0"}, {SettingId::FpsLimit, "0.000", true, "0"}, {SettingId::FpsLimit, "0.00", true, "0"},
    {SettingId::FpsLimit, "", true, "0"}, {SettingId::FpsLimit, "0.5", true, "0.5"}, {SettingId::FpsLimit, "30", true, "30"},
    {SettingId::FpsLimit, "59.94", true, "59.94"}, {SettingId::FpsLimit, "60.0", true, "60"}, {SettingId::FpsLimit, "060", true, "60"},
    {SettingId::FpsLimit, "1000000", true, "1000000"}, {SettingId::FpsLimit, "1000000.000", true, "1000000"},
    {SettingId::FpsLimit, "1000000.0", true, "1000000"}, {SettingId::FpsLimit, "1.234", true, "1.234"},
    {SettingId::FpsLimit, "59.940", true, "59.94"}, {SettingId::FpsLimit, "1.5", true, "1.5"}, {SettingId::FpsLimit, "120.5", true, "120.5"},
    // ANYPS5_UPSCALE — UpscaleMode.hpp:18-21, ENVIRONMENT.md:150
    {SettingId::Upscale, "", true, ""}, {SettingId::Upscale, "fsr", true, "fsr"},
    // ANYPS5_FSR_SHARPNESS — UpscaleMode.hpp:22-27, DecimalFloat.hpp:80-98, ENVIRONMENT.md:135
    {SettingId::FsrSharpness, "", true, "0.2"}, {SettingId::FsrSharpness, "0", true, "0"}, {SettingId::FsrSharpness, "0.0", true, "0"},
    {SettingId::FsrSharpness, "2", true, "2"}, {SettingId::FsrSharpness, "2.0", true, "2"}, {SettingId::FsrSharpness, "0.5", true, "0.5"},
    {SettingId::FsrSharpness, ".5", true, "0.5"}, {SettingId::FsrSharpness, "1.", true, "1"}, {SettingId::FsrSharpness, "0.20", true, "0.2"},
    {SettingId::FsrSharpness, "00.500", true, "0.5"}, {SettingId::FsrSharpness, "1e0", true, "1e0"}, {SettingId::FsrSharpness, "2e0", true, "2e0"},
    {SettingId::FsrSharpness, "0.5E0", true, "0.5E0"}, {SettingId::FsrSharpness, "1.5e+0", true, "1.5e+0"},
    {SettingId::FsrSharpness, "0.333333", true, "0.333333"}, {SettingId::FsrSharpness, "2.0000001", true, "2.0000001"},
    {SettingId::FsrSharpness, "-0", true, "0"}, {SettingId::FsrSharpness, "0.", true, "0"},
    // ANYPS5_PRESENT_MODE — PresentMode.hpp:14-25, ENVIRONMENT.md:143
    {SettingId::PresentMode, "fifo", true, "fifo"}, {SettingId::PresentMode, "fifo_latest_ready", true, "fifo_latest_ready"},
    {SettingId::PresentMode, "mailbox", true, "mailbox"}, {SettingId::PresentMode, "immediate", true, "immediate"},
    // ANYPS5_ASPECT — AspectFit.cpp:24-29, ENVIRONMENT.md:133
    {SettingId::Aspect, "", true, "keep"}, {SettingId::Aspect, "keep", true, "keep"}, {SettingId::Aspect, "stretch", true, "stretch"},
    // ANYPS5_SHADER_CACHE_DIR — ShaderDiskCache.cpp:70-71, ENVIRONMENT.md:53
    {SettingId::ShaderCacheDir, "", true, ""}, {SettingId::ShaderCacheDir, "/var/mobile/Documents/shader_cache", true, "/var/mobile/Documents/shader_cache"},
    {SettingId::ShaderCacheDir, "relative/dir", true, "relative/dir"}, {SettingId::ShaderCacheDir, "/缓存/目录", true, "/缓存/目录"},
    {SettingId::ShaderCacheDir, "has=equals", true, "has=equals"}, {SettingId::ShaderCacheDir, "with#hash", true, "with#hash"},
    {SettingId::ShaderCacheDir, "  /a/b  ", true, "/a/b"}, {SettingId::ShaderCacheDir, "two  spaces", true, "two  spaces"},
};

const Sample kInvalid[]{
    {SettingId::Language, "31", false, ""}, {SettingId::Language, "-1", false, ""}, {SettingId::Language, "+1", false, ""},
    {SettingId::Language, "1.0", false, ""}, {SettingId::Language, "jp", false, ""}, {SettingId::Language, "aut", false, ""},
    {SettingId::Language, "0x1", false, ""}, {SettingId::Language, "2147483648", false, ""}, {SettingId::Language, "\xE3\x80\x87", false, ""},
    {SettingId::Rumble, "", false, ""}, {SettingId::Rumble, "101", false, ""}, {SettingId::Rumble, "1000", false, ""},
    {SettingId::Rumble, "-1", false, ""}, {SettingId::Rumble, "+5", false, ""}, {SettingId::Rumble, "12.5", false, ""},
    {SettingId::Rumble, "50%", false, ""}, {SettingId::Rumble, "abc", false, ""}, {SettingId::Rumble, "1e2", false, ""},
    {SettingId::Rumble, "1 0", false, ""}, {SettingId::Rumble, "6\xEF\xBC\x96", false, ""},
    {SettingId::FpsLimit, "0.499", false, ""}, {SettingId::FpsLimit, "0.001", false, ""}, {SettingId::FpsLimit, "1000000.001", false, ""},
    {SettingId::FpsLimit, "1000001", false, ""}, {SettingId::FpsLimit, "1.2345", false, ""}, {SettingId::FpsLimit, "30.", false, ""},
    {SettingId::FpsLimit, ".", false, ""}, {SettingId::FpsLimit, "-30", false, ""}, {SettingId::FpsLimit, "+30", false, ""},
    {SettingId::FpsLimit, "1e3", false, ""}, {SettingId::FpsLimit, "30 fps", false, ""}, {SettingId::FpsLimit, "abc", false, ""},
    {SettingId::FpsLimit, "30.0.0", false, ""}, {SettingId::FpsLimit, "0,5", false, ""}, {SettingId::FpsLimit, "99999999999", false, ""},
    {SettingId::Upscale, "FSR", false, ""}, {SettingId::Upscale, "fsr1", false, ""}, {SettingId::Upscale, "bilinear", false, ""},
    {SettingId::Upscale, "1", false, ""}, {SettingId::Upscale, "off", false, ""},
    {SettingId::FsrSharpness, "-0.5", false, ""}, {SettingId::FsrSharpness, "2.1", false, ""}, {SettingId::FsrSharpness, "2.0000005", false, ""},
    {SettingId::FsrSharpness, "abc", false, ""}, {SettingId::FsrSharpness, "nan", false, ""}, {SettingId::FsrSharpness, "inf", false, ""},
    {SettingId::FsrSharpness, "+0.5", false, ""}, {SettingId::FsrSharpness, "0x1", false, ""}, {SettingId::FsrSharpness, "0.5f", false, ""},
    {SettingId::FsrSharpness, "1e", false, ""}, {SettingId::FsrSharpness, "1e+", false, ""}, {SettingId::FsrSharpness, "1e400", false, ""},
    {SettingId::FsrSharpness, "1e-400", false, ""}, {SettingId::FsrSharpness, "1e-50", false, ""}, {SettingId::FsrSharpness, ".", false, ""},
    {SettingId::FsrSharpness, "-", false, ""}, {SettingId::FsrSharpness, "0,5", false, ""}, {SettingId::FsrSharpness, "-1", false, ""},
    {SettingId::PresentMode, "", false, ""}, {SettingId::PresentMode, "FIFO", false, ""}, {SettingId::PresentMode, "Fifo", false, ""},
    {SettingId::PresentMode, "MAILBOX", false, ""}, {SettingId::PresentMode, "latest", false, ""}, {SettingId::PresentMode, "fifo fifo", false, ""},
    {SettingId::PresentMode, "0", false, ""}, {SettingId::PresentMode, "off", false, ""},
    {SettingId::Aspect, "Keep", false, ""}, {SettingId::Aspect, "STRETCH", false, ""}, {SettingId::Aspect, "fill", false, ""},
    {SettingId::Aspect, "16:9", false, ""}, {SettingId::Aspect, "1", false, ""},
    {SettingId::ShaderCacheDir, "a\nb", false, ""}, {SettingId::ShaderCacheDir, "a\tb", false, ""}, {SettingId::ShaderCacheDir, "\x01", false, ""},
    {SettingId::ShaderCacheDir, "\x7F", false, ""},
};

void TestKeyTable() {
    for (std::size_t i = 0; i < kSettingCount; ++i) {
        const KeyInfo& key = detail::kKeys[i];
        CHECK(static_cast<std::size_t>(key.id) == i);
        CHECK(FindSettingByName(key.name) == key.id);
        CHECK(FindSettingByEnv(key.env) == key.id);
        CHECK(!key.name.empty() && !key.label.empty() && !key.hint.empty());
        const Validation def = Validate(key.id, std::string(key.def));
        CHECK(def.ok && def.value == key.def);
        for (const Choice& choice : key.choices) {
            const Validation checked = Validate(key.id, std::string(choice.value));
            CHECK(checked.ok);
            if (!choice.value.empty()) CHECK(checked.value == choice.value);
            CHECK(!choice.label.empty());
        }
        for (const Choice& preset : key.presets) {
            const Validation checked = Validate(key.id, std::string(preset.value));
            CHECK(checked.ok && checked.value == preset.value);
            CHECK(!preset.label.empty());
        }
    }
    // Names, display names and variables are unique: a row can be told from another on the page and in storage.
    for (std::size_t i = 0; i < kSettingCount; ++i) {
        for (std::size_t j = i + 1; j < kSettingCount; ++j) {
            CHECK(detail::kKeys[i].name != detail::kKeys[j].name);
            CHECK(detail::kKeys[i].label != detail::kKeys[j].label);
            CHECK(detail::kKeys[i].env != detail::kKeys[j].env);
        }
        CHECK(Info(static_cast<SettingId>(i)).env != kUiOnly);  // every key here has a variable
    }
    CHECK(FindSettingByName("nope") == std::nullopt);
    CHECK(FindSettingByEnv("") == std::nullopt);
    CHECK(FindSettingByEnv("APS5_EBOOT") == std::nullopt);
    CHECK(!Validate(static_cast<SettingId>(99), "x").ok);
    CHECK(Info(SettingId::Language).label == "游戏语言");
}

void TestSamples() {
    for (const Sample& sample : kValid) {
        const Validation checked = Validate(sample.id, sample.raw);
        CHECK(checked.ok);
        if (checked.ok) {
            CHECK(checked.value == sample.canonical);
            CHECK(checked.error.empty());
        } else {
            std::printf("  (valid sample refused: %s)\n", sample.raw);
        }
    }
    for (const Sample& sample : kInvalid) {
        const Validation checked = Validate(sample.id, sample.raw);
        CHECK(!checked.ok);
        CHECK(!checked.error.empty());
        CHECK(checked.value.empty());
        CHECK(checked.error.find(Info(sample.id).label) != std::string::npos);  // the message names the key
    }
    // Surrounding whitespace is trimmed before the rule sees it (the library itself would refuse it).
    CHECK(Validate(SettingId::Language, "auto ").value == "auto");
    CHECK(Validate(SettingId::Rumble, "\t60\n").value == "60");
    // The library parsers, for the boundaries that matter most:
    CHECK(Validate(SettingId::Rumble, "100").ok && !Validate(SettingId::Rumble, "101").ok);
    CHECK(Validate(SettingId::FpsLimit, "0.5").ok && !Validate(SettingId::FpsLimit, "0.499").ok);
    CHECK(Validate(SettingId::FpsLimit, "1000000").ok && !Validate(SettingId::FpsLimit, "1000000.001").ok);
    CHECK(Validate(SettingId::FsrSharpness, "2").ok && !Validate(SettingId::FsrSharpness, "2.1").ok);
    CHECK(!Validate(SettingId::PresentMode, "").ok && !Validate(SettingId::Rumble, "").ok);  // empty stops the game for these two
    CHECK(Validate(SettingId::Aspect, "").ok && Validate(SettingId::Upscale, "").ok && Validate(SettingId::FpsLimit, "").ok);
    CHECK(Validate(SettingId::Aspect, "keep").value == Validate(SettingId::Aspect, "").value);
    // Length limit of the directory name.
    CHECK(Validate(SettingId::ShaderCacheDir, std::string(4096, 'a')).ok);
    CHECK(!Validate(SettingId::ShaderCacheDir, std::string(4097, 'a')).ok);
}

void TestModel() {
    MemoryStore store;
    Model model(store);
    // 1. No override: every key reads as its default.
    for (std::size_t i = 0; i < kSettingCount; ++i) {
        const SettingId id = static_cast<SettingId>(i);
        CHECK(model.value("CUSA00001", id) == Default(id));
        CHECK(!model.overridden("CUSA00001", id));
    }
    CHECK(model.overrideCount("CUSA00001") == 0);
    CHECK(model.table("CUSA00001").invalid.empty());
    CHECK(store.size("CUSA00001") == 0);
    CHECK(model.environment("CUSA00001", false).empty());
    CHECK(model.environment("CUSA00001", true).size() == kSettingCount);

    // 2. Set and read back every key.
    struct Change { SettingId id; const char* raw; const char* canonical; };
    const Change changes[]{
        {SettingId::Language, "11", "11"}, {SettingId::Rumble, "007", "7"}, {SettingId::FpsLimit, "60.0", "60"},
        {SettingId::Upscale, "fsr", "fsr"}, {SettingId::FsrSharpness, "0.50", "0.5"}, {SettingId::PresentMode, "mailbox", "mailbox"},
        {SettingId::Aspect, "stretch", "stretch"}, {SettingId::ShaderCacheDir, "/tmp/cache", "/tmp/cache"},
    };
    for (const Change& change : changes) {
        const SetResult result = model.set("CUSA00001", change.id, change.raw);
        CHECK(result.ok && result.changed && result.error.empty());
        CHECK(model.value("CUSA00001", change.id) == change.canonical);
        CHECK(model.overridden("CUSA00001", change.id));
    }
    CHECK(model.overrideCount("CUSA00001") == kSettingCount);
    CHECK(store.size("CUSA00001") == kSettingCount);
    const Table table = model.table("CUSA00001");
    CHECK(table.invalid.empty());
    for (const Entry& entry : table.entries) CHECK(entry.overridden && entry.value != Default(entry.id));
    // The same value again changes nothing.
    const SetResult again = model.set("CUSA00001", SettingId::Rumble, "7");
    CHECK(again.ok && !again.changed);
    CHECK(model.overrideCount("CUSA00001") == kSettingCount);
    // A different spelling of the stored value is that same override: nothing to write, still one entry.
    const SetResult respelled = model.set("CUSA00001", SettingId::Rumble, "007");
    CHECK(respelled.ok && !respelled.changed);
    CHECK(store.size("CUSA00001") == kSettingCount);
    CHECK(model.value("CUSA00001", SettingId::Rumble) == "7");

    // 3. The default value removes the override ("与默认不同才存").
    for (std::size_t i = 0; i < kSettingCount; ++i) {
        const SettingId id = static_cast<SettingId>(i);
        const SetResult result = model.set("CUSA00001", id, Info(id).def);
        CHECK(result.ok && result.changed);
        CHECK(!model.overridden("CUSA00001", id));
        CHECK(model.value("CUSA00001", id) == Default(id));
        const SetResult none = model.set("CUSA00001", id, Info(id).def);
        CHECK(none.ok && !none.changed);
    }
    CHECK(model.overrideCount("CUSA00001") == 0);
    CHECK(store.size("CUSA00001") == 0);

    // 4. An invalid value is refused by the write API and leaves the default.
    for (const Sample& sample : kInvalid) {
        const SetResult result = model.set("CUSA00001", sample.id, sample.raw);
        CHECK(!result.ok && !result.changed && !result.error.empty());
        CHECK(!model.overridden("CUSA00001", sample.id));
    }
    CHECK(model.overrideCount("CUSA00001") == 0);
    CHECK(store.size("CUSA00001") == 0);
    CHECK(!model.set("CUSA00001", SettingId::PresentMode, "FIFO").ok);  // the enum case the brief names

    // 5. Reset forgets every override; a second reset has nothing to do.
    for (const Change& change : changes) model.set("CUSA00001", change.id, change.raw);
    CHECK(model.overrideCount("CUSA00001") == kSettingCount);
    CHECK(model.reset("CUSA00001") == kSettingCount);
    for (std::size_t i = 0; i < kSettingCount; ++i) CHECK(model.value("CUSA00001", static_cast<SettingId>(i)) == Default(static_cast<SettingId>(i)));
    CHECK(model.overrideCount("CUSA00001") == 0 && store.size("CUSA00001") == 0);
    CHECK(model.reset("CUSA00001") == 0);
    // A stored value that is not valid any more counts as stored: reset removes it too.
    store.put("CUSA00001", "present_mode", "FIFO");
    CHECK(model.reset("CUSA00001") == 1 && store.size("CUSA00001") == 0);

    // 6. Two games do not affect each other.
    CHECK(model.set("CUSA00001", SettingId::Language, "11").ok);
    CHECK(model.set("CUSA00002", SettingId::Language, "0").ok);
    CHECK(model.value("CUSA00001", SettingId::Language) == "11");
    CHECK(model.value("CUSA00002", SettingId::Language) == "0");
    CHECK(model.set("CUSA00002", SettingId::Rumble, "30").ok);
    CHECK(model.overrideCount("CUSA00001") == 1 && model.overrideCount("CUSA00002") == 2);
    CHECK(model.reset("CUSA00002") == 2);
    CHECK(model.overrideCount("CUSA00001") == 1 && model.value("CUSA00001", SettingId::Language) == "11");
    // No title id: a game of its own, as DisplayKey does in Player.mm.
    CHECK(model.overrideCount("") == 0);

    // 7. A stored value that no longer validates is reported, and the default applies.
    store.put("CUSA00003", "rumble", "250");
    store.put("CUSA00003", "upscale", "fsr");
    const Table broken = model.table("CUSA00003");
    CHECK(broken.invalid.size() == 1 && broken.invalid[0].id == SettingId::Rumble && broken.invalid[0].stored == "250");
    CHECK(model.value("CUSA00003", SettingId::Rumble) == "100" && !model.overridden("CUSA00003", SettingId::Rumble));
    CHECK(model.overrideCount("CUSA00003") == 1);
    const std::vector<EnvEntry> only = model.environment("CUSA00003", false);
    CHECK(only.size() == 1 && only[0].name == "ANYPS5_UPSCALE" && only[0].value == "fsr");
    const std::vector<EnvEntry> full = model.environment("CUSA00003", true);
    CHECK(full.size() == kSettingCount);
    for (const EnvEntry& entry : full) CHECK(entry.name != "ANYPS5_RUMBLE" || entry.value == "100");
    CHECK(model.reset("CUSA00003") == 2);

    // 8. The environment list: every variable of the table, defaults included, an empty value meaning "unset".
    model.set("CUSA00004", SettingId::FpsLimit, "30");
    const std::vector<EnvEntry> list = model.environment("CUSA00004", true);
    CHECK(list.size() == kSettingCount);
    for (std::size_t i = 0; i < kSettingCount; ++i) {
        CHECK(list[i].name == Info(static_cast<SettingId>(i)).env);
        CHECK(list[i].value == model.value("CUSA00004", static_cast<SettingId>(i)));
    }
    CHECK(list[3].name == "ANYPS5_UPSCALE" && list[3].value.empty());
    CHECK(list[2].name == "ANYPS5_FPS_LIMIT" && list[2].value == "30");

    // 9. The model outlives nothing: a new Model over the same store reads the same table.
    MemoryStore fresh;
    Model writer(fresh);
    writer.set("A", SettingId::Aspect, "stretch");
    Model reader(fresh);
    CHECK(reader.value("A", SettingId::Aspect) == "stretch" && reader.overrideCount("A") == 1);
}

void TestTextBlob() {
    // Round trip: encode → decode → same map; decode → encode → same text.
    OverrideMap values{{"aspect", "stretch"}, {"language", "11"}, {"shader_cache_dir", "/缓存/a%20b=c#d"}, {"upscale", ""}, {"zz_unknown", "kept"}};
    const std::string text = EncodeOverrides(values);
    const Decoded decoded = DecodeOverrides(text);
    CHECK(decoded.problems.empty());
    CHECK(decoded.values == values);
    CHECK(EncodeOverrides(decoded.values) == text);
    for (const char c : text) CHECK((c >= 0x20 && c < 0x7F) || c == '\n');  // printable ASCII: safe as an NSUserDefaults string
    CHECK(DecodeOverrides("").values.empty());
    CHECK(DecodeOverrides("\n\n").values.empty() && DecodeOverrides("\n\n").problems.empty());
    CHECK(EncodeOverrides({}).empty());
    // CRLF, a final line without a newline, spaces, and a percent-escape.
    const Decoded crlf = DecodeOverrides("aspect = stretch\r\n  rumble=7\r\nfps_limit=59.94");
    CHECK(crlf.problems.empty() && crlf.values.size() == 3);
    CHECK(crlf.values.at("rumble") == "7" && crlf.values.at("fps_limit") == "59.94" && crlf.values.at("aspect") == "stretch");
    CHECK(DecodeOverrides("a=%20").values.at("a") == " ");  // a space written by the codec is kept
    // Problems are counted and named, and the good lines still decode.
    const Decoded bad = DecodeOverrides("no equal sign\n=present\n1abc=1\na=%ZZ\nb=%\nok=1");
    CHECK(bad.problems.size() == 5 && bad.values.size() == 1 && bad.values.at("ok") == "1");
    CHECK(bad.problems[0].rfind("第 1 行", 0) == 0);
    CHECK(EncodeOverrides({{"1bad", "x"}, {"ok", "1"}}) == "ok=1\n");  // an unencodable name is dropped
    // TextBlobStore: the same table through the text codec as through MemoryStore, and it survives a new object.
    MemoryStore memory;
    TextBlobStore blobs;
    Model a(memory);
    Model b(blobs);
    const std::pair<SettingId, const char*> changes[]{
        {SettingId::Language, "11"}, {SettingId::Rumble, "7"}, {SettingId::FpsLimit, "59.94"}, {SettingId::Upscale, "fsr"},
        {SettingId::FsrSharpness, "1.5"}, {SettingId::PresentMode, "immediate"}, {SettingId::Aspect, "stretch"},
        {SettingId::ShaderCacheDir, "/Users/x/缓存"},
    };
    for (const auto& [id, raw] : changes) {
        CHECK(a.set("G", id, raw).ok == b.set("G", id, raw).ok);
    }
    const Table left = a.table("G");
    const Table right = b.table("G");
    CHECK(left.overrideCount == kSettingCount && right.overrideCount == kSettingCount && right.invalid.empty());
    for (std::size_t i = 0; i < kSettingCount; ++i) CHECK(left.entries[i].value == right.entries[i].value);
    // The blob goes out and comes back through the upper layer (one string), into a fresh store.
    const std::string blob = *blobs.blob("G");
    TextBlobStore restored;
    restored.setBlob("G", blob);
    Model c(restored);
    CHECK(c.table("G").overrideCount == kSettingCount);
    for (std::size_t i = 0; i < kSettingCount; ++i) CHECK(c.value("G", static_cast<SettingId>(i)) == right.entries[i].value);
    // Removing one override keeps the others and the unknown name; reset removes the blob.
    CHECK(b.set("G", SettingId::Rumble, "100").ok);
    CHECK(b.overrideCount("G") == kSettingCount - 1);
    restored.setBlob("H", "zz_unknown=kept\nrumble=7\n");
    Model d(restored);
    CHECK(d.set("H", SettingId::Aspect, "stretch").ok);
    CHECK(DecodeOverrides(*restored.blob("H")).values.at("zz_unknown") == "kept");
    CHECK(DecodeOverrides(*restored.blob("H")).values.at("rumble") == "7");
    CHECK(d.reset("H") == 2 && !restored.blob("H") && restored.gameCount() == 1);  // rumble and aspect: the unknown name is not counted
    // A blob holding a value the rule refuses is reported like a MemoryStore one.
    restored.setBlob("I", "present_mode=FIFO\n");
    CHECK(d.table("I").invalid.size() == 1 && d.value("I", SettingId::PresentMode) == "fifo");
}

}  // namespace

int main() {
    TestKeyTable();
    TestSamples();
    TestModel();
    TestTextBlob();
    std::printf("LauncherSettings: checks=%d failures=%d (valid samples=%zu, invalid samples=%zu, keys=%zu)\n", checks, failures,
        std::size(kValid), std::size(kInvalid), kSettingCount);
    return failures == 0 ? 0 : 1;
}
