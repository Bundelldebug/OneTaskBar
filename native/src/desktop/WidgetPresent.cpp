// How a widget looks and moves. Paint draws the card (the wallpaper blurred behind it, then glass in the wallpaper's
// tint, or the widget's own colour) into `face`; Present composes that with the Fluid motion (the ring a widget
// arrives from, the press spring, the light over new content) and the selection mark, and hands it to the window.
#include <windows.h>

#include <algorithm>
#include <cmath>

#include "custom/Widgets.h"
#include "gfx/Colours.h"
#include <d2d1effects.h>
#include "desktop/DesktopWidgets.h"
#include "desktop/WidgetCatalog.h"
#include "desktop/WidgetHost.h"
#include "system/Weather.h"
#include "ui/ArtworkPalette.h"
#include "ui/FluidLook.h"
#include "ui/Style.h"
#include "ui/Material.h"

namespace otb {

namespace {

constexpr UINT_PTR kTimer = 1;

void RetryDrawing(auto& widget) {
    // An empty layered child must not intercept clicks on the desktop.
    if (!widget.retryDrawing) ShowWindow(widget.window, SW_HIDE);
    widget.retryDrawing = true;
    widget.ReleaseDrawing();
    SetTimer(widget.window, kTimer, 1000, nullptr);
}

Com<ID2D1LinearGradientBrush> Gradient(ID2D1DeviceContext* context, std::initializer_list<D2D1_GRADIENT_STOP> stops, D2D1_POINT_2F from, D2D1_POINT_2F to) {
    std::vector<D2D1_GRADIENT_STOP> list(stops);
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1LinearGradientBrush> brush;
    context->CreateGradientStopCollection(list.data(), UINT32(list.size()), collection.Put());
    if (collection) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to), collection.Get(), brush.Put());
    return brush;
}

// A soft round light of `colour` at `at`.
void Pool(ID2D1DeviceContext* context, const D2D1_RECT_F& card, D2D1_POINT_2F at, float across, float down, D2D1_COLOR_F colour) {
    D2D1_GRADIENT_STOP stops[] = {{0.f, colour}, {1.f, D2D1::ColorF(colour.r, colour.g, colour.b, 0)}};
    Com<ID2D1GradientStopCollection> collection;
    Com<ID2D1RadialGradientBrush> brush;
    if (SUCCEEDED(context->CreateGradientStopCollection(stops, 2, collection.Put())))
        context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(at, D2D1::Point2F(), across, down), collection.Get(), brush.Put());
    if (brush) context->FillRectangle(card, brush.Get());
}

D2D1_COLOR_F Shade(unsigned value, float keep, float alpha) {
    D2D1_COLOR_F c = widgets::Rgb(value, alpha);
    return D2D1::ColorF(c.r * keep, c.g * keep, c.b * keep, alpha);
}

float Ease(float t) {  // ease out with a small overshoot, for the outline growing out of the ring
    float u = t - 1;
    return 1 + 2.2f * u * u * u + 1.2f * u * u;
}

float Clamp01(float v) { return std::clamp(v, 0.f, 1.f); }

}  // namespace

TileScheme TileScheme::Coloured() {
    TileScheme scheme;
    scheme.ink = D2D1::ColorF(colour::kWhite);
    scheme.muted = D2D1::ColorF(colour::kWhite, 204 / 255.f);
    scheme.track = D2D1::ColorF(colour::kWhite, 48 / 255.f);
    scheme.fill = D2D1::ColorF(colour::kWhite, 92 / 255.f);
    scheme.surface = D2D1::ColorF(colour::kWhite, 40 / 255.f);
    scheme.coloured = true;
    return scheme;
}

