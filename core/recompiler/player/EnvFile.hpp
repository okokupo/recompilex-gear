// RxPlayer: an env.txt — one NAME=VALUE per line, the equivalent of nxnative's Documents/env.txt — parsed and checked
// against the same rules as LauncherSettings.hpp. Plain C++ with no file access: Player.mm reads the text and makes the
// `setenv` calls; EnvFile.hpp only produces lists.
//
// Priority (nxnative's rule, docs/settings.md:370): a variable the file sets wins over the player's settings page and
// over the default, and the page shows that row greyed out. Whether to adopt it is the caller's decision; this header
// offers ApplyFileOverrides for the final list and FileSets for the greyed-out rows.
//
// A value the game would refuse is never passed on: its line is reported with its number and the reason
// (Result::invalid, FormatReport), and the valid lines still apply. A NAME the key table does not know passes on with a
// warning by default, because the documentation's table may not list every variable.
//
// Syntax (nxnative's main.m:164-181 plus the common dotenv forms):
//  * line breaks are LF, CRLF or CR; a UTF-8 BOM at the very start is skipped; blank lines are ignored.
//  * `#` and `;` start a comment as the first non-blank character of a line. There are no end-of-line comments: in
//    `KEY=50 # half` the value is `50 # half`, which the key's rule then refuses and reports.
//  * spaces and tabs around NAME and VALUE are dropped. An optional `export ` prefix is dropped.
//  * NAME is letters, digits and underscores, not starting with a digit.
//  * VALUE may be in single or double quotes (the pair is dropped; what is inside is literal, `=` and `#` included).
//    A quote that opens and does not close is refused. Nothing else is interpreted: no escapes, no variables.
//  * A line with no `=`, a line with no NAME, a line over 4 KiB, a line holding NUL or a control character in its
//    value, and an input over 1 MiB are refused and reported.
//  * A NAME that appears twice: the later line wins and a warning names both lines.
#pragma once

#include "LauncherSettings.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rx::launcher::envfile {

enum class UnknownKeyPolicy : std::uint8_t { WarnAndPass, Reject };

struct Options {
    UnknownKeyPolicy unknownKeys = UnknownKeyPolicy::WarnAndPass;
    std::size_t maxLineBytes = 4096;
};

// Which NAMEs are known and whether their VALUE is one the game takes. LauncherSettings' table is one implementation
// (SettingsKeys below); `error` is a sentence for the user when false is returned.
class KeyValidator {
public:
    virtual ~KeyValidator() = default;
    virtual bool knows(std::string_view name) const = 0;
    virtual bool check(std::string_view name, std::string_view value, std::string& error) const = 0;
};

class SettingsKeys final : public KeyValidator {
public:
    bool knows(std::string_view name) const override { return FindSettingByEnv(name).has_value(); }
    bool check(std::string_view name, std::string_view value, std::string& error) const override {
        const std::optional<SettingId> id = FindSettingByEnv(name);
        if (!id) return false;
        const Validation checked = Validate(*id, value);
        error = checked.error;
        return checked.ok;
    }
};

struct Pair {
    std::string name;
    std::string value;
    std::size_t line;  // the line that set it, 1-based
};

struct Problem {
    std::size_t line;
    std::string text;    // the line as written, CR dropped
    std::string reason;  // Chinese
};

struct Notice {
    std::size_t line;
    std::string name;
    std::string reason;  // Chinese
};

struct Result {
    std::vector<Pair> pairs;       // valid, in order of first appearance
    std::vector<Problem> invalid;  // lines refused: syntax, or a value the game would refuse
    std::vector<Notice> warnings;  // unknown names passed on, duplicates
    std::size_t lines = 0;         // lines in the input, blank and comment lines included

    bool ok() const { return invalid.empty(); }
    const Pair* find(std::string_view name) const {
        const auto it = std::find_if(pairs.begin(), pairs.end(), [&](const Pair& pair) { return pair.name == name; });
        return it == pairs.end() ? nullptr : &*it;
    }
};

namespace detail {

inline constexpr std::size_t kMaxInputBytes = 1024 * 1024;
inline constexpr std::string_view kBlanks = " \t";

inline std::string_view TrimLeft(std::string_view text) {
    const std::size_t at = text.find_first_not_of(kBlanks);
    return at == std::string_view::npos ? std::string_view{} : text.substr(at);
}

inline std::string_view TrimRight(std::string_view text) {
    const std::size_t at = text.find_last_not_of(kBlanks);
    return at == std::string_view::npos ? std::string_view{} : text.substr(0, at + 1);
}

inline std::string_view Trim(std::string_view text) { return TrimRight(TrimLeft(text)); }

inline bool HasControl(std::string_view value) {
    for (const unsigned char c : value)
        if (c < 0x20 && c != '\t') return true;
    return false;
}

}  // namespace detail

