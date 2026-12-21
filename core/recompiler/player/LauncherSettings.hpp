// RxPlayer: the model behind the pre-launch settings page — one settings set per game — with no UI, no file access and
// no Apple API, so a host compiler can test it. Player.mm keeps the storage (through SettingsStore) and the `setenv`
// calls; EnvFile.hpp checks an env.txt against the same rules.
//
// Every value is text, exactly what the game's libraries read from the environment. Each rule below mirrors the parser
// that library runs (the citation is on the key) and its row of docs/dev/ENVIRONMENT.md. A value the library would
// refuse is refused here too, before the game starts: several of these variables stop the game with an error when they
// hold anything else.
//
// Rules:
//  * Only values that differ from the default are stored. A game with no override reads as all defaults; Reset forgets
//    every override of that game.
//  * A value is stored in one canonical spelling, so 007 and 7 are one override and 60.0 is 60.
//  * A stored value that no longer validates (Table::invalid) is reported and never passed to the game: the default
//    applies instead.
//  * Surrounding ASCII whitespace is trimmed off every value; the libraries themselves accept none.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rx::launcher {

// What KeyInfo::env holds for a key that has no environment variable of its own.
inline constexpr std::string_view kUiOnly = "仅界面";

enum class SettingId : std::uint8_t { Language, Rumble, FpsLimit, Upscale, FsrSharpness, PresentMode, Aspect, ShaderCacheDir, Count };
inline constexpr std::size_t kSettingCount = static_cast<std::size_t>(SettingId::Count);
inline constexpr bool Valid(SettingId id) { return static_cast<std::size_t>(id) < kSettingCount; }

// Integer: whole numbers in a range. Decimal: a number with a limited number of decimals in a range. Enum: one of
// KeyInfo::choices. String: free text. The libraries read every kind as text.
enum class Kind : std::uint8_t { Integer, Decimal, Enum, String };

struct Choice {
    std::string_view value;
    std::string_view label;  // Simplified Chinese
};

struct KeyInfo {
    SettingId id;
    std::string_view name;    // stable id, used in storage
    std::string_view label;   // display name, Simplified Chinese
    std::string_view env;     // environment variable the game reads; empty = 仅界面
    Kind kind;
    std::string_view def;     // default value, canonical spelling
    std::string_view hint;    // what the game accepts, for the UI
    std::span<const Choice> choices;  // Enum: every value the game takes ("" included where it means the default)
    std::span<const Choice> presets;  // optional suggested values for a key that also takes other text
};

