#include "ui/LiveActivityView.h"
#include "gfx/Colours.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <vector>
#include "gfx/Graphics.h"
#include "shell/Icons.h"
#include "ui/BudsSymbol.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Shapes.h"

namespace otb::live_view {
bool HasCardImage(const activity::Item& item) {
    return item.notice && (item.notice->artwork || item.notice->picture);
}
D2D1_COLOR_F Background(const activity::Item& item) {
    return D2D1::ColorF(item.notice ? item.accent : activity::Live(item.kind) ? Accent(item) : colour::kBlack, .96f);
}
D2D1_COLOR_F Ink(const activity::Item& item, float alpha) {
    bool light = !item.notice || item.lightInk;
    if (activity::Live(item.kind)) {
        const auto colour = Background(item);
        light = .2126f * colour.r + .7152f * colour.g + .0722f * colour.b < .55f;
    }
    return D2D1::ColorF(light ? colour::kWhite : colour::kBarDarkInk, alpha);
}
static void ResolveActivityArtwork(ID2D1DeviceContext*& context, auto& item, const D2D1_RECT_F& box, const D2D1_POINT_2F& center,
    const float& edge, auto& drawFit) {
    D2D1_MATRIX_3X2_F transform;
    context->GetTransform(&transform);
    float dpiX = 96, dpiY = 96;
    context->GetDpi(&dpiX, &dpiY);
    const float physical = std::max(std::hypot(transform._11, transform._12) * dpiX / 96, std::hypot(transform._21, transform._22) * dpiY / 96);
    const int pixels = std::max(32, int(std::ceil(std::max(box.right - box.left, box.bottom - box.top) * physical)));
    if (!item.notice && !item.icon.empty()) {
        if (auto* image = Icons::Get(context, item.icon, pixels, item.icon, false)) {
            if (drawFit(image)) return;
        }
    }
    if (item.notice) {
        const auto& image = item.notice->liveLogo ? item.notice->liveLogo : item.notice->logo;
        if (image && item.artwork) {
            auto& art = *item.artwork;
            Com<ID2D1Device> device;
            context->GetDevice(device.Put());
            auto identity = device.As<IUnknown>();
            if (identity.Get() != art.device.Get() || image.Get() != art.source.Get()) {
                art.bitmap.Reset();
                art.device = std::move(identity);
                art.source = image;
            }
            if (!art.bitmap) context->CreateBitmapFromWicBitmap(image.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(art.bitmap.Put()));
            if (art.bitmap) {
                draw::Cover(context, art.bitmap.Get(), box, edge * .23f);
                return;
            }
        }
        const auto source = L"shell:AppsFolder\\" + item.notice->appId;
        if (auto* image = Icons::Get(context, source, pixels, item.notice->appId, false)) {
            if (drawFit(image)) return;
        }
    }
    const char* fallback = item.notice && item.kind == activity::Kind::External ? "apps" : activity::Glyph(item.kind);
    glyphs::Draw(context, fallback, Ink(item), center, edge * .7f);
}

void Icon(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box) {
    if (item.kind == activity::Kind::Timer || item.kind == activity::Kind::Stopwatch) {
        ClockIcon(context, item, box);
        return;
    }
    const auto center = D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    const float edge = std::min(box.right - box.left, box.bottom - box.top);
    if (item.kind == activity::Kind::Buds) {
        std::wstring deviceName = item.notice ? item.notice->title : item.title;
        if (item.notice && BudsModelName(deviceName).empty() && !item.notice->body.empty())
            deviceName += L" " + item.notice->body;
        if (item.notice || IsBudsName(deviceName)) {
            const std::wstring target = IsBudsName(deviceName) ? deviceName : L"Galaxy Buds";
            if (DrawOutputBuds(context, target, Ink(item), center, edge * .78f)) return;
            glyphs::Draw(context, "earbuds", Ink(item), center, edge * .72f);
            return;
        }
        glyphs::Draw(context, item.symbol.empty() ? "bluetooth" : item.symbol.c_str(), Ink(item), center, edge * .7f);
        return;
    }
    auto drawFit = [&](ID2D1Bitmap* image) {
        const auto size = image->GetSize();
        if (size.width <= 0 || size.height <= 0) return false;
        const float margin = edge * .06f;
        const float scale = std::min((box.right - box.left - margin * 2) / size.width, (box.bottom - box.top - margin * 2) / size.height);
        const float x = (box.left + box.right - size.width * scale) / 2, y = (box.top + box.bottom - size.height * scale) / 2;
        context->DrawBitmap(image, D2D1::RectF(x, y, x + size.width * scale, y + size.height * scale), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        return true;
    };
    return ResolveActivityArtwork(context, item, box, center, edge, drawFit);
}
namespace {
struct BudsLevel {
    std::wstring label;
    int percent = -1;
};
// "왼쪽 80% 오른쪽 75% 케이스 60%", "L 80%  R 75%  Case 60%": each percentage with the part named just before or after it.
std::vector<BudsLevel> BudsLevels(const std::wstring& text) {
    std::vector<BudsLevel> levels;
    std::wstring lower;
    for (wchar_t c : text) lower += wchar_t(towlower(c));
    auto part = [&](const std::wstring& around) -> std::wstring {
        auto has = [&](const wchar_t* word) { return around.find(word) != std::wstring::npos; };
        if (has(L"왼") || has(L"left") || has(L"l ") || has(L"(l")) return L"왼쪽";
        if (has(L"오른") || has(L"right") || has(L"r ") || has(L"(r")) return L"오른쪽";
        if (has(L"케이스") || has(L"case")) return L"케이스";
        return L"";
    };
    for (size_t i = 0; i < lower.size(); ++i) {
        if (lower[i] != L'%') continue;
        size_t end = i, begin = i;
        while (begin > 0 && iswdigit(lower[begin - 1])) --begin;
        if (begin == end) continue;
        const int value = std::clamp(_wtoi(lower.substr(begin, end - begin).c_str()), 0, 100);
        const size_t from = begin > 8 ? begin - 8 : 0;
        std::wstring name = part(lower.substr(from, begin - from));
        if (name.empty()) name = part(lower.substr(i + 1, 8));
        levels.push_back({name, value});
    }
    // Names that could not be told are taken in Samsung's order: left, right, case.
    static const wchar_t* order[] = {L"왼쪽", L"오른쪽", L"케이스"};
    for (size_t i = 0; i < levels.size() && i < 3; ++i)
        if (levels[i].label.empty()) levels[i].label = order[i];
    levels.erase(std::remove_if(levels.begin(), levels.end(), [](const BudsLevel& level) { return level.label.empty(); }), levels.end());
    if (levels.size() > 3) levels.resize(3);
    return levels;
}
static void FindBudsArtworkBounds(UINT& height, UINT& width, auto& pixels) {
    // Only the words: the rows split into blocks at fully clear rows, the tallest block is the earbuds and case
    // (they sit low in some models' pictures, so a fixed "lower part" would whiten the pods), and only the
    // blocks under it are words.
    std::vector<bool> filled(height, false);
    for (UINT y = 0; y < height; ++y)
        for (UINT x = 0; x < width && !filled[y]; ++x)
            if (pixels[(size_t(y) * width + x) * 4 + 3] >= 16) filled[y] = true;
    UINT bestStart = 0, bestEnd = 0;
    for (UINT y = 0; y < height;) {
        if (!filled[y]) { ++y; continue; }
        UINT end = y;
        while (end < height && filled[end]) ++end;
        if (end - y > bestEnd - bestStart) { bestStart = y; bestEnd = end; }
        y = end;
    }
    for (UINT y = bestEnd; y < height; ++y) {
        for (UINT x = 0; x < width; ++x) {
            BYTE* p = &pixels[(size_t(y) * width + x) * 4];
            const int a = p[3];
            if (a < 16) continue;
            const int b = p[0] * 255 / a, g = p[1] * 255 / a, r = p[2] * 255 / a;
            if (std::max({r, g, b}) >= 150) continue;
            // keep the alpha of the antialiased edge: premultiplied light ink.
            p[0] = BYTE(0xF8 * a / 255);
            p[1] = BYTE(0xF4 * a / 255);
            p[2] = BYTE(0xF1 * a / 255);
        }
    }
}

// Samsung Settings' battery picture is a transparent PNG with dark pods and dark words. On the dark card the words would
// vanish and a white panel under it was ugly, so the words (the lower part, dark pixels) become light and the
// pods get a soft glow behind them instead. A picture with an opaque background is drawn as it is.
Com<ID2D1Bitmap> BudsPicture(ID2D1DeviceContext* context, IWICBitmapSource* source, bool& transparent) {
    Com<ID2D1Bitmap> result;
    transparent = false;
    auto* wic = Graphics::Instance().Wic();
    Com<IWICFormatConverter> converter;
    UINT width = 0, height = 0;
    if (!wic || !source || FAILED(source->GetSize(&width, &height)) || !width || !height || width > 2048 || height > 2048 ||
        FAILED(wic->CreateFormatConverter(converter.Put())) ||
        FAILED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut)))
        return result;
    std::vector<BYTE> pixels(size_t(width) * height * 4);
    if (FAILED(converter->CopyPixels(nullptr, width * 4, UINT(pixels.size()), pixels.data()))) return result;
    transparent = pixels[3] < 8 && pixels[size_t(width - 1) * 4 + 3] < 8;
    if (transparent) {
        FindBudsArtworkBounds(height, width, pixels);
    }
    context->CreateBitmap(D2D1::SizeU(width, height), pixels.data(), width * 4,
                          D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), result.Put());
    return result;
}
}  // namespace

