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
        bool active = false, playing = false;  // active: playing or paused (C# MediaState.Active)
        bool canPlay = false, canNext = false, canPrevious = false, canShuffle = false, shuffling = false, canSeek = false;
        bool canRepeat = false;
        int repeat = 0;  // MediaPlaybackAutoRepeatMode: 0 off, 1 the track, 2 the list
        double duration = 0, position = 0;  // seconds from the track's start, as of `sampled`
        INT64 sampled = 0;                  // FILETIME (UTC) of `position`
        std::wstring title, artist, appId;
        // C# MediaState.CurrentPosition: the position moved on by the time since it was sampled while playing.
        double Current() const;
        Com<IWICBitmapSource> cover;  // decoded, device independent; null without a cover
        unsigned version = 0;         // increases with every change, so a reader can skip identical states
    };

    explicit MediaSession(HWND target);
    ~MediaSession();
    MediaSession(const MediaSession&) = delete;
    MediaSession& operator=(const MediaSession&) = delete;
    static bool CheckSharing();
    State Read() const;
    // The motion film: every reader sees this track instead of the system's. Null outside that probe.
    static inline const State* sample = nullptr;
    void PlayPause();
    void Next();
    void Previous();
    void Shuffle();
    void Repeat();  // off, the list, the track, off
    void Seek(double fraction);  // 0..1 of the track

    struct Shared;

private:
    MediaSession(HWND target, bool fixture);
    HWND target;
    std::shared_ptr<Shared> shared;
};

}  // namespace otb
