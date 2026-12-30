#include "launcher/DetailPanel.h"
#include "gfx/Colours.h"

#include <algorithm>
#include "ui/BudsSymbol.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {
bool DetailPanel::ReferenceOutput() const {
    return Reference95() && page == L"sound" && !appsPage;
}

void DetailPanel::DrawOutputSummary(ID2D1DeviceContext*& context, auto& fill, auto& ink, auto& soft,
    const D2D1_RECT_F& card) {
    fill(D2D1::RectF(card.left, card.top, card.right, card.top + 78), 32, colour::kOutputTop);
    const auto art = D2D1::RectF(card.left + 18, card.top + 20, card.left + 58, card.top + 60);
    if (coverBitmap) {
        draw::Cover(context, coverBitmap.Get(), art, 8);
    } else {
        glyphs::Draw(context, "volume", ink, D2D1::Point2F(art.left + 20, art.top + 20), 28);
    }
    const auto words = D2D1::RectF(art.right + 10, card.top + 15, card.right - 68, card.top + 65);
    Press(context, kMediaApp, words, [&] {
        const float top = media.artist.empty() ? words.top + 12 : words.top + 3;
        draw::Label(context, media.title.empty() ? L"미디어" : media.title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    Align::Leading, D2D1::RectF(words.left, top, words.right, top + 24), ink, false, true);
        if (!media.artist.empty()) {
            draw::Label(context, media.artist, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                        D2D1::RectF(words.left, top + 23, words.right, words.bottom), soft, false, true);
        }
    });
    const auto play = D2D1::RectF(card.right - 66, card.top + 15, card.right - 18, card.top + 63);
    Press(context, kMediaPlay, play, [&] {
        fill(play, 24, colour::kOutputPlay);
        glyphs::Draw(context, media.playing ? "pause" : "play", ink,
                     D2D1::Point2F((play.left + play.right) / 2, (play.top + play.bottom) / 2), 24);
    });
}

void DetailPanel::DrawOutputSlider(ID2D1DeviceContext*& context, auto& fill, auto& ink, auto& soft,
    const D2D1_RECT_F& view, size_t& index, auto& output, const D2D1_RECT_F& row) {
    const auto color = output.current ? ink : soft;
    const auto mark = D2D1::Point2F(row.left + 33, (row.top + row.bottom) / 2);
    auto icon = [&] {
        if (!DrawOutputBuds(context, output.name, color, mark, 25, output.current && (muted || volume == 0))) {
            glyphs::Draw(context, output.current && (muted || volume == 0) ? "mute" : "volume", color, mark, 22);
        }
    };
    if (output.current) {
        fill(row, 15, colour::kOutputRow);
        Current(row, 15, kOutputs + int(index));
        if (firstCard.right <= firstCard.left) firstCard = row;
        Press(context, kMute, D2D1::RectF(row.left + 8, row.top + 18, row.left + 56, row.bottom - 12), icon);
        draw::Label(context, output.name, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                    D2D1::RectF(row.left + 67, row.top + 9, row.right - 16, row.top + 38), ink, false, true);
        const auto slider = D2D1::RectF(row.left + 67, row.top + 48, row.right - 22, row.top + 69);
        const float level = muted ? 0.f : std::clamp(volume / 100.f, 0.f, 1.f);
        fill(slider, 10.5f, colour::kOutputSlider);
        if (level > 0) {
            fill(D2D1::RectF(slider.left, slider.top, slider.left + (slider.right - slider.left) * level, slider.bottom), 10.5f, colour::kSoftWhite);
        }
        volumeRect = slider;
        volumeRect.top = std::max(view.top, volumeRect.top);
        volumeRect.bottom = std::min(view.bottom, volumeRect.bottom);
        Spot(kVolume, volumeRect);
    } else {
        Press(context, kOutputs + int(index), row, [&] {
            icon();
            draw::Label(context, output.name, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                        D2D1::RectF(row.left + 67, row.top, row.right - 12, row.bottom), soft, false, true);
        });
        fill(D2D1::RectF(row.left + 67, row.bottom + 2, row.right - 14, row.bottom + 2.7f), 0, colour::kOutputLine);
    }
}

void DetailPanel::DrawOutputList(ID2D1DeviceContext*& context, auto& fill, auto& ink, auto& soft,
    const D2D1_RECT_F& card, const D2D1_RECT_F& view) {
    listHeight = 0;
    for (const auto& output : outputs) {
        listHeight += output.current ? 94.f : 58.f;
    }
    viewHeight = std::max(0.f, view.bottom - view.top);
    scroll = std::clamp(scroll, 0.f, std::max(0.f, listHeight - viewHeight));
    volumeRect = {};
    firstCard = {};
    const size_t scrolled = SpotCount();
    viewer.Bar(2);
    viewer.Begin(context, view, scroll, listHeight);
    float top = view.top - scroll;
    for (int pass = 0; pass < 2; ++pass) {
    for (size_t i = 0; i < outputs.size(); ++i) {
        const auto& output = outputs[i];
        if (output.current != (pass == 0)) {
            continue;
        }
        const float rowHeight = output.current ? 94.f : 58.f;
        const auto row = D2D1::RectF(view.left, top, view.right - 2, top + rowHeight - 6);
        top += rowHeight;
        if (row.bottom <= view.top || row.top >= view.bottom) {
            continue;
        }
        DrawOutputSlider(context, fill, ink, soft, view, i, output, row);
    }
    }
    if (outputs.empty()) {
        draw::Label(context, L"사용 가능한 출력 장치가 없습니다", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, view, soft, true, true);
    }
    viewer.End(context);
    ClipSpots(scrolled, view);
    if (!status.empty()) {
        draw::Label(context, status, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                    D2D1::RectF(card.left + 18, card.bottom - 42, card.right - 18, card.bottom - 8), soft, true, true);
    }
}

void DetailPanel::DrawReferenceOutput(ID2D1DeviceContext* context) {
    if (!outputBrush || outputContext != context) {
        outputBrush.Reset();
        outputContext = context;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kOutputCard), outputBrush.Put());
    }
    if (!outputBrush) {
        return;
    }
    auto fill = [&](const D2D1_RECT_F& box, float corner, UINT32 color) {
        outputBrush->SetColor(D2D1::ColorF(color));
        context->FillRoundedRectangle(D2D1::RoundedRect(box, corner, corner), outputBrush.Get());
    };
    const auto ink = D2D1::ColorF(colour::kSoftWhite), soft = D2D1::ColorF(colour::kOutputMuted);
    const auto headerInk = material::Text();
    Press(context, kBack, D2D1::RectF(26, 10, 64, 48), [&] {
        glyphs::Draw(context, "back", headerInk, D2D1::Point2F(45, 29), 19);
    });
    Press(context, kAppVolumes, D2D1::RectF(width - 64, 10, width - 26, 48), [&] {
        glyphs::Draw(context, "settings", headerInk, D2D1::Point2F(width - 45, 29), 19);
    });
    const auto card = D2D1::RectF(20, 50, width - 20, height - 20);
    fill(card, 32, colour::kOutputCard);
    UpdateCover(context);
    // The compact player stays fixed while the endpoint list scrolls below it.
    if (media.active) {
        DrawOutputSummary(context, fill, ink, soft, card);
    }
    const float statusSpace = status.empty() ? 0.f : 38.f;
    const auto view = D2D1::RectF(card.left + 10, card.top + (media.active ? 96.f : 12.f), card.right - 10, card.bottom - 12 - statusSpace);
    DrawOutputList(context, fill, ink, soft, card, view);
}
}  // namespace otb