bool BudsHasImage(const activity::Item& item) {
    return item.kind == activity::Kind::Buds && item.notice && item.artwork && (item.notice->artwork || item.notice->picture);
}
static void DrawBudsArt(ID2D1DeviceContext*& context, auto& item, float& alpha, const D2D1_RECT_F& panel, auto& hero) {
    auto& art = *item.artwork;
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    auto identity = device.As<IUnknown>();
    if (identity.Get() != art.heroDevice.Get() || hero.Get() != art.heroSource.Get()) {
        art.heroBitmap.Reset();
        art.heroDevice = std::move(identity);
        art.heroSource = hero;
    }
    bool transparent = false;
    if (!art.heroBitmap) {
        art.heroBitmap = BudsPicture(context, hero.Get(), transparent);
        art.heroTransparent = transparent;
    }
    if (!art.heroBitmap) context->CreateBitmapFromWicBitmap(hero.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(art.heroBitmap.Put()));
    if (art.heroBitmap) {
        const auto size = art.heroBitmap->GetSize();
        if (size.width > 0 && size.height > 0) {
            const float pad = 4.f;
            const float scale = std::min((panel.right - panel.left - pad * 2) / size.width, (panel.bottom - panel.top - pad * 2) / size.height);
            const float dw = size.width * scale, dh = size.height * scale;
            const float x = (panel.left + panel.right - dw) / 2, y = (panel.top + panel.bottom - dh) / 2;
            if (art.heroTransparent) {
                // a soft light behind the dark pods, not a hard panel.
                Com<ID2D1GradientStopCollection> stops;
                const D2D1_GRADIENT_STOP list[] = {{0.f, D2D1::ColorF(colour::kBudsGlow, .34f * alpha)}, {1.f, D2D1::ColorF(colour::kBudsGlow, 0.f)}};
                Com<ID2D1RadialGradientBrush> glow;
                context->CreateGradientStopCollection(list, 2, stops.Put());
                const auto centre = D2D1::Point2F(x + dw / 2, y + dh * .3f);
                if (stops)
                    context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(centre, D2D1::Point2F(), dw * .5f, dh * .42f), stops.Get(), glow.Put());
                if (glow) context->FillEllipse(D2D1::Ellipse(centre, dw * .5f, dh * .42f), glow.Get());
            }
            context->DrawBitmap(art.heroBitmap.Get(), D2D1::RectF(x, y, x + dw, y + dh), alpha, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        }
    }
}