namespace detail {

// The language numbers are what SystemService.hpp:45-48 names; the other 27 have no name in the repository
// (docs/dev/ENVIRONMENT.md:872 only says "from 0 to 30"), so the number stands in until the localization review.
inline constexpr Choice kLanguageChoices[]{
    {"auto", "跟随系统语言"}, {"0", "日语"}, {"1", "英语（美国）"}, {"2", "语言 2"}, {"3", "语言 3"}, {"4", "语言 4"},
    {"5", "语言 5"}, {"6", "语言 6"}, {"7", "语言 7"}, {"8", "语言 8"}, {"9", "语言 9"}, {"10", "语言 10"},
    {"11", "语言 11"}, {"12", "语言 12"}, {"13", "语言 13"}, {"14", "语言 14"}, {"15", "语言 15"}, {"16", "语言 16"},
    {"17", "语言 17"}, {"18", "语言 18"}, {"19", "语言 19"}, {"20", "语言 20"}, {"21", "阿拉伯语"}, {"22", "语言 22"},
    {"23", "语言 23"}, {"24", "语言 24"}, {"25", "语言 25"}, {"26", "语言 26"}, {"27", "语言 27"}, {"28", "语言 28"},
    {"29", "语言 29"}, {"30", "乌克兰语"},
};
inline constexpr Choice kUpscaleChoices[]{{"", "关闭（保持双线性）"}, {"fsr", "FSR 1"}};
inline constexpr Choice kPresentModeChoices[]{
    {"fifo", "fifo（默认）"}, {"fifo_latest_ready", "fifo_latest_ready"}, {"mailbox", "mailbox"}, {"immediate", "immediate"},
};
inline constexpr Choice kAspectChoices[]{{"keep", "保持原始比例（留黑边）"}, {"stretch", "拉伸铺满窗口"}};
inline constexpr Choice kFpsPresets[]{{"0", "不限"}, {"30", "每秒 30 帧"}, {"60", "每秒 60 帧"}};
inline constexpr Choice kRumblePresets[]{{"0", "关闭"}, {"50", "一半"}, {"100", "全强"}};

// In SettingId order, which is also the order of the settings page.
inline constexpr KeyInfo kKeys[]{
    {SettingId::Language, "language", "游戏语言", "ANYPS5_LANGUAGE", Kind::Enum, "1",
     "0 到 30 的主机语言编号，或 auto（不分大小写，跟随系统语言）", kLanguageChoices, {}},
    {SettingId::Rumble, "rumble", "震动强度", "ANYPS5_RUMBLE", Kind::Integer, "100",
     "0 到 100 的整数百分比，0 为关闭震动", {}, kRumblePresets},
    {SettingId::FpsLimit, "fps_limit", "帧率上限", "ANYPS5_FPS_LIMIT", Kind::Decimal, "0",
     "每秒 0.5 到 1000000 帧，最多三位小数；0 为不限", {}, kFpsPresets},
    {SettingId::Upscale, "upscale", "画面放大", "ANYPS5_UPSCALE", Kind::Enum, "",
     "fsr 用 FSR 1 放大；关闭时保持双线性", kUpscaleChoices, {}},
    {SettingId::FsrSharpness, "fsr_sharpness", "FSR 锐化", "ANYPS5_FSR_SHARPNESS", Kind::Decimal, "0.2",
     "0.0（最锐）到 2.0（最弱），仅在画面放大为 FSR 1 时生效", {}, {}},
    {SettingId::PresentMode, "present_mode", "呈现模式", "ANYPS5_PRESENT_MODE", Kind::Enum, "fifo",
     "fifo、fifo_latest_ready、mailbox 或 immediate；设备不支持时游戏会报错退出", kPresentModeChoices, {}},
    {SettingId::Aspect, "aspect", "画面比例", "ANYPS5_ASPECT", Kind::Enum, "keep",
     "keep 保持原始比例；stretch 拉伸铺满", kAspectChoices, {}},
    {SettingId::ShaderCacheDir, "shader_cache_dir", "着色器缓存目录", "ANYPS5_SHADER_CACHE_DIR", Kind::String, "",
     "着色器磁盘缓存的目录，留空用程序旁的默认目录", {}, {}},
};
static_assert(std::size(kKeys) == kSettingCount);

inline constexpr bool IsDigit(char c) { return c >= '0' && c <= '9'; }
inline constexpr std::string_view kSpaces = " \t\n\r\f\v";

inline std::string_view Trim(std::string_view text) {
    const std::size_t begin = text.find_first_not_of(kSpaces);
    if (begin == std::string_view::npos) return {};
    const std::size_t end = text.find_last_not_of(kSpaces);
    return text.substr(begin, end - begin + 1);
}

inline bool EqualsIgnoreCase(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        char a = left[i];
        char b = right[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

// Unsigned decimal digits; nullopt when a digit is missing or the value does not fit.
inline std::optional<std::uint64_t> ParseDigits(std::string_view text) {
    if (text.empty()) return std::nullopt;
    std::uint64_t value = 0;
    for (const char c : text) {
        if (!IsDigit(c)) return std::nullopt;
        const auto digit = static_cast<std::uint64_t>(c - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) return std::nullopt;
        value = value * 10 + digit;
    }
    return value;
}

// A validated value in its canonical spelling, or the reason (Chinese, without the key's name) it was refused.
struct Checked {
    bool ok = false;
    std::string value;
    std::string_view reason;
};

// "007.500" → "7.5"; "000" → "0"; "0.000" → "0".
inline std::string NormalizeDecimal(std::string_view whole, std::string_view fraction) {
    const std::size_t first = whole.find_first_not_of('0');
    const std::size_t last = fraction.find_last_not_of('0');
    std::string out(first == std::string_view::npos ? "0" : whole.substr(first));
    if (last != std::string_view::npos) {
        out += '.';
        out += fraction.substr(0, last + 1);
    }
    return out;
}

// PadRumbleIntensity.hpp:47-59 (ENVIRONMENT.md:839): one to three digits, at most 100. Empty, signed, fractional or
// longer values stop the game.
inline Checked CheckRumble(std::string_view text) {
    if (text.empty() || text.size() > 3) return {false, {}, "需要 0 到 100 的整数（不带正负号、小数点或空格）"};
    const std::optional<std::uint64_t> number = ParseDigits(text);
    if (!number) return {false, {}, "需要 0 到 100 的整数（不带正负号、小数点或空格）"};
    if (*number > 100) return {false, {}, "不能超过 100"};
    return {true, std::to_string(*number), {}};
}

// SystemService.hpp:59-73 (ENVIRONMENT.md:872): empty is the default; `auto` in any letter case; otherwise
// std::from_chars on an int — an optional leading minus, no plus, no spaces, the whole text — from 0 to 30.
inline Checked CheckLanguage(std::string_view text) {
    if (text.empty()) return {true, "1", {}};
    if (EqualsIgnoreCase(text, "auto")) return {true, "auto", {}};
    bool negative = false;
    if (text.starts_with('-')) {
        negative = true;
        text.remove_prefix(1);
    }
    const std::optional<std::uint64_t> magnitude = ParseDigits(text);
    constexpr std::uint64_t intLimit = 2147483647ull + 1ull;  // -2147483648 parses; anything longer does not
    if (!magnitude || *magnitude > intLimit || (*magnitude == intLimit && !negative)) return {false, {}, "需要 0 到 30 的语言编号或 auto"};
    const std::int64_t value = negative ? -static_cast<std::int64_t>(*magnitude) : static_cast<std::int64_t>(*magnitude);
    if (value < 0 || value > 30) return {false, {}, "需要 0 到 30 的语言编号或 auto"};
    return {true, std::to_string(value), {}};
}

// FrameLimit.hpp:21-50 (ENVIRONMENT.md:134): digits, then optionally a point and one to three digits, and nothing
// else. Zero (in any spelling) or empty is no limit; below 0.5 or above 1000000 is refused.
inline Checked CheckFpsLimit(std::string_view text) {
    constexpr std::string_view reason = "需要 0，或 0.5 到 1000000 之间最多三位小数的数（不带正负号、空格或单位）";
    if (text.empty()) return {true, "0", {}};
    constexpr std::uint64_t maxMilli = 1'000'000'000;
    std::size_t position = 0;
    std::uint64_t whole = 0;
    for (; position < text.size() && IsDigit(text[position]); ++position) {
        whole = whole * 10 + static_cast<std::uint64_t>(text[position] - '0');
        if (whole > maxMilli) return {false, {}, reason};
    }
    if (position == 0) return {false, {}, reason};
    std::uint64_t fraction = 0;
    std::size_t decimals = 0;
    if (position < text.size() && text[position] == '.') {
        for (++position; position < text.size() && IsDigit(text[position]); ++position, ++decimals) {
            if (decimals == 3) return {false, {}, reason};
            fraction = fraction * 10 + static_cast<std::uint64_t>(text[position] - '0');
        }
        if (decimals == 0) return {false, {}, reason};
    }
    if (position != text.size()) return {false, {}, reason};
    for (; decimals < 3; ++decimals) fraction *= 10;
    const std::uint64_t milli = whole * 1000 + fraction;
    if (milli == 0) return {true, "0", {}};
    if (milli < 500 || milli > maxMilli) return {false, {}, reason};
    const std::string digits = std::to_string(milli % 1000 + 1000);
    return {true, NormalizeDecimal(std::to_string(milli / 1000), digits.substr(1)), {}};
}

// UpscaleMode.hpp:22-27 with DecimalFloat.hpp:80-98 (ENVIRONMENT.md:135): std::from_chars on a float — an optional
// leading minus (no plus), digits with an optional point, an optional e/E exponent, no spaces — whose value is finite
// and from 0.0 to 2.0. A value that underflows the float to zero is out of range there too.
inline Checked CheckSharpness(std::string_view text) {
    constexpr std::string_view reason = "需要 0.0 到 2.0 之间的数";
    if (text.empty()) return {true, "0.2", {}};
    std::size_t position = 0;
    const bool negative = text.starts_with('-');
    if (negative) position = 1;
    const std::size_t start = position;
    std::uint64_t mantissa = 0;
    std::size_t kept = 0;
    std::size_t dropped = 0;  // digits beyond the seventeenth: each still makes the value ten times larger
    const auto takeDigits = [&] {
        const std::size_t before = position;
        while (position < text.size() && IsDigit(text[position])) {
            // Leading zeros are not digits of the mantissa, or a long run of them would hide the ones that matter.
            if (mantissa != 0 || text[position] != '0') {
                if (kept < 17) {
                    mantissa = mantissa * 10 + static_cast<std::uint64_t>(text[position] - '0');
                    ++kept;
                } else {
                    ++dropped;
                }
            }
            ++position;
        }
        return position - before;
    };
    const std::size_t wholeDigits = takeDigits();
    std::size_t fractionDigits = 0;
    if (position < text.size() && text[position] == '.') {
        ++position;
        fractionDigits = takeDigits();
    }
    if (wholeDigits + fractionDigits == 0) return {false, {}, reason};
    bool exponentWritten = false;
    std::int64_t exponent = 0;
    if (position < text.size() && (text[position] == 'e' || text[position] == 'E')) {
        exponentWritten = true;
        ++position;
        bool minus = false;
        if (position < text.size() && (text[position] == '+' || text[position] == '-')) {
            minus = text[position] == '-';
            ++position;
        }
        const std::size_t exponentStart = position;
        for (; position < text.size() && IsDigit(text[position]); ++position)
            if (exponent < 100000) exponent = exponent * 10 + (text[position] - '0');
        if (position == exponentStart) return {false, {}, reason};
        if (minus) exponent = -exponent;
    }
    if (position != text.size()) return {false, {}, reason};
    double value = static_cast<double>(mantissa);
    const std::int64_t scale = exponent - static_cast<std::int64_t>(fractionDigits) + static_cast<std::int64_t>(dropped);
    for (std::int64_t i = 0; i < scale && std::isfinite(value); ++i) value *= 10.0;
    for (std::int64_t i = 0; i < -scale && value != 0.0; ++i) value /= 10.0;
    if (negative) value = -value;
    const float single = static_cast<float>(value);
    // A mantissa that vanishes (in the double or in the float) is result_out_of_range for from_chars.
    const bool lost = mantissa != 0 && (value == 0.0 || single == 0.0f);
    if (lost || !std::isfinite(value) || !std::isfinite(single)) return {false, {}, reason};
    if (single < 0.0f || single > 2.0f) return {false, {}, reason};
    if (mantissa == 0) return {true, "0", {}};
    if (exponentWritten) return {true, std::string(text), {}};  // kept as written: 1e-1 and 0.1 are one value, two spellings
    const std::size_t fractionStart = start + wholeDigits + 1;
    const std::string_view fraction = fractionDigits == 0 ? std::string_view{} : text.substr(fractionStart, fractionDigits);
    return {true, NormalizeDecimal(text.substr(start, wholeDigits), fraction), {}};
}

// UpscaleMode.hpp:18-21 (ENVIRONMENT.md:150): empty is the bilinear scaler; fsr is FSR 1; anything else throws.
inline Checked CheckUpscale(std::string_view text) {
    if (text.empty()) return {true, "", {}};
    if (text == "fsr") return {true, "fsr", {}};
    return {false, {}, "需要 fsr 或留空"};
}

// PresentMode.hpp:14-25 (ENVIRONMENT.md:143): unset is fifo; the four names, in lower case, are taken; anything else,
// the empty string included, throws. Whether the device supports the mode is only known when the game presents.
inline Checked CheckPresentMode(std::string_view text) {
    if (text == "fifo" || text == "fifo_latest_ready" || text == "mailbox" || text == "immediate") return {true, std::string(text), {}};
    return {false, {}, "需要 fifo、fifo_latest_ready、mailbox 或 immediate（不能留空）"};
}

// AspectFit.cpp:24-29 (ENVIRONMENT.md:133): empty or keep keeps the title's aspect ratio; stretch fills the window;
// the case must match.
inline Checked CheckAspect(std::string_view text) {
    if (text.empty() || text == "keep") return {true, "keep", {}};
    if (text == "stretch") return {true, "stretch", {}};
    return {false, {}, "需要 keep 或 stretch"};
}

// ShaderDiskCache.cpp:70-71 (ENVIRONMENT.md:53): any non-empty text is the directory. The model adds what a text
// line needs: no control characters (a NUL would cut the value, a newline the file), at most 4096 bytes.
inline Checked CheckShaderCacheDir(std::string_view text) {
    constexpr std::string_view reason = "目录名里有控制字符";
    if (text.size() > 4096) return {false, {}, "目录名超过 4096 字节"};
    for (const unsigned char c : text)
        if (c < 0x20 || c == 0x7F) return {false, {}, reason};
    return {true, std::string(text), {}};
}

inline Checked Check(SettingId id, std::string_view text) {
    switch (id) {
        case SettingId::Language: return CheckLanguage(text);
        case SettingId::Rumble: return CheckRumble(text);
        case SettingId::FpsLimit: return CheckFpsLimit(text);
        case SettingId::Upscale: return CheckUpscale(text);
        case SettingId::FsrSharpness: return CheckSharpness(text);
        case SettingId::PresentMode: return CheckPresentMode(text);
        case SettingId::Aspect: return CheckAspect(text);
        case SettingId::ShaderCacheDir: return CheckShaderCacheDir(text);
        case SettingId::Count: break;
    }
    return {false, {}, "未知的设置键"};
}

inline bool IsNameChar(char c, bool first) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || (!first && IsDigit(c));
}

}  // namespace detail

// ---------------------------------------------------------------------------------------------
// Key table
// ---------------------------------------------------------------------------------------------

inline const KeyInfo& Info(SettingId id) {
    static_assert(kSettingCount == 8);
    return detail::kKeys[static_cast<std::size_t>(id)];
}

inline std::string Default(SettingId id) { return std::string(Info(id).def); }

inline std::optional<SettingId> FindSettingByName(std::string_view name) {
    for (const KeyInfo& key : detail::kKeys)
        if (key.name == name) return key.id;
    return std::nullopt;
}

inline std::optional<SettingId> FindSettingByEnv(std::string_view env) {
    if (env.empty()) return std::nullopt;
    for (const KeyInfo& key : detail::kKeys)
        if (key.env == env) return key.id;
    return std::nullopt;
}

// A raw value checked against the key's rule. `value` is the canonical spelling to store; `error` is a Chinese
// sentence for the UI, named after the key.
struct Validation {
    bool ok = false;
    std::string value;
    std::string error;
};

inline Validation Validate(SettingId id, std::string_view raw) {
    if (!Valid(id)) return {false, {}, "未知的设置键"};
    const std::string text(detail::Trim(raw));
    const detail::Checked checked = detail::Check(id, text);
    if (!checked.ok) return {false, {}, std::string(Info(id).label) + "：" + std::string(checked.reason) + "（收到 \"" + text + "\"）"};
    return {true, checked.value, {}};
}

inline bool ValidSettingName(std::string_view name) {
    if (name.empty() || !detail::IsNameChar(name.front(), true)) return false;
    for (const char c : name)
        if (!detail::IsNameChar(c, false)) return false;
    return true;
}

// ---------------------------------------------------------------------------------------------
// Storage
// ---------------------------------------------------------------------------------------------

// Where the overrides live. Player.mm adapts NSUserDefaults or a file to it; the model only sees this.
// `save` with an empty value removes the key. An empty value is never stored.
class SettingsStore {
public:
    virtual ~SettingsStore() = default;
    virtual std::optional<std::string> load(std::string_view game, std::string_view key) const = 0;
    virtual void save(std::string_view game, std::string_view key, std::string_view value) = 0;
    virtual void clear(std::string_view game) = 0;
};

class MemoryStore final : public SettingsStore {
public:
    std::optional<std::string> load(std::string_view game, std::string_view key) const override {
        const auto gameIt = games_.find(game);
        if (gameIt == games_.end()) return std::nullopt;
        const auto keyIt = gameIt->second.find(key);
        if (keyIt == gameIt->second.end()) return std::nullopt;
        return keyIt->second;
    }
    void save(std::string_view game, std::string_view key, std::string_view value) override {
        if (value.empty()) {
            const auto gameIt = games_.find(game);
            if (gameIt == games_.end()) return;
            const auto keyIt = gameIt->second.find(key);
            if (keyIt != gameIt->second.end()) gameIt->second.erase(keyIt);
            return;
        }
        games_[std::string(game)][std::string(key)] = std::string(value);
    }
    void clear(std::string_view game) override {
        const auto gameIt = games_.find(game);
        if (gameIt != games_.end()) games_.erase(gameIt);
    }
    std::size_t size(std::string_view game) const {
        const auto gameIt = games_.find(game);
        return gameIt == games_.end() ? 0 : gameIt->second.size();
    }
    // Writes without validation, for tests and for a hand-edited store.
    void put(std::string_view game, std::string_view key, std::string_view value) { games_[std::string(game)][std::string(key)] = std::string(value); }

private:
    std::map<std::string, std::map<std::string, std::string, std::less<>>, std::less<>> games_;
};

using OverrideMap = std::map<std::string, std::string, std::less<>>;

// One game's overrides as text lines, `name=value` sorted by name, printable ASCII only: the upper layer keeps it as
// one NSUserDefaults string or one file. Bytes outside printable ASCII (a UTF-8 path, for one) are written as %XX.
struct Decoded {
    OverrideMap values;             // every pair, the names the key table does not know included
    std::vector<std::string> problems;  // "第 N 行：…" for lines that could not be read; they are dropped
};

inline std::string EncodeOverrides(const OverrideMap& values) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (const auto& [name, value] : values) {
        if (!ValidSettingName(name)) continue;
        out += name;
        out += '=';
        for (const unsigned char c : value) {
            if (c == '%' || c < 0x21 || c > 0x7E) {
                out += '%';
                out += hex[c >> 4];
                out += hex[c & 15];
            } else {
                out += static_cast<char>(c);
            }
        }
        out += '\n';
    }
    return out;
}

