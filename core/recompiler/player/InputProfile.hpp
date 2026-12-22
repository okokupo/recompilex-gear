#pragma once

#include <array>
#include <bit>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>

namespace rx::player {

inline constexpr std::array<std::string_view, 21> ControllerButtons{
    "a", "b", "x", "y", "back", "start", "leftshoulder", "rightshoulder", "leftstick", "rightstick", "dpup",
    "dpright", "dpdown", "dpleft", "guide", "misc1", "paddle1", "paddle2", "paddle3", "paddle4", "touchpad",
};

inline constexpr std::array<std::string_view, ControllerButtons.size()> ControllerButtonLabels{
    "A", "B", "X", "Y", "返回键", "开始键", "左肩键", "右肩键", "左摇杆按下", "右摇杆按下",
    "方向键 上", "方向键 右", "方向键 下", "方向键 左", "Home 键", "Misc 1（Pro 2 的 Capture 键 / Xbox 的 Share 键）",
    "背键 1：Pro 2 左背键 GL / 四背键手柄右上", "背键 2：Pro 2 右背键 GR / 四背键手柄左上", "背键 3：四背键手柄右下（Pro 2 没有）",
    "背键 4：四背键手柄左下（Pro 2 没有）", "触摸板",
};

inline constexpr std::string_view NoneTarget = "None";
inline constexpr std::array<std::string_view, 16> PadButtons{
    "Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2", "L3", "R3", "Options", "Up", "Right", "Down", "Left", "TouchPad",
};

inline constexpr std::array<std::string_view, 16> PadButtonLabels{
    "✕", "○", "□", "△", "L1", "R1", "L2", "R2", "L3", "R3", "Options", "上", "右", "下", "左", "触摸板",
};
static_assert(std::size(PadButtonLabels) == std::size(PadButtons));

inline constexpr std::array<std::string_view, ControllerButtons.size()> ControllerButtonDefaults{
    "Cross", "Circle", "Square", "Triangle", "TouchPad", "Options", "L1", "R1", "L3", "R3", "Up", "Right", "Down", "Left",
    "None", "None", "None", "None", "None", "None", "TouchPad",
};

inline constexpr std::size_t NoneTargetIndex = PadButtons.size();
inline constexpr std::size_t UnknownTargetIndex = PadButtons.size() + 1;

inline bool IsSpace(char character) {
    return character == ' ' || character == '\t' || character == '\n' || character == '\v' || character == '\f' || character == '\r';
}

inline std::string_view Trim(std::string_view text) {
    while (!text.empty() && IsSpace(text.front())) text.remove_prefix(1);
    while (!text.empty() && IsSpace(text.back())) text.remove_suffix(1);
    return text;
}

inline char AsciiUpper(char character) {
    return character >= 'a' && character <= 'z' ? static_cast<char>(character - 'a' + 'A') : character;
}

inline bool AsciiEqualIgnoreCase(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (std::size_t index = 0; index < left.size(); ++index)
        if (AsciiUpper(left[index]) != AsciiUpper(right[index])) return false;
    return true;
}

inline std::string_view CanonicalControllerButton(std::string_view name) {
    for (const auto button : ControllerButtons)
        if (AsciiEqualIgnoreCase(button, name)) return button;
    return {};
}

inline std::string_view CanonicalPadButton(std::string_view name) {
    if (AsciiEqualIgnoreCase(name, NoneTarget)) return NoneTarget;
    for (const auto button : PadButtons)
        if (AsciiEqualIgnoreCase(button, name)) return button;
    return {};
}

inline std::size_t ControllerButtonIndex(std::string_view controllerButton) {
    for (std::size_t index = 0; index < ControllerButtons.size(); ++index)
        if (ControllerButtons[index] == controllerButton) return index;
    return ControllerButtons.size();
}

inline std::size_t TargetIndex(std::string_view target) {
    for (std::size_t index = 0; index < PadButtons.size(); ++index)
        if (PadButtons[index] == target) return index;
    return target == NoneTarget ? NoneTargetIndex : UnknownTargetIndex;
}

struct IniLine {
    std::string_view text;
    std::string_view ending;
    std::string_view prefix;
};

class IniReader {
public:
    explicit IniReader(std::string_view text) : remaining_(text) {}

