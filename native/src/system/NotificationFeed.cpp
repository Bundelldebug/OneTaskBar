#include <shobjidl.h>

#include "shell/Icons.h"
#include "system/NotificationFeed.h"

#include "system/NotificationImages.h"
#include "system/LiveNotificationWatch.h"
#include "system/NotificationActivation.h"
#include "shell/Icons.h"
#include "system/BudsModel.h"

#include <roapi.h>
#include <shcore.h>

#include <algorithm>
#include <map>
#include <mutex>

#include "core/Log.h"
#include "shell/PackageIdentity.h"
#include "system/WinRt.h"

namespace otb {

namespace notices {

using winrt::EventToken;
using winrt::IAsyncOperation;

// Windows.UI.Notifications(.Management), slot orders from the metadata.
const IID IID_ListenerStatics = {0xFF6123CF, 0x4386, 0x4AA3, {0xB7, 0x3D, 0xB8, 0x04, 0xE5, 0xB6, 0x3B, 0x23}};
// AsyncOperationCompletedHandler<IVectorView<UserNotification>>, <UserNotificationListenerAccessStatus>,
// TypedEventHandler<UserNotificationListener, UserNotificationChangedEventArgs>, <IRandomAccessStreamWithContentType>.
const IID IID_ListHandler = {0x9E42ED08, 0x45B3, 0x5643, {0xB5, 0xC7, 0xB2, 0x16, 0xF5, 0x78, 0x15, 0x94}};
const IID IID_AccessHandler = {0xF09E843A, 0x13CB, 0x559B, {0xA9, 0xFC, 0x01, 0x57, 0x22, 0xC2, 0xCD, 0x57}};
const IID IID_ChangedHandler = {0x10242902, 0xB897, 0x5507, {0x99, 0x22, 0x2C, 0x0A, 0x7D, 0x34, 0x46, 0x4D}};
const IID IID_StreamHandler = {0x3DDDECF4, 0x1D39, 0x58E8, {0x83, 0xB1, 0xDB, 0xED, 0x54, 0x1C, 0x7F, 0x35}};

struct IListenerStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Current(IInspectable** listener) = 0;
};
struct IListener : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RequestAccessAsync(IAsyncOperation** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetAccessStatus(INT32* status) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_NotificationChanged(IUnknown* handler, EventToken* token) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_NotificationChanged(EventToken token) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNotificationsAsync(UINT32 kinds, IAsyncOperation** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNotification(UINT32 id, IInspectable** notification) = 0;
    virtual HRESULT STDMETHODCALLTYPE ClearNotifications() = 0;
    virtual HRESULT STDMETHODCALLTYPE RemoveNotification(UINT32 id) = 0;
};
struct IUserNotification : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Notification(IInspectable** notification) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AppInfo(IInspectable** info) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Id(UINT32* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_CreationTime(INT64* time) = 0;
};
struct INotification : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_ExpirationTime(IInspectable** time) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ExpirationTime(IInspectable* time) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Visual(IInspectable** visual) = 0;
};
struct INotificationVisual : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Language(HSTRING* language) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Language(HSTRING language) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Bindings(IInspectable** bindings) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetBinding(HSTRING name, IInspectable** binding) = 0;
};
struct INotificationBinding : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Template(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Template(HSTRING value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Language(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Language(HSTRING value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Hints(IInspectable** hints) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTextElements(IInspectable** texts) = 0;
};
struct IAdaptiveText : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING* value) = 0;
};
struct IAppInfo : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Id(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AppUserModelId(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_DisplayInfo(IInspectable** info) = 0;
};
struct SizeF {
    float width, height;
};
struct IAppDisplayInfo : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_DisplayName(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Description(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetLogo(SizeF size, IInspectable** stream) = 0;
};
struct IStreamReference : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE OpenReadAsync(IAsyncOperation** operation) = 0;
};

constexpr UINT32 kToast = 1;  // NotificationKinds.Toast
constexpr INT32 kAllowed = 1, kDenied = 2;

}  // namespace notices

using namespace notices;

struct NotificationFeed::Shared {
    HWND target;
    mutable std::mutex gate;
    State state;
    bool alive = true, reading = false, again = false;
    Com<IListener> listener;
    EventToken changedToken{};
    std::map<std::wstring, Com<IWICBitmapSource>> logos;  // by app id; a null entry: asked already
    // By notification id: its own image and how often it was looked for (the database can lag behind the event).
    struct Picture {
        int attempts = 0;
        Com<IWICBitmapSource> icon, artwork, liveLogo;
        std::wstring signature;
        LiveNotification live;
        int liveAttempts = 0;
    };
    std::map<UINT32, Picture> pictures;
    std::unique_ptr<LiveNotificationWatch> liveWatch;

    void Post() {
        if (alive) PostMessageW(target, kNotificationMessage, 0, 0);
    }
    // The listener belongs to the owner's thread (it is not agile): other threads ask the owner to read again.
    void Again() {
        if (alive) PostMessageW(target, kNotificationMessage, 1, 0);
    }
};

namespace {

std::wstring Text(HSTRING value) { return winrt::Text(value); }

Com<IWICBitmapSource> DecodeStream(IInspectable* stream) {
    Com<IWICBitmapSource> result;
    Com<IStream> classic;
    if (!stream || FAILED(CreateStreamOverRandomAccessStream(stream, __uuidof(IStream), classic.PutVoid()))) return result;
    Com<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), wic.PutVoid()))) return result;
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICFormatConverter> converter;
    Com<IWICBitmap> copy;
    if (FAILED(wic->CreateDecoderFromStream(classic.Get(), nullptr, WICDecodeMetadataCacheOnLoad, decoder.Put())) || FAILED(decoder->GetFrame(0, frame.Put())) ||
        FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)) ||
        FAILED(wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, copy.Put())))
        return result;
    copy = TrimIconPadding(copy);
    copy->AddRef();
    result = Com<IWICBitmapSource>(copy.Get());
    return result;
}

