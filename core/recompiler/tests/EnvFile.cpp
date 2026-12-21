// Host test for EnvFile.hpp: the syntax, the known-key value rules, the reports and the lists.
// Build and run: ./run_tests.sh (g++ -std=c++20 -O0 -Wall -Wextra -Werror, one target at a time).
#include "EnvFile.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace rx::launcher;
namespace env = rx::launcher::envfile;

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

env::SettingsKeys keys;

bool Contains(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

// A validator that knows one variable, for the policy tests: NAME=ok is fine, anything else is refused.
class OneKey final : public env::KeyValidator {
public:
    bool knows(std::string_view name) const override { return name == "KNOWN"; }
    bool check(std::string_view, std::string_view value, std::string& error) const override {
        if (value == "ok") return true;
        error = "已知键：只接受 ok";
        return false;
    }
};

void TestEmptyAndComments() {
    const env::Result empty = env::Parse("", keys);
    CHECK(empty.lines == 0 && empty.pairs.empty() && empty.invalid.empty() && empty.warnings.empty() && empty.ok());
    CHECK(env::FormatReport(empty).empty());
    CHECK(env::SetenvList(empty).empty());

    const env::Result comments = env::Parse("# comment\n; comment\n   \n\t\n  # indented\n\t; tabbed\n\n", keys);
    CHECK(comments.lines == 7 && comments.pairs.empty() && comments.ok());
    CHECK(comments.invalid.empty() && comments.warnings.empty());
    CHECK(env::FormatReport(comments).empty());

    const env::Result spaces = env::Parse("   ", keys);
    CHECK(spaces.lines == 1 && spaces.ok() && spaces.pairs.empty());
}

void TestLineEndings() {
    const env::Result lf = env::Parse("KNOWN=ok\nKNOWN2=ok", keys);  // no final newline
    CHECK(lf.lines == 2 && lf.pairs.size() == 2 && lf.pairs[1].line == 2 && lf.ok());
    const env::Result crlf = env::Parse("KNOWN=ok\r\nKNOWN2=ok\r\n", keys);
    CHECK(crlf.lines == 2 && crlf.pairs.size() == 2 && crlf.pairs[0].value == "ok" && crlf.ok());
    const env::Result cr = env::Parse("KNOWN=ok\rKNOWN2=ok\r", keys);
    CHECK(cr.lines == 2 && cr.pairs.size() == 2 && cr.pairs[1].value == "ok");
    const env::Result bom = env::Parse("\xEF\xBB\xBF" "ANYPS5_RUMBLE=50\n", keys);
    CHECK(bom.lines == 1 && bom.pairs.size() == 1 && bom.pairs[0].name == "ANYPS5_RUMBLE" && bom.ok());
    // A BOM that is not at the very start is part of a name, and that name is refused.
    const env::Result bomMiddle = env::Parse("KNOWN=ok\n\xEF\xBB\xBF" "KNOWN2=ok\n", keys);
    CHECK(bomMiddle.lines == 2 && bomMiddle.pairs.size() == 1 && bomMiddle.invalid.size() == 1 && bomMiddle.invalid[0].line == 2);
    // Trailing whitespace and tabs around both sides.
    const env::Result trim = env::Parse("  ANYPS5_RUMBLE \t=\t 50 \t \n\t export   SDL_HINT=x\r\n", keys);
    CHECK(trim.pairs.size() == 2 && trim.invalid.empty());
    CHECK(trim.pairs[0].name == "ANYPS5_RUMBLE" && trim.pairs[0].value == "50");
    CHECK(trim.pairs[1].name == "SDL_HINT" && trim.pairs[1].value == "x" && trim.warnings.size() == 1);
}

void TestQuotes() {
    struct Case { const char* text; const char* value; };
    const Case paired[]{{"A=\"x y\"", "x y"}, {"A='x y'", "x y"}, {"A=\"\"", ""}, {"A=''", ""}, {"A=\"a=b\"", "a=b"},
        {"A=\"a # b\"", "a # b"}, {"A='a ; b'", "a ; b"}, {"A=\"it's\"", "it's"}, {"A='say \"hi\"'", "say \"hi\""},
        {"  A = \"b\"   ", "b"}, {"A=\"\"", ""}, {"A=\"a=b=c\"", "a=b=c"}, {"A='  '", "  "}};
    for (const Case& item : paired) {
        const env::Result parsed = env::Parse(item.text, keys);
        CHECK(parsed.ok() && parsed.pairs.size() == 1);
        if (parsed.pairs.size() == 1) CHECK(parsed.pairs[0].value == item.value);
    }
    const char* unpaired[]{"A=\"abc", "A='abc", "A='abc\"", "A=\"abc\" x", "A=\"abc\"def", "A=\"\"\""};
    for (const char* text : unpaired) {
        const env::Result parsed = env::Parse(text, keys);
        CHECK(!parsed.ok() && parsed.pairs.empty() && parsed.invalid.size() == 1);
        CHECK(Contains(parsed.invalid[0].reason, "引号"));
    }
    // A quote in the middle of a value is literal.
    const env::Result middle = env::Parse("A=a\"b", keys);
    CHECK(middle.pairs.size() == 1 && middle.pairs[0].value == "a\"b");
    // An empty value is valid text; whether the key takes it is the key's rule.
    CHECK(env::Parse("A=", keys).pairs[0].value.empty());
    CHECK(env::Parse("A=\"\"", keys).pairs[0].value.empty());
}

void TestMalformed() {
    const env::Result noEq = env::Parse("ANYPS5_RUMBLE\n", keys);
    CHECK(!noEq.ok() && noEq.pairs.empty() && Contains(noEq.invalid[0].reason, "缺少 ="));
    const env::Result noName = env::Parse("=\n=value\n   =x", keys);
    CHECK(noName.lines == 3 && noName.invalid.size() == 3 && noName.pairs.empty());
    for (const env::Problem& problem : noName.invalid) CHECK(Contains(problem.reason, "缺少变量名"));
    const env::Result badName = env::Parse("1ABC=x\nMY KEY=x\nA-B=x\n中文=x\nA.B=x", keys);
    CHECK(badName.lines == 5 && badName.invalid.size() == 5 && badName.pairs.empty());
    // The good lines around a bad one still apply, and the report names the line and shows it as written.
    const env::Result mixed = env::Parse("ANYPS5_RUMBLE=50\nbroken\nANYPS5_ASPECT=stretch\n", keys);
    CHECK(mixed.lines == 3 && mixed.pairs.size() == 2 && mixed.invalid.size() == 1 && mixed.invalid[0].line == 2);
    const std::string report = env::FormatReport(mixed);
    CHECK(Contains(report, "共 3 行") && Contains(report, "2 项生效") && Contains(report, "1 行无效") && Contains(report, "0 条警告"));
    CHECK(Contains(report, "第 2 行：broken"));
    const env::Result nul = env::Parse(std::string("A=1\0B=2", 7), keys);
    CHECK(nul.lines == 1 && nul.invalid.size() == 1 && Contains(nul.invalid[0].reason, "NUL"));
    const env::Result control = env::Parse(std::string("A=1\x01"), keys);
    CHECK(control.invalid.size() == 1 && Contains(control.invalid[0].reason, "控制字符"));
    // A tab inside an unquoted value is allowed by the syntax; the key's rule decides.
    CHECK(env::Parse("A=a\tb", keys).pairs.size() == 1);
    // Long lines: 4096 bytes pass, 4097 are refused; an input over 1 MiB is not read at all.
    const std::string longValue(4096 - std::string("SOME_LONG_NAME=").size(), 'a');
    const env::Result fits = env::Parse("SOME_LONG_NAME=" + longValue, keys);
    CHECK(fits.pairs.size() == 1 && fits.pairs[0].value.size() == longValue.size());
    const env::Result tooLong = env::Parse("SOME_LONG_NAME=" + longValue + "a", keys);
    CHECK(tooLong.pairs.empty() && tooLong.invalid.size() == 1 && Contains(tooLong.invalid[0].reason, "行太长"));
    const env::Result huge = env::Parse(std::string(1024 * 1024 + 1, 'a'), keys);
    CHECK(huge.lines == 0 && huge.pairs.empty() && huge.invalid.size() == 1 && Contains(huge.invalid[0].reason, "1 MiB"));
    env::Options small;
    small.maxLineBytes = 12;
    CHECK(env::Parse("A=1234567890", keys, small).pairs.size() == 1);  // 12 bytes: the limit itself passes
    CHECK(env::Parse("A=12345678901", keys, small).invalid.size() == 1);  // 13 bytes
}

void TestExportAndEquals() {
    const env::Result exported = env::Parse("export ANYPS5_RUMBLE=50\nexport\tANYPS5_ASPECT=stretch\nexportA=1\nexport=2\n", keys);
    CHECK(exported.lines == 4 && exported.ok() && exported.pairs.size() == 4);
    CHECK(exported.pairs[0].name == "ANYPS5_RUMBLE" && exported.pairs[0].value == "50");
    CHECK(exported.pairs[1].name == "ANYPS5_ASPECT");
    CHECK(exported.pairs[2].name == "exportA" && exported.pairs[3].name == "export");
    CHECK(exported.warnings.size() == 2);  // exportA and export are names the table does not know
    // `=` in a value: the first one separates.
    const env::Result equals = env::Parse("ANYPS5_SHADER_CACHE_DIR=/a=b=c\n", keys);
    CHECK(equals.ok() && equals.pairs[0].value == "/a=b=c");
    // No end-of-line comments: the value is what is after `=`, and a key that refuses it says so.
    const env::Result inlineComment = env::Parse("ANYPS5_RUMBLE=50 # half\n", keys);
    CHECK(!inlineComment.ok() && Contains(inlineComment.invalid[0].reason, "震动强度"));
    const env::Result pass = env::Parse("SOME_VAR=1 # kept\n", keys);
    CHECK(pass.pairs[0].value == "1 # kept" && pass.warnings.size() == 1);
}

void TestDuplicates() {
    // The later line wins; a warning names both lines.
    const env::Result twice = env::Parse("ANYPS5_RUMBLE=50\nANYPS5_ASPECT=stretch\nANYPS5_RUMBLE=70\n", keys);
    CHECK(twice.lines == 3 && twice.pairs.size() == 2 && twice.ok());
    CHECK(twice.pairs[0].name == "ANYPS5_RUMBLE" && twice.pairs[0].value == "70" && twice.pairs[0].line == 3);
    CHECK(twice.pairs[1].name == "ANYPS5_ASPECT" && twice.pairs[1].line == 2);
    CHECK(twice.warnings.size() == 1 && Contains(twice.warnings[0].reason, "第 1 行") && twice.warnings[0].line == 3);
    // A refused later line does not replace the earlier good one.
    const env::Result goodThenBad = env::Parse("ANYPS5_RUMBLE=50\nANYPS5_RUMBLE=500\n", keys);
    CHECK(goodThenBad.pairs.size() == 1 && goodThenBad.pairs[0].value == "50" && goodThenBad.invalid.size() == 1);
    // A bad earlier line and a good later one: the good one applies.
    const env::Result badThenGood = env::Parse("ANYPS5_RUMBLE=500\nANYPS5_RUMBLE=50\n", keys);
    CHECK(badThenGood.pairs.size() == 1 && badThenGood.pairs[0].value == "50" && badThenGood.invalid.size() == 1 && badThenGood.warnings.empty());
    // Three times: the unknown-name warning on each line and two duplicate warnings.
    const env::Result thrice = env::Parse("X=1\nX=2\nX=3\n", keys);
    CHECK(thrice.pairs.size() == 1 && thrice.pairs[0].value == "3" && thrice.warnings.size() == 5);
}

void TestKnownKeys() {
    // Every key: one valid and one refused value, with the library line the rule mirrors. (More samples per rule are in
    // test_launcher_settings.cpp; this is the path through the parser.)
    struct Case { const char* line; bool ok; const char* value; };
    const Case cases[]{
        // SystemService.hpp:59-73
        {"ANYPS5_LANGUAGE=11", true, "11"}, {"ANYPS5_LANGUAGE=auto", true, "auto"}, {"ANYPS5_LANGUAGE=31", false, ""},
        {"ANYPS5_LANGUAGE=Japanese", false, ""},
        // PadRumbleIntensity.hpp:47-59
        {"ANYPS5_RUMBLE=50", true, "50"}, {"ANYPS5_RUMBLE=007", true, "007"}, {"ANYPS5_RUMBLE=101", false, ""},
        {"ANYPS5_RUMBLE=", false, ""}, {"ANYPS5_RUMBLE=+5", false, ""},
        // FrameLimit.hpp:21-50
        {"ANYPS5_FPS_LIMIT=30", true, "30"}, {"ANYPS5_FPS_LIMIT=59.94", true, "59.94"}, {"ANYPS5_FPS_LIMIT=0", true, "0"},
        {"ANYPS5_FPS_LIMIT=45.6789", false, ""}, {"ANYPS5_FPS_LIMIT=0.25", false, ""},
        // UpscaleMode.hpp:18-21
        {"ANYPS5_UPSCALE=fsr", true, "fsr"}, {"ANYPS5_UPSCALE=FSR", false, ""}, {"ANYPS5_UPSCALE=", true, ""},
        // UpscaleMode.hpp:22-27
        {"ANYPS5_FSR_SHARPNESS=1.5", true, "1.5"}, {"ANYPS5_FSR_SHARPNESS=2.5", false, ""}, {"ANYPS5_FSR_SHARPNESS=abc", false, ""},
        // PresentMode.hpp:14-25
        {"ANYPS5_PRESENT_MODE=mailbox", true, "mailbox"}, {"ANYPS5_PRESENT_MODE=FIFO", false, ""}, {"ANYPS5_PRESENT_MODE=", false, ""},
        // AspectFit.cpp:24-29
        {"ANYPS5_ASPECT=stretch", true, "stretch"}, {"ANYPS5_ASPECT=Stretch", false, ""}, {"ANYPS5_ASPECT=", true, ""},
        // ShaderDiskCache.cpp:70-71
        {"ANYPS5_SHADER_CACHE_DIR=/var/mobile/Documents/cache", true, "/var/mobile/Documents/cache"},
        {"ANYPS5_SHADER_CACHE_DIR=", true, ""},
    };
    for (const Case& item : cases) {
        const env::Result parsed = env::Parse(item.line, keys);
        CHECK(parsed.lines == 1);
        CHECK(parsed.ok() == item.ok);
        CHECK(parsed.pairs.size() == (item.ok ? 1u : 0u));
        CHECK(parsed.invalid.size() == (item.ok ? 0u : 1u));
        CHECK(parsed.warnings.empty());
        if (item.ok && parsed.pairs.size() == 1) CHECK(parsed.pairs[0].value == item.value);
        if (!item.ok && parsed.invalid.size() == 1) CHECK(Contains(parsed.invalid[0].reason, "值无效"));
    }
    // The refused line's message names the key and the rule, and quotes what was written.
    const env::Result bad = env::Parse("ANYPS5_RUMBLE=250\n", keys);
    CHECK(Contains(bad.invalid[0].reason, "震动强度") && Contains(bad.invalid[0].reason, "250"));
    CHECK(bad.invalid[0].text == "ANYPS5_RUMBLE=250");
    // All eight variables of the table in one file, then the setenv list.
    const std::string eight =
        "ANYPS5_LANGUAGE=11\nANYPS5_RUMBLE=70\nANYPS5_FPS_LIMIT=30\nANYPS5_UPSCALE=fsr\nANYPS5_FSR_SHARPNESS=1.5\n"
        "ANYPS5_PRESENT_MODE=fifo\nANYPS5_ASPECT=keep\nANYPS5_SHADER_CACHE_DIR=/cache\n";
    const env::Result all = env::Parse(eight, keys);
    CHECK(all.ok() && all.pairs.size() == kSettingCount);
    const std::vector<EnvEntry> list = env::SetenvList(all);
    CHECK(list.size() == kSettingCount);
    for (std::size_t i = 0; i < kSettingCount; ++i) CHECK(list[i].name == Info(static_cast<SettingId>(i)).env);
    CHECK(list[1].value == "70" && list[7].value == "/cache");
}

void TestUnknownKeys() {
    // Default: warned and passed on.
    const env::Result warn = env::Parse("SOME_OTHER_VAR=1\nAPS5_EBOOT=/x\n", keys);
    CHECK(warn.ok() && warn.pairs.size() == 2 && warn.warnings.size() == 2 && warn.invalid.empty());
    CHECK(Contains(warn.warnings[0].reason, "原样放行") && warn.warnings[0].name == "SOME_OTHER_VAR" && warn.warnings[0].line == 1);
    CHECK(env::SetenvList(warn).size() == 2);
    CHECK(Contains(env::FormatReport(warn), "警告 — 第 1 行：SOME_OTHER_VAR"));
    // Opt-in: refused.
    env::Options reject;
    reject.unknownKeys = env::UnknownKeyPolicy::Reject;
    const env::Result refused = env::Parse("SOME_OTHER_VAR=1\nANYPS5_RUMBLE=50\n", keys, reject);
    CHECK(!refused.ok() && refused.pairs.size() == 1 && refused.pairs[0].name == "ANYPS5_RUMBLE");
    CHECK(refused.invalid.size() == 1 && Contains(refused.invalid[0].reason, "已拒绝") && refused.warnings.empty());
    // Names that only look like the table's.
    const env::Result lookalike = env::Parse("anyps5_rumble=50\nANYPS5_RUMBL=50\n", keys);
    CHECK(lookalike.pairs.size() == 2 && lookalike.warnings.size() == 2 && lookalike.ok());
    // Another validator: the parser does not depend on the key table.
    OneKey one;
    const env::Result other = env::Parse("KNOWN=ok\nKNOWN=no\nKNOWN2=no\n", one);
    CHECK(other.pairs.size() == 2 && other.invalid.size() == 1 && other.warnings.size() == 1);
    CHECK(other.invalid[0].reason == "值无效：已知键：只接受 ok");
}

void TestLists() {
    // The page's values with the file's variables over them (nxnative's rule: the file wins).
    MemoryStore store;
    Model model(store);
    model.set("CUSA00001", SettingId::Rumble, "30");
    model.set("CUSA00001", SettingId::Language, "11");
    const std::vector<EnvEntry> page = model.environment("CUSA00001", true);
    const env::Result file = env::Parse("ANYPS5_RUMBLE=70\nEXTRA_FROM_FILE=1\n", keys);
    const std::vector<EnvEntry> merged = env::ApplyFileOverrides(file, page);
    CHECK(merged.size() == kSettingCount + 1);
    for (const EnvEntry& entry : merged) {
        if (entry.name == "ANYPS5_RUMBLE") CHECK(entry.value == "70");
        if (entry.name == "ANYPS5_LANGUAGE") CHECK(entry.value == "11");  // the page's value stands
        if (entry.name == "ANYPS5_FPS_LIMIT") CHECK(entry.value == "0");  // a default is listed too
    }
    CHECK(merged.back().name == "EXTRA_FROM_FILE" && merged.back().value == "1");
    CHECK(env::ApplyFileOverrides(env::Parse("", keys), page).size() == kSettingCount);
    // Which rows the file locks (the page shows them greyed out).
    CHECK(env::FileSets(file, "ANYPS5_RUMBLE"));
    CHECK(env::FileSets(file, "EXTRA_FROM_FILE"));
    CHECK(!env::FileSets(file, "ANYPS5_LANGUAGE"));
    CHECK(file.find("ANYPS5_RUMBLE") != nullptr && file.find("ANYPS5_RUMBLE")->value == "70" && file.find("nope") == nullptr);
    // Non-ASCII values pass as bytes.
    const env::Result unicode = env::Parse("ANYPS5_SHADER_CACHE_DIR=/Users/x/缓存\n", keys);
    CHECK(unicode.ok() && unicode.pairs[0].value == "/Users/x/\xE7\xBC\x93\xE5\xAD\x98");
}

}  // namespace

int main() {
    TestEmptyAndComments();
    TestLineEndings();
    TestQuotes();
    TestMalformed();
    TestExportAndEquals();
    TestDuplicates();
    TestKnownKeys();
    TestUnknownKeys();
    TestLists();
    std::printf("EnvFile: checks=%d failures=%d\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