void DesktopWidgets::ApplyWidgetEffect(auto& widget, auto& screen, auto& wallpaper, auto& context, float& blur) {
    if (!widget.source) {
        UINT cw = 0, ch = 0;
        wallpaper.picture->GetSize(&cw, &ch);
        int margin = int(std::ceil(blur * 2));
        int ox = widget.px - screen.bounds.left, oy = widget.py - screen.bounds.top;
        int left = std::max(0, ox / 2 - margin), over = std::max(0, oy / 2 - margin);
        int right = std::min<int>(int(cw), (ox + widget.pw) / 2 + margin + 1), under = std::min<int>(int(ch), (oy + widget.ph) / 2 + margin + 1);
        Com<IWICBitmapClipper> clipper;
        WICRect area{left, over, std::max(1, right - left), std::max(1, under - over)};
        if (SUCCEEDED(Graphics::Instance().Wic()->CreateBitmapClipper(clipper.Put())) && SUCCEEDED(clipper->Initialize(wallpaper.picture.Get(), &area))) {
            D2D1_BITMAP_PROPERTIES properties = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
            context->CreateBitmapFromWicBitmap(clipper.Get(), &properties, widget.source.Put());
            widget.sourceLeft = left;
            widget.sourceTop = over;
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

void DesktopWidgets::DrawWidgetShadow(auto& context, auto& tile, SYSTEMTIME& now, auto& scheme) {
    // the tile into a command list, laid down once as a blurred black shadow and once as itself.
    Com<ID2D1CommandList> list;
    Com<ID2D1Image> previous;
    context->CreateCommandList(list.Put());
    if (list) {
        context->GetTarget(previous.Put());
        context->SetTarget(list.Get());
        tile.Draw(context.Get(), scheme, now);
        context->SetTarget(previous.Get());
        list->Close();
        Com<ID2D1Effect> shadow;
        if (SUCCEEDED(context->CreateEffect(CLSID_D2D1Shadow, shadow.Put()))) {
            shadow->SetInput(0, list.Get());
            float deviation = 4;
            D2D1_VECTOR_4F color{0, 0, 0, .45f};
            shadow->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION, deviation);
            shadow->SetValue(D2D1_SHADOW_PROP_COLOR, color);
            context->DrawImage(shadow.Get());
        }
        context->DrawImage(list.Get());
    } else {
        tile.Draw(context.Get(), scheme, now);
    }
}

void DesktopWidgets::FillWidgetBackground(auto& widget, const bool& glass, float& width, float& height, float& radius, D2D1_RECT_F& card,
    auto& context) {
    // GlassOptics.Draw(strong, dark): a shade at the foot, the light-facing rim (.85), the sheen over the upper part; the
    // soft reflection at (.3, .12).
    D2D1_RECT_F box = D2D1::RectF(.65f, .65f, width - .65f, height - .65f);
    // Custom "위젯 윤곽선": a 1 px rim in a tone that shows on light and dark wallpapers alike.
    bool widgetDarkCard = custom::widgets.theme == 2 || (custom::widgets.theme == 0 && style::Dark());
    D2D1_COLOR_F rimTone = custom::widgets.outline ? (widgetDarkCard ? D2D1::ColorF(colour::kWhite, 0x5C / 255.f) : D2D1::ColorF(colour::kBlack, 0x40 / 255.f)) : D2D1::ColorF(colour::kWhite, 0x46 / 255.f);
    if (!glass && !widget.bare && custom::widgets.outline) {
        Com<ID2D1SolidColorBrush> edge;
        context->CreateSolidColorBrush(rimTone, edge.Put());
        if (edge) context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(.5f, .5f, width - .5f, height - .5f), radius - .5f, radius - .5f), edge.Get(), 1);
    }
    if (glass && !widget.bare) {
        auto depth = Gradient(context.Get(), {{0.f, D2D1::ColorF(colour::kBlack, 0 / 255.f)}, {.64f, D2D1::ColorF(colour::kBlack, 0 / 255.f)}, {1.f, D2D1::ColorF(colour::kLensShade, 15 / 255.f)}}, D2D1::Point2F(0, box.top), D2D1::Point2F(0, box.bottom));
        if (depth) context->FillRectangle(box, depth.Get());
        float sheenHeight = std::min((box.bottom - box.top) * .42f, radius * 1.6f + 10);
        auto sheen = Gradient(context.Get(), {{0.f, D2D1::ColorF(colour::kWhite, 16 / 255.f)}, {1.f, D2D1::ColorF(colour::kWhite, 0 / 255.f)}}, D2D1::Point2F(0, box.top), D2D1::Point2F(0, box.top + sheenHeight));
        if (sheen) context->FillRectangle(D2D1::RectF(box.left, box.top, box.right, box.top + sheenHeight), sheen.Get());
        material::GlassEdge(context.Get(), card, radius);
        D2D1_RECT_F inner = D2D1::RectF(1.5f, 1.5f, width - 1.5f, height - 1.5f);
        float iw = inner.right - inner.left, ih = inner.bottom - inner.top;
        Pool(context.Get(), inner, D2D1::Point2F(inner.left + iw * .3f, inner.top + ih * .12f), iw * .75f, ih * .8f, D2D1::ColorF(colour::kWhite, 10 / 255.f));
        if (custom::widgets.outline) {
        // The 1 px light rim (#46FFFFFF).
        Com<ID2D1SolidColorBrush> edge;
        context->CreateSolidColorBrush(rimTone, edge.Put());
        context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(.5f, .5f, width - .5f, height - .5f), radius - .5f, radius - .5f), edge.Get(), 1);
        }
    }
}

