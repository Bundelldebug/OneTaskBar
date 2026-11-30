#include "ui/MediaCard.h"
#include "desktop/DesktopWidgets.h"
#include "desktop/WidgetHost.h"
#include "shell/DataStore.h"

#include <windowsx.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/Pins.h"
#include "ui/Draw.h"
#include "ui/Style.h"

namespace otb {

namespace {

const wchar_t* kClass = L"OneTaskBar.Native.DesktopWidget";
constexpr UINT_PTR kTimer = 1;

bool ClassicRunning() {
    return data::CSharpRunning();
}

D2D1_COLOR_F Argb(int a, int r, int g, int b) { return D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }

// DesktopWidgetNative.FindDesktop: the icon view of the desktop (inside Progman or a WorkerW).
HWND DesktopView() {
    HWND view = nullptr;
    EnumWindows(
        [](HWND window, LPARAM data) -> BOOL {
            wchar_t kind[80] = L"";
            GetClassNameW(window, kind, 80);
            if (wcscmp(kind, L"Progman") != 0 && wcscmp(kind, L"WorkerW") != 0) return TRUE;
            HWND found = FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr);
            if (!found) return TRUE;
            *reinterpret_cast<HWND*>(data) = found;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&view));
    return view;
}

Com<ID2D1LinearGradientBrush> Gradient(ID2D1DeviceContext* context, std::initializer_list<D2D1_GRADIENT_STOP> stops, D2D1_POINT_2F from, D2D1_POINT_2F to) {
    std::vector<D2D1_GRADIENT_STOP> list(stops);
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> brush;
    context->CreateGradientStopCollection(list.data(), UINT32(list.size()), collection.Put());
    if (collection) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to), collection.Get(), brush.Put());
    return brush;
}

}  // namespace

DesktopWidgets::DesktopWidgets() {}

DesktopWidgets::~DesktopWidgets() {
    Forget();
    session.reset();
    widgets.clear();
}

int DesktopWidgets::SavePictures(const std::wstring& folder) const {
    int saved = 0;
    auto* wic = Graphics::Instance().Wic();
    for (const auto& widget : widgets) {
        if (!widget->bits) continue;
        GdiFlush();
        Com<IWICBitmap> source;
        Com<IWICStream> stream;
        Com<IWICBitmapEncoder> encoder;
        Com<IWICBitmapFrameEncode> frame;
        std::wstring path = folder + L"\\native-widget-" + widget->tile.family + L".png";
        if (SUCCEEDED(wic->CreateBitmapFromMemory(UINT(widget->pw), UINT(widget->ph), GUID_WICPixelFormat32bppPBGRA, UINT(widget->pw * 4), UINT(widget->pw * widget->ph * 4), static_cast<BYTE*>(widget->bits), source.Put())) && SUCCEEDED(wic->CreateStream(stream.Put())) &&
            SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) && SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.Put())) &&
            SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(frame.Put(), nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
            SUCCEEDED(frame->WriteSource(source.Get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit()))
            ++saved;
    }
    return saved;
}

