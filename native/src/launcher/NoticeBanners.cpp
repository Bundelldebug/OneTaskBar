#include "system/SoundFile.h"
#include "gfx/Colours.h"
#include "gfx/GradientStops.h"
#include "ui/Loc.h"
#include "launcher/NoticeBanners.h"
#include "dock/TopBar.h"
#include "settings/PrefSpecs.h"
#include "shell/DataStore.h"
#include "activity/Activities.h"

#include <windowsx.h>

#include <algorithm>
#include <deque>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Surface.h"
#include "shell/Icons.h"
#include "ui/Fluid.h"
#include "ui/ArtworkPalette.h"
#include "ui/Draw.h"
#include "ui/FluidLook.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Readability.h"
#include "ui/Style.h"
#include "ui/Motion.h"
#include "ui/Refraction.h"

namespace otb {

using draw::Label;
using draw::TextHeight;
using draw::TextWidth;

namespace {

constexpr float kRadius = 27;
// The Fluid UI's popup is a rounder white pill.
float Radius() { return style::Fluid() ? 38.f : kRadius; }
constexpr UINT_PTR kExpiryTimer = 1;
constexpr UINT kExpiryCheckMs = 200;

ULONGLONG PopupLifetimeMs() {
    Json settings;
    data::Load(L"settings.json", settings);
    return ULONGLONG(prefs::kPopupSeconds.Read(settings)) * 1000;
}

std::wstring Key(const NotificationFeed::Item& item) { return item.appId + L"|" + std::to_wstring(item.id); }

// NotificationAudio.Notify: one cue per new notification (when the setting is on); a burst shares one.
void Cue(const NotificationFeed::Item& item) {
    static std::set<std::wstring> seen;
    static std::deque<std::wstring> order;
    static ULONGLONG playedAt = 0;
    std::wstring key = Key(item);
    if (!seen.insert(key).second) return;
    order.push_back(key);
    while (order.size() > 128) {
        seen.erase(order.front());
        order.pop_front();
    }
    ULONGLONG now = GetTickCount64();
    if (playedAt && now - playedAt < 750) return;
    playedAt = now;
    sound::PlayChosen("NotificationSoundEnabled", "NotificationSoundFile");
}
std::wstring AppKey(const NotificationFeed::Item& item) {
    std::wstring key = !item.appId.empty() ? item.appId : item.app;
    while (!key.empty() && iswspace(key.front())) key.erase(key.begin());
    while (!key.empty() && iswspace(key.back())) key.pop_back();
    for (auto& c : key) c = wchar_t(towlower(c));
    return key;
}

INT64 Now() {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return (INT64(now.dwHighDateTime) << 32) | now.dwLowDateTime;
}

// NotificationBanners.Fresh: created between 5 s ahead and 25 s ago.
bool Fresh(const NotificationFeed::Item& item) {
    double age = (Now() - item.created) / 1e7;
    return age >= -5 && age <= 25;
}

DWORD ReadDword(const std::wstring& path, const wchar_t* name, DWORD fallback) {
    DWORD value = fallback, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, path.c_str(), name, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) return fallback;
    return value;
}

// NotificationBanners.AppAllows: Windows' banners are on, for all apps and for this one.
bool AppAllows(const std::wstring& appId) {
    if (ReadDword(L"Software\\Microsoft\\Windows\\CurrentVersion\\PushNotifications", L"ToastEnabled", 1) == 0) return false;
    if (appId.empty() || appId.find_first_of(L"\\/") != std::wstring::npos) return true;
    std::wstring path = L"Software\\Microsoft\\Windows\\CurrentVersion\\Notifications\\Settings\\" + appId;
    return ReadDword(path, L"Enabled", 1) != 0 && ReadDword(path, L"ShowBanners", 1) != 0;
}

// The C# One TaskBar shows its own popups while it runs.
bool ClassicRunning() {
    return data::CSharpRunning();
}

MONITORINFO Primary() {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(style::DockMonitor(), &info);
    return info;
}

bool Contains(const std::wstring& text, const wchar_t* part) { return FindStringOrdinal(FIND_FROMSTART, text.c_str(), -1, part, -1, TRUE) >= 0; }

// NotificationBanners.IsGalaxyConnect.
bool IsGalaxyConnect(const NotificationFeed::Item& item) {
    const std::wstring &id = item.appId, &app = item.app;
    if (Contains(id, L"SamsungContinuityService") || app == L"갤럭시 커넥트" || CompareStringOrdinal(app.c_str(), -1, L"Galaxy Connect", -1, TRUE) == CSTR_EQUAL)
        return true;
    if (Contains(id, L"SAMSUNGELECTRONICS") || Contains(app, L"Samsung") || Contains(app, L"삼성") || Contains(app, L"갤럭시")) {
        std::wstring text = item.title + L" " + item.body;
        for (const wchar_t* part : {L"저장공간", L"카메라 공유", L"카메라를 공유", L"Storage sharing", L"Camera sharing", L"Share storage", L"Share camera"})
            if (Contains(text, part)) return true;
    }
    // Only Samsung Internet's helper reports here; the browser's own notifications use the normal path.
    return Contains(id, L"SamsungAccountPluginforSa") || Contains(app, L"Browser Helper") || Contains(id, L"SamsungBrowserHelper");
}

}  // namespace