    bool Next(IniLine& line) {
        if (remaining_.empty()) return false;
        std::string_view raw = remaining_;
        std::string_view ending;
        const auto newline = remaining_.find('\n');
        if (newline == std::string_view::npos) remaining_ = {};
        else {
            raw = remaining_.substr(0, newline);
            ending = "\n";
            remaining_.remove_prefix(newline + 1);
        }
        if (!raw.empty() && raw.back() == '\r') {
            raw.remove_suffix(1);
            ending = newline == std::string_view::npos ? "\r" : "\r\n";
        }
        if (raw.find('\0') != std::string_view::npos) nul_ = true;
        if (raw.find('\r') != std::string_view::npos) lone_carriage_return_ = true;
        line.prefix = {};
        line.text = raw;
        if (first_ && raw.starts_with("\xEF\xBB\xBF")) {
            line.prefix = raw.substr(0, 3);
            line.text = raw.substr(3);
        }
        first_ = false;
        line.ending = ending;
        return true;
    }

    bool HasNul() const { return nul_; }
    bool HasLoneCarriageReturn() const { return lone_carriage_return_; }

private:
    std::string_view remaining_;
    bool first_ = true;
    bool nul_ = false;
    bool lone_carriage_return_ = false;
};

inline constexpr std::array<std::string_view, 6> ChordActionNames{
    "TogglePerformanceOverlay", "ShowPadStatus", "VolumeUp", "VolumeDown", "ToggleMute", "ReloadInputMapping",
};

inline constexpr std::array<std::string_view, std::size(ChordActionNames)> ChordActionLabels{
    "性能浮层", "手柄状态", "音量 +", "音量 −", "静音", "重载映射",
};
static_assert(std::size(ChordActionLabels) == std::size(ChordActionNames));

using ChordMask = std::uint32_t;

inline constexpr ChordMask PadButtonBit(std::size_t index) {
    return static_cast<ChordMask>(1) << index;
}

inline constexpr int MaxStickDeadzonePercent = 90;

inline constexpr std::array<std::string_view, 2> StickDeadzoneNames{"LeftStickDeadzone", "RightStickDeadzone"};

inline constexpr std::array<std::string_view, 2> StickDeadzoneLabels{"左摇杆", "右摇杆"};

inline constexpr std::array<int, 8> StickDeadzoneLevels{0, 5, 10, 15, 20, 25, 30, 40};

struct IniEntry {
    std::string_view name;
    std::string_view value;
};

inline IniEntry IniEntryOfLine(std::string_view line) {
    const auto comment = line.find_first_of("#;");
    const auto content = Trim(line.substr(0, comment));
    const auto separator = content.find('=');
    if (separator == std::string_view::npos) return {};
    return {Trim(content.substr(0, separator)), Trim(content.substr(separator + 1))};
}

inline int DeadzonePercent(std::string_view value) {
    int parsed = 0;
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, parsed);
    if (result.ec != std::errc{} || result.ptr != end || parsed < 0 || parsed > MaxStickDeadzonePercent) return -1;
    return parsed;
}

inline bool IsPadSource(std::string_view value) {
    const auto colon = value.find(':');
    return colon != std::string_view::npos && AsciiEqualIgnoreCase(Trim(value.substr(0, colon)), "PAD");
}

struct ChordValue {
    ChordMask bits = 0;
    bool valid = false;
};

inline ChordValue ChordOfValue(std::string_view value) {
    ChordValue result;
    const auto colon = value.find(':');
    if (colon == std::string_view::npos) return result;
    result.valid = true;
    std::string_view rest = value.substr(colon + 1);
    while (true) {
        const auto plus = rest.find('+');
        const auto part = Trim(plus == std::string_view::npos ? rest : rest.substr(0, plus));
        const auto button = CanonicalPadButton(part);
        if (button.empty() || button == NoneTarget) result.valid = false;
        else result.bits |= PadButtonBit(TargetIndex(button));
        if (plus == std::string_view::npos) break;
        rest = rest.substr(plus + 1);
    }
    return result;
}

inline std::string ChordText(ChordMask bits) {
    std::string text;
    for (std::size_t index = 0; index < PadButtons.size(); ++index) {
        if ((bits & PadButtonBit(index)) == 0) continue;
        if (!text.empty()) text.push_back('+');
        text.append(PadButtons[index]);
    }
    return text;
}

inline bool NamesStickDeadzone(std::string_view line, std::size_t stick) {
    return AsciiEqualIgnoreCase(IniEntryOfLine(line).name, StickDeadzoneNames[stick]);
}

