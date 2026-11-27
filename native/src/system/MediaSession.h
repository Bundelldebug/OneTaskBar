#pragma once
#include <windows.h>
#include <wincodec.h>

#include <memory>
#include <string>

#include "core/Com.h"

namespace otb {

// The system's current media session (Windows.Media.Control): what is playing, from which app, its cover, and
// play/pause/next/previous. Windows raises events when the session, its track or its playback state changes; work
// that has to wait (the session manager, track properties, the cover stream) completes on system threads and is posted
// to the owner window as kMediaMessage. Read() then returns a copy on the owner's thread. Nothing polls.
class MediaSession {
public:
    static constexpr UINT kMediaMessage = WM_APP + 24;

    struct State {
        bool active = false, playing = false;
        std::wstring title, artist, appId;
        Com<IWICBitmapSource> cover;  // decoded, device independent; null without a cover
        unsigned version = 0;         // increases with every change, so a reader can skip identical states
    };

    explicit MediaSession(HWND target);
    ~MediaSession();
    State Read() const;
    void PlayPause();
    void Next();
    void Previous();

    struct Shared;

private:
    std::shared_ptr<Shared> shared;
};

}  // namespace otb
