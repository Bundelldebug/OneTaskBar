#include "ui/LiveActivityView.h"

#include <algorithm>
#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"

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
}  // namespace otb::live_view