inline Result Parse(std::string_view text, const KeyValidator& keys, const Options& options = {}) {
    Result result;
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    if (text.size() > detail::kMaxInputBytes) {
        result.invalid.push_back({1, {}, "文件超过 1 MiB，没有读取"});
        return result;
    }
    std::map<std::string, std::size_t, std::less<>> index;  // NAME → its place in pairs
    std::size_t position = 0;
    while (position < text.size()) {
        const std::size_t begin = position;
        while (position < text.size() && text[position] != '\n' && text[position] != '\r') ++position;
        std::string_view raw = text.substr(begin, position - begin);
        if (position < text.size()) {
            const char breakChar = text[position];
            ++position;
            if (breakChar == '\r' && position < text.size() && text[position] == '\n') ++position;
        }
        const std::size_t line = ++result.lines;
        const auto refuse = [&](std::string_view reason) { result.invalid.push_back({line, std::string(raw), std::string(reason)}); };
        const auto warn = [&](std::string_view name, std::string reason) { result.warnings.push_back({line, std::string(name), std::move(reason)}); };

        if (raw.find('\0') != std::string_view::npos) {
            refuse("含 NUL 字节");
            continue;
        }
        if (raw.size() > options.maxLineBytes) {
            refuse("行太长（超过 " + std::to_string(options.maxLineBytes) + " 字节）");
            continue;
        }
        std::string_view body = detail::Trim(raw);
        if (body.empty() || body.front() == '#' || body.front() == ';') continue;
        if (body.starts_with("export ") || body.starts_with("export\t")) body = detail::TrimLeft(body.substr(7));
        const std::size_t eq = body.find('=');
        if (eq == std::string_view::npos) {
            refuse("缺少 =（只写变量名不算赋值）");
            continue;
        }
        const std::string_view name = detail::TrimRight(body.substr(0, eq));
        if (name.empty()) {
            refuse("缺少变量名");
            continue;
        }
        if (!ValidSettingName(name)) {
            refuse("变量名只能由字母、数字和下划线组成，且不能以数字开头");
            continue;
        }
        std::string_view value = detail::TrimLeft(body.substr(eq + 1));
        if (!value.empty() && (value.front() == '"' || value.front() == '\'')) {
            const char quote = value.front();
            const std::size_t close = value.find(quote, 1);
            if (close == std::string_view::npos) {
                refuse("引号不成对");
                continue;
            }
            if (!detail::Trim(value.substr(close + 1)).empty()) {
                refuse("引号后面还有内容");
                continue;
            }
            value = value.substr(1, close - 1);
        } else {
            value = detail::TrimRight(value);
        }
        if (detail::HasControl(value)) {
            refuse("值里有控制字符");
            continue;
        }
        if (keys.knows(name)) {
            std::string error;
            if (!keys.check(name, value, error)) {
                refuse("值无效：" + error);
                continue;
            }
        } else if (options.unknownKeys == UnknownKeyPolicy::Reject) {
            refuse("文档表里没有这个变量，已拒绝");
            continue;
        } else {
            warn(name, "文档表里没有这个变量，原样放行");
        }
        const auto place = index.find(name);
        if (place != index.end()) {
            Pair& earlier = result.pairs[place->second];
            warn(name, "重复的变量，覆盖了第 " + std::to_string(earlier.line) + " 行的值");
            earlier.value = std::string(value);
            earlier.line = line;
        } else {
            index.emplace(std::string(name), result.pairs.size());
            result.pairs.push_back({std::string(name), std::string(value), line});
        }
    }
    return result;
}

// The (name, value) list to hand to setenv — the valid lines only; a refused line is never in it.
inline std::vector<EnvEntry> SetenvList(const Result& result) {
    std::vector<EnvEntry> out;
    for (const Pair& pair : result.pairs) out.push_back({pair.name, pair.value});
    return out;
}

inline bool FileSets(const Result& file, std::string_view name) { return file.find(name) != nullptr; }

// The page's list with the file's variables put over it: a name the file sets takes the file's value, a name only the
// file has is appended. This is nxnative's rule (the file wins); the caller decides whether to call it.
inline std::vector<EnvEntry> ApplyFileOverrides(const Result& file, const std::vector<EnvEntry>& page) {
    std::vector<EnvEntry> out = page;
    for (const Pair& pair : file.pairs) {
        const auto it = std::find_if(out.begin(), out.end(), [&](const EnvEntry& entry) { return entry.name == pair.name; });
        if (it == out.end()) out.push_back({pair.name, pair.value});
        else it->value = pair.value;
    }
    return out;
}

// What to show or log: nothing when there is nothing to report.
inline std::string FormatReport(const Result& result) {
    if (result.invalid.empty() && result.warnings.empty()) return {};
    std::string out = "env.txt：共 " + std::to_string(result.lines) + " 行，" + std::to_string(result.pairs.size()) + " 项生效，" +
        std::to_string(result.invalid.size()) + " 行无效，" + std::to_string(result.warnings.size()) + " 条警告";
    for (const Problem& problem : result.invalid) {
        out += "\n  无效 — 第 " + std::to_string(problem.line) + " 行：" + problem.text + " —— " + problem.reason;
    }
    for (const Notice& notice : result.warnings) {
        out += "\n  警告 — 第 " + std::to_string(notice.line) + " 行：" + notice.name + " —— " + notice.reason;
    }
    return out;
}

}  // namespace rx::launcher::envfile
