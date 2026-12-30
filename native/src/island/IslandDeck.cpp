#include "ui/NowPlayerLayout.h"
#include "gfx/Colours.h"
#include "ui/Headline.h"
#include "island/Island.h"

#include <algorithm>
#include <cmath>
#include "island/IslandParts.h"
#include "system/AudioWatcher.h"
#include "ui/Draw.h"
#include "ui/LiveActivityView.h"
#include "ui/Loc.h"
#include "ui/Shapes.h"
#include "ui/Style.h"
#include "ui/Text.h"

namespace otb {
namespace {
constexpr float kHeader = 30;
float Fade(float value, float from, float to) {
    const float k = std::clamp((value - from) / (to - from), 0.f, 1.f);
    return k * k * (3 - 2 * k);
}
void Plate(ID2D1DeviceContext* context, const D2D1_RECT_F& box, D2D1_COLOR_F color, float corner = 24) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, corner, corner), brush.Get());
}
}  // namespace

void Island::CacheDeckCaption(auto& cached, auto& format) {
    cached.layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    Com<IDWriteInlineObject> ellipsis;
    Graphics::Instance().Write()->CreateEllipsisTrimmingSign(format, ellipsis.Put());
    cached.layout->SetTrimming(&trim, ellipsis.Get());
}

void Island::DrawDeckCaption(ID2D1DeviceContext* context, size_t depth, Source source, const activity::Item* item,
                            const D2D1_RECT_F& box, float width, float alpha) {
    auto& cached = deckText[depth - 1];
    const double bucket = item && !item->notice ? item->kind == activity::Kind::Timer ? std::ceil(item->seconds - .001) : std::floor(item->seconds) : 0;
    const auto notice = item ? item->notice : nullptr;
    const wchar_t* locale = loc::Locale();
    if (!locale) locale = L"";  // Windows' user-default locale is represented by a null pointer.
    if (!cached.layout || cached.source != source || cached.bucket != bucket || cached.notice != notice || cached.width != width || cached.locale != locale ||
        (source == Source::Media && cached.device != deckDevice)) {
        const auto label = source == Source::Media ? deckDevice : item ?
            live_view::Title(*item) + L"  " + activity::Text(*item) : L"";
        cached.source = source;
        cached.bucket = bucket;
        cached.width = width;
        cached.notice = notice;
        cached.device = source == Source::Media ? deckDevice : L"";
        cached.locale = locale;
        auto* format = Text::Message(11, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading);
        if (format) Graphics::Instance().Write()->CreateTextLayout(label.c_str(), UINT32(label.size()), format, width, 30, cached.layout.Put());
        if (cached.layout) {
            CacheDeckCaption(cached, format);
        }
    }
    Com<ID2D1Device> device;
    context->GetDevice(device.Put());
    const auto owner = device.As<IUnknown>();
    if (owner.Get() != deckBrushOwner.Get()) {
        for (auto& each : deckText) each.brush.Reset();
        deckBrushOwner = owner;
    }
    const auto color = item ? live_view::Ink(*item, alpha) : D2D1::ColorF(colour::kWhite, alpha);
    if (!cached.brush) context->CreateSolidColorBrush(color, cached.brush.Put());
    else cached.brush->SetColor(color);
    if (cached.layout && cached.brush) {
        context->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        context->DrawTextLayout(D2D1::Point2F(box.left, box.top), cached.layout.Get(), cached.brush.Get());
        context->PopAxisAlignedClip();
    }
}

float Island::CardHeight(Source source) const {
    if (source == Source::Media) {
        const float room = GetSystemMetrics(SM_CYSCREEN) / surface.Scale() - 100;
        return now_player::Body(now_player::Poster(headlinePoster, bool(media.cover), island::kSquircleCardWidth, room));
    }
    if (const auto* item = Activity(source); item && activity::Live(item->kind)) return 144.f;
    return source == Source::External ? 124.f : island::kSquircleActivityHeight;
}
size_t Island::DeckHeaders() const {
    return deckSources.empty() ? 0 : std::min<size_t>(2, deckSources.size() - 1);
}
bool Island::DeckMotion() const {
    return content.kind == Kind::Card || (before.kind == Kind::Card && (!spring.AtRest() || contentAge < .48) && style::Animations());
}
D2D1_RECT_F Island::MainCardBox(const D2D1_RECT_F& shape) const {
    float progress = 1;
    if (content.kind == Kind::Card && before.kind != Kind::Card) progress = float(std::clamp(spring.Value(), 0.0, 1.0));
    else if (content.kind != Kind::Card) progress = float(1 - std::clamp(spring.Value(), 0.0, 1.0));
    float headers = float(DeckHeaders()) * progress;
    if (content.kind == Kind::Card && before.kind == Kind::Card)
        headers = float(fromHeaders) + (float(DeckHeaders()) - float(fromHeaders)) * float(std::clamp(spring.Value(), 0.0, 1.0));
    return D2D1::RectF(shape.left, shape.top + kHeader * headers, shape.right, shape.bottom);
}

