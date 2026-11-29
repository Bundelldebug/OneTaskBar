#pragma once
#include <regex>
#include <string>

namespace otb {

// C# OutputIcons.Kind: the glyph for the kind of sound output its name tells ("earbuds", "headphones", "computer"
// for a display), or null when the name says nothing and the level icon stays.
inline const char* OutputKind(const std::wstring& name) {
    if (name.empty()) return nullptr;
    static const auto flags = std::regex_constants::icase | std::regex_constants::ECMAScript;
    static const std::wregex earbuds(LR"(AirPods|Pixel\s*Buds|Earbuds?|Earphones?|WF-\d|Jabra\s*Elite|Galaxy\s*Buds|\bBuds\b|이어버드|이어폰|버즈)", flags);
    static const std::wregex headphones(LR"(Headphones?|Headset|WH-\d|Over-?ear|Beats|헤드폰|헤드셋)", flags);
    static const std::wregex display(LR"(HDMI|DisplayPort|\bDP\b|Monitor|\bTV\b|NVIDIA|AMD\s*High|Display|모니터|디스플레이)", flags);
    if (std::regex_search(name, earbuds)) return "earbuds";
    if (std::regex_search(name, headphones)) return "headphones";
    if (std::regex_search(name, display)) return "computer";
    return nullptr;
}

}  // namespace otb
