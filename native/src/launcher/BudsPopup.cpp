#include "launcher/BudsPopup.h"
#include "gfx/Colours.h"

#include <windowsx.h>

#include <algorithm>
#include <cwctype>
#include <regex>

#include "core/Json.h"
#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "gfx/Graphics.h"
#include "shell/DataStore.h"
#include "system/AudioOutputs.h"
#include "shell/PackageLogo.h"
#include "ui/BudsSymbol.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Motion.h"
#include "ui/Readability.h"
#include "ui/Style.h"

namespace otb {

using draw::Label;

namespace {

constexpr float kRadius = 31;
constexpr UINT_PTR kExpiry = 1;
constexpr UINT kOutsidePress = WM_APP + 120;
constexpr UINT32 kIslandId = 0xB0D5;

// BudsConnectionTracker.Normalize.
std::wstring Normalize(std::wstring name) {
    if (name.size() > 3 && towupper(name[0]) == L'L' && towupper(name[1]) == L'E' && (name[2] == L'_' || name[2] == L' ' || name[2] == L'-'))
        name = name.substr(3);
    std::wstring result;
    for (wchar_t c : name)
        if (!iswspace(c)) result += wchar_t(towupper(c));
    return result;
}

bool Has(const std::wstring& text, const wchar_t* pattern) {
    return std::regex_search(text, std::wregex(pattern, std::regex::ECMAScript | std::regex::icase));
}

static Com<IWICBitmapSource> RenderBudsPicture(auto& result, auto& wic, auto& bitmap) {
    // The drawing is thin line art in the middle of a wide empty field: only the drawn part is kept, so it fills its place.
    UINT width = 0, height = 0;
    bitmap->GetSize(&width, &height);
    std::vector<BYTE> pixels(size_t(width) * height * 4);
    if (SUCCEEDED(bitmap->CopyPixels(nullptr, width * 4, UINT(pixels.size()), pixels.data()))) {
        UINT left = width, top = height, right = 0, bottom = 0;
        for (UINT y = 0; y < height; ++y)
            for (UINT x = 0; x < width; ++x)
                if (pixels[(size_t(y) * width + x) * 4 + 3] > 16) {
                    left = std::min(left, x), right = std::max(right, x + 1);
                    top = std::min(top, y), bottom = std::max(bottom, y + 1);
                }
        Com<IWICBitmapClipper> clipper;
        WICRect drawn{INT(left), INT(top), INT(right) - INT(left), INT(bottom) - INT(top)};
        if (drawn.Width > 0 && drawn.Height > 0 && SUCCEEDED(wic->CreateBitmapClipper(clipper.Put())) && SUCCEEDED(clipper->Initialize(bitmap.Get(), &drawn))) {
            clipper->QueryInterface(__uuidof(IWICBitmapSource), result.PutVoid());
            return result;
        }
    }
    bitmap->QueryInterface(__uuidof(IWICBitmapSource), result.PutVoid());
    return result;
}

// The model's picture from the installed Samsung Settings app (no artwork is shipped).
Com<IWICBitmapSource> Picture(const std::wstring& model) {
    Com<IWICBitmapSource> result;
    if (model.empty()) return result;
    std::wstring file;
    for (const wchar_t* family : {L"SAMSUNGELECTRONICSCO.LTD.SamsungSettings1.5_3c1yjt4zspk6g", L"SAMSUNGELECTRONICSCO.LTD.SamsungSettings_3c1yjt4zspk6g"}) {
        std::wstring folder = PackageFolder(family);
        if (folder.empty()) continue;
        std::wstring candidate = folder + L"\\EasyConnect2\\Assets\\Buds\\" + model + L"_IMG_Connect.png";
        if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
            file = candidate;
            break;
        }
    }
    if (file.empty()) return result;
    auto* wic = Graphics::Instance().Wic();
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> frame;
    Com<IWICBitmapScaler> scaler;
    Com<IWICFormatConverter> converter;
    Com<IWICBitmap> bitmap;
    UINT w = 0, h = 0;
    if (FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.Put())) ||
        FAILED(decoder->GetFrame(0, frame.Put())) || FAILED(frame->GetSize(&w, &h)) || !w || !h)
        return result;
    double fit = std::min(1.0, 192.0 / std::max(w, h));
    if (FAILED(wic->CreateBitmapScaler(scaler.Put())) ||
        FAILED(scaler->Initialize(frame.Get(), std::max(1u, UINT(w * fit)), std::max(1u, UINT(h * fit)), WICBitmapInterpolationModeFant)) ||
        FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)) ||
        FAILED(wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, bitmap.Put())))
        return result;
    return RenderBudsPicture(result, wic, bitmap);
}