struct NoticeBanners::Banner {
    MONITORINFO placement{sizeof(MONITORINFO)};
    Surface surface{L"One TaskBar · notification popup", false, true};
    std::vector<NotificationFeed::Item> entries;  // this app's, newest first
    ULONGLONG expires = 0;
    float x = 0, y = 0, width = 370, height = 98;
    double progress = 0, from = 0, to = 1, elapsed = 0;
    bool arriving = false;  // its own way in or out runs
    Tween slide{0, 0, 0, 0, 1, 0};  // DIPs from where it stands to its new place in the stack
    double brightness = -1;  // of the screen around it
    bool closing = false, hovered = false, tracking = false;
    bool compact = false;  // Galaxy Connect's small popup
    D2D1_RECT_F closeKey{};
    std::unique_ptr<FluidUnfold> unfold;  // the Fluid UI's arrival
    Bud source{};
    Com<ID2D1Bitmap> faceBitmap;
    Com<IWICBitmapSource> faceSource;
    ID2D1DeviceContext* faceContext = nullptr;
    Com<ID2D1Bitmap> stillBitmap;
    Com<IWICBitmap> stillSource;
    ID2D1DeviceContext* stillContext = nullptr;
    int legibility = 0;

    const NotificationFeed::Item& Entry() const { return entries.front(); }
    float DesiredHeight() const { return compact ? (Entry().body.empty() ? 54.f : 68.f) : (Entry().body.empty() ? 98.f : 126.f); }
    Com<IWICBitmap> still;  // LiquidRefraction
    float Corner() const { return compact ? 22.f : Radius(); }
    void Move() {
        // The card itself moves: 8 DIP to the right when hidden.
        const auto& monitor = placement;
        const float y = this->y + slide.value;
        float scale = surface.Scale(), shown = float(std::clamp(progress, 0.0, 1.0));
        if (unfold) {
            // The outline does the moving; the card stays at its place.
            SetWindowPos(surface.Handle(), HWND_TOPMOST, monitor.rcMonitor.left + int(x * scale + .5f), monitor.rcMonitor.top + int(y * scale + .5f), 0, 0,
                         SWP_NOSIZE | SWP_NOACTIVATE);
            return;
        }
        // From the right, or (the small popup) up from 16 below.
        float slideX = compact ? 0 : (1 - shown) * 8;
        float slideY = compact ? (1-shown)*16 : 0;
        SetWindowPos(surface.Handle(), HWND_TOPMOST, monitor.rcMonitor.left + int((x + slideX) * scale + .5f), monitor.rcMonitor.top + int((y + slideY) * scale + .5f), 0, 0,
                     SWP_NOSIZE | SWP_NOACTIVATE);
        surface.SetPlateOpacity(shown);
        surface.SetBackdropOpacity(shown);
        surface.SetContentMotion(shown, 1, .5f, .5f, 0);
    }
};

NoticeBanners::NoticeBanners() {}

NoticeBanners::~NoticeBanners() {
    for (auto& banner : visible) FrameClock::Instance().Stop(banner.get());
    for (auto& banner : retired) FrameClock::Instance().Stop(banner.get());
}

void NoticeBanners::Purge() {
    retired.clear();
}

void NoticeBanners::Observe(const NotificationFeed::State& state) {
    Purge();
    if (muted) return;
    if (state.access != NotificationFeed::Access::Allowed) return;
    std::set<std::wstring> current;
    for (const auto& item : state.items) current.insert(Key(item));
    // A banner keeps only notifications that are still there, and goes with the last (NotificationBanner.Retain).
    std::vector<Banner*> empty;
    for (auto& banner : visible) {
        auto& entries = banner->entries;
        entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const NotificationFeed::Item& item) { return !current.count(Key(item)); }), entries.end());
        if (entries.empty()) empty.push_back(banner.get());
    }
    for (Banner* banner : empty) Close(banner, false);
    std::vector<NotificationFeed::Item> fresh;
    for (const auto& item : state.items)
        if (!known.count(Key(item)) && Fresh(item)) fresh.push_back(item);
    known = current;
    if (!baseline) {
        baseline = true;
        return;
    }
    if (fresh.empty() || ClassicRunning()) {
        Layout();
        return;
    }
    // The three newest, oldest first.
    std::sort(fresh.begin(), fresh.end(), [](const auto& a, const auto& b) { return a.created < b.created; });
    if (fresh.size() > 3) fresh.erase(fresh.begin(), fresh.end() - 3);
    for (const auto& item : fresh)
        if (AppAllows(item.appId)) Show(item);
    Layout();
}

