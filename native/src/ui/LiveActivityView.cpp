#include "ui/LiveActivityView.h"

#include <algorithm>
#include <cmath>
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
    return D2D1::ColorF(item.notice ? item.accent : activity::Live(item.kind) ? Accent(item) : 0x000000, .96f);
}
D2D1_COLOR_F Ink(const activity::Item& item, float alpha) {
    bool light = !item.notice || item.lightInk;
    if (activity::Live(item.kind)) {
        const auto colour = Background(item);
        light = .2126f * colour.r + .7152f * colour.g + .0722f * colour.b < .55f;
    }
    return D2D1::ColorF(light ? 0xFFFFFF : 0x10151C, alpha);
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
void ExternalCard(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha,
                  const std::function<void(const D2D1_RECT_F&, bool)>& key) {
    if (!item.notice) return;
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
    }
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
void ClockCard(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha,
               const std::function<void(const D2D1_RECT_F&, activity::Control)>& key) {
    const auto white = Ink(item, alpha);
    const bool watch = item.kind == activity::Kind::Stopwatch;
    const bool busy = activity::Busy(item);
    ClockSurface(context, box, 24, alpha);
    const auto icon = D2D1::RectF(box.left + 14, box.top + 14, box.left + 56, box.top + 56);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, alpha), brush.Put());
    ClockIcon(context, item, icon, alpha);
    draw::Label(context, activity::Text(item, watch), 27, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(icon.right + 14, box.top + 8, box.right - 18, box.top + 43), white, false);
    std::wstring label = item.label.empty() ? loc::T(activity::Title(item.kind)) : item.label;
    if (!watch && item.total > 0) {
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
    if (activity::Failed(item)) label = loc::T(L"길게 눌러 시계 열기");
    else if (busy) label = loc::T(L"처리 중");
    draw::Label(context, label, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(icon.right + 14, box.top + 43, box.right - 16, box.top + 64), white, false);
    const float center = (box.left + box.right) / 2;
    const auto left = D2D1::RectF(box.left + 12, box.bottom - 37, center - 7, box.bottom - 7);
    const auto right = D2D1::RectF(center + 7, box.bottom - 37, box.right - 12, box.bottom - 7);
    if (brush) {
        brush->SetColor(D2D1::ColorF(1, 1, 1, alpha * .24f));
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