void Island::PaintDeckDepth(ID2D1DeviceContext*& context, const bool& opening, auto& list, float& progress,
    const size_t& count, const float& headerAlpha) {
    // Back cards show just their header, inset as in the phone's deck. The complete selected card is in front.
    for (size_t depth = count; depth > 0; --depth) {
        if (depth >= list.size()) continue;
        const auto& source = list[depth];
        const auto* item = Activity(source);
        const float inset = 7.f * float(depth) * progress;
        const float y = MainCardBox(current).top - kHeader * float(depth) * progress;
        const auto head = D2D1::RectF(current.left + inset, y, current.right - inset, y + kHeader * progress + 20);
        auto face = item ? live_view::Background(*item) : D2D1::ColorF(colour::kDeckCard);
        face.a *= headerAlpha;
        Plate(context, head, face, 22);
        const auto row = D2D1::RectF(head.left + 10, y + 3, head.right - 10, y + kHeader - 2);
        if (headerAlpha > .3f) {
            const auto icon = D2D1::RectF(row.left + 3, y + 6, row.left + 21, y + 24);
            if (item) {
                if (!item->notice) Plate(context, icon, D2D1::ColorF(item->kind == activity::Kind::Timer ? colour::kClockViolet : activity::Colour(item->kind), headerAlpha), 5);
                live_view::Icon(context, *item, icon);
            }
            else if (auto* picture = Cover(context)) draw::Cover(context, picture, icon, 5);
            const float more = depth == count && list.size() > count + 1 ? 38.f : 0.f;
            DrawDeckCaption(context, depth, source, item, D2D1::RectF(row.left + 30, y, row.right - more, y + kHeader),
                            island::kSquircleCardWidth - 14.f * float(depth) - 50 - more, headerAlpha);
        }
        if (opening && progress > .96f) {
            spots.push_back({D2D1::RectF(head.left, y, head.right, y + kHeader), kSourcePick, source});
            if (depth == count && list.size() > count + 1) {
                const auto more = D2D1::RectF(head.right - 42, y, head.right - 5, y + kHeader);
                draw::Label(context, L"+" + std::to_wstring(list.size() - count - 1), 10, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, more,
                            D2D1::ColorF(colour::kWhite, headerAlpha), false);
                spots.push_back({more, kSourceList});
            }
        }
    }
}

void Island::RestoreDeckSource(ID2D1DeviceContext*& context, const D2D1_RECT_F& front, auto& shape, auto& source,
    float& opacity, float& offset, bool& actionable) {
    if (opacity < .001f || !Present(source)) return;
    content.source = source;
    content.kind = Kind::Card;
    const auto design = D2D1::RectF(front.left, front.top, front.right, front.top + CardHeight(source));
    const size_t first = spots.size();
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), shape.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                           D2D1::IdentityMatrix(), opacity), nullptr);
    D2D1_MATRIX_3X2_F saved;
    context->GetTransform(&saved);
    context->SetTransform(D2D1::Matrix3x2F::Translation(0, offset) * saved);
    if (source == Source::Media) SquircleCard(context, design);
    else DrawActivityCard(context, design);
    context->SetTransform(saved);
    context->PopLayer();
    if (!actionable) spots.resize(first);
}

void Island::RenderDeck(ID2D1DeviceContext* context) {
    const Content kept = content;
    const bool opening = content.kind == Kind::Card;
    const Source selected = opening ? content.source : before.source;
    const auto& list = deckSources;
    float progress = 1;
    if (opening && before.kind != Kind::Card) progress = float(std::clamp(spring.Value(), 0.0, 1.0));
    else if (!opening) progress = float(1 - std::clamp(spring.Value(), 0.0, 1.0));
    const size_t count = DeckHeaders();
    const float headerAlpha = Fade(progress, .16f, .8f);
    PaintDeckDepth(context, opening, list, progress, count, headerAlpha);
    const auto front = MainCardBox(current);
    auto shape = Squircle(front, std::min(24.f, (front.bottom - front.top) / 2), 2.6);
    const auto* item = Activity(selected);
    Plate(context, front, item ? live_view::Background(*item) : D2D1::ColorF(colour::kBlack), std::min(24.f, (front.bottom - front.top) / 2));
    if (!shape) return;
    const bool switching = opening && before.kind == Kind::Card && before.source != selected && style::Animations() && contentAge < .44;
    const float exchanged = switching ? Fade(float(contentAge), .02f, .42f) : 1;
    const float alpha = Fade(progress, .25f, .94f);
    auto card = [&](Source source, float opacity, float offset, bool actionable) {
        RestoreDeckSource(context, front, shape, source, opacity, offset, actionable);
    };
    if (switching) card(before.source, alpha * (1 - exchanged), -18 * exchanged, false);
    card(selected, alpha * exchanged, switching ? 20 * (1 - exchanged) : -12 * (1 - progress),
         opening && progress > .995f && !switching);
    content = kept;
    if (!opening || before.kind == Kind::Compact) {
        // Keep the old compact content visible as it opens; bring it back as the deck gathers into the camera pill.
        const float words = 1 - Fade(progress, .08f, .5f);
        const auto compact = opening ? from : to;
        const float left = (current.left + current.right - (compact.right - compact.left)) / 2;
        const auto pill = D2D1::RectF(left, current.top, left + compact.right - compact.left, current.top + compact.bottom - compact.top);
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), shape.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                               D2D1::IdentityMatrix(), words), nullptr);
        if (opening) content = before;
        SquircleCompact(context, pill);
        context->PopLayer();
        content = kept;
        // The rim stays on the shape's edge all the way down (and leaves early on the way up).
        const float lit = opening ? 1 - Fade(progress, .02f, .4f) : Fade(float(contentAge), 0, .07f);
        headline::Rim(context, front, std::min(24.f, (front.bottom - front.top) / 2), RimColour(opening ? before.source : content.source), lit);
    }
}
}  // namespace otb
