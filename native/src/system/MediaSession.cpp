#include "system/MediaSession.h"

#include <inspectable.h>
#include <roapi.h>
#include <shcore.h>
#include <shlwapi.h>
#include <winstring.h>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#include "core/Log.h"
#include "system/WinRt.h"
#include "system/YouTubeArtwork.h"

namespace otb {

// Named, not anonymous: GCC treats an abstract class with internal linkage and no implementation in the file as
// never instantiated and turned the calls into jumps to nowhere in optimised builds (2026-11-27). Windows
// implements these interfaces, so they must have external linkage.
namespace media {

using winrt::EventToken;
using winrt::IAsyncOperation;

// Interfaces of Windows.Media.Control and Windows.Storage.Streams that MinGW does not declare. IIDs and slot orders
// were read from the system winmd with Windows PowerShell 5.1; the parameterized ones (IAsyncOperation<T>,
// TypedEventHandler<A,B>) were computed with native/tools/PinterfaceIid.ps1, which reproduces known values.
const IID IID_ManagerStatics = {0x2050C4EE, 0x11A0, 0x57DE, {0xAE, 0xD7, 0xC9, 0x7C, 0x70, 0x33, 0x82, 0x45}};
const IID IID_AsyncManagerHandler = {0x10F0074E, 0x923D, 0x5510, {0x8F, 0x4A, 0xDD, 0xE3, 0x77, 0x54, 0xCA, 0x0E}};
const IID IID_AsyncPropertiesHandler = {0x84593A3D, 0x951A, 0x55B6, {0x83, 0x53, 0x52, 0x05, 0xE5, 0x77, 0x79, 0x7B}};
const IID IID_AsyncStreamHandler = {0x3DDDECF4, 0x1D39, 0x58E8, {0x83, 0xB1, 0xDB, 0xED, 0x54, 0x1C, 0x7F, 0x35}};
const IID IID_CurrentChangedHandler = {0x228BD0ED, 0x1FA2, 0x5E9B, {0xA6, 0xEC, 0x42, 0x56, 0x61, 0x73, 0x10, 0x3B}};
const IID IID_PropertiesChangedHandler = {0x0F2CE2B7, 0xAFA7, 0x5ED0, {0x8C, 0xB6, 0x8C, 0x40, 0xCF, 0x9B, 0x3A, 0x5F}};
const IID IID_PlaybackChangedHandler = {0x2BDF1426, 0xD41F, 0x5896, {0x89, 0x7F, 0xEF, 0xC0, 0xB0, 0xFA, 0x73, 0x92}};
// TypedEventHandler<GlobalSystemMediaTransportControlsSession, TimelinePropertiesChangedEventArgs>
const IID IID_TimelineChangedHandler = {0xE8BF62AF, 0xFAC1, 0x5FFF, {0x90, 0x53, 0x0B, 0xF1, 0x91, 0xAE, 0x77, 0x7E}};
struct IManagerStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RequestAsync(IAsyncOperation** operation) = 0;
};
struct IManager : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetCurrentSession(IInspectable** session) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSessions(IInspectable** sessions) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_CurrentSessionChanged(IUnknown* handler, EventToken* token) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_CurrentSessionChanged(EventToken token) = 0;
};
struct ISession : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_SourceAppUserModelId(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetMediaPropertiesAsync(IAsyncOperation** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTimelineProperties(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPlaybackInfo(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryPlayAsync(IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryPauseAsync(IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryStopAsync(IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryRecordAsync(IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryFastForwardAsync(IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryRewindAsync(IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TrySkipNextAsync(IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TrySkipPreviousAsync(IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeChannelUpAsync(IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeChannelDownAsync(IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryTogglePlayPauseAsync(IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeAutoRepeatModeAsync(INT32, IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangePlaybackRateAsync(double, IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeShuffleActiveAsync(boolean, IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangePlaybackPositionAsync(INT64, IAsyncOperation**) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_TimelinePropertiesChanged(IUnknown*, EventToken*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_TimelinePropertiesChanged(EventToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_PlaybackInfoChanged(IUnknown*, EventToken*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_PlaybackInfoChanged(EventToken) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_MediaPropertiesChanged(IUnknown*, EventToken*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_MediaPropertiesChanged(EventToken) = 0;
};
struct IProperties : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Title(HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Subtitle(HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumArtist(HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Artist(HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumTitle(HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_TrackNumber(INT32*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Genres(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumTrackCount(INT32*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackType(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Thumbnail(IInspectable**) = 0;
};
struct IPlaybackInfo : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Controls(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackStatus(INT32*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackType(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AutoRepeatMode(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackRate(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsShuffleActive(IInspectable**) = 0;  // IReference<boolean>
};
struct IPlaybackControls : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_IsPlayEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsPauseEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsStopEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsRecordEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsFastForwardEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsRewindEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsNextEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsPreviousEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsChannelUpEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsChannelDownEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsPlayPauseToggleEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsShuffleEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsRepeatEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsPlaybackRateEnabled(boolean*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsPlaybackPositionEnabled(boolean*) = 0;
};
// TimeSpan and DateTime are 100 ns counts (DateTime: since 1601, as FILETIME).
struct ITimelineProperties : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_StartTime(INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_EndTime(INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MinSeekTime(INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MaxSeekTime(INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Position(INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_LastUpdatedTime(INT64*) = 0;
};
struct IReferenceBoolean : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Value(boolean*) = 0;
};
// IReference<MediaPlaybackAutoRepeatMode>: the same layout, an INT32 value. It must stay in this named namespace as
// every WinRT interface here: declared locally, GCC takes it for a class it knows all of and calls into nowhere.
struct IReferenceMode : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Value(INT32*) = 0;
};
struct IStreamReference : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE OpenReadAsync(IAsyncOperation** operation) = 0;
};

}  // namespace media

using namespace media;
using namespace winrt;

struct MediaSession::Shared {
    HWND target;
    mutable std::mutex gate;
    State state;
    bool alive = true;
    Com<IManager> manager;
    Com<ISession> session;
    EventToken currentToken{}, propertiesToken{}, playbackToken{}, timelineToken{};
    INT64 start = 0, end = 0;  // the timeline's ends, for seeking
    unsigned request = 0;  // the newest property read; older completions are dropped
    std::wstring sharpKey;  // the track whose large YouTube cover was loaded or is being looked for
    Com<IWICBitmapSource> sharpCover;
    // the cover's pixels (a hash), so a re-read finding the same picture changes nothing; when the title
    // last changed, and the track's key the re-reads are for.
    unsigned long long coverHash = 0;
    ULONGLONG titleAt = 0;
    std::wstring trackKey;
    // a read without a picture keeps the last cover for a moment (the browser gives the next track's title
    // before its thumbnail); bareTicket names that wait, and a cover arriving meanwhile cancels it.
    unsigned bareTicket = 0;
    void Post() {
        if (alive) PostMessageW(target, kMediaMessage, 0, 0);
    }
};

namespace {

// A stream's picture, premultiplied and independent of the stream; `longest` bounds it (0: as it is).
Com<IWICBitmapSource> Picture(IStream* stream, UINT longest) {
    Com<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), wic.PutVoid()))) return {};
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICBitmapScaler> scaler;
    Com<IWICFormatConverter> converter;
    Com<IWICBitmap> copy;
    UINT w = 0, h = 0;
    if (FAILED(wic->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, decoder.Put())) ||
        FAILED(decoder->GetFrame(0, frame.Put())) || FAILED(frame->GetSize(&w, &h)) || !w || !h || FAILED(wic->CreateFormatConverter(converter.Put())))
        return {};
    IWICBitmapSource* from = frame.Get();
    UINT largest = std::max(w, h);
    if (longest && largest > longest) {
        if (FAILED(wic->CreateBitmapScaler(scaler.Put())) ||
            FAILED(scaler->Initialize(frame.Get(), std::max(1u, w * longest / largest), std::max(1u, h * longest / largest), WICBitmapInterpolationModeFant)))
            return {};
        from = scaler.Get();
    }
    if (FAILED(converter->Initialize(from, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)) ||
        FAILED(wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, copy.Put())))
        return {};
    copy->AddRef();
    return Com<IWICBitmapSource>(copy.Get());
}

// C# SystemServices with ArtworkUpgradeSchedule: the large cover is looked for now and, as the browser may write its
// history late, 2 and 6 seconds later.
void Sharpen(const std::shared_ptr<MediaSession::Shared>& shared, const std::wstring& key, const std::wstring& appId, const std::wstring& title) {
    std::thread([shared, key, appId, title] {
        HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        // also 15 and 40 s after (Whale often writes the visit down late).
        for (DWORD wait : {0u, 2000u, 4000u, 9000u, 25000u}) {
            Sleep(wait);
            {
                std::lock_guard<std::mutex> lock(shared->gate);
                if (!shared->alive || shared->sharpKey != key) break;
            }
            std::vector<unsigned char> bytes = youtube::Read(appId, title);
            if (bytes.empty()) continue;
            IStream* stream = SHCreateMemStream(bytes.data(), UINT(bytes.size()));
            if (!stream) break;
            Com<IWICBitmapSource> picture = Picture(stream, 1280);
            stream->Release();
            UINT w = 0, h = 0;
            if (!picture || FAILED(picture->GetSize(&w, &h)) || w < 480 || h < 270) continue;
            std::lock_guard<std::mutex> lock(shared->gate);
            if (shared->sharpKey == key) {
                shared->sharpCover = picture;
                shared->state.cover = picture;
                ++shared->bareTicket;
                ++shared->state.version;
                shared->Post();
                Log("media", "large cover " + std::to_string(w) + "x" + std::to_string(h));
            }
            break;
        }
        if (SUCCEEDED(init)) CoUninitialize();
    }).detach();
}

// a picture's pixels as one number (FNV-1a over a sample of them).
unsigned long long PixelHash(IWICBitmapSource* picture) {
    UINT w = 0, h = 0;
    if (!picture || FAILED(picture->GetSize(&w, &h)) || !w || !h) return 0;
    std::vector<BYTE> pixels(size_t(w) * h * 4);
    if (FAILED(picture->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data()))) return 0;
    unsigned long long hash = 1469598103934665603ULL ^ ((unsigned long long)w << 32 | h);
    size_t step = std::max<size_t>(1, pixels.size() / 65536);
    for (size_t i = 0; i < pixels.size(); i += step) {
        hash ^= pixels[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

void Decode(const std::shared_ptr<MediaSession::Shared>& shared, unsigned request, IInspectable* thumbnail) {
    if (!thumbnail) return;
    // The thumbnail comes as IRandomAccessStreamReference, whose first method opens the stream.
    auto* reference = reinterpret_cast<IStreamReference*>(thumbnail);
    Com<IAsyncOperation> opening;
    if (FAILED(reference->OpenReadAsync(opening.Put()))) return;
    Await(opening.Get(), IID_AsyncStreamHandler, [shared, request](IInspectable* stream) {
        if (!stream) return;
        Com<IStream> classic;
        if (FAILED(CreateStreamOverRandomAccessStream(stream, __uuidof(IStream), classic.PutVoid()))) return;
        Com<IWICBitmapSource> picture = Picture(classic.Get(), 0);
        if (!picture) return;
        unsigned long long hash = PixelHash(picture.Get());
        std::lock_guard<std::mutex> lock(shared->gate);
        if (request != shared->request) return;
        if (shared->sharpCover) return;  // the large cover of this track is already up
        // the same picture again (a re-read, or the browser still giving the last track's) changes nothing.
        if (hash && hash == shared->coverHash && shared->state.cover) return;
        bool late = shared->state.cover && shared->titleAt;
        ++shared->bareTicket;
        shared->coverHash = hash;
        shared->state.cover = picture;
        ++shared->state.version;
        shared->Post();
        if (late) Log("media", "cover changed " + std::to_string(GetTickCount64() - shared->titleAt) + " ms after the title");
    });
}

static void ReadPlaybackControls(auto& next, auto& playback) {
    INT32 status = 0;
    if (SUCCEEDED(playback->get_PlaybackStatus(&status))) {
        next.playing = status == 4;
        next.active = status == 4 || status == 5;
    }
    Com<IInspectable> controlsObject;
    if (SUCCEEDED(playback->get_Controls(controlsObject.Put())) && controlsObject) {
        auto* controls = reinterpret_cast<IPlaybackControls*>(controlsObject.Get());
        boolean value = 0;
        if (SUCCEEDED(controls->get_IsPlayPauseToggleEnabled(&value))) next.canPlay = value;
        if (SUCCEEDED(controls->get_IsNextEnabled(&value))) next.canNext = value;
        if (SUCCEEDED(controls->get_IsPreviousEnabled(&value))) next.canPrevious = value;
        if (SUCCEEDED(controls->get_IsShuffleEnabled(&value))) next.canShuffle = value;
        if (SUCCEEDED(controls->get_IsRepeatEnabled(&value))) next.canRepeat = value;
        if (SUCCEEDED(controls->get_IsPlaybackPositionEnabled(&value))) next.canSeek = value;
    }
    Com<IInspectable> shuffle;
    boolean on = 0;
    if (SUCCEEDED(playback->get_IsShuffleActive(shuffle.Put())) && shuffle &&
        SUCCEEDED(reinterpret_cast<IReferenceBoolean*>(shuffle.Get())->get_Value(&on)))
        next.shuffling = on;
    Com<IInspectable> mode;
    INT32 repeat = 0;
    if (SUCCEEDED(playback->get_AutoRepeatMode(mode.Put())) && mode &&
        SUCCEEDED(reinterpret_cast<IReferenceMode*>(mode.Get())->get_Value(&repeat)))
        next.repeat = repeat;
}

static void ReadTimeline(auto& session, auto& next, auto& start, auto& end) {
    Com<IInspectable> info;
    auto* playback = SUCCEEDED(session->GetPlaybackInfo(info.Put())) && info ? reinterpret_cast<IPlaybackInfo*>(info.Get()) : nullptr;
    if (playback) {
        ReadPlaybackControls(next, playback);
    }
    Com<IInspectable> timelineObject;
    if (SUCCEEDED(session->GetTimelineProperties(timelineObject.Put())) && timelineObject) {
        auto* timeline = reinterpret_cast<ITimelineProperties*>(timelineObject.Get());
        INT64 position = 0, updated = 0;
        timeline->get_StartTime(&start);
        timeline->get_EndTime(&end);
        timeline->get_Position(&position);
        timeline->get_LastUpdatedTime(&updated);
        next.duration = std::max(0.0, (end - start) / 1e7);
        next.position = std::max(0.0, (position - start) / 1e7);
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        INT64 nowTicks = (INT64(now.dwHighDateTime) << 32) | now.dwLowDateTime;
        // A date more than a day off is the app's clock being wrong; count from now instead (as C#).
        next.sampled = updated > 0 && std::llabs(nowTicks - updated) < 864000000000LL ? updated : nowTicks;
    }
    next.canSeek = next.canSeek && next.duration > 0;
}

void ReadPlayback(const std::shared_ptr<MediaSession::Shared>& shared) {
    Com<ISession> session;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        session = shared->session;
    }
    // C# SystemServices.Refresh: status (4 playing, 5 paused), the controls the app allows, shuffle and the timeline.
    MediaSession::State next;
    INT64 start = 0, end = 0;
    if (session) {
        ReadTimeline(session, next, start, end);
    }
    std::lock_guard<std::mutex> lock(shared->gate);
    auto& state = shared->state;
    shared->start = start;
    shared->end = end;
    bool same = state.playing == next.playing && state.active == next.active && state.canPlay == next.canPlay && state.canNext == next.canNext &&
                state.canPrevious == next.canPrevious && state.canShuffle == next.canShuffle && state.shuffling == next.shuffling &&
                state.canSeek == next.canSeek && state.canRepeat == next.canRepeat && state.repeat == next.repeat && state.duration == next.duration &&
                state.position == next.position && state.sampled == next.sampled;
    if (same) return;
    state.playing = next.playing;
    state.active = next.active;
    state.canPlay = next.canPlay;
    state.canNext = next.canNext;
    state.canPrevious = next.canPrevious;
    state.canShuffle = next.canShuffle;
    state.shuffling = next.shuffling;
    state.canRepeat = next.canRepeat;
    state.repeat = next.repeat;
    state.canSeek = next.canSeek;
    state.duration = next.duration;
    state.position = next.position;
    state.sampled = next.sampled;
    ++state.version;
    shared->Post();
}

void ReadProperties(const std::shared_ptr<MediaSession::Shared>& shared);

static void RefreshChangedTrack(auto& shared, const std::wstring& key, bool& newTrack) {
    // a browser that goes on to the next track by itself names it first and changes the picture a
    // moment later, without saying so: the picture is read again 0.5, 1.5, 3 and 6 s on.
    if (newTrack) {
        std::weak_ptr<MediaSession::Shared> weak = shared;
        std::thread([weak, key] {
            HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            for (DWORD wait : {500u, 1000u, 1500u, 3000u}) {
                Sleep(wait);
                auto alive = weak.lock();
                if (!alive) break;
                {
                    std::lock_guard<std::mutex> lock(alive->gate);
                    if (!alive->alive || alive->trackKey != key || alive->sharpCover) break;
                }
                ReadProperties(alive);
            }
            Sleep(1500);  // the last read finishes first
            if (SUCCEEDED(init)) CoUninitialize();
        }).detach();
    }
}

static void CompleteArtworkRequest(auto& shared) {
    // between two tracks (or Shorts) the bar would show the browser's logo for a moment; the
    // last cover stays up to 1.5 s and only a track that still has no picture then drops it.
    unsigned ticket = ++shared->bareTicket;
    std::weak_ptr<MediaSession::Shared> weak = shared;
    std::thread([weak, ticket] {
        Sleep(1500);
        auto alive = weak.lock();
        if (!alive) return;
        std::lock_guard<std::mutex> lock(alive->gate);
        if (!alive->alive || alive->bareTicket != ticket) return;
        alive->state.cover.Reset();
        alive->coverHash = 0;
        ++alive->state.version;
        alive->Post();
    }).detach();
}

static void ApplyMediaProperties(auto& shared, auto& request, auto& properties, auto& title, auto& artist) {
    Com<IInspectable> thumbnail;
    properties->get_Thumbnail(thumbnail.Put());
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        if (request != shared->request) {
            WindowsDeleteString(title);
            WindowsDeleteString(artist);
            return;
        }
        shared->state.title = Text(title);
        shared->state.artist = Text(artist);
        const std::wstring app = shared->state.appId, name = shared->state.title;
        std::wstring key = app + L"|" + name + L"|" + shared->state.artist;
        bool permitted = !name.empty() && youtube::Allowed(app, name);
        bool fresh = permitted && key != shared->sharpKey;
        if (!permitted || fresh) shared->sharpCover.Reset();
        shared->sharpKey = permitted ? key : L"";
        // the last track's cover stays until this one's arrives (no flash of a bare bar); only a
        // track without a picture drops it.
        if (shared->sharpCover) shared->state.cover = shared->sharpCover;
        else if (!thumbnail && shared->state.cover) {
            CompleteArtworkRequest(shared);
        } else if (thumbnail) {
            ++shared->bareTicket;
        }
        bool newTrack = key != shared->trackKey;
        if (newTrack) {
            shared->trackKey = key;
            shared->titleAt = GetTickCount64();
        }
        ++shared->state.version;
        shared->Post();
        if (fresh) Sharpen(shared, key, app, name);
        RefreshChangedTrack(shared, key, newTrack);
    }
    Decode(shared, request, thumbnail.Get());
}

void ReadProperties(const std::shared_ptr<MediaSession::Shared>& shared) {
    Com<ISession> session;
    unsigned request;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        session = shared->session;
        request = ++shared->request;
    }
    if (!session) return;
    Com<IAsyncOperation> reading;
    if (FAILED(session->TryGetMediaPropertiesAsync(reading.Put()))) return;
    Await(reading.Get(), IID_AsyncPropertiesHandler, [shared, request](IInspectable* result) {
        if (!result) return;
        auto* properties = reinterpret_cast<IProperties*>(result);
        HSTRING title = nullptr, artist = nullptr;
        properties->get_Title(&title);
        properties->get_Artist(&artist);
        return ApplyMediaProperties(shared, request, properties, title, artist);
    });
}

static void SubscribeToSession(auto& shared, auto& session, std::wstring& appId) {
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        if (!shared->alive) return;
        shared->session = session;
        if (!session) {
            unsigned version = shared->state.version;
            shared->state = MediaSession::State();
            shared->state.version = version;
        }
        shared->state.appId = appId;
        ++shared->state.version;
        shared->Post();
    }
    if (!session) return;
    std::weak_ptr<MediaSession::Shared> weak = shared;
    Com<IUnknown> onProperties(new Delegate(IID_PropertiesChangedHandler, [weak](IInspectable*, IInspectable*) {
        if (auto s = weak.lock()) ReadProperties(s);
    }));
    Com<IUnknown> onPlayback(new Delegate(IID_PlaybackChangedHandler, [weak](IInspectable*, IInspectable*) {
        if (auto s = weak.lock()) ReadPlayback(s);
    }));
    Com<IUnknown> onTimeline(new Delegate(IID_TimelineChangedHandler, [weak](IInspectable*, IInspectable*) {
        if (auto s = weak.lock()) ReadPlayback(s);
    }));
    EventToken a{}, b{}, c{};
    session->add_MediaPropertiesChanged(onProperties.Get(), &a);
    session->add_PlaybackInfoChanged(onPlayback.Get(), &b);
    session->add_TimelinePropertiesChanged(onTimeline.Get(), &c);
    {
        std::unique_lock<std::mutex> lock(shared->gate);
        if (!shared->alive || shared->session.Get() != session.Get()) {
            lock.unlock();
            session->remove_MediaPropertiesChanged(a);
            session->remove_PlaybackInfoChanged(b);
            session->remove_TimelinePropertiesChanged(c);
            return;
        }
        shared->propertiesToken = a;
        shared->playbackToken = b;
        shared->timelineToken = c;
    }
    ReadProperties(shared);
    ReadPlayback(shared);
}

// Follows the manager's current session: drops the old one's events, reads the new one, subscribes to it.
void Attach(const std::shared_ptr<MediaSession::Shared>& shared) {
    Com<IManager> manager;
    Com<ISession> old;
    EventToken propertiesToken, playbackToken, timelineToken;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        manager = shared->manager;
        old = shared->session;
        propertiesToken = shared->propertiesToken;
        playbackToken = shared->playbackToken;
        timelineToken = shared->timelineToken;
    }
    if (old) {
        old->remove_MediaPropertiesChanged(propertiesToken);
        old->remove_PlaybackInfoChanged(playbackToken);
        old->remove_TimelinePropertiesChanged(timelineToken);
    }
    Com<IInspectable> current;
    if (manager) manager->GetCurrentSession(current.Put());
    Com<ISession> session;
    std::wstring appId;
    if (current) {
        session = Com<ISession>(reinterpret_cast<ISession*>(current.Get()));
        current->AddRef();
        HSTRING id = nullptr;
        if (SUCCEEDED(session->get_SourceAppUserModelId(&id))) appId = Text(id);
    }
    return SubscribeToSession(shared, session, appId);
}

}  // namespace

MediaSession::MediaSession(HWND target) : shared(std::make_shared<Shared>()) {
    shared->target = target;
    HSTRING_HEADER header;
    HSTRING name;
    const wchar_t* className = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
    WindowsCreateStringReference(className, UINT32(wcslen(className)), &header, &name);
    Com<IManagerStatics> statics;
    if (FAILED(RoGetActivationFactory(name, IID_ManagerStatics, statics.PutVoid()))) {
        Log("media", "session manager unavailable");
        return;
    }
    Com<IAsyncOperation> request;
    if (FAILED(statics->RequestAsync(request.Put()))) return;
    std::weak_ptr<Shared> weak = shared;
    Await(request.Get(), IID_AsyncManagerHandler, [weak](IInspectable* result) {
        auto s = weak.lock();
        if (!s || !result) return;
        Com<IManager> manager(reinterpret_cast<IManager*>(result));
        result->AddRef();
        Com<IUnknown> onCurrent(new Delegate(IID_CurrentChangedHandler, [weak](IInspectable*, IInspectable*) {
            if (auto s2 = weak.lock()) Attach(s2);
        }));
        EventToken token{};
        manager->add_CurrentSessionChanged(onCurrent.Get(), &token);
        {
            std::unique_lock<std::mutex> lock(s->gate);
            if (!s->alive) {
                lock.unlock();
                manager->remove_CurrentSessionChanged(token);
                return;
            }
            s->manager = manager;
            s->currentToken = token;
        }
        Attach(s);
    });
}

MediaSession::~MediaSession() {
    // Revocation may wait for an in-flight callback which also acquires gate.
    // Detach the owner first and invoke WinRT after releasing the lock.
    std::unique_lock<std::mutex> lock(shared->gate);
    shared->alive = false;
    auto session = std::move(shared->session);
    auto manager = std::move(shared->manager);
    const auto properties = shared->propertiesToken, playback = shared->playbackToken;
    const auto timeline = shared->timelineToken, current = shared->currentToken;
    lock.unlock();
    if (session) {
        session->remove_MediaPropertiesChanged(properties);
        session->remove_PlaybackInfoChanged(playback);
        session->remove_TimelinePropertiesChanged(timeline);
    }
    if (manager) manager->remove_CurrentSessionChanged(current);
}

MediaSession::State MediaSession::Read() const {
    std::lock_guard<std::mutex> lock(shared->gate);
    return shared->state;
}

namespace {
void Command(const std::shared_ptr<MediaSession::Shared>& shared, HRESULT (STDMETHODCALLTYPE ISession::*call)(IAsyncOperation**)) {
    Com<ISession> session;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        session = shared->session;
    }
    if (!session) return;
    Com<IAsyncOperation> operation;
    (session.Get()->*call)(operation.Put());
}
}  // namespace

void MediaSession::PlayPause() { Command(shared, &ISession::TryTogglePlayPauseAsync); }
void MediaSession::Next() { Command(shared, &ISession::TrySkipNextAsync); }
void MediaSession::Previous() { Command(shared, &ISession::TrySkipPreviousAsync); }

void MediaSession::Shuffle() {
    // C# ControlMedia("shuffle"): flips it only when the app allows shuffle control.
    Com<ISession> session;
    bool allowed, on;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        session = shared->session;
        allowed = shared->state.canShuffle;
        on = shared->state.shuffling;
    }
    if (!session || !allowed) return;
    Com<IAsyncOperation> operation;
    session->TryChangeShuffleActiveAsync(!on, operation.Put());
}

void MediaSession::Repeat() {
    Com<ISession> session;
    bool allowed;
    int mode;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        session = shared->session;
        allowed = shared->state.canRepeat;
        mode = shared->state.repeat;
    }
    if (!session || !allowed) return;
    Com<IAsyncOperation> operation;
    session->TryChangeAutoRepeatModeAsync(mode == 0 ? 2 : mode == 2 ? 1 : 0, operation.Put());
}

void MediaSession::Seek(double fraction) {
    // C# SeekPercent: start + (end - start) * fraction, in 100 ns.
    Com<ISession> session;
    INT64 start, end;
    bool allowed;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        session = shared->session;
        start = shared->start;
        end = shared->end;
        allowed = shared->state.canSeek;
    }
    if (!session || !allowed || end <= start) return;
    Com<IAsyncOperation> operation;
    session->TryChangePlaybackPositionAsync(start + INT64((end - start) * std::clamp(fraction, 0.0, 1.0)), operation.Put());
}

double MediaSession::State::Current() const {
    double moved = 0;
    if (playing && sampled > 0) {
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        INT64 ticks = (INT64(now.dwHighDateTime) << 32) | now.dwLowDateTime;
        moved = std::max(0.0, (ticks - sampled) / 1e7);
    }
    return std::max(0.0, std::min(duration, position + moved));
}

}  // namespace otb