// The picture for a notice: the model its name tells, else the one its words or the current output tell.
std::wstring ModelFor(const std::wstring& name, const std::wstring& detail) {
    std::wstring model = BudsModelName(name);
    if (model.empty()) model = BudsModelName(detail);
    if (model.empty())
        for (const auto& output : AudioOutputs())
            if (output.current) model = BudsModelName(output.name);
    if (model.empty() && IsBudsName(name + L" " + detail)) model = L"Buds";
    return model;
}

// NotificationPopups and BudsConnectionPopups, and the C# app (which shows its own) not running.
bool Enabled() {
    auto settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    return settings["NotificationPopups"].Bool(true) && settings["BudsConnectionPopups"].Bool(true) && !data::CSharpRunning();
}

}  // namespace

BudsPopup::BudsPopup() {}

BudsPopup::~BudsPopup() {
    arrival.Stop();
    FrameClock::Instance().Stop(this);
}

void BudsPopup::Connected(const std::wstring& name, const std::wstring& detail) {
    if (!Enabled()) return;
    Info info;
    info.name = name;
    info.detail = detail;
    Show(std::move(info), true);
}

bool BudsPopup::Take(const NotificationFeed::Item& item) {
    // BudsInfo.Toast: Samsung's notice that Buds connected, not one about them disconnecting.
    bool samsung = item.appId.find(L"SamsungSettings") != std::wstring::npos || item.appId.find(L"GalaxyBuds") != std::wstring::npos ||
                   item.app == L"삼성 설정" || _wcsicmp(item.app.c_str(), L"Samsung Settings") == 0;
    std::wstring words = item.title + L" " + item.body;
    if (!samsung || !IsBudsName(words) || Has(words, L"disconnected|not connected|연결 해제|연결 끊|연결되지")) return false;
    bool connection = Has(words, L"connected|연결됨|연결되었|연결됐|L\\s*(·|:)|케이스|case|[0-9]\\s*%");
    if (!connection && !(IsBudsName(item.title) && item.body.empty())) return false;
    if (!Enabled()) return false;
    Info info;
    info.name = item.title;
    info.detail = item.body.empty() ? L"연결됨" : item.body;
    info.native = true;
    info.source = item;
    Show(std::move(info), false);
    return true;
}