void DesktopWidgets::PrepareDrawingContext(auto& widget, float& scale, float& width, float& height, auto& context, float& radius,
    D2D1_RECT_F& card, auto& paintBase, auto& signature) {
    context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    context->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    // A cached backdrop is made first, on its own target, so the drawing below only lays it down.
    if (!widget.bare) {
        const std::wstring now_ = signature();
        if (!widget.base || widget.baseSignature != now_) {
            widget.base.Reset();
            Com<ID2D1BitmapRenderTarget> baseTarget;
            D2D1_SIZE_F size = D2D1::SizeF(width, height);
            D2D1_SIZE_U pixels = D2D1::SizeU(UINT32(widget.pw), UINT32(widget.ph));
            Com<ID2D1DeviceContext> baseContext;
            if (SUCCEEDED(widget.target->CreateCompatibleRenderTarget(&size, &pixels, nullptr, D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE, baseTarget.Put())) && baseTarget &&
                SUCCEEDED(baseTarget->QueryInterface(__uuidof(ID2D1DeviceContext), baseContext.PutVoid())) && baseContext) {
                baseTarget->SetDpi(96 * scale, 96 * scale);
                baseContext->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                baseContext->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                baseContext->BeginDraw();
                baseContext->Clear(D2D1::ColorF(colour::kBlack, 0));
                Com<ID2D1RoundedRectangleGeometry> baseShape;
                Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(card, radius, radius), baseShape.Put());
                baseContext->PushLayer(D2D1::LayerParameters1(card, baseShape.Get()), nullptr);
                paintBase(baseContext);
                baseContext->PopLayer();
                if (SUCCEEDED(baseContext->EndDraw()) && SUCCEEDED(baseTarget->GetBitmap(widget.base.Put()))) widget.baseSignature = now_;
                else widget.base.Reset();
            }
        }
    }
    context->BeginDraw();
    context->Clear(D2D1::ColorF(colour::kBlack, 0));
    Com<ID2D1RoundedRectangleGeometry> shape;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(card, radius, radius), shape.Put());
    context->PushLayer(D2D1::LayerParameters1(card, shape.Get()), nullptr);
    if (widget.base && !widget.bare) context->DrawBitmap(widget.base.Get(), card, 1.f, D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    else paintBase(context);
}

bool DesktopWidgets::DrawWidgetHeader(auto& widget, float& scale) {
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
    if (!widget.memory || !widget.bitmap || !widget.bits) return true;
    widget.old = SelectObject(widget.memory, widget.bitmap);
    if (!widget.old || widget.old == HGDI_ERROR) return true;
    D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96 * scale, 96 * scale);
    Graphics::Instance().D2DFactory()->CreateDCRenderTarget(&properties, widget.target.Put());
    if (!widget.target) return true;
    RECT whole{0, 0, widget.pw, widget.ph};
    return FAILED(widget.target->BindDC(widget.memory, &whole));
}

void DesktopWidgets::DrawSelectionState(auto& tile, auto& picked, auto& kind, auto& top, auto& bottom) {
    top = picked ? picked->top : kind->top;
    bottom = picked ? picked->bottom : kind->bottom;
    if (!picked && tile.family == L"weather") {
        WeatherReport report;
        if (Weather::Instance().Current(report)) {
            if (report.code >= 51) top = colour::kRainTop, bottom = colour::kRainBottom;
            else if (!report.day) top = colour::kNightTop, bottom = colour::kNightBottom;
            else if (report.code >= 3) top = colour::kCloudTop, bottom = colour::kCloudBottom;
        }
    }
    if (!picked && tile.family == L"player" && media.active && media.cover) {
        ArtworkPalette palette = ArtworkPalette::Read(media.cover.Get());
        auto pack = [](D2D1_COLOR_F c, float keep) {
            return unsigned(Clamp01(c.r * keep) * 255) << 16 | unsigned(Clamp01(c.g * keep) * 255) << 8 | unsigned(Clamp01(c.b * keep) * 255);
        };
        top = pack(palette.dominant, .82f);
        bottom = pack(palette.background, 1);
    }
}