void DesktopWidgets::Start(bool probing) {
    beside = probing;
    if (!beside && ClassicRunning()) return;
    // The C# settings: DesktopWidgets on; the widgets of the primary monitor from desktop-widgets.json.
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    if (!settings["DesktopWidgets"].Bool(false)) return;
    HWND view = DesktopView();
    if (!view) {
        Log("widgets", "no desktop view");
        return;
    }
    screens = ReadWidgetScreens();
    if (screens.empty()) return;
    // WidgetMaterial.Glass / Blur / Tinted.
    glass = style::Glass95() && settings["WidgetGlass"].Bool(true);
    int percent = std::clamp(int(settings["WidgetOpacity"].Number(100)), 10, 100);
    int radius = std::clamp(int(settings["WidgetBlur"].Number(0)), 0, 40);
    opacity = percent / 100.f;
    blurRadius = glass ? std::max(26, radius) : radius;
    bool tinted = glass || percent < 60;
    for (auto& screen : screens) {
        screen.wallpaper = Wallpaper::Read(screen.bounds);
        screen.scheme = tinted ? TileScheme::Tinted(screen.wallpaper.average) : TileScheme::Plain(style::Dark());
    }
    WNDCLASSEXW type{sizeof(type)};
    type.lpfnWndProc = &DesktopWidgets::Procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = kClass;
    RegisterClassExW(&type);
    Json slots = Json::ReadFile(LegacyDataFolder() + L"\\desktop-widgets.json");
    for (const auto& slot : slots.Items()) {
        std::wstring key = slot["Key"].String();
        size_t colon = key.find(L':');
        if (colon == std::wstring::npos || key.size() < colon + 4) continue;
        auto widget = std::make_unique<Widget>();
        widget->owner = this;
        widget->id = slot["Id"].String();
        widget->tile.family = key.substr(0, colon);
        widget->tile.columns = key[colon + 1] - L'0';
        widget->tile.rows = key[colon + 3] - L'0';
        // A widget whose monitor is not connected is not shown (it keeps its saved place), as C#. With a single
        // display it is shown there instead, so a changed display does not empty the desktop; its saved monitor stays
        // until it is dragged.
        widget->screen = FindWidgetScreen(screens, slot["Monitor"].String());
        if (widget->screen < 0 && screens.size() == 1) {
            widget->screen = 0;
            widget->borrowed = true;
        }
        if (!widget->tile.Known() || widget->screen < 0) continue;
        const WidgetScreen& screen = screens[size_t(widget->screen)];
        widget->x = float(slot["X"].Number());
        widget->y = float(slot["Y"].Number());
        widget->width = float(slot["Width"].Number(widget->tile.Width()));
        widget->height = float(slot["Height"].Number(widget->tile.Height()));
        widget->x = std::clamp(widget->x, 0.f, std::max(0.f, screen.width - widget->width));
        widget->y = std::clamp(widget->y, 0.f, std::max(0.f, screen.height - widget->height));
        Place(*widget);
        POINT at{widget->px, widget->py};
        MapWindowPoints(nullptr, view, &at, 1);
        widget->window = CreateWindowExW(WS_EX_LAYERED, kClass, L"One TaskBar · 바탕화면 위젯", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, at.x, at.y, widget->pw, widget->ph, view,
                                         nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!widget->window) {
            Log("widgets", "window refused " + std::to_string(GetLastError()));
            continue;
        }
        SetWindowLongPtrW(widget->window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(widget.get()));
        widget->touch.Bind(widget->window);
        widget->tile.host = widget->window;
        // Above the icon list, which would otherwise take its presses.
        SetWindowPos(widget->window, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (widget->tile.family == L"player" && !session) {
            // One media session for the player, owned by its window (MediaSession posts kMediaMessage there).
            session.reset(new MediaSession(widget->window));
            media = session->Read();
        }
        if (widget->tile.family == L"player") widget->tile.media = &media;
        widget->tile.action = [this](int id) { Act(id); };
        Paint(*widget);
        widgets.push_back(std::move(widget));
    }
    Log("widgets", "shown " + std::to_string(widgets.size()));
}

// The widget's pixels from its place on its monitor.
void DesktopWidgets::Place(Widget& widget) const {
    const WidgetScreen& screen = screens[size_t(widget.screen)];
    widget.px = screen.work.left + int(std::lround(widget.x * screen.scale));
    widget.py = screen.work.top + int(std::lround(widget.y * screen.scale));
    widget.pw = int(std::lround(widget.width * screen.scale));
    widget.ph = int(std::lround(widget.height * screen.scale));
}

void DesktopWidgets::Paint(Widget& widget) {
    const WidgetScreen& screen = screens[size_t(widget.screen)];
    float scale = screen.scale;
    const Wallpaper& wallpaper = screen.wallpaper;
    const TileScheme& scheme = screen.scheme;
    if (!widget.memory) {
        HDC desktop = GetDC(nullptr);
        widget.memory = CreateCompatibleDC(desktop);
        ReleaseDC(nullptr, desktop);
        BITMAPINFO header{};
        header.bmiHeader.biSize = sizeof(header.bmiHeader);
        header.bmiHeader.biWidth = widget.pw;
        header.bmiHeader.biHeight = -widget.ph;
        header.bmiHeader.biPlanes = 1;
        header.bmiHeader.biBitCount = 32;
        widget.bitmap = CreateDIBSection(widget.memory, &header, DIB_RGB_COLORS, &widget.bits, nullptr, 0);
        widget.old = SelectObject(widget.memory, widget.bitmap);
        D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96 * scale, 96 * scale);
        Graphics::Instance().D2DFactory()->CreateDCRenderTarget(&properties, widget.target.Put());
        if (!widget.target) return;
    }
    RECT bounds{0, 0, widget.pw, widget.ph};
    widget.target->BindDC(widget.memory, &bounds);
    Com<ID2D1DeviceContext> context;
    widget.target->QueryInterface(__uuidof(ID2D1DeviceContext), context.PutVoid());
    if (!context) return;
    float w = widget.width, h = widget.height;
    WidgetTile& tile = widget.tile;
    // DesktopWidgetView.Shape: a pill for one-row wide tiles, else radius 28.
    float radius = tile.Pill() ? std::min(w, h) / 2 : 28.f;
    D2D1_RECT_F card = D2D1::RectF(0, 0, w, h);
    SYSTEMTIME now;
    GetLocalTime(&now);
    context->BeginDraw();
    context->Clear(D2D1::ColorF(0, 0, 0, 0));
    Com<ID2D1RoundedRectangleGeometry> shape;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(card, radius, radius), shape.Put());
    context->PushLayer(D2D1::LayerParameters1(card, shape.Get()), nullptr);

    // The backdrop: the wallpaper behind the widget at half detail (C# WidgetMaterial.Detail), blurred with radius
    // 26 x scale (in monitor pixels; 13 x scale on the half-size picture), laid back under the card.
    if (wallpaper.valid && blurRadius > 0) {
        float blur = blurRadius * scale * .5f;
        if (!widget.source) {
            UINT cw = 0, ch = 0;
            wallpaper.picture->GetSize(&cw, &ch);
            int margin = int(std::ceil(blur * 2));
            int ox = widget.px - screen.bounds.left, oy = widget.py - screen.bounds.top;
            int left = std::max(0, ox / 2 - margin), top = std::max(0, oy / 2 - margin);
            int right = std::min<int>(int(cw), (ox + widget.pw) / 2 + margin + 1), bottom = std::min<int>(int(ch), (oy + widget.ph) / 2 + margin + 1);
            Com<IWICBitmapClipper> clipper;
            WICRect area{left, top, std::max(1, right - left), std::max(1, bottom - top)};
            if (SUCCEEDED(Graphics::Instance().Wic()->CreateBitmapClipper(clipper.Put())) && SUCCEEDED(clipper->Initialize(wallpaper.picture.Get(), &area))) {
                D2D1_BITMAP_PROPERTIES properties = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
                context->CreateBitmapFromWicBitmap(clipper.Get(), &properties, widget.source.Put());
                widget.sourceLeft = left;
                widget.sourceTop = top;
            }
        }
        static const CLSID kGaussianBlur = {0x1FEB6D69, 0x2FE6, 0x4AC9, {0x8C, 0x58, 0x1D, 0x7F, 0x93, 0xE7, 0xA6, 0xA5}};
        Com<ID2D1Effect> effect;
        if (widget.source && SUCCEEDED(context->CreateEffect(kGaussianBlur, effect.Put()))) {
            float deviation = blur / 3;
            UINT32 hard = 1;  // D2D1_BORDER_MODE_HARD: no dark fringe at the picture's edge
            effect->SetValue(0, D2D1_PROPERTY_TYPE_FLOAT, reinterpret_cast<const BYTE*>(&deviation), sizeof(deviation));
            effect->SetValue(2, D2D1_PROPERTY_TYPE_ENUM, reinterpret_cast<const BYTE*>(&hard), sizeof(hard));
            effect->SetInput(0, widget.source.Get());
            // In pixels (96 DPI for this step, as the picture): one picture pixel is two monitor pixels.
            float ox = float(widget.sourceLeft * 2 - (widget.px - screen.bounds.left)), oy = float(widget.sourceTop * 2 - (widget.py - screen.bounds.top));
            float dpiX = 96, dpiY = 96;
            context->GetDpi(&dpiX, &dpiY);
            context->SetDpi(96, 96);
            D2D1_MATRIX_3X2_F before;
            context->GetTransform(&before);
            context->SetTransform(D2D1::Matrix3x2F::Scale(2, 2) * D2D1::Matrix3x2F::Translation(ox, oy));
            context->DrawImage(effect.Get(), D2D1_INTERPOLATION_MODE_LINEAR);
            context->SetTransform(before);
            context->SetDpi(dpiX, dpiY);
        }
    }

    // The card: the navy film for the weather, else the wallpaper's tint as a frosted film (WidgetMaterial.Film: lighter
    // and a little more opaque toward the top left).
    bool navy = glass && !style::Fluid() && tile.family == L"weather";
    if (!glass) {
        // WidgetMaterial.Surface: the scheme's colour at the chosen opacity, without optics or rim.
        Com<ID2D1SolidColorBrush> plain;
        context->CreateSolidColorBrush(D2D1::ColorF(scheme.surface.r, scheme.surface.g, scheme.surface.b, opacity), plain.Put());
        if (plain) context->FillRectangle(card, plain.Get());
    } else if (navy) {
        auto film = Gradient(context.Get(), {{0.f, Argb(255, 0x1B, 0x2D, 0x66)}, {1.f, Argb(255, 0x1B, 0x45, 0x8E)}}, D2D1::Point2F(w * .1f, 0), D2D1::Point2F(w * .9f, h));
        if (film) context->FillRectangle(card, film.Get());
    } else {
        D2D1_COLOR_F c = scheme.surface;
        auto lift = [](float v) { return v + (1 - v) * .38f; };
        auto film = Gradient(context.Get(), {{0.f, D2D1::ColorF(lift(c.r), lift(c.g), lift(c.b), std::min(1.f, c.a + 22 / 255.f))}, {.55f, c}, {1.f, c}},
                             D2D1::Point2F(w * .15f, 0), D2D1::Point2F(w * .7f, h));
        if (film) context->FillRectangle(card, film.Get());
    }
    // GlassOptics.Draw(strong, dark): a shade at the foot, the light-facing rim (.85), the sheen over the upper part; the
    // soft reflection at (.3, .12).
    D2D1_RECT_F box = D2D1::RectF(.65f, .65f, w - .65f, h - .65f);
    if (glass) {
    auto depth = Gradient(context.Get(), {{0.f, Argb(0, 0, 0, 0)}, {.64f, Argb(0, 0, 0, 0)}, {1.f, Argb(27, 8, 16, 27)}}, D2D1::Point2F(0, box.top), D2D1::Point2F(0, box.bottom));
    if (depth) context->FillRectangle(box, depth.Get());
    float sheenHeight = std::min((box.bottom - box.top) * .42f, radius * 1.6f + 10);
    auto sheen = Gradient(context.Get(), {{0.f, Argb(26, 255, 255, 255)}, {1.f, Argb(0, 255, 255, 255)}}, D2D1::Point2F(0, box.top), D2D1::Point2F(0, box.top + sheenHeight));
    if (sheen) context->FillRectangle(D2D1::RectF(box.left, box.top, box.right, box.top + sheenHeight), sheen.Get());
    float bw = box.right - box.left, bh = box.bottom - box.top;
    auto rim = Gradient(context.Get(), {{0.f, Argb(155, 255, 255, 255)}, {.18f, Argb(72, 234, 245, 255)}, {.52f, Argb(12, 215, 231, 250)}, {1.f, Argb(33, 84, 108, 142)}},
                        D2D1::Point2F(box.left + bw * .18f, box.top), D2D1::Point2F(box.left + bw * .78f, box.bottom));
    if (rim) context->DrawRoundedRectangle(D2D1::RoundedRect(box, radius, radius), rim.Get(), .85f);
    Com<ID2D1GradientStopCollection> glintStops;
    D2D1_GRADIENT_STOP glint[] = {{0.f, Argb(10, 255, 255, 255)}, {1.f, Argb(0, 255, 255, 255)}};
    context->CreateGradientStopCollection(glint, 2, glintStops.Put());
    Com<ID2D1RadialGradientBrush> reflection;
    D2D1_RECT_F inner = D2D1::RectF(1.5f, 1.5f, w - 1.5f, h - 1.5f);
    float iw = inner.right - inner.left, ih = inner.bottom - inner.top;
    if (glintStops)
        context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(inner.left + iw * .3f, inner.top + ih * .12f), D2D1::Point2F(0, 0), iw * .75f, ih * .8f),
                                           glintStops.Get(), reflection.Put());
    if (reflection) context->FillRoundedRectangle(D2D1::RoundedRect(inner, std::max(0.f, radius - 1.5f), std::max(0.f, radius - 1.5f)), reflection.Get());
    // The 1 px light rim (#46FFFFFF).
    Com<ID2D1SolidColorBrush> edge;
    context->CreateSolidColorBrush(Argb(0x46, 255, 255, 255), edge.Put());
    context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(.5f, .5f, w - .5f, h - .5f), radius - .5f, radius - .5f), edge.Get(), 1);
    }

    // The tile, scaled uniformly into the card inside its 1 px border (a Viewbox).
    float inside = std::min((w - 2) / tile.Width(), (h - 2) / tile.Height());
    widget.tileScale = inside;
    float tx = (w - tile.Width() * inside) / 2, ty = (h - tile.Height() * inside) / 2;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Scale(inside, inside) * D2D1::Matrix3x2F::Translation(tx, ty) * before);
    widget.tileX = tx;
    widget.tileY = ty;
    TileScheme tileScheme = navy ? TileScheme::Navy() : scheme;
    tile.Draw(context.Get(), tileScheme, now);
    context->SetTransform(before);
    context->PopLayer();
    if (FAILED(context->EndDraw())) {
        widget.target.Reset();
        widget.tile.cover.Reset();
        widget.tile.coverVersion = ~0u;
        widget.source.Reset();
        return;
    }
    POINT origin{0, 0};
    SIZE size{widget.pw, widget.ph};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(widget.window, nullptr, nullptr, &size, widget.memory, &origin, 0, &blend, ULW_ALPHA);
    SetTimer(widget.window, kTimer, tile.NextChange(now), nullptr);
}