bool NoticeBanners::PrepareBanner(auto& banner, UINT& message, WPARAM& wParam, LRESULT& result, float& x, float& y) {
    switch (message) {
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    case WM_MOUSEMOVE:
        if (!banner->tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, banner->surface.Handle(), 0};
            TrackMouseEvent(&track);
            banner->tracking = true;
        }
        banner->hovered = true;
        return true;
    case WM_MOUSELEAVE:
        banner->tracking = banner->hovered = false;
        return true;
    case WM_LBUTTONUP: {
        if (banner->closing) return true;
        const auto& key = banner->closeKey;
        if (x >= key.left && x < key.right && y >= key.top && y < key.bottom) {
            Close(banner, true);  // the X: the history keeps the notification
        } else {
            NotificationFeed::Item entry = banner->Entry();
            Close(banner, false);
            if (open) open(entry);
        }
        return true;
    }
    case WM_TIMER:
        if (wParam != kExpiryTimer) return false;
        // NotificationBanners.Expire: a hovered banner gets 2 s more.
        if (banner->hovered) banner->expires = std::max(banner->expires, GetTickCount64() + 2000);
        else if (GetTickCount64() >= banner->expires && !banner->closing) Close(banner, true);
        return true;
    default:
        return false;
    }
}

void NoticeBanners::Show(const NotificationFeed::Item& item,bool audible) {
    if(audible)Cue(item);
    if (activity::OwnsNotification(item)) return;
    bool connect = IsGalaxyConnect(item);
    if(inlineHome && inlineHome(item))return;
    if (!connect && ((buds && buds(item)) || (island && island(item)))) return;
    const ULONGLONG lifetime = PopupLifetimeMs();
    for (auto& banner : visible)
        if (!banner->closing && AppKey(banner->Entry()) == AppKey(item)) {
            banner->entries.insert(banner->entries.begin(), item);
            banner->expires = GetTickCount64() + lifetime;
            return;
        }
    while (visible.size() >= 3) Close(visible.front().get(), false);
    auto made = std::make_unique<Banner>();
    Banner* banner = made.get();
    banner->entries.push_back(item);
    banner->compact = connect;
    banner->expires = GetTickCount64() + lifetime;
    banner->surface.OnMessage([this, banner](UINT message, WPARAM w, LPARAM l, LRESULT& result) -> bool {
        float s = banner->surface.Scale(), x = GET_X_LPARAM(l) / s, y = GET_Y_LPARAM(l) / s;
        return PrepareBanner(banner, message, w, result, x, y);
    });
    visible.push_back(std::move(made));
    SetTimer(banner->surface.Handle(), kExpiryTimer, kExpiryCheckMs, nullptr);
    Log("notifications", "popup");
}

namespace {

// Fluid.IconGlowBrush: light of the sender's own colour spilling in from the icon side; none for a grey icon.
void IconSpill(ID2D1DeviceContext* context, IWICBitmapSource* logo, const D2D1_RECT_F& card, float radius) {
    D2D1_COLOR_F colour = ArtworkPalette::Read(logo).dominant;
    if (std::max({colour.r, colour.g, colour.b}) - std::min({colour.r, colour.g, colour.b}) < 28 / 255.f) return;
    D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(colour.r, colour.g, colour.b, 150 / 255.f)}, {1.f, D2D1::ColorF(colour.r, colour.g, colour.b, 0)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1RadialGradientBrush> brush;
    collection = gradient::Stops(context, stops, 2);
    if (!collection) return;
    float w = card.right - card.left, h = card.bottom - card.top;
    context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(card.left + w * .08f, card.top + h * .6f), D2D1::Point2F(), w * .85f, h * 1.3f),
                                       collection.Get(), brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(card, radius, radius), brush.Get());
}

}  // namespace

void NoticeBanners::PaintBannerFace(auto& banner, float& height, float& width, D2D1_RECT_F& shape, int& legibility,
    bool& pill, ID2D1DeviceContext*& context) {
    // LiquidRefraction: the whole card is the still of what was behind it.
    if (banner->still) {
        if (banner->still) {
            if (banner->stillSource.Get() != banner->still.Get() || banner->stillContext != context) {
                banner->stillSource = banner->still;
                banner->stillContext = context;
                banner->stillBitmap.Reset();
                context->CreateBitmapFromWicBitmap(banner->still.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(banner->stillBitmap.Put()));
            }
            if (banner->stillBitmap) context->DrawBitmap(banner->stillBitmap.Get(), shape, 1, D2D1_INTERPOLATION_MODE_LINEAR);
        }
        return;
    }
    if (!pill) {
        const float round = banner->compact ? 22.f : kRadius;
        material::GlassPlate(context, shape, round, true, legibility);
        // The words are always light: over a bright screen the glass darkens until they can be read (4.5:1).
        const float bright = float(std::clamp((banner->brightness - .25) / .5, 0.0, 1.0));
        Com<ID2D1SolidColorBrush> shade;
        context->CreateSolidColorBrush(colour::Of(colour::kBannerShadow, .55f * bright), shade.Put());
        if (shade && bright > 0) context->FillRoundedRectangle(D2D1::RoundedRect(shape, round, round), shade.Get());
        return;
    }
    Com<ID2D1SolidColorBrush> face;
    context->CreateSolidColorBrush(fluid_look::Pill(), face.Put());
    float radius = std::min(banner->Corner(), height / 2);
    if (face)
        context->FillRoundedRectangle(D2D1::RoundedRect(shape, radius, radius), face.Get());
    Com<ID2D1SolidColorBrush> edge;
    context->CreateSolidColorBrush(style::Day() ? D2D1::ColorF(colour::kBlack, .14f) : D2D1::ColorF(colour::kWhite, .14f), edge.Put());
    auto within = D2D1::RectF(.6f, .6f, width - .6f, height - .6f);
    if (edge)
        context->DrawRoundedRectangle(D2D1::RoundedRect(within, radius - .6f, radius - .6f), edge.Get(), 1.2f);
}

