#include "settings/SettingsBlocks.h"

#include <algorithm>
#include <cmath>

#include "settings/SettingsArt.h"
#include "ui/Glyphs.h"
#include "ui/FluidLook.h"
#include "ui/M3Expressive.h"
#include "ui/Style.h"

// Each block stands for one child of a C# settings page; the numbers are that child's margins and sizes in DIPs.

namespace otb::settings {

namespace {

constexpr float kLine = 19;  // the line height of a row's description

D2D1_COLOR_F Mix(D2D1_COLOR_F from, D2D1_COLOR_F to, float t) {
    return D2D1::ColorF(from.r + (to.r - from.r) * t, from.g + (to.g - from.g) * t, from.b + (to.b - from.b) * t, from.a + (to.a - from.a) * t);
}

// The chip's width for a label: SettingsChip's padding 16 on each side.
float ChipWidth(const std::wstring& label) { return std::ceil(draw::TextWidth(label, 13, DWRITE_FONT_WEIGHT_NORMAL)) + 32; }
constexpr float kChip = 31.5f;

void Chevron(ID2D1DeviceContext* context, float x, float y, float degrees, float size, D2D1_COLOR_F color) {
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Rotation(degrees, D2D1::Point2F(x, y)) * before);
    glyphs::Draw(context, "chevron", color, D2D1::Point2F(x, y), size);
    context->SetTransform(before);
}

}  // namespace

void BlockPainter::AddSpot(Spot spot) {
    if (!context) return;
    spot.rect.left = std::max(spot.rect.left, clip.left);
    spot.rect.top = std::max(spot.rect.top, clip.top);
    spot.rect.right = std::min(spot.rect.right, clip.right);
    spot.rect.bottom = std::min(spot.rect.bottom, clip.bottom);
    if (spot.rect.right <= spot.rect.left || spot.rect.bottom <= spot.rect.top) return;
    spots.push_back(std::move(spot));
}

void BlockPainter::Button(const D2D1_RECT_F& box, Key key, const std::function<void()>& body, std::function<void()> click) {
    if (!context) return;
    float scale = 1, opacity = 1;
    auto press = state.presses.find(key);
    if (press != state.presses.end()) {
        scale = press->second.scale.value;
        opacity = press->second.opacity.value;
    }
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    if (scale != 1.f)
        context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, D2D1::Point2F((box.left + box.right) / 2, (box.top + box.bottom) / 2)) *
                              before);
    bool layered = opacity < .999f;
    if (layered)
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                                  D2D1::IdentityMatrix(), opacity),
                           nullptr);
    body();
    if (layered) context->PopLayer();
    context->SetTransform(before);
    Spot spot{box, key, std::move(click)};
    spot.button = true;
    AddSpot(std::move(spot));
}

void BlockPainter::Chip(const D2D1_RECT_F& box, Key key, const std::wstring& label, bool selected, std::function<void()> click, Align align) {
    Button(box, key, [&] {
        auto it = state.presses.find(key);
        float pressT = (it != state.presses.end() && it->second.scale.value < 0.99f) ? 1.f : 0.f;
        m3e::DrawExpressiveChip(context, box, selected, pressT, style::Dark());
        const auto sc = m3e::Current(style::Dark());
        D2D1_RECT_F words = align == Align::Center ? box : D2D1::RectF(box.left + 16, box.top, box.right - 12, box.bottom);
        Words(context, label, 13, selected ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, align, words,
              selected ? sc.onSecondaryContainer : sc.onSurface);
    }, std::move(click));
}

void BlockPainter::ComboBox(const D2D1_RECT_F& box, const void* owner, const std::vector<std::wstring>& options, int selected,
                            std::function<void(int)> pick) {
    if (!context) return;
    float size = box.bottom - box.top > 40 ? 15.f : 13.f;
    Fill(context, box, 14, palette.accentLight);
    Stroke(context, box, 14, palette.stroke, 1);
    if (selected >= 0 && selected < int(options.size()))
        Words(context, options[size_t(selected)], size, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(box.left + 14, box.top, box.right - 38, box.bottom), palette.text);
    const auto mark = D2D1::Point2F(box.right - 19, (box.top + box.bottom) * .5f);
    D2D1_MATRIX_3X2_F old;
    context->GetTransform(&old);
    context->SetTransform(D2D1::Matrix3x2F::Rotation(90.f, mark) * old);
    glyphs::Draw(context, "chevron", palette.muted, mark, 12);
    context->SetTransform(old);
    ViewState* view = &state;
    AddSpot({box, {owner, 0}, [view, owner, box, options, selected, pick] {
                 view->combo = owner;
                 view->comboBox = box;
                 view->comboOptions = options;
                 view->comboSelected = selected;
                 view->comboPick = pick;
                 // The chosen row comes into view.
                 view->comboScroll = std::max(0.f, float(selected) * 42 - 150);
             }});
}