// The app's logo (C# NotificationService icon: AppDisplayInfo.GetLogo(256 x 256)), once per app.
void ReadLogo(const std::shared_ptr<NotificationFeed::Shared>& shared, const std::wstring& appId, IAppDisplayInfo* display) {
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        if (shared->logos.count(appId)) return;
        shared->logos[appId] = Com<IWICBitmapSource>();
    }
    Com<IInspectable> reference;
    HRESULT got = display->GetLogo(SizeF{256, 256}, reference.Put());
    if (FAILED(got) || !reference) {
        return;
    }
    Com<IAsyncOperation> opening;
    HRESULT opened = reinterpret_cast<IStreamReference*>(reference.Get())->OpenReadAsync(opening.Put());
    if (FAILED(opened)) {
        Log("notifications", "logo stream refused (" + std::to_string(opened) + ")");
        return;
    }
    std::weak_ptr<NotificationFeed::Shared> weak = shared;
    winrt::Await(opening.Get(), IID_StreamHandler, [weak, appId](IInspectable* stream) {
        auto s = weak.lock();
        if (!s) return;
        auto logo = DecodeStream(stream);
        if (!logo) {
            Log("notifications", std::string("logo not decoded") + (stream ? "" : " (no stream)"));
            return;
        }
        // C# NotificationIcons.Best: under 128 px the installed app's own icon is the sharper picture (the panels draw
        // it when an item has no logo).
        UINT w = 0, h = 0;
        logo->GetSize(&w, &h);
        Com<IShellItem> installed;
        if (std::min(w, h) < 128 && !appId.empty() &&
            SUCCEEDED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + appId).c_str(), nullptr, __uuidof(IShellItem), installed.PutVoid())))
            return;
        std::lock_guard<std::mutex> lock(s->gate);
        if (s->state.access == NotificationFeed::Access::Denied || !s->alive) return;
        s->logos[appId] = logo;
        for (auto& item : s->state.items)
            if (item.appId == appId) item.logo = logo;
        ++s->state.version;
        s->Post();
    });
}

// Each notification's own image, looked for once or twice and forgotten with the notification.
void ReadPictures(const std::shared_ptr<NotificationFeed::Shared>& shared, std::vector<NotificationFeed::Item>& items) {
    std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.created > b.created; });
    std::map<UINT32, NotificationFeed::Shared::Picture> known, kept;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        known = shared->pictures;
    }
    int richCount = 0;
    for (auto& item : items) {
        auto entry = known[item.id];
        const auto signature = item.appId + L"\n" + item.title + L"\n" + item.body + std::to_wstring(item.created);
        std::wstring xml;
        if (entry.signature != signature || entry.live.Ongoing() || entry.liveAttempts < 2) {
            xml = activation::StoredXml(item.appId, item.id);
            entry.live = LiveNotification::Parse(xml);
            entry.liveAttempts = xml.empty() ? entry.liveAttempts + 1 : 2;
            entry.signature = signature;
        }
        item.live = entry.live;
        if (item.live.Ongoing() && !entry.liveLogo) entry.liveLogo = Icons::Original(L"shell:AppsFolder\\" + item.appId, 64).As<IWICBitmapSource>();
        item.liveLogo = entry.liveLogo;
        bool buds = (item.appId.find(L"SamsungSettings") != std::wstring::npos || item.appId.find(L"GalaxyBuds") != std::wstring::npos) &&
                    IsBudsName(item.title + L" " + item.body);
        bool rich = buds && richCount < 6;
        if (buds)
            ++richCount;
        if (!rich)
            entry.artwork.Reset();
        if ((!entry.icon || (rich && !entry.artwork)) && entry.attempts < 2 && !item.appId.empty()) {
            ++entry.attempts;
            Com<IWICBitmapSource> artwork;
            if (xml.empty()) xml = activation::StoredXml(item.appId, item.id);
            auto icon = notification_images::ReadXml(item.appId, xml, rich ? &artwork : nullptr);
            if (icon)
                entry.icon = std::move(icon);
            if (artwork)
                entry.artwork = std::move(artwork);
            if (entry.icon) Log("notifications", "own image for " + std::to_string(item.id));
        }
        item.picture = entry.icon;
        item.artwork = entry.artwork;
        kept[item.id] = entry;
    }
    std::lock_guard<std::mutex> lock(shared->gate);
    shared->pictures = std::move(kept);
}

