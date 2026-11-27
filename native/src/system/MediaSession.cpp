#include "system/MediaSession.h"

#include <inspectable.h>
#include <roapi.h>
#include <shcore.h>
#include <winstring.h>

#include <functional>
#include <mutex>

#include "core/Log.h"

namespace otb {

// Named, not anonymous: GCC treats an abstract class with internal linkage and no implementation in the file as
// never instantiated and turned the calls into jumps to nowhere in optimised builds (2026-11-27). Windows
// implements these interfaces, so they must have external linkage.
namespace media {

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
const IID IID_Agile = {0x94EA2B94, 0xE9CC, 0x49E0, {0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90}};

struct EventToken { INT64 value; };

struct IAsyncOperation : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(IInspectable** result) = 0;
};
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
    virtual HRESULT STDMETHODCALLTYPE Slot21() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot22() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot23() = 0;
    virtual HRESULT STDMETHODCALLTYPE Slot24() = 0;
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
};
struct IStreamReference : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE OpenReadAsync(IAsyncOperation** operation) = 0;
};

}  // namespace media

using namespace media;

namespace {

std::wstring Text(HSTRING value) {
    UINT32 length = 0;
    const wchar_t* raw = WindowsGetStringRawBuffer(value, &length);
    std::wstring result(raw ? raw : L"", length);
    WindowsDeleteString(value);
    return result;
}

// A WinRT delegate: AsyncOperationCompletedHandler<T> (Invoke(operation, status)) or TypedEventHandler<A,B>
// (Invoke(sender, args)). Both are IUnknown with one Invoke of two arguments; the IID decides which it is. Agile, as
// the callbacks come on system threads.
class Delegate : public IUnknown {
public:
    using Fn = std::function<void(IInspectable*, IInspectable*)>;
    Delegate(const IID& iid, Fn fn) : iid(iid), fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID wanted, void** result) override {
        if (wanted == __uuidof(IUnknown) || wanted == iid || wanted == IID_Agile) {
            *result = this;
            AddRef();
            return S_OK;
        }
        *result = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&references); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = InterlockedDecrement(&references);
        if (left == 0) delete this;
        return left;
    }
    // Slot 3. The second argument is an enum (status) for completion handlers; only pointers are read here.
    virtual HRESULT STDMETHODCALLTYPE Invoke(IInspectable* first, IInspectable* second) {
        if (fn) fn(first, second);
        return S_OK;
    }

private:
    IID iid;
    Fn fn;
    LONG references = 1;
};

// Completion handler: status arrives as a 32-bit enum in the second argument register.
class Completion : public IUnknown {
public:
    using Fn = std::function<void(IAsyncOperation*, int)>;
    Completion(const IID& iid, Fn fn) : iid(iid), fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID wanted, void** result) override {
        if (wanted == __uuidof(IUnknown) || wanted == iid || wanted == IID_Agile) {
            *result = this;
            AddRef();
            return S_OK;
        }
        *result = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&references); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = InterlockedDecrement(&references);
        if (left == 0) delete this;
        return left;
    }
    virtual HRESULT STDMETHODCALLTYPE Invoke(IAsyncOperation* operation, int status) {
        if (fn) fn(operation, status);
        return S_OK;
    }

private:
    IID iid;
    Fn fn;
    LONG references = 1;
};

constexpr int kCompleted = 1;

void Await(IAsyncOperation* operation, const IID& handler, std::function<void(IInspectable*)> done) {
    if (!operation) return;
    Com<IUnknown> completion(new Completion(handler, [done](IAsyncOperation* op, int status) {
        Com<IInspectable> result;
        if (status == kCompleted && op && SUCCEEDED(op->GetResults(result.Put()))) done(result.Get());
        else done(nullptr);
    }));
    operation->put_Completed(completion.Get());
}

}  // namespace

struct MediaSession::Shared {
    HWND target;
    mutable std::mutex gate;
    State state;
    bool alive = true;
    Com<IManager> manager;
    Com<ISession> session;
    EventToken currentToken{}, propertiesToken{}, playbackToken{};
    unsigned request = 0;  // the newest property read; older completions are dropped