void BudsPopup::ReadBluetoothEntry(auto& info, std::wstring& name, ULONGLONG& now) {
    if (!visible && island) {
        NotificationFeed::Item entry;
        entry.id = kIslandId;
        entry.app = L"Bluetooth";
        entry.appId = L"OneTaskBar.Buds";
        entry.title = info.name;
        entry.body = info.detail;
        FILETIME time;
        GetSystemTimeAsFileTime(&time);
        entry.created = (INT64(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        entry.logo = Picture(ModelFor(info.name, info.detail));
        if (!entry.logo)
            entry.logo = info.source.logo;
        entry.artwork = info.source.artwork;
        auto source = info.source;
        bool native = info.native;
        auto notification = openNotification;
        auto bluetooth = openBluetooth;
        if (island(entry, [source, native, notification, bluetooth](const NotificationFeed::Item&) {
                if (native && notification) notification(source);
                else if (!native && bluetooth) bluetooth();
            })) {
            lastName = name;
            lastShown = now;
            return;
        }
    }
    lastName = name;
    lastShown = now;
    if (visible && Normalize(current.name) == name && current.native && !info.native) {
        expires = now + 7000;
        return;
    }
    Present(info);
}

void BudsPopup::Show(Info info, bool connection) {
    std::wstring name = Normalize(info.name);
    ULONGLONG now = GetTickCount64(), since = lastShown ? now - lastShown : ~0ull;
    // Samsung's own notice (each earbud's and the case's battery) outranks the plain "connected" one.
    if (connection && !info.native && lastNative && name == lastName && since < 30000) return;
    if (!visible && !connection && name == lastName && lastNative && since < 15000) return;
    if (info.native) lastNative = true;
    else if (name != lastName || since >= 30000) lastNative = false;
    return ReadBluetoothEntry(info, name, now);
}

void BudsPopup::PlaceBudsPopup() {
    // BudsConnectionPopup.Position: centred at the bottom of the foreground window's screen, clear of the dock.
    HWND front = GetForegroundWindow();
    MONITORINFO monitor{sizeof(monitor)};
    HMONITOR targetMonitor = nullptr;
    if (!visible) {
        targetMonitor = MonitorFromWindow(front, MONITOR_DEFAULTTOPRIMARY);
        GetMonitorInfoW(targetMonitor, &monitor);
        screen = monitor.rcMonitor;
    } else {
        targetMonitor = MonitorFromRect(&screen, MONITOR_DEFAULTTOPRIMARY);
        GetMonitorInfoW(targetMonitor, &monitor);
    }
    surface->UseMonitorDpi(targetMonitor);
    float scale = surface->Scale();
    width = std::min(356.f, (monitor.rcWork.right - monitor.rcWork.left) / scale - 24);
    bool rich = current.native && current.source.artwork;
    headerHeight = !rich && picture ? 94.f : 82.f;
    heroHeight = 0;
    if (rich) {
        UINT imageWidth = 0, imageHeight = 0;
        if (SUCCEEDED(current.source.artwork->GetSize(&imageWidth, &imageHeight)) && imageWidth && imageHeight)
            heroHeight = std::clamp((width - 44) * float(imageHeight) / imageWidth, 76.f, 180.f);
    }
    height = headerHeight + (heroHeight > 0 ? heroHeight + 12 : 0);
    float bottom = (monitor.rcWork.bottom - monitor.rcMonitor.top) / scale - 14;
    if (monitor.dwFlags & MONITORINFOF_PRIMARY)
        bottom = std::min(bottom, (monitor.rcMonitor.bottom - monitor.rcMonitor.top) / scale - style::DockBelow() - 10);
    x = ((monitor.rcMonitor.right - monitor.rcMonitor.left) / scale - width) / 2;
    y = bottom - height;
    surface->Place(screen.left + int(x * scale + .5f), screen.top + int((y + 12) * scale + .5f), int(width * scale + .5f), int(height * scale + .5f));
    Paint();
    SetTimer(surface->Handle(), kExpiry, 500, nullptr);
}

void BudsPopup::Present(const Info& info) {
    if (info.source.artwork.Get() != current.source.artwork.Get())
        heroBitmap.Reset();
    current = info;
    expires = GetTickCount64() + 7000;
    std::wstring model = ModelFor(info.name, info.detail);
    if (model != pictureModel || !picture) {
        pictureModel = model;
        picture = Picture(model);
        modelBitmap.Reset();
    }
    if (!surface) {
        surface = std::make_unique<Surface>(L"One TaskBar · Buds popup", false, true);
        surface->OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
    }
    PlaceBudsPopup();
    if (!visible) {
        visible = true;
        hovered = false;
        progress = 0;
        Move();
        surface->Show();
        outside.Arm(surface->Handle(), kOutsidePress);
        arrival.Begin([this] { Paint(); });
    }
    Animate(true);
    Log("buds", std::string(info.native ? "popup from Samsung's notification" : "popup") + (picture ? ", picture " + Narrow(model) : ", no picture"));
}

void BudsPopup::DrawModelBitmap(ID2D1DeviceContext*& context, float& left) {
    Com<ID2D1SolidColorBrush> ink;
    if (!modelBitmap)
        context->CreateBitmapFromWicBitmap(picture.Get(), nullptr, modelBitmap.Put());
    if (modelBitmap && SUCCEEDED(context->CreateSolidColorBrush(material::Text(), ink.Put()))) {
        // Grey line art as shipped; drawn in the words' ink so it reads on the light and on the dark glass.
        D2D1_SIZE_F size = modelBitmap->GetSize();
        float fit = 56 / std::max(size.width, size.height), w = size.width * fit, h = size.height * fit;
        float cx = left + 31, cy = headerHeight / 2;
        auto before = context->GetAntialiasMode();
        context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        context->FillOpacityMask(modelBitmap.Get(), ink.Get(), D2D1_OPACITY_MASK_CONTENT_GRAPHICS, D2D1::RectF(cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2),
                                 D2D1::RectF(0, 0, size.width, size.height));
        context->SetAntialiasMode(before);
    }
    left += 74;
}

void BudsPopup::DrawBudsHero(D2D1_RECT_F& shape, ID2D1DeviceContext*& context) {
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    if (device.Get() != bitmapDevice) {
        bitmapDevice = device.Get();
        modelBitmap.Reset();
        heroBitmap.Reset();
    }
    arrival.Content(context, shape, kRadius, [&] {
    // Padding 21 14 35 14; the picture 62 in a 74 column; the name (15 semibold), and 5 under it the orange
    // Bluetooth badge (20) with the state (12); the X (11 in a 24 key) 6 from the top and 7 from the right.
    float left = 21, right = width - 35;
    bool rich = current.native && current.source.artwork;
    if (!rich && picture) {
        DrawModelBitmap(context, left);
    }
    if (rich && heroHeight > 0) {
        if (!heroBitmap)
            context->CreateBitmapFromWicBitmap(current.source.artwork.Get(), nullptr, heroBitmap.Put());
        if (heroBitmap) {
            auto size = heroBitmap->GetSize();
            float scale = std::min((width - 44) / size.width, heroHeight / size.height);
            float w = size.width * scale, h = size.height * scale;
            auto box = D2D1::RectF((width - w) / 2, headerHeight + (heroHeight - h) / 2, (width + w) / 2, headerHeight + (heroHeight + h) / 2);
            context->DrawBitmap(heroBitmap.Get(), box, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        }
    }
    float top = (headerHeight - 45) / 2;
    Label(context, current.name, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left, top, right, top + 20), material::Text(), false);
    Com<ID2D1SolidColorBrush> orange;
    if (SUCCEEDED(context->CreateSolidColorBrush(D2D1::ColorF(colour::kBudsLow), orange.Put())))
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(left + 10, top + 35), 10, 10), orange.Get());
    glyphs::Draw(context, "bluetooth", D2D1::ColorF(colour::kBudsGround), D2D1::Point2F(left + 10, top + 35), 13);
    Label(context, current.detail, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + 26, top + 25, right, top + 45), material::Muted(), false);
    glyphs::Draw(context, "close", material::Muted(), D2D1::Point2F(width - 19, 18), 11);
    });
}