void ReadAll(const std::shared_ptr<NotificationFeed::Shared>& shared);

void Finish(const std::shared_ptr<NotificationFeed::Shared>& shared, std::vector<NotificationFeed::Item> items, NotificationFeed::Access access) {
    if (shared->liveWatch) shared->liveWatch->SetActive(access == NotificationFeed::Access::Allowed && std::any_of(items.begin(), items.end(), [](const auto& item) { return item.live.Ongoing(); }));
    bool again;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        for (auto& item : items) {
            auto found = shared->logos.find(item.appId);
            if (found != shared->logos.end()) item.logo = found->second;
        }
        if (access != NotificationFeed::Access::Allowed) {
            shared->pictures.clear();
            shared->logos.clear();
        }
        shared->state.items = std::move(items);
        shared->state.access = access;
        ++shared->state.version;
        shared->reading = false;
        again = shared->again;
        shared->again = false;
        shared->Post();
    }
    if (again) shared->Again();
}

// GetNotificationsAsync(Toast): every item's app, time and text (the ToastGeneric binding: the first text is the
// title, the others the body).
void ReadAll(const std::shared_ptr<NotificationFeed::Shared>& shared) {
    Com<IListener> listener;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        if (shared->reading) {
            shared->again = true;
            return;
        }
        shared->reading = true;
        listener = shared->listener;
    }
    if (!listener) {
        Finish(shared, {}, NotificationFeed::Access::Unavailable);
        return;
    }
    INT32 status = 0;
    listener->GetAccessStatus(&status);
    if (status != kAllowed) {
        Finish(shared, {}, status == kDenied ? NotificationFeed::Access::Denied : NotificationFeed::Access::Unspecified);
        return;
    }
    Com<IAsyncOperation> reading;
    if (FAILED(listener->GetNotificationsAsync(kToast, reading.Put()))) {
        Finish(shared, {}, NotificationFeed::Access::Allowed);
        return;
    }
    std::weak_ptr<NotificationFeed::Shared> weak = shared;
    winrt::Await(reading.Get(), IID_ListHandler, [weak](IInspectable* result) {
        auto s = weak.lock();
        if (!s) return;
        std::vector<NotificationFeed::Item> items;
        auto* list = reinterpret_cast<winrt::IVectorView*>(result);
        UINT32 count = 0;
        if (list) list->get_Size(&count);
        for (UINT32 i = 0; i < count; ++i) {
            Com<IInspectable> entry;
            if (FAILED(list->GetAt(i, entry.Put())) || !entry) continue;
            auto* notice = reinterpret_cast<IUserNotification*>(entry.Get());
            NotificationFeed::Item item;
            notice->get_Id(&item.id);
            notice->get_CreationTime(&item.created);
            Com<IInspectable> infoObject;
            if (SUCCEEDED(notice->get_AppInfo(infoObject.Put())) && infoObject) {
                auto* info = reinterpret_cast<IAppInfo*>(infoObject.Get());
                HSTRING aumid = nullptr;
                if (SUCCEEDED(info->get_AppUserModelId(&aumid))) item.appId = Text(aumid);
                Com<IInspectable> displayObject;
                if (SUCCEEDED(info->get_DisplayInfo(displayObject.Put())) && displayObject) {
                    auto* display = reinterpret_cast<IAppDisplayInfo*>(displayObject.Get());
                    HSTRING name = nullptr;
                    if (SUCCEEDED(display->get_DisplayName(&name))) item.app = Text(name);
                    ReadLogo(s, item.appId, display);
                }
            }
            Com<IInspectable> notificationObject, visualObject, bindingObject, textsObject;
            if (SUCCEEDED(notice->get_Notification(notificationObject.Put())) && notificationObject &&
                SUCCEEDED(reinterpret_cast<INotification*>(notificationObject.Get())->get_Visual(visualObject.Put())) && visualObject) {
                HSTRING_HEADER header;
                HSTRING name;
                WindowsCreateStringReference(L"ToastGeneric", 12, &header, &name);
                if (SUCCEEDED(reinterpret_cast<INotificationVisual*>(visualObject.Get())->GetBinding(name, bindingObject.Put())) && bindingObject &&
                    SUCCEEDED(reinterpret_cast<INotificationBinding*>(bindingObject.Get())->GetTextElements(textsObject.Put())) && textsObject) {
                    auto* texts = reinterpret_cast<winrt::IVectorView*>(textsObject.Get());
                    UINT32 lines = 0;
                    texts->get_Size(&lines);
                    for (UINT32 t = 0; t < lines; ++t) {
                        Com<IInspectable> textObject;
                        if (FAILED(texts->GetAt(t, textObject.Put())) || !textObject) continue;
                        HSTRING value = nullptr;
                        if (FAILED(reinterpret_cast<IAdaptiveText*>(textObject.Get())->get_Text(&value))) continue;
                        std::wstring line = Text(value);
                        if (t == 0) item.title = line;
                        else item.body += (item.body.empty() ? L"" : L"\n") + line;
                    }
                }
            }
            items.push_back(std::move(item));
        }
        ReadPictures(s, items);
        Finish(s, std::move(items), NotificationFeed::Access::Allowed);
    });
}

}  // namespace

