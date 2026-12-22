#include "../player/SystemLanguage.hpp"

#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

using namespace rx::launcher::syslang;

static int failures = 0;
static int checks = 0;

static void Check(bool condition, const char* what) {
    ++checks;
    if (!condition) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failures;
    }
}

static Resolution Run(std::initializer_list<const char*> preferred, std::initializer_list<int> supported) {
    const std::vector<std::string> tags(preferred.begin(), preferred.end());
    return Resolve(tags, supported);
}

static void Picks(std::initializer_list<const char*> preferred, int expected, const char* what) {
    const Resolution resolution = Run(preferred, {});
    Check(resolution.language == expected && resolution.recognised && !resolution.alternative, what);
}

int main() {
    Check(FamilyAlternative(10) == 11 && FamilyAlternative(11) == 10 && FamilyAlternative(1) == kNoLanguage, "family: only the two Chinese variants pair up");
    Check(IsAuto("auto") && IsAuto("AUTO") && IsAuto("Auto") && !IsAuto("11") && !IsAuto(""), "auto: any letter case, nothing else");
    Picks({"zh-Hans-CN"}, 11, "zh-Hans-CN is Simplified Chinese");
    Picks({"zh-Hans-SG"}, 11, "zh-Hans-SG is Simplified Chinese");
    Picks({"zh-CN"}, 11, "zh-CN is Simplified Chinese");
    Picks({"zh"}, 11, "bare zh is Simplified Chinese");
    Picks({"cmn-Hans-CN"}, 11, "cmn-Hans-CN is Simplified Chinese");
    Picks({"zh-Hant-TW"}, 10, "zh-Hant-TW is Traditional Chinese");
    Picks({"zh-Hant-HK"}, 10, "zh-Hant-HK is Traditional Chinese");
    Picks({"zh-HK"}, 10, "zh-HK is Traditional Chinese");
    Picks({"zh-TW"}, 10, "zh-TW is Traditional Chinese");
    Picks({"zh-Hant"}, 10, "zh-Hant is Traditional Chinese");
    Picks({"yue-Hant-HK"}, 10, "yue-Hant-HK is Traditional Chinese");
    Picks({"yue-Hans-CN"}, 11, "yue-Hans-CN is Simplified Chinese");
    Picks({"en-US"}, 1, "en-US is English (United States)");
    Picks({"en"}, 1, "bare en is English (United States)");
    Picks({"en-GB"}, 18, "en-GB is English (United Kingdom)");
    Picks({"en-AU"}, 18, "en-AU is English (United Kingdom)");
    Picks({"ja-JP"}, 0, "ja-JP is Japanese");
    Picks({"ja"}, 0, "bare ja is Japanese");
    Picks({"ko-KR"}, 9, "ko-KR is Korean");
    Picks({"fr-FR"}, 2, "fr-FR is French");
    Picks({"fr-CA"}, 22, "fr-CA is French (Canada)");
    Picks({"es-ES"}, 3, "es-ES is Spanish");
    Picks({"es-MX"}, 20, "es-MX is Latin American Spanish");
    Picks({"de-DE"}, 4, "de-DE is German");
    Picks({"de-AT"}, 4, "de-AT falls back to German");
    Picks({"it-IT"}, 5, "it-IT is Italian");
    Picks({"nl-NL"}, 6, "nl-NL is Dutch");
    Picks({"pt-PT"}, 7, "pt-PT is Portuguese (Portugal)");
    Picks({"pt-BR"}, 17, "pt-BR is Portuguese (Brazil)");
    Picks({"ru-RU"}, 8, "ru-RU is Russian");
    Picks({"fi-FI"}, 12, "fi-FI is Finnish");
    Picks({"sv-SE"}, 13, "sv-SE is Swedish");
    Picks({"da-DK"}, 14, "da-DK is Danish");
    Picks({"nb-NO"}, 15, "nb-NO is Norwegian");
    Picks({"pl-PL"}, 16, "pl-PL is Polish");
    Picks({"tr-TR"}, 19, "tr-TR is Turkish");
    Picks({"ar-SA"}, 21, "ar-SA is Arabic");
    Picks({"cs-CZ"}, 23, "cs-CZ is Czech");
    Picks({"hu-HU"}, 24, "hu-HU is Hungarian");
    Picks({"el-GR"}, 25, "el-GR is Greek");
    Picks({"ro-RO"}, 26, "ro-RO is Romanian");
    Picks({"th-TH"}, 27, "th-TH is Thai");
    Picks({"vi-VN"}, 28, "vi-VN is Vietnamese");
    Picks({"id-ID"}, 29, "id-ID is Indonesian");
    Picks({"uk-UA"}, 30, "uk-UA is Ukrainian");
    Picks({"lt-LT", "zh-Hans-CN"}, 11, "an unrecognised first language is skipped");
    Picks({"zh-Hans-CN", "en-US"}, 11, "the first recognised language wins");
    Picks({"zh-Hant-TW", "zh-Hans-CN", "en-US"}, 10, "the first recognised language wins in order");
    {
        const Resolution resolution = Run({"C", "POSIX", ""}, {});
        Check(resolution.language == 1 && !resolution.recognised, "C, POSIX and empty are not languages");
    }
    {
        const Resolution resolution = Run({"lt-LT"}, {});
        Check(resolution.language == 1 && !resolution.recognised && !resolution.alternative && resolution.tag.empty(), "nothing recognised gives the default language");
    }
    {
        const Resolution resolution = Run({}, {});
        Check(resolution.language == 1 && !resolution.recognised, "no preferred language gives the default language");
    }
    {
        const Resolution resolution = Run({"zh-Hans-CN"}, {1, 10});
        Check(resolution.language == 10 && resolution.recognised && resolution.alternative && resolution.tag == "zh-Hans-CN", "no Simplified Chinese in the game gives Traditional Chinese");
    }
    {
        const Resolution resolution = Run({"zh-Hant-TW"}, {1, 11});
        Check(resolution.language == 11 && resolution.recognised && resolution.alternative && resolution.tag == "zh-Hant-TW", "no Traditional Chinese in the game gives Simplified Chinese");
    }
    {
        const Resolution resolution = Run({"zh-CN", "en-US"}, {0, 10});
        Check(resolution.language == 10 && resolution.alternative, "the same-family alternative wins over the next preferred language");
    }
    Check(Run({"zh-Hans-CN"}, {1, 11}).language == 11, "an exact match is kept when the game has it");
    Check(Run({"zh-Hans-CN"}, {1, 11, 10}).language == 11, "the exact match beats the alternative");
    Check(Run({"en-US"}, {1, 10}).language == 1, "an exact non-Chinese match is kept");
    Check(Run({"zh-Hans-CN"}, {1}).language == 1, "no Chinese at all in the game gives the default language");
    Check(Run({"zh-Hans-CN", "ja-JP", "en-US"}, {0, 1}).language == 0, "the next preferred language is used when the first has no match");
    Check(Run({"zh-Hant-TW", "ja-JP"}, {0, 1}).language == 0, "the next preferred language is used before the default");
    Check(Run({"zh-Hans-CN", "ko-KR"}, {9, 1}).language == 9, "a later preferred language is used when the first is unsupported");
    Check(Run({"zh-Hans-CN"}, {0}).language == 0, "without the default language the first supported one is used");
    Check(Run({}, {0, 10}).language == 0, "a game without the default language falls back to its first language");
    Check(Run({}, {10}).language == 10, "a one-language game falls back to that language");
    Check(Run({"zh-Hans-CN"}, {}).language == 11, "an unknown game language list accepts every language");
    std::fprintf(stderr, "SystemLanguage: checks=%d failures=%d\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