namespace detail {
inline int HexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
}  // namespace detail

inline Decoded DecodeOverrides(std::string_view text) {
    Decoded out;
    std::size_t number = 0;
    std::size_t position = 0;
    while (position < text.size()) {
        const std::size_t begin = position;
        while (position < text.size() && text[position] != '\n') ++position;
        std::string_view line = text.substr(begin, position - begin);
        if (position < text.size()) ++position;
        ++number;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const auto problem = [&](std::string_view reason) { out.problems.push_back("第 " + std::to_string(number) + " 行：" + std::string(reason)); };
        if (line.empty()) continue;
        const std::size_t eq = line.find('=');
        const std::string_view name = detail::Trim(eq == std::string_view::npos ? line : line.substr(0, eq));
        if (eq == std::string_view::npos || !ValidSettingName(name)) {
            problem("没有 name=value，或变量名无效");
            continue;
        }
        std::string value;
        bool broken = false;
        // Raw spaces and tabs around the value are dropped before the escapes are read, so a %20 keeps its space.
        const std::string_view rest = detail::Trim(line.substr(eq + 1));
        for (std::size_t i = 0; i < rest.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(rest[i]);
            if (c == '%') {
                const int high = i + 2 < rest.size() ? detail::HexValue(rest[i + 1]) : -1;
                const int low = high < 0 ? -1 : detail::HexValue(rest[i + 2]);
                if (low < 0) {
                    broken = true;
                    break;
                }
                value += static_cast<char>(high * 16 + low);
                i += 2;
            } else if (c < 0x20 || c == 0x7F) {
                broken = true;  // the codec never writes these
                break;
            } else {
                value += static_cast<char>(c);
            }
        }
        if (broken) {
            problem("值无法解码");
            continue;
        }
        out.values.insert_or_assign(std::string(name), std::move(value));
    }
    return out;
}