static void DrawBudsChip(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, float& alpha, auto& notice,
    const float& plate, auto& white) {
    const float left = box.left + 18 + plate + 14, right = box.right - 16;
    std::wstring name = notice.title.empty() ? L"Galaxy Buds" : notice.title;
    draw::Label(context, name, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left, box.top + 14, right, box.top + 36), white, false);
    // Connected: a green dot and the state; the battery chips carry the numbers.
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kBatteryGreen, alpha), brush.Put());
    if (brush) context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(left + 4, box.top + 46), 3.5f, 3.5f), brush.Get());
    draw::Label(context, loc::T(L"연결됨"), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + 14, box.top + 37, right, box.top + 55), D2D1::ColorF(colour::kWhite, .78f * alpha), false);
    const auto levels = BudsLevels(notice.body + L" " + notice.title);
    if (!levels.empty()) {
        const float gap = 6.f;
        const float chipW = std::max(36.f, (right - left - gap * float(levels.size() - 1)) / float(levels.size()));
        for (size_t i = 0; i < levels.size(); ++i) {
            const float x = left + float(i) * (chipW + gap);
            const auto chip = D2D1::RectF(x, box.top + 62, x + chipW, box.top + 62 + 38);
            Com<ID2D1SolidColorBrush> face;
            context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, .10f * alpha), face.Put());
            if (face) context->FillRoundedRectangle(D2D1::RoundedRect(chip, 11, 11), face.Get());
            const float level = std::clamp(levels[i].percent / 100.f, 0.f, 1.f);
            const auto bar = D2D1::RectF(chip.left + 8, chip.bottom - 8, chip.right - 8, chip.bottom - 5);
            if (face) {
                face->SetColor(D2D1::ColorF(colour::kWhite, .18f * alpha));
                context->FillRoundedRectangle(D2D1::RoundedRect(bar, 1.5f, 1.5f), face.Get());
                face->SetColor(level < .2f ? D2D1::ColorF(colour::kLowBatteryRed, alpha) : D2D1::ColorF(colour::kBatteryGreen, alpha));
                context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bar.left, bar.top, bar.left + (bar.right - bar.left) * level, bar.bottom), 1.5f, 1.5f), face.Get());
            }
            draw::Label(context, loc::T(levels[i].label.c_str()) + L" " + std::to_wstring(levels[i].percent) + L"%", 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                        D2D1::RectF(chip.left, chip.top + 3, chip.right, chip.top + 24), white, false);
        }
    } else {
        if (notice.body != L"연결됨") draw::Label(context, notice.body, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left, box.top + 60, right, box.top + 100), D2D1::ColorF(colour::kWhite, .7f * alpha), true);
    }
}