void DesktopWidgets::DrawWidgetContent(auto& widget, float& width, float& height, auto& context, auto& tile, SYSTEMTIME& now,
    bool& coloured, auto& tint, bool& navy) {
    // The tile, scaled uniformly into the card inside its 1 px border (a Viewbox).
    float inside = std::min((width - 2) / tile.Width(), (height - 2) / tile.Height());
    widget.tileScale = inside;
    float tx = (width - tile.Width() * inside) / 2, ty = (height - tile.Height() * inside) / 2;
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Scale(inside, inside) * D2D1::Matrix3x2F::Translation(tx, ty) * before);
    widget.tileX = tx;
    widget.tileY = ty;
    TileScheme scheme = coloured ? TileScheme::Coloured() : navy ? TileScheme::Navy() : tint;
    if (widget.bare) {
        DrawWidgetShadow(context, tile, now, scheme);
    } else {
        tile.Draw(context.Get(), scheme, now);
    }
    context->SetTransform(before);
    context->PopLayer();
    if (FAILED(context->EndDraw())) {
        // A lost target: the next draw makes everything again.
        context.Reset();
        RetryDrawing(widget);
        return;
    }
    Present(widget);
    if (!widget.retryDrawing) SetTimer(widget.window, kTimer, tile.NextChange(now), nullptr);
}

void DesktopWidgets::DrawCardHitArea(D2D1_RECT_F& card, auto& context) {
    // Custom "배경 제거": no card at all; a soft shadow under the tile keeps it readable. The card's place is still
    // filled at 1/255: a layered window lets clicks through where it is fully clear.
    Com<ID2D1SolidColorBrush> catcher;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kBlack, 1 / 255.f), catcher.Put());
    if (catcher) context->FillRectangle(card, catcher.Get());
}

void DesktopWidgets::DrawLiftFilm(float& width, float& height, D2D1_RECT_F& card, auto& tint, auto& context) {
    D2D1_COLOR_F c = tint.surface;
    auto lift = [](float v) { return v + (1 - v) * .38f; };
    auto film = Gradient(context.Get(), {{0.f, D2D1::ColorF(lift(c.r), lift(c.g), lift(c.b), std::min(1.f, c.a + 10 / 255.f))}, {.55f, c}, {1.f, c}},
                         D2D1::Point2F(width * .15f, 0), D2D1::Point2F(width * .7f, height));
    if (film) context->FillRectangle(card, film.Get());
}

void DesktopWidgets::DrawWallpaperLayer(auto& widget, auto& screen, float& scale, const int& blurRadius, auto& wallpaper,
    auto& context) {
    // The backdrop: the wallpaper behind the widget at half detail (C# WidgetMaterial.Detail), blurred with radius
    // 26 x scale (in monitor pixels; 13 x scale on the half-size picture), laid back under the card.
    if (wallpaper.valid && blurRadius > 0 && !widget.bare) {
        float blur = blurRadius * scale * .5f;
        ApplyWidgetEffect(widget, screen, wallpaper, context, blur);
    }
}

bool DesktopWidgets::DrawWidgetFace(auto& widget, float& scale, float& width, float& height) {
    D2D1_SIZE_F size = D2D1::SizeF(width, height);
    D2D1_SIZE_U pixels = D2D1::SizeU(UINT32(widget.pw), UINT32(widget.ph));
    widget.target->CreateCompatibleRenderTarget(&size, &pixels, nullptr, D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE, widget.face.Put());
    if (!widget.face) return true;
    widget.face->SetDpi(96 * scale, 96 * scale);
    return false;
}