void BudsPopup::Paint() {
    D2D1_RECT_F shape = D2D1::RectF(0, 0, width, height);
    legibility = readability::At(surface->Handle(), surface->Scale());
    arrival.Glass(*surface, shape, kRadius, legibility);
    surface->Draw([&](ID2D1DeviceContext* context) {
        DrawBudsHero(shape, context);
    });
}

void BudsPopup::Move() {
    float scale = surface->Scale(), shown = float(std::clamp(progress, 0.0, 1.0));
    SetWindowPos(surface->Handle(), HWND_TOPMOST, screen.left + int(x * scale + .5f), screen.top + int((y + (1 - shown) * 12) * scale + .5f), 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    surface->SetPlateOpacity(shown);
    surface->SetBackdropOpacity(shown);
    surface->SetContentMotion(shown, 1, .5f, .5f, 0);
}

void BudsPopup::Animate(bool in) {
    from = progress;
    to = in ? 1 : 0;
    elapsed = 0;
    FrameClock::Instance().Run(this, [this](double seconds) {
        elapsed += seconds;
        double t = style::Animations() ? std::min(1.0, elapsed / (to == 1 ? .24 : .15)) : 1.0;
        progress = from + (to - from) * SpringPosition(t, 1);
        Move();
        if (t < 1) return true;
        progress = to;
        Move();
        if (to == 0) {
            arrival.Stop();
            surface->Hide();
            visible = false;
            RetireArtwork();
        }
        return false;
    });
}

void BudsPopup::Hide(bool animate) {
    if (!visible) return;
    outside.Disarm();
    arrival.Stop();
    KillTimer(surface->Handle(), kExpiry);
    if (animate) {
        Animate(false);
        return;
    }
    FrameClock::Instance().Stop(this);
    surface->Hide();
    visible = false;
    progress = 0;
    RetireArtwork();
}

void BudsPopup::RetireArtwork() {
    modelBitmap.Reset();
    heroBitmap.Reset();
    picture.Reset();
    pictureModel.clear();
    current = Info{};
    bitmapDevice = nullptr;
}

void BudsPopup::Open() {
    Info info = current;
    Hide(true);
    if (info.native && openNotification) openNotification(info.source);
    else if (!info.native && openBluetooth) openBluetooth();
}

bool BudsPopup::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float scale = surface->Scale(), px = GET_X_LPARAM(l) / scale, py = GET_Y_LPARAM(l) / scale;
    switch (message) {
    case WM_MOUSEACTIVATE:
        result = MA_NOACTIVATE;
        return true;
    case WM_MOUSEMOVE:
        if (!tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface->Handle(), 0};
            TrackMouseEvent(&track);
            tracking = true;
        }
        hovered = true;
        return true;
    case WM_MOUSELEAVE:
        tracking = hovered = false;
        return true;
    case WM_LBUTTONUP:
        if (!visible || to == 0) return true;
        if (px >= width - 31 && py < 30) Hide(true);
        else Open();
        return true;
    case kOutsidePress:
        Hide(true);
        return true;
    case WM_TIMER:
        if (w != kExpiry) return false;
        if (hovered) expires = std::max(expires, GetTickCount64() + 2000);
        else if (GetTickCount64() >= expires) Hide(true);
        return true;
    default:
        return false;
    }
}

void BudsPopup::Probe() {
    Info info;
    info.name = L"Galaxy Buds4 Pro";
    info.detail = L"연결됨 · 배터리 80%";
    Present(info);
}

}  // namespace otb