static bool DrawBudsDetails(ID2D1DeviceContext*& context, auto& item, const D2D1_RECT_F& box, float& alpha, auto& key,
    auto& notice) {
    const bool picture = BudsHasImage(item);
    const D2D1_ROUNDED_RECT shape = D2D1::RoundedRect(box, 24, 24);
    // Deep night-blue glass over the accent the caller filled, so the card reads the same on any wallpaper.
    {
        Com<ID2D1GradientStopCollection> stops;
        const D2D1_GRADIENT_STOP list[] = {{0.f, D2D1::ColorF(colour::kBudsTop, .98f * alpha)}, {1.f, D2D1::ColorF(colour::kBudsBottom, .98f * alpha)}};
        Com<ID2D1LinearGradientBrush> fill;
        context->CreateGradientStopCollection(list, 2, stops.Put());
        if (stops) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(box.left, box.top), D2D1::Point2F(box.right, box.bottom)), stops.Get(), fill.Put());
        if (fill) context->FillRoundedRectangle(shape, fill.Get());
    }
    if (picture) {
        // Samsung Settings' own picture (the earbuds and their battery levels) straight on the card under the name.
        const auto white = D2D1::ColorF(colour::kWhite, alpha);
        std::wstring name = notice.title.empty() ? L"Galaxy Buds" : notice.title;
        draw::Label(context, name, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(box.left + 18, box.top + 10, box.right - 100, box.top + 32), white, false);
        Com<ID2D1SolidColorBrush> dot;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kBatteryGreen, alpha), dot.Put());
        if (dot) context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(box.right - 76, box.top + 21), 3.5f, 3.5f), dot.Get());
        draw::Label(context, loc::T(L"연결됨"), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(box.right - 68, box.top + 11, box.right - 12, box.top + 31), D2D1::ColorF(colour::kWhite, .8f * alpha), false);
        const auto panel = D2D1::RectF(box.left + 12, box.top + 38, box.right - 12, box.bottom - 40);
        const auto& hero = notice.artwork ? notice.artwork : notice.picture;
        DrawBudsArt(context, item, alpha, panel, hero);
        const float middle = (box.left + box.right) / 2;
        const auto open = D2D1::RectF(box.left + 12, box.bottom - 35, middle - 4, box.bottom - 5);
        const auto close = D2D1::RectF(middle + 4, box.bottom - 35, box.right - 12, box.bottom - 5);
        draw::Label(context, L"앱 열기", 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, open, white, false);
        draw::Label(context, L"숨기기", 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, close, white, false);
        key(open, true);
        key(close, false);
        return true;
    }
    return false;
}