void DesktopWidgets::DrawSelectionOutline(const bool& glass, const float& opacity, float& width, float& height, D2D1_RECT_F& card,
    auto& top, auto& bottom, auto& context) {
    float keep = style::Dark() ? .8f : 1, alpha = glass ? .86f : opacity;
    auto film = Gradient(context.Get(), {{0.f, Shade(top, keep, alpha)}, {1.f, Shade(bottom, keep, alpha)}}, D2D1::Point2F(width * .12f, 0), D2D1::Point2F(width * .88f, height));
    if (film) context->FillRectangle(card, film.Get());
    // The Fluid light: pale from the upper left, the second colour rising from the lower right.
    Pool(context.Get(), card, D2D1::Point2F(width * .16f, -height * .05f), width * .85f, height * .8f, D2D1::ColorF(colour::kWhite, style::Dark() ? .16f : .3f));
    Pool(context.Get(), card, D2D1::Point2F(width * 1.0f, height * 1.05f), width * .75f, height * .75f, Shade(top, keep * 1.15f, .55f));
}

void DesktopWidgets::PaintWidgetMaterial(auto& widget, const bool& glass, const float& opacity, float& width, float& height,
    float& radius, D2D1_RECT_F& card, bool& coloured, auto& top, auto& bottom, auto& tint, bool& navy, auto& context) {
    // The card: its colour, else the navy film for the weather, else the wallpaper's tint as a frosted film
    // (WidgetMaterial.Film: lighter and a little more opaque toward the top left).
    if (widget.bare) {
        DrawCardHitArea(card, context);
    } else if (coloured) {
        DrawSelectionOutline(glass, opacity, width, height, card, top, bottom, context);
    } else if (!glass) {
        // WidgetMaterial.Surface: the scheme's colour at the chosen opacity, without optics or rim.
        Com<ID2D1SolidColorBrush> plain;
        context->CreateSolidColorBrush(D2D1::ColorF(tint.surface.r, tint.surface.g, tint.surface.b, opacity), plain.Put());
        if (plain) context->FillRectangle(card, plain.Get());
    } else if (navy) {
        auto film = Gradient(context.Get(), {{0.f, D2D1::ColorF(colour::kWidgetNight)}, {1.f, D2D1::ColorF(colour::kWidgetDusk)}}, D2D1::Point2F(width * .1f, 0), D2D1::Point2F(width * .9f, height));
        if (film) context->FillRectangle(card, film.Get());
    } else {
        DrawLiftFilm(width, height, card, tint, context);
    }
    FillWidgetBackground(widget, glass, width, height, radius, card, context);
}

void DesktopWidgets::PaintWidgetLayers(auto& widget, auto& screen, float& scale, const bool& glass, const float& opacity,
    const int& blurRadius, auto& wallpaper, float& width, float& height, auto& context, auto& tile, float& radius, D2D1_RECT_F& card,
    SYSTEMTIME& now) {
    // The widget's colour: the one chosen for it, else (Fluid) its kind's own; the weather and the player follow what
    // they show.
    const widgets::Colour* picked = widgets::FindColour(widget.color);
    const widgets::Kind* kind = widgets::Find(tile.family);
    bool coloured = picked ? picked->top != 0 : (glass && style::Fluid() && kind != nullptr && kind->top != 0);
    unsigned top = 0, bottom = 0;
    if (coloured) {
        DrawSelectionState(tile, picked, kind, top, bottom);
    }
    widget.coloured = coloured;

    const TileScheme& tint = screen.scheme;
    bool navy = !coloured && glass && !style::Fluid() && tile.family == L"weather" && !widget.bare;
    // The card's backdrop, film and rim: they do not change between the redraws of a live tile, so they are drawn once
    // into a picture of their own and laid down again (the wallpaper blur alone was most of a redraw).
    auto paintBase = [&](const Com<ID2D1DeviceContext>& context) {
    DrawWallpaperLayer(widget, screen, scale, blurRadius, wallpaper, context);

    PaintWidgetMaterial(widget, glass, opacity, width, height, radius, card, coloured, top, bottom, tint, navy, context);

    };
    auto signature = [&] {
        wchar_t text[512];
        const D2D1_COLOR_F& c = tint.surface;
        _snwprintf(text, ARRAYSIZE(text), L"%d,%d|%g,%g|%g|%u,%u,%u|%d,%g,%d|%p|%d,%d|%d,%d|%d,%d,%d|%g,%g,%g,%g|%d,%d|%d,%d,%d", widget.pw, widget.ph, width, height, scale, top, bottom, coloured ? 1 : 0, glass ? 1 : 0, opacity,
                   blurRadius, static_cast<const void*>(wallpaper.valid ? wallpaper.picture.Get() : nullptr), widget.px, widget.py, screen.bounds.left, screen.bounds.top,
                   navy ? 1 : 0, style::Dark() ? 1 : 0, style::Fluid() ? 1 : 0, c.r, c.g, c.b, c.a, custom::widgets.outline ? 1 : 0, custom::widgets.theme,
                   tile.Pill() ? 1 : 0, 0, 0);
        return std::wstring(text);
    };

    PrepareDrawingContext(widget, scale, width, height, context, radius, card, paintBase, signature);

    return DrawWidgetContent(widget, width, height, context, tile, now, coloured, tint, navy);
}