NotificationFeed::NotificationFeed(HWND target) : shared(std::make_shared<Shared>()) {
    if (!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0)) shared->liveWatch = std::make_unique<LiveNotificationWatch>(target);
    shared->target = target;
    if (!identity::Current()) {
        Log("notifications", "no package identity; Windows notifications cannot be read");
        return;
    }
    auto statics = winrt::Statics<IListenerStatics>(L"Windows.UI.Notifications.Management.UserNotificationListener", IID_ListenerStatics);
    Com<IInspectable> current;
    if (!statics || FAILED(statics->get_Current(current.Put())) || !current) {
        Log("notifications", "listener unavailable");
        return;
    }
    current->AddRef();
    shared->listener = Com<IListener>(reinterpret_cast<IListener*>(current.Get()));
    std::weak_ptr<Shared> weak = shared;
    Com<IUnknown> changed(new winrt::Delegate(IID_ChangedHandler, [weak](IInspectable*, IInspectable*) {
        if (auto s = weak.lock()) s->Again();
    }));
    // Adding the handler fails while access is not granted; Refresh after the consent adds it again.
    if (FAILED(shared->listener->add_NotificationChanged(changed.Get(), &shared->changedToken))) shared->changedToken.value = 0;
}

NotificationFeed::~NotificationFeed() {
    if (shared->liveWatch) shared->liveWatch->SetActive(false);
    std::lock_guard<std::mutex> lock(shared->gate);
    shared->alive = false;
    if (shared->listener && shared->changedToken.value) shared->listener->remove_NotificationChanged(shared->changedToken);
    shared->listener.Reset();
    shared->logos.clear();
    shared->state.items.clear();
}

NotificationFeed::State NotificationFeed::Read() const {
    std::lock_guard<std::mutex> lock(shared->gate);
    return shared->state;
}

void NotificationFeed::Refresh() {
    if (shared->listener && !shared->changedToken.value) {
        std::weak_ptr<Shared> weak = shared;
        Com<IUnknown> changed(new winrt::Delegate(IID_ChangedHandler, [weak](IInspectable*, IInspectable*) {
            if (auto s = weak.lock()) s->Again();
        }));
        if (FAILED(shared->listener->add_NotificationChanged(changed.Get(), &shared->changedToken))) shared->changedToken.value = 0;
    }
    ReadAll(shared);
}

void NotificationFeed::RequestAccess() {
    if (!shared->listener) return;
    Com<IAsyncOperation> asking;
    if (FAILED(shared->listener->RequestAccessAsync(asking.Put()))) return;
    // The answer is an enum; read the status again when Windows is done.
    std::weak_ptr<Shared> weak = shared;
    Com<IUnknown> done(new winrt::Completion(IID_AccessHandler, [weak](IAsyncOperation*, int) {
        if (auto s = weak.lock()) s->Again();
    }));
    asking->put_Completed(done.Get());
}

void NotificationFeed::Remove(UINT32 id) {
    if (shared->listener) shared->listener->RemoveNotification(id);
    ReadAll(shared);
}

void NotificationFeed::Clear() {
    if (shared->listener) shared->listener->ClearNotifications();
    ReadAll(shared);
}

}  // namespace otb