void NoticeBanners::PaintBannerContents(float& width, float& height, D2D1_RECT_F& shape, bool& pill, D2D1_COLOR_F& muted,
    D2D1_COLOR_F& title, D2D1_COLOR_F& words, auto& entry, size_t& count, ID2D1DeviceContext*& context, auto& picture) {
    bool icon = picture != nullptr;
    float left = 17 + (icon ? 45.f : 0.f), right = width - 33;
    std::wstring sender = entry.app + (count > 1 ? L"  ·  " + loc::T(L"알림") + L" " + std::to_wstring(count) + loc::T(L"개") : L"");
    // The words sit together, centred in the card between its paddings (the button centres its content).
    float senderHeight = TextHeight(L"가", 11, DWRITE_FONT_WEIGHT_NORMAL, 300, 40);
    float titleBlock = std::min(39.f, TextHeight(entry.title, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, std::max(1.f, right - 12 - left), 200));
    float bodyBlock = entry.body.empty() ? 0 : std::min(34.f, TextHeight(entry.body, 12, DWRITE_FONT_WEIGHT_NORMAL, std::max(1.f, right - 4 - left), 200));
    float block = std::max(icon ? 39.f : 0.f, senderHeight + 5 + titleBlock + 3 + bodyBlock);
    float y = 14 + std::max(0.f, (height - 27 - block) / 2);
    if (pill && entry.Face() && fluid::IconGlows()) IconSpill(context, entry.Face().Get(), shape, std::min(Radius(), height / 2));
    // The icon (32 in its 35 box) 4 under the block's top, 10 before the words.
    if (picture) context->DrawBitmap(picture, D2D1::RectF(17 + 1.5f, y + 5.5f, 17 + 33.5f, y + 37.5f), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    Label(context, sender, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left, y, right, y + senderHeight), muted, false, true);
    y += senderHeight + 5;
    float titleHeight = std::min(39.f, TextHeight(entry.title, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, std::max(1.f, right - 12 - left), 200));
    Label(context, entry.title, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left, y, right - 12, y + titleHeight), title, true, true);
    y += titleHeight + 3;
    if (!entry.body.empty())
        Label(context, entry.body, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left, y, right - 4, std::min(height - 13, y + 34)), words, true,
              true);
}

// The sender's logo, else the installed app's icon.
static ID2D1Bitmap* BannerPicture(ID2D1DeviceContext* context, const auto& entry, float scale, auto& banner) {
    ID2D1Bitmap* picture = nullptr;
    if (entry.Face()) {
        if (banner->faceSource.Get() != entry.Face().Get() || banner->faceContext != context) {
            banner->faceSource = entry.Face();
            banner->faceContext = context;
            banner->faceBitmap.Reset();
            context->CreateBitmapFromWicBitmap(entry.Face().Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(banner->faceBitmap.Put()));
        }
        picture = banner->faceBitmap.Get();
    } else if (!entry.appId.empty()) {
        picture = Icons::Get(context, L"shell:AppsFolder\\" + entry.appId, int(32 * scale + .5f));
    }
    return picture;
}

void NoticeBanners::Paint(Banner* banner) {
    // The card: #E6101216 with a .7 #36FFFFFF rim; the icon (32) in a 45 column, 4 down; the app (11, "· 알림 N개"),
    // the title (14 semibold, up to 39 high, 5 above and 3 below) and the body (12, up to 34 high); padding 17 14 33 13;
    // the X (13 in a 28 key) 7 from the top right.
    Surface& surface = banner->surface;
    float scale = surface.Scale(), width = banner->width, height = banner->height;
    D2D1_RECT_F shape = D2D1::RectF(0, 0, width, height);
    surface.SetGlassShape(shape, banner->Corner());
    // UI 9.5: the panels' own glass (PanelMaterial.PopupSurface with the Glass95 rim), as quick settings.
    // Outside the Fluid UI the card has a shade of its own (PaintBannerFace).
    int legibility = style::Fluid() ? readability::At(surface.Handle(), surface.Scale()) : 0;
    banner->legibility = legibility;
    RECT place{};
    GetWindowRect(surface.Handle(), &place);
    const double around = style::Fluid() ? -1 : readability::Around(place, scale);
    if (around >= 0) banner->brightness = around;
    bool pill = style::Fluid();
    surface.SetBackdropHidden(bool(banner->still));
    surface.DrawPlate([&](ID2D1DeviceContext* context) {
        PaintBannerFace(banner, height, width, shape, legibility, pill, context);
    });
    D2D1_COLOR_F muted = pill ? fluid_look::Faded() : D2D1::ColorF(colour::kBannerEdge), title = pill ? fluid_look::Ink() : D2D1::ColorF(colour::kBannerFace),
                 words = pill ? fluid_look::Ink(.82f) : D2D1::ColorF(colour::kBannerShade);
    const auto& entry = banner->Entry();
    size_t count = banner->entries.size();
    surface.Draw([&](ID2D1DeviceContext* context) {
        ID2D1Bitmap* picture = BannerPicture(context, entry, scale, banner);
        if (banner->compact) {
            PaintCompact(banner, context, picture);
            return;
        }
        PaintBannerContents(width, height, shape, pill, muted, title, words, entry, count, context, picture);
        banner->closeKey = D2D1::RectF(width - 7 - 28, 7, width - 7, 35);
        glyphs::Draw(context, "close", muted, D2D1::Point2F(width - 7 - 14, 21), 13);
    });
}

