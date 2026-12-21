// RxPlayer: reads and edits the `SDLButton:` lines, the two stick deadzones and the `PAD:` chords of an anyps5-input profile
// and leaves every other line alone.
//
// The file format is the one Pad::ApplyInputMapping parses (core/libs/prx/libSceVideoOut/src/InputMapping.cpp, described in
// docs/user/INPUT_MAPPING.md under "Controller button remapping"): `SDLButton:<SDL button> = <button or None>`,
// `LeftStickDeadzone = <0 to 90>`, `RightStickDeadzone = <0 to 90>` and `<emulator action> = PAD:<button>[+<button>...]`. A
// line the game rejects stops it when video output starts, so the editor writes names from the tables below only and never
// rewrites a line it does not understand.
//
// Plain C++ so that a host compiler can test it; Player.mm keeps the file access and the NSString conversion.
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

// The entries of map_StringForControllerButton in SDL2 74be4c28 (src/joystick/SDL_gamecontroller.c), the commit
// 3rdparty/SDL2 pins. InputMapping.cpp:416-419 takes the name after the colon of a `SDLButton:` line and resolves it with
// SDL_GameControllerGetButtonFromString, which compares them with SDL_strcasecmp.
inline constexpr std::array<std::string_view, 21> ControllerButtons{
    "a", "b", "x", "y", "back", "start", "leftshoulder", "rightshoulder", "leftstick", "rightstick", "dpup",
    "dpright", "dpdown", "dpleft", "guide", "misc1", "paddle1", "paddle2", "paddle3", "paddle4", "touchpad",
};

// What the menu calls them, in the same order.
inline constexpr std::array<std::string_view, ControllerButtons.size()> ControllerButtonLabels{
    "A", "B", "X", "Y", "返回键", "开始键", "左肩键", "右肩键", "左摇杆按下", "右摇杆按下",
    "方向键 上", "方向键 右", "方向键 下", "方向键 左", "Home 键", "Misc 1", "背键 1", "背键 2", "背键 3", "背键 4",
    "触摸板",
};

// Pad::parsePadButton (InputMapping.cpp:124-143) accepts these after uppercasing the name; InputMapping.cpp:424 maps "None" to
// PadButton::None.
inline constexpr std::string_view NoneTarget = "None";
inline constexpr std::array<std::string_view, 16> PadButtons{
    "Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2", "L3", "R3", "Options", "Up", "Right", "Down", "Left", "TouchPad",
};

// What the menu calls the entries of PadButtons, in the same order. For display only: a profile file gets the PadButtons
// spelling.
inline constexpr std::array<std::string_view, 16> PadButtonLabels{
    "✕", "○", "□", "△", "L1", "R1", "L2", "R2", "L3", "R3", "Options", "上", "右", "下", "左", "触摸板",
};
static_assert(std::size(PadButtonLabels) == std::size(PadButtons));

// DefaultControllerButtons (PadInput.cpp:41-59) assigns these when neither file mentions the button and leaves the rest at
// PadButton::None. Back sends None instead on a controller with a PlayStation layout (PadInput.cpp:481-482).
inline constexpr std::array<std::string_view, ControllerButtons.size()> ControllerButtonDefaults{
    "Cross", "Circle", "Square", "Triangle", "TouchPad", "Options", "L1", "R1", "L3", "R3", "Up", "Right", "Down", "Left",
    "None", "None", "None", "None", "None", "None", "TouchPad",
};

// The row of a target in the target list: 0 to 15 for PadButtons, 16 for None, 17 when the target is neither.
inline constexpr std::size_t NoneTargetIndex = PadButtons.size();
inline constexpr std::size_t UnknownTargetIndex = PadButtons.size() + 1;

inline bool IsSpace(char character) {
    return character == ' ' || character == '\t' || character == '\n' || character == '\v' || character == '\f' || character == '\r';
}

// trim() of InputMapping.cpp:79-83, whose std::isspace runs in the "C" locale.
inline std::string_view Trim(std::string_view text) {
    while (!text.empty() && IsSpace(text.front())) text.remove_prefix(1);
    while (!text.empty() && IsSpace(text.back())) text.remove_suffix(1);
    return text;
}

inline char AsciiUpper(char character) {
    return character >= 'a' && character <= 'z' ? static_cast<char>(character - 'a' + 'A') : character;
}

// The comparison upper() makes in InputMapping.cpp:71-76 for names built from ASCII letters.
inline bool AsciiEqualIgnoreCase(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (std::size_t index = 0; index < left.size(); ++index)
        if (AsciiUpper(left[index]) != AsciiUpper(right[index])) return false;
    return true;
}

// The table's spelling of an SDL controller button, or empty when the game rejects the name.
inline std::string_view CanonicalControllerButton(std::string_view name) {
    for (const auto button : ControllerButtons)
        if (AsciiEqualIgnoreCase(button, name)) return button;
    return {};
}

// "None" or the table's spelling of a PlayStation button, or empty when the game rejects the value.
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