// One text blob per game. The upper layer hands a blob in (from NSUserDefaults or a file) and reads it back to store it.
class TextBlobStore final : public SettingsStore {
public:
    std::optional<std::string> blob(std::string_view game) const {
        const auto it = blobs_.find(game);
        if (it == blobs_.end()) return std::nullopt;
        return it->second;
    }
    void setBlob(std::string_view game, std::string_view text) { blobs_[std::string(game)] = std::string(text); }
    std::size_t gameCount() const { return blobs_.size(); }

    std::optional<std::string> load(std::string_view game, std::string_view key) const override {
        const auto it = blobs_.find(game);
        if (it == blobs_.end()) return std::nullopt;
        const Decoded decoded = DecodeOverrides(it->second);
        const auto value = decoded.values.find(key);
        if (value == decoded.values.end()) return std::nullopt;
        return value->second;
    }
    void save(std::string_view game, std::string_view key, std::string_view value) override {
        const auto it = blobs_.find(game);
        Decoded decoded = DecodeOverrides(it == blobs_.end() ? std::string_view{} : std::string_view(it->second));
        const auto old = decoded.values.find(key);
        if (value.empty()) {
            if (old == decoded.values.end()) return;
            decoded.values.erase(old);
        } else {
            decoded.values.insert_or_assign(std::string(key), std::string(value));
        }
        blobs_[std::string(game)] = EncodeOverrides(decoded.values);
    }
    void clear(std::string_view game) override {
        const auto it = blobs_.find(game);
        if (it != blobs_.end()) blobs_.erase(it);
    }

private:
    std::map<std::string, std::string, std::less<>> blobs_;
};