TextField* BlockPainter::Input(const D2D1_RECT_F& box, const void* owner, const std::wstring& value, bool masked, const std::wstring& hint,
                               D2D1_COLOR_F ground, D2D1_COLOR_F ink, std::function<void(const std::wstring&)> commit,
                               bool commitOnLeave) {
    if (!context) return nullptr;
    Field& field = state.fields[owner];
    if (!field.box) {
        field.box = std::make_unique<TextField>(200);
        field.box->masked = masked;
        field.box->SetText(value);
    }
    field.commit = std::move(commit);
    field.commitOnLeave = commitOnLeave;
    Fill(context, box, 4, ground);
    field.box->Draw(context, D2D1::RectF(box.left + 12, box.top + 8, box.right - 12, box.bottom - 6), 13, ink, hint, palette.muted);
    Spot spot{box, {owner, 1}, nullptr};
    spot.field = field.box.get();
    AddSpot(std::move(spot));
    return field.box.get();
}

float BlockPainter::Column(const std::vector<Block>& blocks, float left, float right, float y) {
    return ColumnRange(blocks, 0, blocks.size(), left, right, y);
}

float BlockPainter::ColumnRange(const std::vector<Block>& blocks, size_t begin, size_t end, float left, float right, float y) {
    bool first = true, heading = true;
    for (size_t index = begin; index < end; ++index) {
        const auto& block = blocks[index];
        if (block.visible && !block.visible()) continue;
        if (!first && !heading) Fill(context, D2D1::RectF(left + 16, y - .3f, right - 16, y + .3f), 0, palette.stroke);
        bool dim = context && block.faded && block.enabled && !block.enabled();
        size_t before = spots.size();
        if (dim)
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                                      D2D1::IdentityMatrix(), .45f),
                               nullptr);
        const float top = y;
        y = One(block, left, right, y, first);
        if (&block == state.locate) {
            state.locatedTop = top;
            state.locatedBottom = y;
        }
        if (context && &block == state.flash && state.flashTime < ViewState::kFlashSeconds) {
            // rises quickly, holds, then fades.
            const double t = state.flashTime;
            float k = t < .18 ? float(t / .18) : t < .9 ? 1.f : float(1 - (t - .9) / (ViewState::kFlashSeconds - .9));
            auto wash = palette.accent;
            wash.a = .16f * std::clamp(k, 0.f, 1.f);
            Fill(context, D2D1::RectF(left + 6, top + 2, right - 6, y - 2), 16, wash);
        }
        if (dim) {
            context->PopLayer();
            spots.resize(before);  // a disabled control takes no pointer
        }
        heading = block.kind == Kind::Heading;
        first = false;
    }
    return y;
}

void BlockPainter::DrawTimeCard(float& left, float& right, float& y, int& arrived, float& preceding, D2D1_RECT_F& box,
    auto& body) {
    double time = state.arrival - .12 * arrived;
    if (arrived && time > 0 && time < .24) {
        float centre = (left + right) * .5f;
        float thickness = 9 * (1 - float(time / .24));
        fluid_look::Thread(context, D2D1::RectF(centre - 30, preceding - 12, centre + 30, preceding),
                           D2D1::RectF(centre - 28, y, centre + 28, y + 12), false, thickness, .8f);
    }
    size_t before = spots.size();
    fluid_look::Arrive(context, box, 24, time, body);
    if (time < fluid_look::kArriveSeconds)
        spots.resize(before);
}