void NoticeBanners::PaintCompact(Banner* banner, ID2D1DeviceContext* context, ID2D1Bitmap* picture) {
    // No app name: the icon (26 in its 28 box, 9 before the words) and the title (13 semibold) over the body (11.5),
    // centred together in the card's padding 14 9 30 9.
    const auto& entry = banner->Entry();
    float width = banner->width, height = banner->height;
    bool pill = style::Fluid();
    D2D1_COLOR_F muted = pill ? fluid_look::Faded() : D2D1::ColorF(colour::kBannerEdge), title = pill ? fluid_look::Ink() : D2D1::ColorF(colour::kBannerFace),
                 words = pill ? fluid_look::Ink(.82f) : D2D1::ColorF(colour::kBannerShade);
    if (pill && entry.Face() && fluid::IconGlows())
        IconSpill(context, entry.Face().Get(), D2D1::RectF(0, 0, width, height), std::min(banner->Corner(), height / 2));
    float icon = picture ? 37.f : 0.f, room = std::max(1.f, width - 44 - icon);
    float titleWidth = TextWidth(entry.title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 8;
    float bodyWidth = entry.body.empty() ? 0 : TextWidth(entry.body, 11.5f, DWRITE_FONT_WEIGHT_NORMAL);
    float column = std::min(room, std::max(titleWidth, bodyWidth) + 1);
    float left = 14 + std::max(0.f, (width - 44 - icon - column) / 2);
    float titleHeight = TextHeight(L"가", 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, 100, 20);
    float bodyHeight = entry.body.empty() ? 0 : TextHeight(L"가", 11.5f, DWRITE_FONT_WEIGHT_NORMAL, 100, 18);
    float block = titleHeight + 2 + bodyHeight, y = (height - block) / 2;
    if (picture)
        context->DrawBitmap(picture, D2D1::RectF(left + 1, height / 2 - 13, left + 27, height / 2 + 13), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    float x = left + icon;
    Label(context, entry.title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(x, y, x + column - 8, y + titleHeight), title, false);
    if (!entry.body.empty())
        Label(context, entry.body, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(x, y + titleHeight + 2, x + column, y + block), words, false);
    banner->closeKey = D2D1::RectF(width - 7 - 28, 7, width - 7, 35);
    glyphs::Draw(context, "close", muted, D2D1::Point2F(width - 7 - 14, 21), 13);
}

void NoticeBanners::LayoutCompact() {
    // Centred above the dock, stacking upward 8 apart (NotificationBanners.LayoutCompact).
    MONITORINFO monitor = Primary();
    float s = visible.front()->surface.Scale();
    float screenWidth = (monitor.rcMonitor.right - monitor.rcMonitor.left) / s, screenHeight = (monitor.rcMonitor.bottom - monitor.rcMonitor.top) / s;
    float width = std::min(330.f, screenWidth - 24);
    float bottom = std::min((monitor.rcWork.bottom - monitor.rcMonitor.top) / s - 14, screenHeight - style::DockBelow() - 10);
    std::vector<Banner*> overflow;
    for (size_t i = visible.size(); i-- > 0;) {
        Banner* banner = visible[i].get();
        if (banner->closing || !banner->compact) continue;
        float h = banner->DesiredHeight();
        if (bottom - h < 12) {
            overflow.push_back(banner);
            continue;
        }
        Present(banner, int((screenWidth - width) / 2), int(bottom - h), int(width), int(h));
        bottom -= h + 8;
    }
    for (Banner* banner : overflow) Close(banner, false);
}

void NoticeBanners::ReadStill(Banner* banner, const MONITORINFO& monitor, int x, int y, int width, int height) {
    const float scale = banner->surface.Scale();
    banner->still.Reset();
    if (!banner->compact && refraction::Enabled()) {
        RECT place{monitor.rcMonitor.left + int((x + 8) * scale + .5f), monitor.rcMonitor.top + int(y * scale + .5f), 0, 0};
        place.right = place.left + int(width * scale + .5f);
        place.bottom = place.top + int(height * scale + .5f);
        // Light words need the dark tint; the Fluid light mode has dark words.
        banner->still = refraction::Still(place, std::min(banner->Corner(), height / 2.f) * scale, scale, !style::Day(), false);
    }
}

void NoticeBanners::GlideFrom(Banner* banner, float stood) {
    // Room was made for another one, or one has gone: it glides to its new place.
    if (style::Animations() && !banner->unfold && std::abs(stood - banner->y) > .5f &&
        (!banner->slide.Moving() || std::abs(stood - banner->slide.value - banner->y) > .5f)) {
        banner->slide = Tween{0, 0, 0, 0, 1, 0};
        banner->slide.value = stood - banner->y;
        banner->slide.Start(0, .3, 1);
        FrameClock::Instance().Run(banner, [this, banner](double seconds) { return AnimateBannerSurface(banner, seconds); });
    }
}

void NoticeBanners::Present(Banner* banner, int x, int y, int width, int height) {
    MONITORINFO monitor = Primary();
    banner->placement = monitor;
    float s = banner->surface.Scale();
    bool resized = banner->width != width || banner->height != height || !banner->surface.Visible();
    const float stood = banner->y + banner->slide.value;
    banner->x = float(x);
    banner->y = float(y);
    banner->width = float(width);
    banner->height = float(height);
    if (resized)
        banner->surface.Place(monitor.rcMonitor.left + int((x + 8) * s + .5f), monitor.rcMonitor.top + int(y * s + .5f), int(width * s + .5f), int(height * s + .5f));
    if (!banner->surface.Visible()) ReadStill(banner, monitor, x, y, width, height);
    Paint(banner);
    if (!banner->surface.Visible()) {
        banner->progress = 0;
        // The small popup slides up; it does not unfold from the bar.
        if (!banner->compact && style::Animations() && style::FluidMotion() && bar && bar(banner->source.source)) {
            banner->unfold = std::make_unique<FluidUnfold>();
            banner->surface.SetPlateOpacity(0);
            banner->surface.SetBackdropOpacity(0);
            banner->surface.SetContentMotion(0, 1, .5f, .5f, 0);
        }
        banner->Move();
        banner->surface.Show();
        Animate(banner, true);
    } else {
        GlideFrom(banner, stood);
        banner->Move();
    }
}

void NoticeBanners::Layout() {
    // Bottom right beside the status area, above the dock band, stacking upward 9 apart (NotificationBanners.Layout).
    if (visible.empty()) return;
    for(auto& b:visible)b->surface.UseMonitorDpi(style::DockMonitor());
    MONITORINFO monitor = Primary();
    float s = visible.front()->surface.Scale();
    float workRight = (monitor.rcWork.right - monitor.rcMonitor.left) / s, workTop = (monitor.rcWork.top - monitor.rcMonitor.top) / s;
    float workBottom = (monitor.rcWork.bottom - monitor.rcMonitor.top) / s, screenBottom = (monitor.rcMonitor.bottom - monitor.rcMonitor.top) / s;
    float workWidth = (monitor.rcWork.right - monitor.rcWork.left) / s;
    float width = std::min(370.f, workWidth - 24), x = workRight - width - 12;
    float bottom = std::min(workBottom - 12, screenBottom - style::DockBelow() - 10), top = workTop + 12;
    std::vector<Banner*> overflow;
    for (size_t i = visible.size(); i-- > 0;) {
        Banner* banner = visible[i].get();
        if (banner->closing || banner->compact) continue;
        float h = banner->DesiredHeight();
        if (bottom - h < top) {
            overflow.push_back(banner);
            continue;
        }
        Present(banner, int(x), int(bottom - h), int(width), int(h));
        bottom -= h + 9;
    }
    for (Banner* banner : overflow) Close(banner, false);
    if (!visible.empty()) LayoutCompact();
}

// Parked; freed on the next snapshot, outside this step.
void NoticeBanners::Park(Banner* banner) {
    auto found = std::find_if(visible.begin(), visible.end(), [&](const auto& item) { return item.get() == banner; });
    if (found != visible.end()) {
        retired.push_back(std::move(*found));
        visible.erase(found);
        Layout();
    }
}

bool NoticeBanners::AnimateBannerSurface(auto& banner, double& seconds) {
    banner->slide.Step(seconds * style::Pace());
    if (!banner->arriving) {
        banner->Move();
        return banner->slide.Moving();
    }
    banner->elapsed += seconds * style::Pace();
    bool unfolding = banner->unfold != nullptr;
    double length = unfolding ? (banner->to == 1 ? FluidUnfold::kTotal : FluidUnfold::kCloseSeconds) : banner->to == 1 ? .28 : .16;
    double t = style::Animations() ? std::min(1.0, banner->elapsed / length) : 1.0;
    if (unfolding) {
        double at = banner->to == 1 ? t * FluidUnfold::kTotal : FluidUnfold::kBack * (1 - t);
        banner->unfold->Frame(at);
        banner->surface.SetContentMotion(banner->unfold->PillContent(at), 1, .5f, .5f, 0);
    } else {
        banner->progress = banner->from + (banner->to - banner->from) * SpringPosition(t, 1);
    }
    banner->Move();
    if (t < 1) return true;
    banner->arriving = false;
    if (unfolding) {
        banner->progress = banner->to;
        if (banner->to == 1) {
            banner->surface.SetPlateOpacity(1);
            banner->surface.SetBackdropOpacity(1);
        }
        if (banner->to == 1) banner->surface.SetContentMotion(1, 1, .5f, .5f, 0);
        banner->unfold->Hide();
    }
    if (banner->to == 0) {
        banner->surface.Hide();
        Park(banner);
        return false;
    }
    return banner->slide.Moving();
}

void NoticeBanners::Animate(Banner* banner, bool in) {
    // NotificationBanner.Animate: SpringEase.Out over 280 ms in, 160 ms out.
    banner->from = banner->progress;
    banner->to = in ? 1 : 0;
    banner->elapsed = 0;
    banner->arriving = true;
    if (banner->unfold) {
        RECT card;
        GetWindowRect(banner->surface.Handle(), &card);
        banner->unfold->pill = true;
        banner->unfold->Begin(card, std::min(banner->Corner(), banner->height / 2), &banner->source, banner->legibility);
        banner->surface.SetPlateOpacity(0);
        banner->surface.SetBackdropOpacity(0);
        SetWindowPos(banner->surface.Handle(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    FrameClock::Instance().Run(banner, [this, banner](double seconds) {
        return AnimateBannerSurface(banner, seconds);
    });
}

void NoticeBanners::Close(Banner* banner, bool animate) {
    if (!banner || banner->closing) return;
    banner->closing = true;
    KillTimer(banner->surface.Handle(), kExpiryTimer);
    if (animate && banner->surface.Visible()) {
        Animate(banner, false);
        return;
    }
    FrameClock::Instance().Stop(banner);
    if (banner->unfold) banner->unfold->Hide();
    banner->surface.Hide();
    auto found = std::find_if(visible.begin(), visible.end(), [&](const auto& item) { return item.get() == banner; });
    if (found != visible.end()) {
        retired.push_back(std::move(*found));
        visible.erase(found);
    }
    Layout();
}

}  // namespace otb

namespace otb {

bool NoticeBanners::CheckOrdinaryBanner(bool& passed, auto& expect, auto& feed, RECT& area) {
    if(!feed.visible.empty()){
        const auto work=Primary().rcWork;
        auto& popup=feed.visible.front();popup->progress=1;popup->Move();GetWindowRect(popup->surface.Handle(),&area);
        expect(area.top>(work.top+work.bottom)/2&&area.right>=work.right-50,"ordinary banner keeps its original bottom-right position");
    }
    return passed;
}

void NoticeBanners::CheckIslandRoute(auto& expect, auto& host, auto& feed, auto& firstNotice, auto& secondNotice, auto& thirdNotice, auto& updated) {
    host.SetNotices({firstNotice,updated});
    expect(host.inlineRow.detail==updated.body&&host.inlineLogoSource.Get()==updated.logo.Get(),"a live edit and late app logo update the existing notice, without a second popup");
    feed.Probe(thirdNotice);
    expect(host.inlineRow.title.size()==72&&host.inlineRow.detail.size()==144,"island has bounded single-line text even for oversized incoming messages");
    host.SetNotices({firstNotice,secondNotice});
}

bool NoticeBanners::ExerciseHomeFeed(bool& passed, auto& expect, auto& settings, auto& host, const HWND& center,
    auto& feed, auto& firstNotice, auto& secondNotice, RECT& area) {
    activity::Item owner;owner.kind=activity::Kind::External;owner.key=L"synthetic-live";owner.notice=std::make_shared<NotificationFeed::Item>(firstNotice);
    host.activities={owner};feed.Probe(firstNotice);
    expect(host.inlineNotice.live.empty()&&feed.visible.empty(),"notification already owned by a live activity produces no second face or popup");
    host.activities.clear();
    host.probeInlineAllowed=false;feed.Probe(secondNotice);
    expect(host.inlineNotice.live.empty()&&feed.visible.empty(),"blocked notification policy has no island or duplicate fallback");
    host.probeInlineAllowed=true;feed.Probe(secondNotice);host.probeInlineAllowed=false;
    host.CheckInlineLeaseExpiry(GetTickCount64());
    expect(host.inlineRow.title.empty()&&host.inlineRow.detail.empty()&&!host.inlineLogoSource&&host.inlineNotice.live.empty(),"a policy change drops preview text and artwork rather than replaying after unlock");
    host.probeInlineAllowed=true;feed.Probe(secondNotice);
    std::wstring opened;UINT32 id=0;host.openInlineNotice=[&](const auto& app,auto n){opened=app;id=n;};
    host.glance->VisibleFootprint(area);POINT pt{(area.left+area.right)/2,(area.top+area.bottom)/2};ScreenToClient(center,&pt);
    const LPARAM at=MAKELPARAM(pt.x,pt.y);SendMessageW(center,WM_LBUTTONDOWN,MK_LBUTTON,at);SendMessageW(center,WM_LBUTTONUP,0,at);
    expect(opened==secondNotice.appId&&id==secondNotice.id&&host.inlineNotice.live.empty(),"clicking the drawn center notification identifies only the pressed sender and id");
    feed.Probe(secondNotice);SendMessageW(center,WM_KEYDOWN,VK_ESCAPE,0);
    expect(host.inlineNotice.live.empty()&&id==secondNotice.id,"Escape dismisses the transient notice without activating it");
    feed.Probe(firstNotice);host.glance->VisibleFootprint(area);pt={(area.left+area.right)/2,(area.top+area.bottom)/2};ScreenToClient(center,&pt);
    SendMessageW(center,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(pt.x,pt.y));host.SetNotices({});
    SendMessageW(center,WM_LBUTTONUP,0,MAKELPARAM(pt.x,pt.y));
    expect(!host.HomeInMotion()&&host.inlineNotice.live.empty()&&GetCapture()!=center&&id==secondNotice.id,"withdrawal during a press cannot activate the underlying player or stale sender");
    host.ShowReferenceHome(true,true);feed.Probe(firstNotice);
    expect(host.HomeInMotion()&&host.inlineNotice.live.empty()&&feed.visible.empty(),"an expanded Home already owns its history and receives no duplicate popup");
    host.ShowReferenceHome(false,true);
    settings.Set("Animations",Json::Of(true));data::Save(L"settings.json",settings);style::Reload();
    feed.Probe(firstNotice);expect(!style::Animations()||FrameClock::Instance().Running(&host.glanceAmount),"arrival uses the existing live-activity morph rather than creating another surface");
    host.inlineHover=false;host.CheckInlineLeaseExpiry(GetTickCount64()+30000);
    host.glance->Hide();feed.Probe(secondNotice);
    expect(feed.visible.size()==1&&feed.visible.front()->surface.Handle()!=center,"a missing compact Home still routes to the ordinary banner");
    return CheckOrdinaryBanner(passed, expect, feed, area);
}

bool NoticeBanners::CheckHomeRoute(std::string& report) {
    if(!GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER",nullptr,0) || !GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",nullptr,0)) return false;
    bool ok=true;
    const auto expect=[&](bool value,const char* label){report+=(value?"PASS ":"FAIL ")+std::string(label)+"\n";ok &= value;};
    Json saved;if(!data::Load(L"settings.json",saved))saved=Json::Object();
    struct Restore{Json value;~Restore(){data::Save(L"settings.json",value);style::Reload();}}restore{saved};
    auto settings=saved;settings.Set("CompanionTopBar",Json::Of(true));settings.Set("Animations",Json::Of(false));settings.Set("DexDesktop",Json::Of(false));
    if(!data::Save(L"settings.json",settings))return false;
    style::Reload();
    TopBar host(false);host.probe=true;host.Layout();
    host.activities.clear();host.media=MediaCard::Sample();host.media.playing=true;host.Layout();
    const HWND center=host.glance->Handle();const auto order=host.sourceOrder.shown;
    NoticeBanners feed;feed.inlineHome=[&](const auto& n){return host.ShowInlineNotice(n);};
    NotificationFeed::Item a;a.id=1;a.app=L"Fixture A";a.appId=L"fixture.A";a.title=L"private 924613";a.body=L"Never shown message text";a.picture=MediaCard::Sample().cover;
    auto b=a;b.id=2;b.app=L"Fixture B";b.appId=L"fixture.B";b.title=L"Build ready";b.body=L"Tap to see\nthe changelog";
    auto c=b;c.id=4;c.title=std::wstring(90,L'T');c.body=std::wstring(180,L'B');
    feed.Probe(a);RECT area{};
    expect(feed.visible.empty()&&host.glance->Handle()==center&&host.glance->VisibleFootprint(area)&&!IsRectEmpty(&area)&&
           host.inlineRow.key==L"@incoming-notice"&&host.referenceCompactKeys.empty(),"the actual main Home displays the incoming face with no toast HWND or stale transport control");
    expect(host.inlineRow.title.find(a.app)!=std::wstring::npos&&host.inlineRow.title.find(L"924613")==std::wstring::npos&&
           host.inlineRow.title.find(a.body)==std::wstring::npos&&!host.inlineLogoSource,"a sensitive notification shows only its app identity, never the code, body or contact photo");
    feed.Probe(a);feed.Probe(b);expect(host.inlineNotice.live.size()==2&&host.inlineNotice.live.front().id==2&&
           host.sourceOrder.shown==order&&feed.visible.empty(),"duplicate delivery is ignored and a new sender takes the same face without mutating the live order");
    expect(host.inlineRow.title==b.title&&host.inlineRow.detail==L"Tap to see the changelog"&&host.inlineLogoSource.Get()==b.picture.Get()&&
        host.glanceWidthToken.find(b.title)==std::wstring::npos,"normal notification uses the actual title, body and supplied local image without caching the text as a layout key");
    auto updated=b;updated.picture.Reset();updated.logo=a.picture;updated.body=L"New detail";
    CheckIslandRoute(expect, host, feed, a, b, c, updated);
    auto a2=a;a2.id=3;feed.Probe(a2);
    expect(host.inlineRow.title.find(L"2")!=std::wstring::npos,"same-sender notices share one counted face");
    host.SetNotices({a,b});expect(host.inlineNotice.live.size()==2&&host.inlineNotice.live.front().id==b.id,"withdrawn notice immediately yields to the next valid lease");
    const auto end=host.inlineNotice.live.front().until+10000;host.inlineHover=false;
    host.CheckInlineLeaseExpiry(end);
    expect(host.inlineNotice.live.empty()&&host.glanceKey==L"@media"&&host.sourceOrder.shown==order&&feed.visible.empty(),
           "expiry clears the inline face and restores the underlying real playback on the same HWND");
    return ExerciseHomeFeed(ok, expect, settings, host, center, feed, a, b, area);
}

void NoticeBanners::Probe(const NotificationFeed::Item& item) {
    Purge();
    baseline = true;
    Show(item,false);
    Layout();
}

}  // namespace otb