// ---------------------------------------------------------------------------------------------
// Model
// ---------------------------------------------------------------------------------------------

struct Entry {
    SettingId id = SettingId::Count;
    std::string value;      // the value in effect, canonical
    bool overridden = false;  // false: the default
};

struct InvalidOverride {
    SettingId id = SettingId::Count;
    std::string stored;
    std::string reason;
};

struct Table {
    std::array<Entry, kSettingCount> entries{};
    std::vector<InvalidOverride> invalid;  // stored values that no longer validate; their defaults apply
    std::size_t overrideCount = 0;
};

struct EnvEntry {
    std::string name;
    std::string value;
};

struct SetResult {
    bool ok = false;       // false: refused, `error` says why and nothing was stored
    bool changed = false;  // true: an override was added, replaced or removed
    std::string error;
};

// The effective values of one game, read through a store. Create one per page or one for the player; it owns nothing.
class Model {
public:
    explicit Model(SettingsStore& store) : store_(&store) {}

    Table table(std::string_view game) const {
        Table table;
        for (std::size_t i = 0; i < kSettingCount; ++i) {
            const KeyInfo& key = detail::kKeys[i];
            Entry& entry = table.entries[i];
            entry.id = key.id;
            entry.value = std::string(key.def);
            const std::optional<std::string> stored = store_->load(game, key.name);
            if (!stored) continue;
            const Validation checked = Validate(key.id, *stored);
            if (!checked.ok) {
                table.invalid.push_back({key.id, *stored, checked.error});
            } else if (checked.value != key.def) {
                entry.value = checked.value;
                entry.overridden = true;
                ++table.overrideCount;
            }
        }
        return table;
    }

