#include "ui/LiveActivityView.h"

#include <algorithm>
#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"

namespace otb::live_view {
D2D1_COLOR_F Background(const activity::Item& item) {
    return D2D1::ColorF(item.notice ? item.accent : 0x000000, .96f);
}
D2D1_COLOR_F Ink(const activity::Item& item, float alpha) {
    return D2D1::ColorF(!item.notice || item.lightInk ? 0xFFFFFF : 0x10151C, alpha);
}
void Icon(ID2D1DeviceContext* context, const activity::Item& item, const D2D1_RECT_F& box) {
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
    const auto icon = D2D1::RectF(box.left + 16, box.top + 15, box.left + 44, box.top + 43);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(0x6862E7, alpha), brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(icon, 9, 9), brush.Get());
    Icon(context, item, icon);
    draw::Label(context, activity::Text(item, watch), 31, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center,
                D2D1::RectF(box.left + 48, box.top + 8, box.right - 20, box.top + 56), white, false);
    std::wstring label = activity::Failed(item) ? loc::T(L"길게 눌러 시계 열기") : busy ? loc::T(L"처리 중") :
                         item.label.empty() ? loc::T(activity::Title(item.kind)) : item.label;
    draw::Label(context, label, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
                D2D1::RectF(box.left + 16, box.top + 53, box.right - 16, box.bottom - 43), white, false);
    const float center = (box.left + box.right) / 2;
    const auto left = D2D1::RectF(box.left + 14, box.bottom - 39, center - 5, box.bottom - 9);
    const auto right = D2D1::RectF(center + 5, box.bottom - 39, box.right - 14, box.bottom - 9);
    for (const auto& target : {left, right}) {
        if (!brush) break;
        brush->SetColor(D2D1::ColorF(target.left == left.left ? 0x333338 : 0xE5E5EA, alpha * (busy ? .5f : 1.f)));
        context->FillRoundedRectangle(D2D1::RoundedRect(target, 15, 15), brush.Get());
    }
    const auto leftAction = watch && item.running ? activity::Control::Lap : activity::Control::Reset;
    draw::Label(context, loc::T(watch ? item.running ? L"랩" : L"초기화" : L"취소"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, left, white, false);
    draw::Label(context, loc::T(item.running ? L"일시정지" : L"계속"), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, right, D2D1::ColorF(0x17171B, alpha), false);
    if (!busy) {
        key(left, leftAction);
        key(right, activity::Control::Toggle);
    }
}
}  // namespace otb::live_view
