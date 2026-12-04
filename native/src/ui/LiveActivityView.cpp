#include "ui/LiveActivityView.h"

#include <algorithm>
#include <cmath>
#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Shapes.h"

namespace otb::live_view {
D2D1_COLOR_F Background(const activity::Item& item) {
    return D2D1::ColorF(item.notice ? item.accent : activity::Live(item.kind) ? activity::Colour(item.kind) : 0x000000, .96f);
}
D2D1_COLOR_F Ink(const activity::Item& item, float alpha) {
    return D2D1::ColorF(!item.notice || item.lightInk ? 0xFFFFFF : 0x10151C, alpha);
}
void Icon(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box) {
    if (!item.notice && !item.icon.empty()) {
        if (auto* image = Icons::Get(context, item.icon, 64, item.icon, false)) {
            draw::Cover(context, image, box, (box.bottom - box.top) * .23f);
            return;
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
                draw::Cover(context, art.bitmap.Get(), box, (box.bottom - box.top) * .23f);
                return;
            }
        }
        const auto source = L"shell:AppsFolder\\" + item.notice->appId;
        if (auto* image = Icons::Get(context, source, 64, item.notice->appId, false)) {
            context->DrawBitmap(image, box, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            return;
        }
    }
    const auto center = D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2);
    glyphs::Draw(context, item.notice ? "apps" : activity::Glyph(item.kind), Ink(item), center, (box.bottom - box.top) * .7f);
}
void ExternalCard(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box, float alpha,
                  const std::function<void(const D2D1_RECT_F&, bool)>& key) {
    if (!item.notice) return;
    const auto ink = Ink(item, alpha);
    const auto& notice = *item.notice;
    Icon(context, item, D2D1::RectF(box.left + 14, box.top + 14, box.left + 42, box.top + 42));
    draw::Label(context, notice.app, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(box.left + 50, box.top + 8, box.right - 16, box.top + 27), ink, false);
    draw::Label(context, notice.title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                D2D1::RectF(box.left + 50, box.top + 25, box.right - 14, box.top + 47), ink, false);
    const auto detail = notice.live.status.empty() ? notice.body : notice.live.status;
    draw::Label(context, detail, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                D2D1::RectF(box.left + 16, box.top + 49, box.right - 16, box.top + 72), ink, false);
    if (notice.live.kind == LiveNotification::Kind::Progress) {
        Com<ID2D1SolidColorBrush> brush;
        auto muted = ink;
        muted.a *= .23f;
        context->CreateSolidColorBrush(muted, brush.Put());
        const auto track = D2D1::RectF(box.left + 16, box.top + 77, box.right - 16, box.top + 81);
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
    const D2D1_GRADIENT_STOP colors[] = {{0.f, D2D1::ColorF(0x4A365F, alpha * .93f)},
                                        {.52f, D2D1::ColorF(0x1D2939, alpha * .96f)}, {1.f, D2D1::ColorF(0x210708, alpha * .96f)}};
    Com<ID2D1GradientStopCollection> stops;
    Com<ID2D1LinearGradientBrush> film;
    context->CreateGradientStopCollection(colors, 3, stops.Put());
    if (stops) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(box.left, box.top), D2D1::Point2F(box.right, box.bottom)), stops.Get(), film.Put());
    if (film) context->FillRoundedRectangle(D2D1::RoundedRect(box, 24, 24), film.Get());
    const auto icon = D2D1::RectF(box.left + 14, box.top + 14, box.left + 56, box.top + 56);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(0x625DE0, alpha), brush.Put());
    const auto tile = Squircle(icon, 15, 2.6);
    if (brush && tile) context->FillGeometry(tile.Get(), brush.Get());
    Icon(context, item, icon);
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