void DesktopWidgets::Paint(Widget& widget) {
    const WidgetScreen& screen = screens[size_t(widget.screen)];
    float scale = screen.scale;
    const bool glass = screen.glass;
    const float opacity = screen.opacity;
    const int blurRadius = screen.blurRadius;
    const Wallpaper& wallpaper = screen.wallpaper;
    float w = widget.width, h = widget.height;
    ++widget.painted;
    if ((!widget.memory && DrawWidgetHeader(widget, scale)) || !widget.target ||
        (!widget.face && DrawWidgetFace(widget, scale, w, h)))
        return RetryDrawing(widget);
    Com<ID2D1DeviceContext> context;
    widget.face->QueryInterface(__uuidof(ID2D1DeviceContext), context.PutVoid());
    if (!context) return RetryDrawing(widget);
    WidgetTile& tile = widget.tile;
    // DesktopWidgetView.Shape: a pill for one-row wide tiles, else radius 28.
    float radius = tile.Pill() ? std::min(w, h) / 2 : 28.f;
    D2D1_RECT_F card = D2D1::RectF(0, 0, w, h);
    SYSTEMTIME now;
    GetLocalTime(&now);

    return PaintWidgetLayers(widget, screen, scale, glass, opacity, blurRadius, wallpaper, w, h, context, tile, radius, card, now);
}

void DesktopWidgets::ComposeWidget(auto& widget, auto& face, auto& context, float& width, float& height, float& radius,
    D2D1_RECT_F& card, D2D1_POINT_2F& centre, bool& fluid) {
    context->SetTransform(D2D1::Matrix3x2F::Scale(widget.press, widget.press, centre));
    if (widget.appear >= 1) {
        context->DrawBitmap(face.Get(), card);
        if (fluid) fluid_look::Rim(context.Get(), card, radius, 1.2f, widget.turn, widget.coloured ? .5f : .35f);
    } else {
        // The ring first; the card's outline grows out of it and shows the widget from inside.
        float t = widget.appear, grown = Ease(Clamp01((t - .2f) / .8f));
        float ring = std::min(22.f, std::min(width, height) / 3);
        float half = ring + (width / 2 - ring) * grown, tall = ring + (height / 2 - ring) * grown;
        float corner = ring + (radius - ring) * Clamp01(grown);
        D2D1_RECT_F outline = D2D1::RectF(std::max(0.f, centre.x - half), std::max(0.f, centre.y - tall), std::min(width, centre.x + half), std::min(height, centre.y + tall));
        float shown = Clamp01((t - .2f) / .25f);
        if (shown > 0) {
            Com<ID2D1RoundedRectangleGeometry> clip;
            Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(outline, corner, corner), clip.Put());
            context->PushLayer(D2D1::LayerParameters1(card, clip.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::Matrix3x2F::Identity(), shown), nullptr);
            context->DrawBitmap(face.Get(), card);
            context->PopLayer();
            fluid_look::Rim(context.Get(), outline, corner, 1.6f, widget.turn, shown);
        }
        fluid_look::Orb(context.Get(), centre, ring, widget.turn * 4, Clamp01(t / .12f) * (1 - Clamp01((t - .25f) / .3f)));
    }
    if (widget.sweep < 1 && widget.appear >= 1) fluid_look::Sweep(context.Get(), card, radius, widget.sweep);
    if (widget.selected) {
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kWidgetGlow, 46 / 255.f), brush.Put());
        if (brush) {
            context->FillRoundedRectangle(D2D1::RoundedRect(card, radius, radius), brush.Get());
            brush->SetColor(D2D1::ColorF(colour::kWidgetGlowDeep));
            context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(1.5f, 1.5f, width - 1.5f, height - 1.5f), radius - 1.5f, radius - 1.5f), brush.Get(), 3);
            brush->SetColor(D2D1::ColorF(colour::kWhite, 230 / 255.f));
            context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(3.5f, 3.5f, width - 3.5f, height - 3.5f), radius - 3.5f, radius - 3.5f), brush.Get(), 1);
        }
    }
    context->SetTransform(D2D1::Matrix3x2F::Identity());
}