float BlockPainter::Cards(const std::vector<Block>& blocks, float left, float right, float y) {
    int arrived = 0;
    float preceding = 0;
    for (size_t begin = 0; begin < blocks.size();) {
        size_t end = begin + 1;
        while (end < blocks.size() && blocks[end].kind != Kind::Heading)
            ++end;
        bool visible = false;
        for (size_t index = begin; index < end; ++index)
            if (blocks[index].kind != Kind::Heading && (!blocks[index].visible || blocks[index].visible()))
                visible = true;
        if (visible) {
            std::vector<Spot> unused;
            BlockPainter measure(nullptr, palette, state, unused, clip);
            float bottom = measure.ColumnRange(blocks, begin, end, left + 4, right - 4, y + 4) + 8;
            if (context && bottom > clip.top && y < clip.bottom) {
                auto box = D2D1::RectF(left, y, right, bottom);
                auto body = [&] {
                    Fill(context, box, 24, palette.card);
                    if (style::Fluid())
                        Stroke(context, box, 24, palette.stroke, .8f);
                    ColumnRange(blocks, begin, end, left + 4, right - 4, y + 4);
                };
                if (style::Fluid() && style::Animations() && state.arrival < 1.1) {
                    DrawTimeCard(left, right, y, arrived, preceding, box, body);
                } else {
                    body();
                }
                preceding = bottom;
                ++arrived;
            }
            y = bottom + 16;
        }
        begin = end;
    }
    return y;
}

float BlockPainter::DrawBlockText(auto& block, float& left, float& right, float& y) {
    std::wstring text = block.text ? block.text() : block.detail.empty() ? block.title : block.detail;
    float x = left + block.left, width = right - block.right - x;
    float height = Paragraph(context, text, block.size, x, y + block.top, width, block.muted ? palette.muted : palette.text, 0,
                             Align::Leading, block.bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL);
    return y + block.top + (text.empty() ? 16 : height) + block.bottom;
}

float BlockPainter::One(const Block& block, float left, float right, float y, bool first) {
    switch (block.kind) {
    case Kind::Heading:
        return Heading(block, left, right, y, first);
    case Kind::Note: {
        return DrawBlockText(block, left, right, y);
    }
    case Kind::Toggle:
        return Toggle(block, left, right, y);
    case Kind::Choice:
        return Choice(block, left, right, y);
    case Kind::Chips:
        return Chips(block, left, right, y);
    case Kind::Glow:
        return Glow(block, left, right, y);
    case Kind::Buttons:
        return Buttons(block, left, right, y);
    case Kind::Slider:
        return Slider(block, left, right, y);
    case Kind::Combo:
        return Combo(block, left, right, y);
    case Kind::DesktopStyle:
        return DesktopStyle(block, left, right, y);
    case Kind::Expander:
        return Expander(block, left, right, y);
    case Kind::Input:
        return InputRow(block, left, right, y);
    case Kind::Power:
        return Power(block, left, right, y);
    case Kind::Info:
        return Info(block, left, right, y);
    case Kind::Charge:
        return Charge(block, left, right, y);
    case Kind::Wallpaper:
        return Wallpaper(block, left, right, y);
    }
    return y;
}

float BlockPainter::Heading(const Block& block, float left, float, float y, bool first) {
    float top = y + (first ? 14 : 18);
    const char* glyph = InferRowIcon(block.title, block.symbol);
    const D2D1_COLOR_F badge = BadgeColor(glyph);
    if (context) {
        Fill(context, D2D1::RectF(left + 15, top + 2, left + 19, top + 17), 2.f, badge);
        glyphs::Draw(context, glyph, badge, D2D1::Point2F(left + 31, top + 9.5f), 13.5f);
    }
    Paragraph(context, block.title, 13.5f, left + 44, top, 500, badge, 0, Align::Leading, DWRITE_FONT_WEIGHT_BOLD);
    return top + 21 + 2;
}

void BlockPainter::Switch(const Block& block, float x, float middle) {
    float target = block.get && block.get() ? 1.f : 0.f;
    auto found = state.toggles.find(&block);
    if (found == state.toggles.end()) {
        Tween tween;
        tween.value = tween.from = tween.to = target;
        found = state.toggles.emplace(&block, tween).first;
    } else if (found->second.to != target) {
        found->second.Start(target, .28, .60);  // M3 Expressive Fast Spatial spring (0.6, 800)
    }
    float p = found->second.value;
    D2D1_RECT_F track = D2D1::RectF(x - 4.f, middle - 15.f, x + 48.f, middle + 15.f);
    m3e::DrawExpressiveSwitch(context, track, p, found->second.Moving(), style::Dark());
    const Block* self = &block;
    AddSpot({D2D1::RectF(x - 6.f, middle - 16.f, x + 50.f, middle + 16.f), {self, 0}, [self] {
                 if (self->set) self->set(self->get && self->get() ? 0 : 1);
             }});
}

