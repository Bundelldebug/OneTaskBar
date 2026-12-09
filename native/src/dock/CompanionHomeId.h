#pragma once
#include "ui/MediaCard.h"
#include <cstddef>
#include <string>
namespace otb::companion_home {
enum class Id { None, Close, Wifi, Bluetooth, Display, Quick, Mute, Level, Sound, Previous, Play, Next, Timer, Focus, Stash, Brightness, Shuffle, Seek, Art, Repeat, Notices };
inline constexpr std::size_t kNoticeLimit = 12;
struct NoticePreview {
    std::wstring app, title, body;
    bool operator==(const NoticePreview&) const = default;
};
constexpr MediaCard::Ids PlayerKeys(){
    return {int(Id::Sound),int(Id::Shuffle),int(Id::Previous),int(Id::Play),int(Id::Next),int(Id::Seek),0,int(Id::Art),int(Id::Repeat)};
}
}