inline bool IsChordLine(std::string_view line, std::size_t action) {
    const auto entry = IniEntryOfLine(line);
    return AsciiEqualIgnoreCase(entry.name, ChordActionNames[action]) && IsPadSource(entry.value);
}

struct StickDeadzoneAssignment {
    bool present = false;
    bool valid = false;
    int percent = 0;
};

struct ChordAssignment {
    bool present = false;
    ChordValue value;
};

inline std::string_view ControllerButtonOfLine(std::string_view line, std::string_view& value) {
    value = {};
    const auto comment = line.find_first_of("#;");
    const auto content = Trim(line.substr(0, comment));
    if (content.empty()) return {};
    const auto separator = content.find('=');
    if (separator == std::string_view::npos) return {};
    const auto actionName = Trim(content.substr(0, separator));
    value = Trim(content.substr(separator + 1));
    const auto colon = actionName.find(':');
    if (colon == std::string_view::npos || !AsciiEqualIgnoreCase(Trim(actionName.substr(0, colon)), "SDLButton")) return {};
    return CanonicalControllerButton(Trim(actionName.substr(colon + 1)));
}

struct ControllerButtonAssignment {
    bool present = false;
    bool valid = false;
    std::string_view target;
};

enum class TargetSource { Profile, SharedFile, Default, Invalid };

struct EffectiveTarget {
    std::string_view target;
    TargetSource source = TargetSource::Default;
};

class InputProfile {
public:
    InputProfile() = default;
    explicit InputProfile(std::string_view text) : text_(text) { Read(); }

    const std::string& text() const { return text_; }

    std::string_view SaveBlockedReason() const {
        return unsafe_to_rewrite_ ? std::string_view{"配置文件里有无法识别的字符，请在电脑上用文本编辑器另存后再试。"} : std::string_view{};
    }

    ControllerButtonAssignment Assignment(std::string_view controllerButton) const {
        const auto index = ControllerButtonIndex(CanonicalControllerButton(controllerButton));
        return index < assignments_.size() ? assignments_[index] : ControllerButtonAssignment{};
    }

    EffectiveTarget Effective(std::string_view controllerButton, const InputProfile& inherited) const {
        const auto assignment = inherited.Assignment(controllerButton);
        return Effective(controllerButton, assignment.present && assignment.valid ? assignment.target : std::string_view{});
    }

    EffectiveTarget Effective(std::string_view controllerButton, std::string_view inherited) const {
        const auto index = ControllerButtonIndex(CanonicalControllerButton(controllerButton));
        EffectiveTarget result;
        if (index >= ControllerButtons.size()) {
            result.source = TargetSource::Invalid;
            return result;
        }
        const auto& assignment = assignments_[index];
        if (assignment.present) {
            result.source = assignment.valid ? TargetSource::Profile : TargetSource::Invalid;
            result.target = assignment.valid ? assignment.target : std::string_view{};
        } else if (!inherited.empty()) {
            result.source = TargetSource::SharedFile;
            result.target = inherited;
        } else {
            result.target = ControllerButtonDefaults[index];
        }
        return result;
    }

    std::string WithAssignment(std::string_view controllerButton, std::string_view target) const {
        const auto button = CanonicalControllerButton(controllerButton);
        const auto destination = CanonicalPadButton(target);
        if (button.empty() || (!target.empty() && destination.empty())) return text_;
        std::string output;
        output.reserve(text_.size() + 32);
        IniReader reader(text_);
        IniLine line;
        bool listed = false;
        while (reader.Next(line)) {
            std::string_view value;
            if (ControllerButtonOfLine(line.text, value) != button) {
                output.append(line.prefix).append(line.text).append(line.ending);
                continue;
            }
            if (listed || destination.empty()) continue;
            listed = true;
            output.append(line.prefix).append("SDLButton:").append(button).append(" = ").append(destination);
            const auto comment = line.text.find_first_of("#;");
            if (comment != std::string_view::npos) {
                output.push_back(' ');
                output.append(line.text.substr(comment));
            }
            output.append(line.ending);
        }
        if (!listed && !destination.empty()) {
            if (!output.empty() && output.back() != '\n') output.push_back('\n');
            output.append("SDLButton:").append(button).append(" = ").append(destination).append(Newline());
        }
        return output;
    }

    StickDeadzoneAssignment StickDeadzone(std::size_t stick) const {
        return stick < deadzones_.size() ? deadzones_[stick] : StickDeadzoneAssignment{};
    }