    bool overridden(std::string_view game, SettingId id) const { return table(game).entries[static_cast<std::size_t>(id)].overridden; }
    std::string value(std::string_view game, SettingId id) const { return table(game).entries[static_cast<std::size_t>(id)].value; }
    std::size_t overrideCount(std::string_view game) const { return table(game).overrideCount; }

    // Checks the raw value and stores it — unless it is the default, which removes any override instead.
    SetResult set(std::string_view game, SettingId id, std::string_view raw) {
        SetResult result;
        if (!Valid(id)) {
            result.error = "未知的设置键";
            return result;
        }
        const Validation checked = Validate(id, raw);
        if (!checked.ok) {
            result.error = checked.error;
            return result;
        }
        result.ok = true;
        const KeyInfo& key = Info(id);
        const std::optional<std::string> stored = store_->load(game, key.name);
        if (checked.value == key.def) {
            result.changed = stored.has_value();
            if (stored) store_->save(game, key.name, {});
            return result;
        }
        result.changed = !stored || *stored != checked.value;
        if (result.changed) store_->save(game, key.name, checked.value);
        return result;
    }

    // "恢复默认": forgets every override of the game, the invalid ones too. Returns how many of the key table's
    // names were stored (a name the table does not know is not counted, though it is forgotten with the rest).
    std::size_t reset(std::string_view game) {
        const Table before = table(game);
        const std::size_t count = before.overrideCount + before.invalid.size();
        store_->clear(game);
        return count;
    }

    // The variables to set before the game loads. With defaults, every key of the table is listed, so a variable left
    // behind by an earlier game in the same process gets its default back; without, only the overrides. A key whose
    // env is empty (仅界面) is never listed. An empty value means the default (unsetenv and setenv("") are the same to
    // every key here).
    std::vector<EnvEntry> environment(std::string_view game, bool includeDefaults) const {
        const Table table = this->table(game);
        std::vector<EnvEntry> out;
        for (const Entry& entry : table.entries) {
            const KeyInfo& key = Info(entry.id);
            if (key.env.empty()) continue;
            if (entry.overridden || includeDefaults) out.push_back({std::string(key.env), entry.value});
        }
        return out;
    }

private:
    SettingsStore* store_;
};

}  // namespace rx::launcher