    void Post() {
        if (alive) PostMessageW(target, kMediaMessage, 0, 0);
    }
};

namespace {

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
        Com<IWICImagingFactory> wic;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), wic.PutVoid()))) return;
        Com<IWICBitmapDecoder> decoder;
        Com<IWICBitmapFrameDecode> frame;
        Com<IWICFormatConverter> converter;
        Com<IWICBitmap> copy;
        if (FAILED(wic->CreateDecoderFromStream(classic.Get(), nullptr, WICDecodeMetadataCacheOnLoad, decoder.Put())) ||
            FAILED(decoder->GetFrame(0, frame.Put())) || FAILED(wic->CreateFormatConverter(converter.Put())) ||
            FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)) ||
            FAILED(wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, copy.Put())))
            return;
        std::lock_guard<std::mutex> lock(shared->gate);
        if (request != shared->request) return;
        shared->state.cover = Com<IWICBitmapSource>(copy.Get());
        copy->AddRef();
        ++shared->state.version;
        shared->Post();
    });
}

void ReadPlayback(const std::shared_ptr<MediaSession::Shared>& shared) {
    Com<ISession> session;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        session = shared->session;
    }
    bool playing = false;
    if (session) {
        Com<IInspectable> info;
        Com<IPlaybackInfo> playback;
        INT32 status = 0;
        if (SUCCEEDED(session->GetPlaybackInfo(info.Put())) && info) {
            playback = Com<IPlaybackInfo>(reinterpret_cast<IPlaybackInfo*>(info.Get()));
            info->AddRef();
            if (SUCCEEDED(playback->get_PlaybackStatus(&status))) playing = status == 4;
        }
    }
    std::lock_guard<std::mutex> lock(shared->gate);
    if (shared->state.playing != playing) {
        shared->state.playing = playing;
        ++shared->state.version;
        shared->Post();
    }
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
            shared->state.cover.Reset();
            ++shared->state.version;
            shared->Post();
        }
        Decode(shared, request, thumbnail.Get());
    });
}

// Follows the manager's current session: drops the old one's events, reads the new one, subscribes to it.
void Attach(const std::shared_ptr<MediaSession::Shared>& shared) {
    Com<IManager> manager;
    Com<ISession> old;
    EventToken propertiesToken, playbackToken;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        manager = shared->manager;
        old = shared->session;
        propertiesToken = shared->propertiesToken;
        playbackToken = shared->playbackToken;
    }
    if (old) {
        old->remove_MediaPropertiesChanged(propertiesToken);
        old->remove_PlaybackInfoChanged(playbackToken);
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
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        shared->session = session;
        shared->state.active = bool(session);
        shared->state.appId = appId;
        if (!session) {
            shared->state.title.clear();
            shared->state.artist.clear();
            shared->state.cover.Reset();
            shared->state.playing = false;
        }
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
    EventToken a{}, b{};
    session->add_MediaPropertiesChanged(onProperties.Get(), &a);
    session->add_PlaybackInfoChanged(onPlayback.Get(), &b);
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        shared->propertiesToken = a;
        shared->playbackToken = b;
    }
    ReadProperties(shared);
    ReadPlayback(shared);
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
            std::lock_guard<std::mutex> lock(s->gate);
            s->manager = manager;
            s->currentToken = token;
        }
        Attach(s);
    });
}

MediaSession::~MediaSession() {
    std::lock_guard<std::mutex> lock(shared->gate);
    shared->alive = false;
    if (shared->session) {
        shared->session->remove_MediaPropertiesChanged(shared->propertiesToken);
        shared->session->remove_PlaybackInfoChanged(shared->playbackToken);
    }
    if (shared->manager) shared->manager->remove_CurrentSessionChanged(shared->currentToken);
    shared->session.Reset();
    shared->manager.Reset();
    shared->state.cover.Reset();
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

}  // namespace otb
