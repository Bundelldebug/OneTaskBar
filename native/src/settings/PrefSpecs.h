#pragma once
#include <algorithm>
#include <iterator>

#include "core/Json.h"

// Settings with their default and range, written once: the settings window and what follows the setting read them here.
namespace otb::prefs {

struct Number {
    const char* key;
    int fallback, low, high;
    int Read(const Json& settings) const { return std::clamp(int(settings[key].Number(fallback)), low, high); }
};
struct Flag {
    const char* key;
    bool fallback;
    bool Read(const Json& settings) const { return settings[key].Bool(fallback); }
};

inline constexpr Number kPopupSeconds{"NotificationPopupSeconds", 7, 2, 10};
inline constexpr Number kDragSpeed{"DragGroupingSpeed", 2, 0, 2};              // calm, medium, quick
inline constexpr Number kOverviewBackground{"OverviewBackground", 0, 0, 2};  // theme, blurred screen, blurred wallpaper
inline constexpr Number kSwitcherMonitor{"AltTabMonitor", 1, 0, 2};          // pointer's, window's, primary
inline constexpr Flag kSwitcherPerMonitor{"AltTabPerMonitor", false};
inline constexpr Flag kDragTurnsPages{"StartDragPageFlip", true};
inline constexpr Flag kTrayMenuAlone{"TrayContextHideOverflow", false};
inline constexpr Flag kSidePanelBottom{"SidePanelBottom", true};
inline constexpr Flag kLaunchBloom{"LaunchBloom", true};
inline constexpr Flag kLaunchBloomBlur{"LaunchBloomBlur", true};

// Quick settings as tall as their tiles: on for interface 9.5 until chosen.
inline constexpr const char* kQuickAutoHeight = "QuickAutoHeight";
inline constexpr bool QuickAutoHeight(int version) { return version == 95; }

}  // namespace otb::prefs