void DesktopWidgets::Act(int id) {
    // The player keys go to the media session; its cover brings the playing app forward (C# OpenMediaApplication);
    // the search tile opens the native search.
    if (id == 20 && session) session->Previous();
    else if (id == 21 && session) session->PlayPause();
    else if (id == 22 && session) session->Next();
    else if (id == 23 && !media.appId.empty()) MediaCard::OpenApp(media.appId);
    else if (id == 30 && openSearch) openSearch();
}

LRESULT CALLBACK DesktopWidgets::Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto* widget = reinterpret_cast<Widget*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!widget) return DefWindowProcW(window, message, w, l);
    if (widget->touch.Message(message, w, l))
        return 0;
    switch (message) {
    case WM_TIMER:
        if (w == kTimer) {
            widget->owner->Paint(*widget);
            return 0;
        }
        break;
    case WidgetTile::kRefresh:
        widget->owner->Paint(*widget);
        return 0;
    case MediaSession::kMediaMessage: {
        MSG pending;
        while (PeekMessageW(&pending, window, MediaSession::kMediaMessage, MediaSession::kMediaMessage, PM_REMOVE)) {}
        DesktopWidgets* owner = widget->owner;
        if (owner->session) owner->media = owner->session->Read();
        for (const auto& each : owner->widgets)
            if (each->tile.family == L"player") owner->Paint(*each);
        return 0;
    }
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_LBUTTONDOWN: {
        input::PointerPosition(&widget->grabbed);
        widget->startPixel = POINT{widget->px, widget->py};
        widget->held = true;
        widget->dragging = false;
        SetCapture(window);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (!widget->held) return 0;
        POINT now;
        input::PointerPosition(&now);
        int dx = now.x - widget->grabbed.x, dy = now.y - widget->grabbed.y;
        if (!widget->dragging && (std::abs(dx) > 6 || std::abs(dy) > 6)) widget->dragging = data::Writable();
        if (!widget->dragging) return 0;
        DesktopWidgets* owner = widget->owner;
        owner->DragTo(*widget, POINT{widget->startPixel.x + dx, widget->startPixel.y + dy}, now);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (widget->held && widget->dragging) widget->owner->Drop(*widget);
        widget->held = widget->dragging = false;
        return 0;
    case WM_MOUSEWHEEL:
        if (widget->tile.Scroll(GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA)) widget->owner->Paint(*widget);
        return 0;
    case WM_RBUTTONUP:
        widget->owner->Menu(*widget);
        return 0;
    case WM_LBUTTONUP: {
        bool dragged = widget->dragging, held = widget->held;
        widget->held = widget->dragging = false;
        if (GetCapture() == window) ReleaseCapture();
        if (dragged) {
            widget->owner->Drop(*widget);
            return 0;
        }
        if (!held) return 0;
        // The tile's own keys (the calendar's month steps); its design units are inside the scaled card.
        float s = widget->owner->screens[size_t(widget->screen)].scale, tx = widget->tileX, ty = widget->tileY;
        float x = (GET_X_LPARAM(l) / s - tx) / widget->tileScale, y = (GET_Y_LPARAM(l) / s - ty) / widget->tileScale;
        for (const auto& spot : widget->tile.spots)
            if (x >= spot.rect.left && x < spot.rect.right && y >= spot.rect.top && y < spot.rect.bottom) {
                if (widget->tile.Press(spot.id)) widget->owner->Paint(*widget);
                break;
            }
        return 0;
    }
    case WM_DESTROY:
        break;
    default:
        break;
    }
    return DefWindowProcW(window, message, w, l);
}

}  // namespace otb
