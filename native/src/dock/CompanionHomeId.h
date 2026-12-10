#pragma once
#include "ui/MediaCard.h"
#include <array>
#include <cstddef>
#include <string>
namespace otb::companion_home {
enum class Id { None, Close, Wifi, Bluetooth, Display, Quick, Mute, Level, Sound, Previous, Play, Next, Timer, Focus, Stash, Brightness, Shuffle, Seek, Art, Repeat, Notices, NoticeCard, ActivityAction, Theme, HomeDnd, HomeEfficiency, HomeAwake };
inline constexpr std::array<Id,3> HomeToggles{Id::HomeDnd,Id::HomeEfficiency,Id::HomeAwake};
inline constexpr std::array<const wchar_t*,3> HomeToggleKeys{L"dnd",L"efficiency",L"awake"};
struct QuickSnapshot {
    std::wstring bluetooth;
    std::array<bool,3> on{};
};
inline constexpr std::size_t kNoticeLimit = 12;

constexpr MediaCard::Ids PlayerKeys(){
    return {int(Id::Sound),int(Id::Shuffle),int(Id::Previous),int(Id::Play),int(Id::Next),int(Id::Seek),int(Id::Close),int(Id::Art),int(Id::Repeat)};
}
}
