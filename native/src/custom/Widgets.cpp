#include "custom/Widgets.h"

#include <algorithm>
#include <regex>

namespace otb::custom {
namespace {
bool Has(const std::wstring& name, const wchar_t* pattern) {
    return std::regex_search(name, std::wregex(pattern, std::regex::icase));
}
const char* FromName(const std::wstring& name, const char* fallback) {
    if (name.find_first_not_of(L" \t") == std::wstring::npos) return fallback;
    // "Galaxy Buds4 Pro" has no word break after "Buds", so it used to fall through to headphones.
    if (Has(name, L"buds|airpods|earbud|earphone|\\bear ?\\(|\\bear\\b|in-?ear|이어폰|이어버드|버즈|\\btws\\b|wf-|\\bpods\\b")) return "earbuds";
    if (Has(name, L"watch|\\bband\\b|\\bfit\\d|gear s|garmin|amazfit|mi band")) return "watch";
    if (Has(name, L"\\btab\\b|galaxy tab|ipad")) return "tablet";
    if (Has(name, L"galaxy (s|z|a|note|m)\\s?\\d|\\bz ?(flip|fold)|iphone|pixel \\d|phone|\\bsm-[a-z]\\d")) return "phone";
    if (Has(name, L"headset|headphone|wh-|\\bqc\\s?\\d|\\bbose\\b|\\bjbl\\b|\\bsennheiser\\b|\\bmomentum\\b|\\bbeats\\b|\\bsteelseries\\b|\\barctis\\b|\\bhyperx\\b"))
        return "headphones";
    if (Has(name, L"keyboard|\\bkeys\\b|키보드")) return "keyboard";
    if (Has(name, L"mouse|\\bmx (master|anywhere)|마우스")) return "mouse";
    if (Has(name, L"controller|dualsense|dualshock|xbox|gamepad|joy-?con|pro controller")) return "gamepad";
    return fallback;
}
}  // namespace

void ReloadWidgets(const Json& s) {
    widgets.theme = std::clamp(int(s["WidgetTheme"].Number(0)), 0, 2);
    widgets.outline = s["WidgetOutline"].Bool(false);
    widgets.ring = std::clamp(int(s["WidgetRingThickness"].Number(5)), 2, 8);
}

const char* RefineDeviceIcon(const char* icon, const std::wstring& name) {
    std::string kind = icon ? icon : "";
    if (kind.empty() || kind == "bluetooth" || kind == "volume" || kind == "devices") return FromName(name, kind.empty() ? "bluetooth" : icon);
    // Buds and earphones are earbuds even when their class of device says headphones (or headset, microphone).
    if ((kind == "headphones" || kind == "microphone") && FromName(name, "") == std::string("earbuds")) return "earbuds";
    return icon;
}
}  // namespace otb::custom
