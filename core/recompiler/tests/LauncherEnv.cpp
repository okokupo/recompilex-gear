#include "../player/LauncherEnv.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace rx::launcher;
using namespace rx::launcher::env;

static int failures = 0;
static int checks = 0;

static void Check(bool condition, const char* what) {
    ++checks;
    if (!condition) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failures;
    }
}

static Sources Make(std::string_view stored = {}, std::string_view globalText = {}, std::string_view gameText = {}, bool gameIsGlobal = false,
    std::string_view shaderCacheFallback = {}) {
    return {stored, globalText, gameText, gameIsGlobal, shaderCacheFallback};
}

static bool Has(const std::vector<EnvEntry>& entries, std::string_view name, std::string_view value) {
    return std::any_of(entries.begin(), entries.end(), [&](const EnvEntry& entry) { return entry.name == name && entry.value == value; });
}

static std::size_t Count(const std::vector<EnvEntry>& entries, std::string_view name) {
    return static_cast<std::size_t>(std::count_if(entries.begin(), entries.end(), [&](const EnvEntry& entry) { return entry.name == name; }));
}

static bool Unsets(const Plan& plan, std::string_view name) {
    return std::find(plan.unset.begin(), plan.unset.end(), name) != plan.unset.end();
}

static std::size_t EnvNamesCovered(const Plan& plan) {
    std::size_t covered = 0;
    for (std::size_t i = 0; i < kSettingCount; ++i) {
        const std::string_view name = Info(static_cast<SettingId>(i)).env;
        if (Count(plan.set, name) + static_cast<std::size_t>(Unsets(plan, name)) == 1) ++covered;
    }
    return covered;
}

