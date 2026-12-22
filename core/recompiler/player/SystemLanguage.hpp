#pragma once

#include "../../libs/prx/libSceSystemService/LanguageLocale.hpp"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>

namespace rx::launcher::syslang {

inline constexpr int kNoLanguage = SystemServiceLocale::NoConsoleLanguage;

inline bool IsAuto(std::string_view value) { return SystemServiceLocale::Detail::EqualsIgnoringCase(value, "auto"); }

struct Resolution {
    int language;
    bool recognised;
    bool alternative;
    std::string tag;
};

inline constexpr int FamilyAlternative(int language) {
    if (language == SystemServiceLocale::ChineseSimplified) return SystemServiceLocale::ChineseTraditional;
    if (language == SystemServiceLocale::ChineseTraditional) return SystemServiceLocale::ChineseSimplified;
    return kNoLanguage;
}

inline bool Available(int language, std::span<const int> supported) {
    return supported.empty() || std::find(supported.begin(), supported.end(), language) != supported.end();
}

inline Resolution Resolve(std::span<const std::string> preferred, std::span<const int> supported) {
    for (const std::string& entry : preferred) {
        SystemServiceLocale::Tag tag;
        if (!SystemServiceLocale::ParseLocale(entry, tag)) continue;
        const int language = SystemServiceLocale::ConsoleLanguageForTag(tag);
        if (language == kNoLanguage) continue;
        if (Available(language, supported)) return {language, true, false, entry};
        const int alternative = FamilyAlternative(language);
        if (alternative != kNoLanguage && Available(alternative, supported)) return {alternative, true, true, entry};
    }
    if (Available(SystemServiceLocale::EnglishUs, supported)) return {SystemServiceLocale::EnglishUs, false, false, {}};
    return {supported.empty() ? SystemServiceLocale::EnglishUs : supported.front(), false, false, {}};
}

}