// A bare card has a 1/255 hit layer even when its content failed.
static bool DrewNothing(const auto& widget) {
    const auto* pixels = static_cast<const uint32_t*>(widget.bits);
    return !pixels || std::none_of(pixels, pixels + size_t(widget.pw) * widget.ph, [](uint32_t pixel) { return (pixel >> 24) > 1; });
}

void DesktopWidgets::Present(Widget& widget) {
    if (!widget.target || !widget.face || !widget.window) return;
    Com<ID2D1Bitmap> face;
    widget.face->GetBitmap(face.Put());
    if (!face) return RetryDrawing(widget);
    Com<ID2D1DeviceContext> context;
    widget.target->QueryInterface(__uuidof(ID2D1DeviceContext), context.PutVoid());
    if (!context) return RetryDrawing(widget);
    float w = widget.width, h = widget.height;
    float radius = widget.tile.Pill() ? std::min(w, h) / 2 : 28.f;
    D2D1_RECT_F card = D2D1::RectF(0, 0, w, h);
    D2D1_POINT_2F centre = D2D1::Point2F(w / 2, h / 2);
    bool fluid = style::Fluid() && glass;

    context->BeginDraw();
    context->SetTransform(D2D1::Matrix3x2F::Identity());
    context->Clear(D2D1::ColorF(colour::kBlack, 0));
    if (widget.delay <= 0) {
        ComposeWidget(widget, face, context, w, h, radius, card, centre, fluid);
    }
    if (FAILED(context->EndDraw())) {
        context.Reset();
        face.Reset();
        RetryDrawing(widget);
        return;
    }
    POINT origin{0, 0};
    SIZE size{widget.pw, widget.ph};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    if (widget.delay <= 0 && widget.appear >= 1 && DrewNothing(widget)) return RetryDrawing(widget);
    if (!UpdateLayeredWindow(widget.window, nullptr, nullptr, &size, widget.memory, &origin, 0, &blend, ULW_ALPHA))
        return RetryDrawing(widget);
    if (widget.retryDrawing) {
        widget.retryDrawing = false;
        ShowWindow(widget.window, SW_SHOWNOACTIVATE);
    }
}

void DesktopWidgets::Animate(Widget& widget) {
    if (FrameClock::Instance().Running(&widget)) return;
    Widget* moving = &widget;
    FrameClock::Instance().Run(moving, [this, moving](double seconds) {
        float time = std::min(.05f, float(seconds)) * float(style::Pace());
        if (moving->delay > 0) moving->delay -= time;
        else if (moving->appear < 1) moving->appear = std::min(1.f, moving->appear + time / .62f);
        // The press spring, a little under critical damping, in small steps.
        float target = moving->pressed ? .95f : 1.f;
        for (float left = time; left > 0; left -= 1 / 240.f) {
            float step = std::min(left, 1 / 240.f);
            moving->speed += (900 * (target - moving->press) - 33 * moving->speed) * step;
            moving->press += moving->speed * step;
        }
        bool resting = std::abs(target - moving->press) < .0008f && std::abs(moving->speed) < .01f;
        if (resting) {
            moving->press = target;
            moving->speed = 0;
        }
        if (moving->sweep < 1) moving->sweep = std::min(1.f, moving->sweep + time / .7f);
        bool more = moving->delay > 0 || moving->appear < 1 || !resting || moving->sweep < 1;
        if (more) moving->turn += time * .22f;
        Present(*moving);
        return more;
    });
}

void DesktopWidgets::Press(Widget& widget, bool down) {
    bool pressed = down && style::Animations() && !style::Light();
    if (widget.pressed == pressed) return;
    widget.pressed = pressed;
    // A press ends an arrival still running.
    widget.delay = 0;
    widget.appear = 1;
    Animate(widget);
}

}  // namespace otb
