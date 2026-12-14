#pragma once
#include <cstdint>

namespace otb::status_route {
// An action is independent of the surface that opens it. There may be two
// entry points during migration; this table deliberately does not change ownership.
enum class Action : std::uint8_t { Notifications, QuickSettings, Clipboard };
enum class Surface : std::uint8_t { LowerRight, CompanionRight };

struct Descriptor {
    const char* systemSetting;
    unsigned short systemKey;
    int companionPart;
    bool lowerEnabled;
};
constexpr Descriptor Describe(Action action) {
    switch(action) {
    case Action::Notifications: return {"NativeNotifications",'N',5,true};
    case Action::QuickSettings: return {"NativeQuickSettings",'A',7,true};
    case Action::Clipboard:     return {nullptr,0,9,false};
    }
    return {};
}
constexpr bool Available(Action action,Surface surface) {
    const auto descriptor=Describe(action);
    return surface==Surface::LowerRight?descriptor.lowerEnabled:descriptor.companionPart>0;
}
template<class ReadPreference> bool UsesWindows(Action action,const ReadPreference& read) {
    const char* key=Describe(action).systemSetting;
    return key&&read(key);
}
static_assert(Available(Action::Notifications,Surface::LowerRight));
static_assert(Available(Action::QuickSettings,Surface::LowerRight));
static_assert(!Available(Action::Clipboard,Surface::LowerRight));
static_assert(Available(Action::Clipboard,Surface::CompanionRight));
static_assert(Describe(Action::Notifications).companionPart!=Describe(Action::QuickSettings).companionPart);
} // namespace otb::status_route