int main() {
    {
        Plan plan = Compose(Make("upscale=fsr\nfps_limit=60\n", "", ""));
        Check(Has(plan.set, "ANYPS5_UPSCALE", "fsr"), "page: upscale from the page");
        Check(Has(plan.set, "ANYPS5_FPS_LIMIT", "60"), "page: fps limit from the page");
        Check(Has(plan.set, "ANYPS5_RUMBLE", "100"), "page: rumble at its default");
        Check(Has(plan.set, "ANYPS5_LANGUAGE", "auto"), "page: language at its default");
        Check(Has(plan.set, "ANYPS5_FSR_SHARPNESS", "0.2"), "page: sharpness at its default");
        Check(Has(plan.set, "ANYPS5_PRESENT_MODE", "fifo"), "page: present mode at its default");
        Check(Has(plan.set, "ANYPS5_ASPECT", "keep"), "page: aspect at its default");
        Check(!Unsets(plan, "ANYPS5_UPSCALE") && Count(plan.set, "ANYPS5_UPSCALE") == 1, "page: a set name is not also unset");
        Check(EnvNamesCovered(plan) == kSettingCount, "page: every one of the 8 names is set or unset exactly once");
        Check(plan.set.size() == 7 && plan.unset.size() == 1, "page: 7 defaults set, the shader cache dir unset");
        Check(plan.invalidStored.empty(), "page: no invalid stored values");
    }
    {
        Plan plan = Compose(Make("", "ANYPS5_RUMBLE=0\nRX_DIAGNOSTIC=1\n", ""));
        Check(Has(plan.set, "ANYPS5_RUMBLE", "0"), "global: rumble from the global file");
        Check(Has(plan.set, "RX_DIAGNOSTIC", "1"), "global: an unknown name is passed on");
        Check(Has(plan.set, "ANYPS5_FPS_LIMIT", "0"), "global: what the file does not name stays at its default");
        Check(plan.set.size() == 7, "global: 6 defaults plus the unknown name; the empty upscale is unset");
        Check(InvalidLineCount(plan) == 0 && WarningCount(plan) == 1, "global: no invalid lines, one warning for the unknown name");
    }
    {
        Plan plan = Compose(Make("fps_limit=45\n", "ANYPS5_FPS_LIMIT=30\n", "ANYPS5_FPS_LIMIT=60\n"));
        Check(Has(plan.set, "ANYPS5_FPS_LIMIT", "60"), "priority: the game file beats the global file and the page");
        Check(!Has(plan.set, "ANYPS5_FPS_LIMIT", "30") && !Has(plan.set, "ANYPS5_FPS_LIMIT", "45"), "priority: the losing values are gone");
        Check(Count(plan.set, "ANYPS5_FPS_LIMIT") == 1, "priority: the name appears once");
    }
    {
        Plan plan = Compose(Make("", "RX_GLOBAL=1\nANYPS5_FPS_LIMIT=30\n", "RX_GAME=2\n"));
        Check(Has(plan.set, "ANYPS5_FPS_LIMIT", "30"), "two files: a name only the global file has survives the game file");
        Check(Has(plan.set, "RX_GLOBAL", "1") && Has(plan.set, "RX_GAME", "2"), "two files: names only one file has are appended");
    }
    {
        Plan plan = Compose(Make("fps_limit=45\n", "", "ANYPS5_FPS_LIMIT=60\n"));
        Check(Has(plan.set, "ANYPS5_FPS_LIMIT", "60"), "game file alone beats the page");
    }
    {
        Plan plan = Compose(Make("", "ANYPS5_RUMBLE=abc\nANYPS5_UPSCALE=FSR\nANYPS5_FPS_LIMIT=60\n", ""));
        Check(Has(plan.set, "ANYPS5_FPS_LIMIT", "60"), "invalid: the valid line still applies");
        Check(!Unsets(plan, "ANYPS5_FPS_LIMIT"), "invalid: the valid line is not undone");
        Check(Has(plan.set, "ANYPS5_RUMBLE", "100"), "invalid: a refused value leaves the default");
        Check(Unsets(plan, "ANYPS5_UPSCALE") && Count(plan.set, "ANYPS5_UPSCALE") == 0, "invalid: FSR in capitals is refused, upscale stays unset");
        Check(InvalidLineCount(plan) == 2, "invalid: two lines are reported");
        Check(plan.global.invalid.size() == 2 && plan.global.invalid[0].line == 1 && plan.global.invalid[1].line == 2, "invalid: line numbers are reported");
        Check(plan.global.invalid[0].text == "ANYPS5_RUMBLE=abc", "invalid: the line as written is reported");
        Check(!plan.global.invalid[0].reason.empty(), "invalid: a reason is reported");
        Check(!plan.global.ok(), "invalid: the file is not ok");
    }
    {
        Plan plan = Compose(Make("", "ANYPS5_RUMBLE=abc\nANYPS5_FPS_LIMIT=30\n", "", true));
        Check(plan.game.pairs.size() == 1 && plan.global.pairs.size() == 1, "legacy: one file parsed once");
        Check(&GameFile(plan) == &plan.global, "legacy: the game file is the global file");
        Check(InvalidLineCount(plan) == 1, "legacy: the invalid line is counted once");
        Check(Has(plan.set, "ANYPS5_FPS_LIMIT", "30"), "legacy: the file's value applies");
        Check(FileLocks(plan, SettingId::FpsLimit), "legacy: the file locks the row");
        Check(Has(plan.set, "ANYPS5_RUMBLE", "100"), "legacy: the refused line leaves the default");
    }
    {
        Plan plan = Compose(Make("", "", "ANYPS5_FPS_LIMIT=60\n"));
        Check(InvalidLineCount(plan) == 0 && plan.game.pairs.size() == 1, "two files: the game file counts on its own");
        Check(FileLocks(plan, SettingId::FpsLimit) && !FileLocks(plan, SettingId::Rumble), "two files: only the named row is locked");
    }
    {
        Plan plan = Compose(Make("", "ANYPS5_FPS_LIMIT=30\n", ""));
        Check(FileLocks(plan, SettingId::FpsLimit), "two files: the global file locks the row too");
    }
    {
        Plan plan = Compose(Make("", "ANYPS5_UPSCALE=\n", ""));
        Check(Unsets(plan, "ANYPS5_UPSCALE") && Count(plan.set, "ANYPS5_UPSCALE") == 0, "empty: a file value that is empty unsets the name");
        Check(plan.global.ok() && plan.global.pairs.size() == 1, "empty: an empty upscale value is a valid line");
    }
    {
        Plan plan = Compose(Make("", "ANYPS5_PRESENT_MODE=\n", ""));
        Check(InvalidLineCount(plan) == 1, "empty: an empty present mode is refused, not unset");
        Check(Has(plan.set, "ANYPS5_PRESENT_MODE", "fifo"), "empty: the refused present mode leaves the default");
    }
    {
        Plan plan = Compose(Make("fps_limit=abc\nupscale=fsr\n", "", ""));
        Check(plan.invalidStored.size() == 1 && plan.invalidStored[0].id == SettingId::FpsLimit, "stored: a stale stored value is reported");
        Check(plan.invalidStored[0].stored == "abc" && !plan.invalidStored[0].reason.empty(), "stored: with its text and a reason");
        Check(Has(plan.set, "ANYPS5_FPS_LIMIT", "0"), "stored: the stale value falls back to the default");
        Check(Has(plan.set, "ANYPS5_UPSCALE", "fsr"), "stored: the valid stored value still applies");
    }
    {
        Plan plan = Compose(Make("", "", "", false, "/docs/RecompileX/ShaderCache/GAME"));
        Check(Has(plan.set, "ANYPS5_SHADER_CACHE_DIR", "/docs/RecompileX/ShaderCache/GAME"), "fallback: used when nothing sets the dir");
        Check(!Unsets(plan, "ANYPS5_SHADER_CACHE_DIR"), "fallback: the name is not unset");
    }
    {
        Plan plan = Compose(Make("shader_cache_dir=/b\n", "", "", false, "/fb"));
        Check(Has(plan.set, "ANYPS5_SHADER_CACHE_DIR", "/b"), "fallback: the page beats the fallback");
    }
    {
        Plan plan = Compose(Make("shader_cache_dir=/b\n", "", "ANYPS5_SHADER_CACHE_DIR=/g\n", false, "/fb"));
        Check(Has(plan.set, "ANYPS5_SHADER_CACHE_DIR", "/g"), "fallback: the file beats the page and the fallback");
    }
    {
        Plan plan = Compose(Make("", "ANYPS5_SHADER_CACHE_DIR=\n", "", false, "/fb"));
        Check(Has(plan.set, "ANYPS5_SHADER_CACHE_DIR", "/fb"), "fallback: an empty file value falls back too");
    }
    {
        Plan plan = Compose(Make("", "", ""));
        Check(plan.set.size() == 6 && plan.unset.size() == 2, "fallback: without one the dir is unset");
        Check(Unsets(plan, "ANYPS5_SHADER_CACHE_DIR") && Unsets(plan, "ANYPS5_UPSCALE"), "fallback: the dir and the unsettable upscale are both unset");
    }
    {
        Plan plan = Compose(Make("", "ANYPS5_LANGUAGE=31\n", ""));
        Check(!Has(plan.set, "ANYPS5_LANGUAGE", "31") && Has(plan.set, "ANYPS5_LANGUAGE", "auto"), "invalid: a language number out of range never reaches the game");
    }
    {
        Plan plan = Compose(Make("rumble=007\n", "", ""));
        Check(Has(plan.set, "ANYPS5_RUMBLE", "7"), "normalised: the stored spelling is canonical before it is set");
    }
    {
        Plan plan = Compose(Make("upscale=metalfx\n", "", ""));
        Check(Has(plan.set, "ANYPS5_UPSCALE", "metalfx") && Has(plan.set, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS", "1"), "metalfx: the page selection forces MoltenVK synchronous queue submits");
        Check(Count(plan.set, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS") == 1 && !Unsets(plan, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS"), "metalfx: the forced variable is set exactly once and never unset");
    }
    {
        Plan plan = Compose(Make("upscale=metalfx\n", "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=0\n", ""));
        Check(Has(plan.set, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS", "1") && !Has(plan.set, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS", "0"), "metalfx: the forced value beats a file value of 0");
    }
    {
        Plan plan = Compose(Make("", "ANYPS5_UPSCALE=metalfx\nMVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=\n", ""));
        Check(Has(plan.set, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS", "1") && !Unsets(plan, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS"), "metalfx: an empty file value is replaced, not unset");
    }
    {
        Plan plan = Compose(Make("upscale=fsr\n", "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=0\n", ""));
        Check(Has(plan.set, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS", "0") && !Has(plan.set, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS", "1"), "fsr: the MoltenVK variable passes through untouched");
    }
    {
        Plan plan = Compose(Make("", "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=0\n", ""));
        Check(Has(plan.set, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS", "0"), "unset: the MoltenVK variable passes through untouched too");
        Plan empty = Compose(Make("", "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=\n", ""));
        Check(Unsets(empty, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS") && Count(empty.set, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS") == 0, "unset: an empty file value still unsets the name");
    }
    {
        Plan plan = Compose(Make("", "", ""));
        Check(Count(plan.set, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS") == 0 && !Unsets(plan, "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS"), "default: the plan never mentions the MoltenVK variable on its own");
    }
    std::printf("LauncherEnv: checks=%d failures=%d\n", checks, failures);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