// One line of an INI file as std::getline reads it (InputMapping.cpp:405-407): cut at '\n', with the trailing '\r' of a CRLF
// ending and the byte-order mark of the first line taken off, and the pieces kept so that the text can be rebuilt as it was.
struct IniLine {
    std::string_view text;    // the line without its ending and without a byte-order mark
    std::string_view ending;  // "", "\n", "\r" or "\r\n"
    std::string_view prefix;  // the byte-order mark of the first line, when it has one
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

private:
    std::string_view remaining_;
    bool first_ = true;
};

// The emulator actions a `PAD:` chord can trigger (isEmulatorAction, InputMapping.cpp:110-122) that the player lists. The
// other two, ToggleFullscreen and Screenshot, are left out: Screenshot saves beside the executable (Screenshot.cpp:30-40)
// unless ANYPS5_SCREENSHOTS names a folder, which the player does not set, and a full-screen toggle has nothing to switch on
// a device whose window fills the screen.
// findAction (InputMapping.cpp:85-91) compares these names without regard to case; a file gets this spelling.
inline constexpr std::array<std::string_view, 6> ChordActionNames{
    "TogglePerformanceOverlay", "ShowPadStatus", "VolumeUp", "VolumeDown", "ToggleMute", "ReloadInputMapping",
};

// What the menu calls the entries of ChordActionNames, in the same order. For display only.
inline constexpr std::array<std::string_view, std::size(ChordActionNames)> ChordActionLabels{
    "性能浮层", "手柄状态", "音量 +", "音量 −", "静音", "重载映射",
};
static_assert(std::size(ChordActionLabels) == std::size(ChordActionNames));

// The buttons of a chord as bits over PadButtons: bit `index` is set when PadButtons[index] is one of them. The editor's own
// numbering; the game's PadButton values never leave InputMapping.cpp.
using ChordMask = std::uint32_t;

inline constexpr ChordMask PadButtonBit(std::size_t index) {
    return static_cast<ChordMask>(1) << index;
}

// parseDeadzonePercent (InputMapping.cpp:294-302) accepts a whole number from 0 to Pad::MaxStickDeadzonePercent and makes the
// game reject the file for anything else. Pad::MaxStickDeadzonePercent is 90 (InputMapping.hpp:26).
inline constexpr int MaxStickDeadzonePercent = 90;

// Two entries of settingNames (InputMapping.cpp:270-271); findSetting (InputMapping.cpp:286-292) compares them without regard
// to case. The built-in deadzone is 0 (InputMapping.hpp:31-32), so the menu's 0 removes the line instead of writing one.
inline constexpr std::array<std::string_view, 2> StickDeadzoneNames{"LeftStickDeadzone", "RightStickDeadzone"};

// What the menu calls the entries of StickDeadzoneNames, in the same order.
inline constexpr std::array<std::string_view, 2> StickDeadzoneLabels{"左摇杆", "右摇杆"};

// The deadzones the menu offers, in percent.
inline constexpr std::array<int, 8> StickDeadzoneLevels{0, 5, 10, 15, 20, 25, 30, 40};

// The name and the value of a `name = value` line, as applyInputStream (InputMapping.cpp:408-414) reads them: the line cut
// at its first '#' or ';', trimmed, and both empty when what is left has no '='.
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

// parseDeadzonePercent for a value that is trimmed already, or -1 when the game rejects the value.
inline int DeadzonePercent(std::string_view value) {
    int parsed = 0;
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, parsed);
    if (result.ec != std::errc{} || result.ptr != end || parsed < 0 || parsed > MaxStickDeadzonePercent) return -1;
    return parsed;
}

// True when `value` is a `PAD:` source as parseSource (InputMapping.cpp:178-182) splits it: the text before the first colon,
// trimmed, spells PAD in any case. parsePadChord (InputMapping.cpp:145-157) then reads what follows the colon.
inline bool IsPadSource(std::string_view value) {
    const auto colon = value.find(':');
    return colon != std::string_view::npos && AsciiEqualIgnoreCase(Trim(value.substr(0, colon)), "PAD");
}

// What a `PAD:` value names, as parsePadChord reads it: every PadButtons entry of it, a repeated one too. `valid` is false
// when the game rejects the value, since parsePadButton (InputMapping.cpp:124-143) takes a PadButtons name and nothing else.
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

// The buttons of a chord in the file's spelling, joined for a `PAD:` value, in the order of PadButtons.
inline std::string ChordText(ChordMask bits) {
    std::string text;
    for (std::size_t index = 0; index < PadButtons.size(); ++index) {
        if ((bits & PadButtonBit(index)) == 0) continue;
        if (!text.empty()) text.push_back('+');
        text.append(PadButtons[index]);
    }
    return text;
}

// The line names the deadzone setting of `stick` (0 left, 1 right).
inline bool NamesStickDeadzone(std::string_view line, std::size_t stick) {
    return AsciiEqualIgnoreCase(IniEntryOfLine(line).name, StickDeadzoneNames[stick]);
}