void BudsCard(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha,
              const std::function<void(const D2D1_RECT_F&, bool)>& key) {
    const auto& notice = *item.notice;
    const float w = box.right - box.left, h = box.bottom - box.top;
    if (DrawBudsDetails(context, item, box, alpha, key, notice)) return;
    // The earbuds on a soft glow.
    const float plate = std::min(h - 52.f, 84.f);
    const auto centre = D2D1::Point2F(box.left + 18 + plate / 2, box.top + 16 + plate / 2);
    {
        Com<ID2D1GradientStopCollection> stops;
        const D2D1_GRADIENT_STOP list[] = {{0.f, D2D1::ColorF(colour::kPhoneGlow, .55f * alpha)}, {.6f, D2D1::ColorF(colour::kPhoneDeep, .16f * alpha)}, {1.f, D2D1::ColorF(colour::kPhoneDeep, 0.f)}};
        Com<ID2D1RadialGradientBrush> glow;
        context->CreateGradientStopCollection(list, 3, stops.Put());
        if (stops) context->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(centre, D2D1::Point2F(0, 0), plate * .72f, plate * .72f), stops.Get(), glow.Put());
        if (glow) context->FillEllipse(D2D1::Ellipse(centre, plate * .72f, plate * .72f), glow.Get());
    }
    std::wstring deviceName = notice.title;
    if (BudsModelName(deviceName).empty() && !notice.body.empty()) deviceName += L" " + notice.body;
    const std::wstring target = IsBudsName(deviceName) ? deviceName : L"Galaxy Buds";
    const auto white = D2D1::ColorF(colour::kWhite, alpha);
    if (!DrawOutputBuds(context, target, white, centre, plate * .86f)) glyphs::Draw(context, "earbuds", white, centre, plate * .7f);

    DrawBudsChip(context, box, alpha, notice, plate, white);
    const float centerX = (box.left + box.right) / 2;
    const auto open = D2D1::RectF(box.left + 12, box.bottom - 35, centerX - 4, box.bottom - 5);
    const auto close = D2D1::RectF(centerX + 4, box.bottom - 35, box.right - 12, box.bottom - 5);
    draw::Label(context, L"앱 열기", 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, open, white, false);
    draw::Label(context, L"숨기기", 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, close, white, false);
    (void)w;
    key(open, true);
    key(close, false);
}