float BlockPainter::Toggle(const Block& block, float left, float right, float y) {
    const float iconSpan = 36.f;
    float x = left + 15 + iconSpan, end = right - 15, words = end - 58 - 22 - x;
    float text = block.detail.empty() ? 0 : Paragraph(nullptr, block.detail, 13, 0, 0, words, palette.muted, kLine);
    float title = Paragraph(nullptr, block.title, 15, 0, 0, words, palette.text, 0, Align::Leading, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    float content = title + (text > 0 ? 5 + text : 0);
    float tall = std::max(52.f, content);
    float top = y + 13 + (tall - content) / 2;
    if (context) {
        const char* glyph = InferRowIcon(block.title + L" " + block.detail, block.symbol);
        DrawColorBadge(context, glyph, D2D1::Point2F(left + 29, y + 13 + tall / 2), 28.f, false);
    }
    Paragraph(context, block.title, 15, x, top, words, palette.text, 0, Align::Leading, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    if (text > 0) Paragraph(context, block.detail, 13, x, top + title + 5, words, palette.muted, kLine);
    if (context) Switch(block, end - 48, y + 13 + tall / 2);
    return y + 26 + tall;
}

float BlockPainter::Choice(const Block& block, float left, float right, float y) {
    const float iconSpan = 36.f;
    float x = left + 15 + iconSpan, end = right - 15, words = end - 218 - 16 - x;
    float text = block.detail.empty() ? 0 : Paragraph(nullptr, block.detail, 13, 0, 0, words, palette.muted, kLine);
    float title = Paragraph(nullptr, block.title, 15, 0, 0, words, palette.text, 0, Align::Leading, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    float content = title + (text > 0 ? 5 + text : 0);
    float tall = std::max(54.f, content);
    float top = y + 15 + (tall - content) / 2;
    if (context) {
        const char* glyph = InferRowIcon(block.title + L" " + block.detail, block.symbol);
        DrawColorBadge(context, glyph, D2D1::Point2F(left + 29, y + 15 + tall / 2), 28.f, false);
    }
    Paragraph(context, block.title, 15, x, top, words, palette.text, 0, Align::Leading, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    if (text > 0) Paragraph(context, block.detail, 13, x, top + title + 5, words, palette.muted, kLine);
    float middle = y + 15 + tall / 2;
    D2D1_RECT_F frame = D2D1::RectF(end - 218, middle - 22, end, middle + 22);
    Fill(context, frame, 22, palette.card);
    int value = context && block.get ? block.get() : 0;
    float half = (218 - 4) / 2.f;
    for (int option = 0; option < 2 && option < int(block.options.size()); ++option) {
        D2D1_RECT_F button = D2D1::RectF(frame.left + 2 + option * half + 1, frame.top + 2, frame.left + 2 + (option + 1) * half - 1,
                                         frame.bottom - 2);
        bool selected = value == option;
        const Block* self = &block;
        Button(button, {self, option + 1}, [&] {
            if (selected) Fill(context, button, 20, palette.accent);
            Words(context, block.options[size_t(option)], 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, button,
                  selected ? palette.white : palette.text);
        }, [self, option] {
            if (self->set && self->get && self->get() != option) self->set(option);
        });
    }
    return y + 30 + tall;
}

void BlockPainter::DrawChipOptions(auto& block, float& x, float& centerY, auto& self) {
    centerY += 8;
    float cx = x + 2;
    for (int i = 0; i < int(block.extra.size()); ++i) {
        float width = ChipWidth(block.extra[size_t(i)]);
        Chip(D2D1::RectF(cx, centerY, cx + width, centerY + kChip), {self, 100 + i}, block.extra[size_t(i)], false, [self, i] {
            if (self->extraSet) self->extraSet(i);
        });
        cx += width + 1;
    }
    centerY += kChip;
}

float BlockPainter::Chips(const Block& block, float left, float right, float y) {
    float x = left + 15, end = right - 15;
    float cy = y + 14;
    cy += Paragraph(context, block.title, 15, x, cy, end - x, palette.text);
    if (!block.detail.empty()) cy += 4 + Paragraph(context, block.detail, 13, x, cy + 4, end - x, palette.muted);
    cy += 10;
    int value = context && block.get ? block.get() : -1;
    const Block* self = &block;
    auto chip = [&](const D2D1_RECT_F& box, int option) {
        Chip(box, {self, option + 1}, block.options[size_t(option)], value == option, [self, option] {
            if (self->set) self->set(option);
        });
    };
    if (block.columns > 0) {
        // A uniform grid, 38 high with a margin of 2 around each.
        float cell = (end - x) / float(block.columns);
        for (int i = 0; i < int(block.options.size()); ++i) {
            float cx = x + float(i % block.columns) * cell, top = cy + float(i / block.columns) * 42;
            chip(D2D1::RectF(cx + 2, top + 2, cx + cell - 2, top + 40), i);
        }
        cy += 42 * float((int(block.options.size()) + block.columns - 1) / block.columns);
    } else {
        float cx = x;
        for (int i = 0; i < int(block.options.size()); ++i) {
            float width = ChipWidth(block.options[size_t(i)]);
            if (cx + width > end && cx > x) {
                cx = x;
                cy += kChip + 8;
            }
            chip(D2D1::RectF(cx, cy, cx + width, cy + kChip), i);
            cx += width + 8;
        }
        cy += kChip + 8;
    }
    if (!block.extra.empty()) {
        DrawChipOptions(block, x, cy, self);
    }
    return cy + (block.columns > 0 || !block.extra.empty() ? 14 : 6);
}

float BlockPainter::Glow(const Block& block, float left, float right, float y) {
    float x = left + 15, end = right - 15, cx = x, cy = y + 4;
    int value = context && block.get ? block.get() : 0;
    std::wstring custom = context && block.text ? block.text() : std::wstring();
    const UINT32 dots[] = {0xFF8A3D, 0xFF5C9E, 0x9A6BFF, 0x3D9BFF, 0x3DD68C};
    const Block* self = &block;
    for (int i = 0; i < int(block.options.size()); ++i) {
        float width = 12 + 16 + 8 + std::ceil(draw::TextWidth(block.options[size_t(i)], 13.5f, DWRITE_FONT_WEIGHT_NORMAL)) + 14 + 2.4f;
        if (cx + width > end && cx > x) {
            cx = x;
            cy += 32 + 8;
        }
        D2D1_RECT_F box = D2D1::RectF(cx, cy, cx + width, cy + 32);
        bool selected = value == i;
        Button(box, {self, i + 1}, [&] {
            Fill(context, box, 16, selected ? palette.accentLight : palette.card);
            Stroke(context, box, 16, selected ? palette.accent : palette.stroke, 1.2f);
            float dot = box.left + 13.2f + 8, middle = box.top + 16;
            if (i < 5) {
                Disc(context, dot, middle, 8, Rgb(dots[i]));
            } else if (i == 5) {
                Stroke(context, D2D1::RectF(dot - 8, middle - 8, dot + 8, middle + 8), 8, palette.muted, 1.2f);
            } else if (i == 6) {
                Disc(context, dot, middle, 8, Argb(custom, 0xFF8A3D));
            } else {
                Disc(context, dot, middle, 8, WallpaperAccent());
            }
            Words(context, block.options[size_t(i)], 13.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(dot + 16, box.top, box.right, box.bottom), palette.text);
        }, [self, i] {
            if (self->set) self->set(i);
        });
        cx += width + 8;
    }
    return cy + 32 + 8 + 8;
}

float BlockPainter::Buttons(const Block& block, float left, float right, float y) {
    float x = left + block.left, end = right - block.right, cy = y + block.top;
    const Block* self = &block;
    if (block.stretch) {
        for (int i = 0; i < int(block.options.size()); ++i) {
            Chip(D2D1::RectF(x, cy, end, cy + kChip), {self, i + 1}, block.options[size_t(i)], false, [self, i] {
                if (self->set) self->set(i);
            }, block.left < 15 ? Align::Leading : Align::Center);
            cy += kChip;
        }
        return cy + block.bottom;
    }
    float cx = x;
    for (int i = 0; i < int(block.options.size()); ++i) {
        float width = ChipWidth(block.options[size_t(i)]);
        if (cx + width > end && cx > x) {
            cx = x;
            cy += kChip + 6;
        }
        Chip(D2D1::RectF(cx, cy, cx + width, cy + kChip), {self, i + 1}, block.options[size_t(i)], false, [self, i] {
            if (self->set) self->set(i);
        });
        cx += width + 1;
    }
    return cy + kChip + block.bottom;
}

float BlockPainter::Slider(const Block& block, float left, float right, float y) {
    float x = left + 15, end = right - 15;
    bool held = state.slider == &block;
    int value = held ? state.sliderValue : context && block.get ? block.get() : block.low;
    Words(context, block.title, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(x, y + 8, end - 60, y + 27), palette.text);
    Words(context, std::to_wstring(value) + block.unit, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing,
          D2D1::RectF(end - 70, y + 8, end, y + 27), palette.muted);
    float top = y + 36;
    D2D1_RECT_F track = D2D1::RectF(x, top, end, top + 34);
    float ratio = block.high > block.low ? float(value - block.low) / float(block.high - block.low) : 0;
    ratio = std::clamp(ratio, 0.f, 1.f);
    m3e::DrawExpressiveSlider(context, track, ratio, held, style::Dark());
    const Block* self = &block;
    ViewState* view = &state;
    Spot spot{track, {self, 0}, nullptr};
    spot.drag = [self, view, x, end](float at, bool release) {
        float span = end - x - 16;
        float part = std::clamp((at - x - 8) / std::max(1.f, span), 0.f, 1.f);
        int raw = self->low + int(std::lround(part * float(self->high - self->low)));
        int step = std::max(1, self->step);
        int next = std::clamp(self->low + int(std::lround(float(raw - self->low) / float(step))) * step, self->low, self->high);
        view->slider = release ? nullptr : self;
        view->sliderValue = next;
        if (release && self->set && self->get && self->get() != next) self->set(next);
    };
    AddSpot(std::move(spot));
    return top + 34 + 12;
}

float BlockPainter::Combo(const Block& block, float left, float right, float y) {
    float x = left + 15, end = right - 15;
    if (block.compact) {
        constexpr float pickerWidth = 112, pickerHeight = 36;
        const float wordsWidth = end - pickerWidth - x - 16;
        const float titleHeight = Paragraph(nullptr, block.title, 15, x, 0, wordsWidth, palette.text);
        const float detailHeight = block.detail.empty() ? 0.f
            : 4.f + Paragraph(nullptr, block.detail, 12, x, 0, wordsWidth, palette.muted);
        const float height = std::max(58.f, titleHeight + detailHeight + 22.f);
        const float top = y + (height - titleHeight - detailHeight) / 2.f;
        const float pickerTop = y + (height - pickerHeight) / 2.f;
        if (context) {
            Paragraph(context, block.title, 15, x, top, wordsWidth, palette.text, 0, Align::Leading, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            if (detailHeight > 0)
                Paragraph(context, block.detail, 12, x, top + titleHeight + 4.f, wordsWidth, palette.muted);
            const Block* self = &block;
            const int selected = block.get ? block.get() : -1;
            ComboBox(D2D1::RectF(end - pickerWidth, pickerTop, end, pickerTop + pickerHeight), self, block.options, selected,
                     [self](int index) { if (self->set) self->set(index); });
        }
        return y + height;
    }
    float cy = y;
    bool group = !block.title.empty();
    // A picker with its own title (monitor, clock) sits 14 from the rows around it; a bare one follows its title row.
    if (group) {
        cy += 14;
        cy += Paragraph(context, block.title, block.size >= 15 ? 15.f : 13.f, x, cy, end - x, palette.text);
        cy += 10;
    }
    float height = group && block.size >= 15 ? 44.f : 38.f;
    int selected = context && block.get ? block.get() : -1;
    const Block* self = &block;
    ComboBox(D2D1::RectF(x, cy, end, cy + height), self, block.options, selected, [self](int index) {
        if (self->set) self->set(index);
    });
    cy += height;
    if (!block.detail.empty()) cy += 8 + Paragraph(context, block.detail, 13, x, cy + 8, end - x, palette.muted);
    return cy + (group ? 14 : 5);
}

float BlockPainter::DesktopStyle(const Block& block, float left, float right, float y) {
    float x = left + 15, end = right - 15, cy = y + 14;
    cy += Paragraph(context, block.title, 15, x, cy, end - x, palette.text, 0, Align::Leading, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    cy += 4;
    cy += Paragraph(context, block.detail, 13, x, cy, end - x, palette.muted) + 10;
    const wchar_t* const names[] = {L"커스텀 데스크톱", L"Windows", L"Mac", L"Dex"};
    const wchar_t* const notes[] = {L"직접 바꾼 설정 그대로", L"기본 하단 작업표시줄", L"다이나믹 아일랜드 + 하단바 · 나우바 끔 · 듀오 아이콘",
                                    L"상단 상태 표시줄 + 전체 폭 작업표시줄"};
    int current = context && block.get ? block.get() : -1;
    float bottom = cy;
    const Block* self = &block;
    for (int i = 0; i < 4; ++i) {
        float from = x + i * 144.4f, to = from + 139;
        float image = 130, tall = image * 112 / 190;
        D2D1_RECT_F frame = D2D1::RectF(from, cy, to, cy + tall + 9);
        float below = frame.bottom + 8;
        float name = Paragraph(nullptr, names[i], 14, 0, 0, to - from, palette.text, 0, Align::Center, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        float note = Paragraph(nullptr, notes[i], 13, 0, 0, to - from - 6, palette.muted, 0, Align::Center);
        Button(D2D1::RectF(from, cy, to, below + name + 2 + note), {self, i + 1}, [&] {
            if (current == i) Stroke(context, frame, 14, palette.accent, 2.5f);
            DesktopStylePreview(context, i - 1, D2D1::RectF(frame.left + 4.5f, frame.top + 4.5f, frame.right - 4.5f, frame.bottom - 4.5f));
            Paragraph(context, names[i], 14, from, below, to - from, palette.text, 0, Align::Center, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            Paragraph(context, notes[i], 13, from + 3, below + name + 2, to - from - 6, palette.muted, 0, Align::Center);
        }, [self, i] {
            if (self->set) self->set(i);
        });
        bottom = std::max(bottom, below + name + 2 + note);
    }
    return bottom + 14;
}

float BlockPainter::Expander(const Block& block, float left, float right, float y) {
    bool open = state.expanded.count(&block) > 0;
    const Block* self = &block;
    ViewState* view = &state;
    auto flip = [self, view] {
        if (!view->expanded.erase(self)) view->expanded.insert(self);
    };
    float cy = y;
    if (block.chip) {
        float x = left + 12;
        const std::wstring& label = open ? block.detail : block.title;
        Chip(D2D1::RectF(x, cy, x + ChipWidth(label), cy + kChip), {self, 1}, label, false, flip);
        cy += kChip + 10;
    } else {
        float x = left + 15;
        D2D1_RECT_F header = D2D1::RectF(x, cy + 6, right - 15, cy + 36);
        Button(header, {self, 1}, [&] {
            float middle = cy + 21;
            Stroke(context, D2D1::RectF(x, middle - 9, x + 18, middle + 9), 9, palette.stroke, 1);
            Chevron(context, x + 9, middle, open ? 90.f : 0.f, 10, palette.text);
            Words(context, block.title, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(x + 26, middle - 11, right - 15, middle + 11), palette.text);
        }, flip);
        cy += 42;
    }
    if (open) cy = Column(block.children, left, right, cy);
    return cy;
}

float BlockPainter::InputRow(const Block& block, float left, float right, float y) {
    float x = left + 15, end = right - 15;
    float chip = ChipWidth(block.title);
    D2D1_RECT_F box = D2D1::RectF(x, y, end - chip - 8, y + 33);
    const Block* self = &block;
    ViewState* view = &state;
    std::wstring value = context && block.text ? block.text() : std::wstring();
    Input(box, self, value, block.masked, L"", Rgb(0xF4F8F5), Rgb(0x19221E), [self](const std::wstring& text) {
        if (self->submit) self->submit(text);
    });
    Chip(D2D1::RectF(end - chip, y + .5f, end, y + 32.5f), {self, 2}, block.title, false, [self, view] {
        auto found = view->fields.find(self);
        if (found != view->fields.end() && self->submit) self->submit(found->second.box->Committed());
    });
    return y + 33 + std::max(4.f, block.bottom == 12 ? 12.f : 4.f);
}

float BlockPainter::Power(const Block& block, float left, float right, float y) {
    float x = left + 15, end = right - 15, words = end - 105 - 18 - x;
    float cy = y + 11;
    float title = Paragraph(context, block.title, 14, x, cy, words, palette.text);
    float help = Paragraph(context, block.detail, 13, x, cy + title + 3, words, palette.muted);
    float tall = std::max(33.f, title + 3 + help);
    float middle = y + 11 + tall / 2;
    D2D1_RECT_F box = D2D1::RectF(end - 105, middle - 17, end, middle + 17);
    const Block* self = &block;
    std::wstring value = context && block.get ? std::to_wstring(block.get()) : std::wstring();
    Input(box, self, value, false, L"", palette.card, palette.text, [self](const std::wstring& text) {
        int watts = 0;
        for (wchar_t c : text)
            if (c >= L'0' && c <= L'9') watts = std::min(9999, watts * 10 + (c - L'0'));
        if (self->set && self->get && self->get() != watts) self->set(watts);
    }, true);
    Stroke(context, box, 4, palette.stroke, 1);
    return y + 22 + tall;
}

float BlockPainter::Info(const Block& block, float left, float right, float y) {
    float x = left + 15, end = right - 15, cy = y + 11;
    float label = Paragraph(context, block.title, 14, x, cy, 120, palette.muted);
    float value = Paragraph(context, block.detail, 14, x + 120, cy, end - x - 120, palette.text);
    return cy + std::max(label, value) + 11;
}

float BlockPainter::Charge(const Block& block, float left, float right, float y) {
    float x = left + 15, end = right - 15, cy = y + 5;
    float middle = cy + 22;
    ChargePreview(context, x + 34, middle);
    const Block* self = &block;
    float width = ChipWidth(block.title);
    Chip(D2D1::RectF(end - width, cy, end, cy + 44), {self, 1}, block.title, false, [self] {
        ChargePreviewStart();
        if (self->set) self->set(0);
    });
    return cy + 44 + 12;
}

float BlockPainter::Wallpaper(const Block& block, float left, float right, float y) {
    float x = left + 15, end = right - 15, cy = y + 14;
    cy += Paragraph(context, block.title, 15, x, cy, end - x, palette.text, 0, Align::Leading, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    cy += 4;
    cy += Paragraph(context, block.detail, 13, x, cy, end - x, palette.muted) + 8;
    std::wstring both = context && block.text ? block.text() : std::wstring(L"|");
    size_t bar = both.find(L'|');
    std::wstring files[2] = {both.substr(0, bar), bar == std::wstring::npos ? L"" : both.substr(bar + 1)};
    float half = (end - x - 6) / 2;
    for (int i = 0; i < 2; ++i) {
        D2D1_RECT_F box = D2D1::RectF(x + i * (half + 6), cy, x + i * (half + 6) + half, cy + 96);
        Fill(context, box, 12, palette.accentLight);
        if (context && !files[i].empty()) Picture(context, files[i], box, 12);
    }
    cy += 106;
    const wchar_t* const labels[] = {L"바탕화면", L"잠금화면"};
    for (int i = 0; i < 2; ++i) {
        size_t slash = files[i].find_last_of(L"\\/");
        std::wstring name = files[i].empty() ? std::wstring(L"선택 안 함") : files[i].substr(slash == std::wstring::npos ? 0 : slash + 1);
        cy += Paragraph(context, std::wstring(labels[i]) + L" · " + name, 13, x, cy, end - x, palette.text);
    }
    cy += 10;
    float cx = x - 7;
    const Block* self = &block;
    for (int i = 0; i < int(block.options.size()); ++i) {
        float width = ChipWidth(block.options[size_t(i)]);
        if (cx + width > end + 7 && cx > x - 7) {
            cx = x - 7;
            cy += kChip + 6;
        }
        Chip(D2D1::RectF(cx, cy, cx + width, cy + kChip), {self, i + 1}, block.options[size_t(i)], false, [self, i] {
            if (self->set) self->set(i);
        });
        cx += width + 6;
    }
    return cy + kChip + 14;
}

}  // namespace otb::settings