// The line binds the emulator action `action` of ChordActionNames to a `PAD:` chord.
inline bool IsChordLine(std::string_view line, std::size_t action) {
    const auto entry = IniEntryOfLine(line);
    return AsciiEqualIgnoreCase(entry.name, ChordActionNames[action]) && IsPadSource(entry.value);
}

// What a file says about one stick's deadzone.
struct StickDeadzoneAssignment {
    bool present = false;  // the file has a line naming the setting
    bool valid = false;    // present, its value is one parseDeadzonePercent accepts, and the line is the only one (InputMapping.cpp:441-443)
    int percent = 0;       // the value when valid
};

// What a file says about the chord of one action: what the last `PAD:` line the file has for it names. The game keeps every
// such line (InputMapping.cpp:462-471); an edit replaces them all with one.
struct ChordAssignment {
    bool present = false;  // the file has a `PAD:` line for the action
    ChordValue value;      // what its last such line names
};

// The SDL button a `SDLButton:` line assigns, in table spelling, and the line's trimmed value. InputMapping.cpp:407-419 decides
// the same way, so an empty button means the line is something else or a line the game rejects; such a line is kept as it is.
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

// What a file says about one controller button.
struct ControllerButtonAssignment {
    bool present = false;     // the file has a `SDLButton:` line for the button
    bool valid = false;       // present, the line has a value the game accepts, and it is the only one (InputMapping.cpp:420-422)
    std::string_view target;  // "None" or a PadButtons entry when valid, else empty
};

// Where the target the game uses for a button comes from.
enum class TargetSource { Profile, SharedFile, Default, Invalid };

struct EffectiveTarget {
    std::string_view target;  // empty when the source is Invalid
    TargetSource source = TargetSource::Default;
};

// The `SDLButton:` assignments of one ini file.
class InputProfile {
public:
    InputProfile() = default;
    explicit InputProfile(std::string_view text) : text_(text) { Read(); }

    const std::string& text() const { return text_; }

    ControllerButtonAssignment Assignment(std::string_view controllerButton) const {
        const auto index = ControllerButtonIndex(CanonicalControllerButton(controllerButton));
        return index < assignments_.size() ? assignments_[index] : ControllerButtonAssignment{};
    }

    // The target the game uses for the button: the file's line, else the line of `inherited` (the shared file), else the
    // built-in default.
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

    // The file after `controllerButton` is assigned to `target` ("None" or a PadButtons entry) or, for an empty target, after
    // its line is removed. Every other line is kept byte for byte, and a comment on the replaced line stays with it. A second
    // line for the same button goes too, since the game rejects the file for it. A name outside the tables changes nothing.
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

    // The file after the deadzone of `stick` (0 left, 1 right) is `percent`, one of StickDeadzoneLevels. 0, the built-in
    // value, takes the setting's lines out, since the game rejects a file that names it twice (InputMapping.cpp:443); any
    // other value rewrites the first of them and drops the rest, or adds a line. Every other line is kept byte for byte. A
    // value outside 0 to MaxStickDeadzonePercent, which the game rejects, leaves the file as it is.
    std::string WithStickDeadzone(std::size_t stick, int percent) const {
        if (stick >= StickDeadzoneNames.size() || percent < 0 || percent > MaxStickDeadzonePercent) return text_;
        const std::string replacement = percent == 0 ? std::string{}
                                                    : std::string(StickDeadzoneNames[stick]) + " = " + std::to_string(percent);
        return WithLines([stick](std::string_view line) { return NamesStickDeadzone(line, stick); }, replacement);
    }

    // The file after the chord of `action` is the buttons `bits` names over PadButtons. Fewer than two buttons takes the
    // action's `PAD:` lines out, since the game triggers the action for a chord of one as well. A line of the action with
    // another source, a key for one, stays and keeps working beside the chord: the game drops a binding only for the first
    // line of the file that names its action (InputMapping.cpp:462-464).
    std::string WithChord(std::size_t action, ChordMask bits) const {
        if (action >= ChordActionNames.size()) return text_;
        std::string replacement;
        if (std::popcount(bits) >= 2) replacement = std::string(ChordActionNames[action]) + " = PAD:" + ChordText(bits);
        return WithLines([action](std::string_view line) { return IsChordLine(line, action); }, replacement);
    }

    // The file after every `PAD:` line of ChordActionNames is removed: the chords this editor writes. A line of another
    // action, or of one of these actions with another source, stays.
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

    // The file after the lines `isOurs` names are replaced. An empty `replacement` drops them; else the first of them is
    // rewritten, a comment on it stays, and the rest are dropped. A file without such a line gets `replacement` as its last
    // line, after a newline when the file does not end with one.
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
    std::array<ControllerButtonAssignment, ControllerButtons.size()> assignments_{};
    std::array<StickDeadzoneAssignment, StickDeadzoneNames.size()> deadzones_{};
    std::array<ChordAssignment, ChordActionNames.size()> chords_{};
};

}  // namespace rx::player