static void DrawExternalHero(ID2D1DeviceContext*& context, float& alpha, const D2D1_COLOR_F& ink, auto& art,
    const D2D1_RECT_F& heroBox) {
    Com<ID2D1SolidColorBrush> frame;
    auto tint = ink;
    tint.a *= .08f;
    context->CreateSolidColorBrush(tint, frame.Put());
    if (frame) context->FillRoundedRectangle(D2D1::RoundedRect(heroBox, 14, 14), frame.Get());
    const auto size = art.heroBitmap->GetSize();
    if (size.width > 0 && size.height > 0) {
        const float pad = 6.f;
        const float availW = std::max(1.f, heroBox.right - heroBox.left - pad * 2);
        const float availH = std::max(1.f, heroBox.bottom - heroBox.top - pad * 2);
        const float scale = std::min(availW / size.width, availH / size.height);
        const float drawW = size.width * scale;
        const float drawH = size.height * scale;
        const float x = (heroBox.left + heroBox.right - drawW) / 2;
        const float y = (heroBox.top + heroBox.bottom - drawH) / 2;
        Com<ID2D1RoundedRectangleGeometry> clip;
        Com<ID2D1Factory> factory;
        context->GetFactory(factory.Put());
        if (factory) factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(heroBox, 14, 14), clip.Put());
        if (clip) {
            context->PushLayer(D2D1::LayerParameters1(heroBox, clip.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), alpha), nullptr);
            context->DrawBitmap(art.heroBitmap.Get(), D2D1::RectF(x, y, x + drawW, y + drawH), 1.f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            context->PopLayer();
        } else {
            context->DrawBitmap(art.heroBitmap.Get(), D2D1::RectF(x, y, x + drawW, y + drawH), alpha, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        }
    }
}

static void DrawProgressTrack(ID2D1DeviceContext*& context, const D2D1_RECT_F& box, auto& key, const D2D1_COLOR_F& ink,
    auto& notice, const float& textRight) {
    if (notice.live.kind == LiveNotification::Kind::Progress) {
        Com<ID2D1SolidColorBrush> brush;
        auto muted = ink;
        muted.a *= .23f;
        context->CreateSolidColorBrush(muted, brush.Put());
        const auto track = D2D1::RectF(box.left + 16, box.top + 77, textRight, box.top + 81);
        if (brush) {
            context->FillRoundedRectangle(D2D1::RoundedRect(track, 2, 2), brush.Get());
            if (notice.live.progress >= 0) {
                brush->SetColor(ink);
                const auto end = track.left + (track.right - track.left) * float(notice.live.progress);
                context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(track.left, track.top, end, track.bottom), 2, 2), brush.Get());
            }
        }
    }
    const float center = (box.left + box.right) / 2;
    const auto open = D2D1::RectF(box.left + 12, box.bottom - 35, center - 4, box.bottom - 5);
    const auto close = D2D1::RectF(center + 4, box.bottom - 35, box.right - 12, box.bottom - 5);
    draw::Label(context, L"앱 열기", 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, open, ink, false);
    draw::Label(context, L"숨기기", 11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, close, ink, false);
    key(open, true);
    key(close, false);
}