    ChordAssignment Chord(std::size_t action) const {
        return action < chords_.size() ? chords_[action] : ChordAssignment{};
    }

    std::string WithStickDeadzone(std::size_t stick, int percent) const {
        if (stick >= StickDeadzoneNames.size() || percent < 0 || percent > MaxStickDeadzonePercent) return text_;
        const std::string replacement = percent == 0 ? std::string{}
                                                    : std::string(StickDeadzoneNames[stick]) + " = " + std::to_string(percent);
        return WithLines([stick](std::string_view line) { return NamesStickDeadzone(line, stick); }, replacement);
    }

    std::string WithChord(std::size_t action, ChordMask bits) const {
        if (action >= ChordActionNames.size() || (bits >> PadButtons.size()) != 0) return text_;
        std::string replacement;
        if (std::popcount(bits) >= 2) replacement = std::string(ChordActionNames[action]) + " = PAD:" + ChordText(bits);
        return WithLines([action](std::string_view line) { return IsChordLine(line, action); }, replacement);
    }

    std::string WithoutChords() const {
        return WithLines(
            [](std::string_view line) {
                const auto entry = IniEntryOfLine(line);
                if (!IsPadSource(entry.value)) return false;
                for (const auto name : ChordActionNames)
                    if (AsciiEqualIgnoreCase(entry.name, name)) return true;
                return false;
            },
            std::string{});
    }

private:
    std::string_view Newline() const { return text_.find("\r\n") != std::string_view::npos ? "\r\n" : "\n"; }

    template <typename Predicate>
    std::string WithLines(Predicate isOurs, const std::string& replacement) const {
        std::string output;
        output.reserve(text_.size() + replacement.size() + 32);
        IniReader reader(text_);
        IniLine line;
        bool listed = false;
        while (reader.Next(line)) {
            if (!isOurs(line.text)) {
                output.append(line.prefix).append(line.text).append(line.ending);
                continue;
            }
            if (listed || replacement.empty()) continue;
            listed = true;
            output.append(line.prefix).append(replacement);
            const auto comment = line.text.find_first_of("#;");
            if (comment != std::string_view::npos) {
                output.push_back(' ');
                output.append(line.text.substr(comment));
            }
            output.append(line.ending);
        }
        if (!listed && !replacement.empty()) {
            if (!output.empty() && output.back() != '\n') output.push_back('\n');
            output.append(replacement).append(Newline());
        }
        return output;
    }

    void Read() {
        IniReader reader(text_);
        IniLine line;
        while (reader.Next(line)) {
            std::string_view value;
            const auto index = ControllerButtonIndex(ControllerButtonOfLine(line.text, value));
            if (index < assignments_.size()) {
                const auto destination = CanonicalPadButton(value);
                auto& assignment = assignments_[index];
                if (assignment.present) assignment.valid = false;
                else {
                    assignment.present = true;
                    assignment.valid = !destination.empty();
                    assignment.target = destination;
                }
                continue;
            }
            ReadSetting(line.text);
        }
        unsafe_to_rewrite_ = reader.HasNul() || reader.HasLoneCarriageReturn();
    }

    void ReadSetting(std::string_view line) {
        const auto entry = IniEntryOfLine(line);
        for (std::size_t stick = 0; stick < StickDeadzoneNames.size(); ++stick) {
            if (!AsciiEqualIgnoreCase(entry.name, StickDeadzoneNames[stick])) continue;
            auto& assignment = deadzones_[stick];
            if (assignment.present) assignment.valid = false;
            else {
                assignment.present = true;
                assignment.percent = DeadzonePercent(entry.value);
                assignment.valid = assignment.percent >= 0;
            }
            return;
        }
        for (std::size_t action = 0; action < ChordActionNames.size(); ++action) {
            if (!AsciiEqualIgnoreCase(entry.name, ChordActionNames[action]) || !IsPadSource(entry.value)) continue;
            chords_[action].present = true;
            chords_[action].value = ChordOfValue(entry.value);
            return;
        }
    }

    std::string text_;
    bool unsafe_to_rewrite_ = false;
    std::array<ControllerButtonAssignment, ControllerButtons.size()> assignments_{};
    std::array<StickDeadzoneAssignment, StickDeadzoneNames.size()> deadzones_{};
    std::array<ChordAssignment, ChordActionNames.size()> chords_{};
};

}  // namespace rx::player