void ExternalCard(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha,
                  const std::function<void(const D2D1_RECT_F&, bool)>& key) {
    if (!item.notice) return;
    if (item.kind == activity::Kind::Buds) {
        BudsCard(context, item, box, alpha, key);
        return;
    }
    const auto ink = Ink(item, alpha);
    const auto& notice = *item.notice;
    const auto& hero = notice.artwork ? notice.artwork : notice.picture;
    const bool hasHero = hero && item.artwork;
    const float heroWide = hasHero ? std::min(108.f, std::max(72.f, (box.right - box.left) * .30f)) : 0.f;
    const float textRight = hasHero ? box.right - heroWide - 22.f : box.right - 14.f;
    Icon(context, item, D2D1::RectF(box.left + 14, box.top + 14, box.left + 42, box.top + 42));
    draw::Label(context, notice.app, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(box.left + 50, box.top + 8, textRight, box.top + 27), ink, false);
    draw::Label(context, notice.title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                D2D1::RectF(box.left + 50, box.top + 25, textRight, box.top + 47), ink, false);
    const auto detail = notice.live.status.empty() ? notice.body : notice.live.status;
    draw::Label(context, detail, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(box.left + 16, box.top + 49, textRight, box.top + (hasHero ? 92.f : 72.f)), ink, hasHero);
    if (hasHero) {
        auto& art = *item.artwork;
        Com<ID2D1Device> device;
        context->GetDevice(device.Put());
        auto identity = device.As<IUnknown>();
        if (identity.Get() != art.heroDevice.Get() || hero.Get() != art.heroSource.Get()) {
            art.heroBitmap.Reset();
            art.heroDevice = std::move(identity);
            art.heroSource = hero;
        }
        if (!art.heroBitmap) context->CreateBitmapFromWicBitmap(hero.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(art.heroBitmap.Put()));
        const auto heroBox = D2D1::RectF(box.right - heroWide - 14.f, box.top + 14.f, box.right - 14.f, box.bottom - 42.f);
        if (art.heroBitmap && heroBox.right > heroBox.left + 8 && heroBox.bottom > heroBox.top + 8) {
            DrawExternalHero(context, alpha, ink, art, heroBox);
        }
    }
    DrawProgressTrack(context, box, key, ink, notice, textRight);
}
static void DrawClockProgress(auto& item, std::wstring& label) {
    activity::Item duration = item;
    duration.seconds = item.total;
    label = item.total < 3600 && std::fmod(item.total, 60.0) < .01 ? std::to_wstring(int(item.total / 60)) + loc::T(L"분") : activity::Text(duration);
    if (item.running) {
        FILETIME now{}, local{};
        GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER value{};
        value.LowPart = now.dwLowDateTime;
        value.HighPart = now.dwHighDateTime;
        value.QuadPart += ULONGLONG(std::max(0.0, item.seconds) * 1e7);
        const FILETIME end{value.LowPart, value.HighPart};
        SYSTEMTIME time{};
        wchar_t text[64]{};
        if (FileTimeToLocalFileTime(&end, &local) && FileTimeToSystemTime(&local, &time) &&
            GetTimeFormatEx(loc::Locale(), TIME_NOSECONDS, &time, nullptr, text, ARRAYSIZE(text))) label += L" / " + std::wstring(text);
    } else label += L" · " + loc::T(L"일시정지");
}

void ClockCard(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha,
               const std::function<void(const D2D1_RECT_F&, activity::Control)>& key) {
    const auto white = Ink(item, alpha);
    const bool watch = item.kind == activity::Kind::Stopwatch;
    const bool busy = activity::Busy(item);
    ClockSurface(context, box, 24, alpha);
    const auto icon = D2D1::RectF(box.left + 14, box.top + 14, box.left + 56, box.top + 56);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(colour::kWhite, alpha), brush.Put());
    ClockIcon(context, item, icon, alpha);
    draw::Label(context, activity::Text(item, watch), 27, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(icon.right + 14, box.top + 8, box.right - 18, box.top + 43), white, false);
    std::wstring label = item.label.empty() ? loc::T(activity::Title(item.kind)) : item.label;
    if (!watch && item.total > 0) {
        DrawClockProgress(item, label);
    }
    if (activity::Failed(item)) label = loc::T(L"길게 눌러 시계 열기");
    else if (busy) label = loc::T(L"처리 중");
    draw::Label(context, label, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(icon.right + 14, box.top + 43, box.right - 16, box.top + 64), white, false);
    const float center = (box.left + box.right) / 2;
    const auto left = D2D1::RectF(box.left + 12, box.bottom - 37, center - 7, box.bottom - 7);
    const auto right = D2D1::RectF(center + 7, box.bottom - 37, box.right - 12, box.bottom - 7);
    if (brush) {
        brush->SetColor(D2D1::ColorF(colour::kWhite, alpha * .24f));
        context->DrawLine(D2D1::Point2F(center, box.bottom - 30), D2D1::Point2F(center, box.bottom - 14), brush.Get(), 1);
    }
    const auto leftAction = watch && item.running ? activity::Control::Lap : activity::Control::Reset;
    auto ink = white;
    if (busy) ink.a *= .5f;
    draw::Label(context, loc::T(watch ? item.running ? L"랩" : L"초기화" : L"취소"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, left, ink, false);
    draw::Label(context, loc::T(item.running ? L"일시정지" : L"계속"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, right, ink, false);
    if (!busy) {
        key(left, leftAction);
        key(right, activity::Control::Toggle);
    }
}

}  // namespace otb::live_view
