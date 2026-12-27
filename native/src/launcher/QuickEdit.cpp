// Quick settings' "배치 편집" (C# QuickGridSurface.SetEditing / QuickWidgetBoard / QuickWidgetFrame /
// QuickWidgetPicker): every widget gets an outline, a "−" that hides it and a curve at its corner that resizes it;
// dragging moves it, snapping to the four columns and pushing the others down. The group's "편집" reorders its toggles
// or drags one out; "항목 추가" lists what is hidden; "배치 초기화" puts the defaults back. Escape cancels a drag, then
// leaves editing. Changes are written to the C# files when a drag ends or a key is pressed.
#include <algorithm>
#include <cmath>

#include "launcher/QuickPanel.h"
#include "launcher/QuickToggles.h"
#include "gfx/FrameClock.h"
#include "ui/Draw.h"
#include "ui/GlassMenu.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

using draw::Label;
using draw::TextWidth;

namespace {

constexpr float kLeft = 18, kRight = 18, kHintHeight = 66;
constexpr UINT_PTR kScrollTimer = 83, kBlinkTimer = 84;

D2D1_COLOR_F Argb(int a, int r, int g, int b) { return D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }

bool Inside(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

D2D1_RECT_F RemoveRect(const D2D1_RECT_F& frame) { return D2D1::RectF(frame.left, frame.top, frame.left + 23, frame.top + 23); }
D2D1_RECT_F GripRect(const D2D1_RECT_F& frame) { return D2D1::RectF(frame.right - 32, frame.bottom - 32, frame.right, frame.bottom); }
D2D1_RECT_F ContentsRect(const D2D1_RECT_F& frame) {
    float x = (frame.left + frame.right) / 2, y = (frame.top + frame.bottom) / 2;
    return D2D1::RectF(x - 27, y - 14, x + 27, y + 14);
}

void Fill(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush.Get());
}

// QuickWidgetBoard.Snap: a size changes once the pointer is .6 of a cell past it.
int Snap(float requested, int previous, int maximum) {
    while (previous < maximum && requested >= previous + .6f) ++previous;
    while (previous > 1 && requested <= previous - .6f) --previous;
    return std::clamp(previous, 1, maximum);
}

}  // namespace

std::wstring QuickPanel::TitleOf(const std::wstring& key) const {
    if (const toggles::Spec* spec = toggles::Find(key)) return spec->title;
    if (key == L"brightness") return L"밝기";
    if (key == L"volume") return L"음량";
    if (key == L"media") return L"미디어 플레이어";
    return L"기능 토글";
}

// For screen readers: the round buttons and sliders show no words of their own.
std::wstring QuickPanel::SpotName(int id) const {
    if (id == kBrightness) return loc::T(L"밝기") + L" " + std::to_wstring(std::max(0, light)) + L"%";
    if (id == kVolume) return loc::T(L"음량") + L" " + std::to_wstring(volume) + L"%";
    if (id >= kToggles && id - kToggles < int(members.size())) return loc::T(TitleOf(members[size_t(id - kToggles)]));
    if (id >= kTiles && id < kToggles) {
        const auto shown = Presented();
        const size_t index = size_t(id >= kCircles ? id - kCircles : id - kTiles);
        if (index >= shown.size() || (id < kCircles && shown[index].columns * shown[index].rows > 1)) return {};
        return loc::T(TitleOf(shown[index].key));
    }
    return {};
}

std::optional<bool> QuickPanel::Switched(int id) const {
    std::wstring key;
    if (id >= kToggles && id - kToggles < int(members.size())) {
        key = members[size_t(id - kToggles)];
    } else if (id >= kTiles && id < kToggles) {
        const auto shown = Presented();
        const size_t index = size_t(id >= kCircles ? id - kCircles : id - kTiles);
        if (index < shown.size() && (id >= kCircles || shown[index].columns * shown[index].rows == 1)) key = shown[index].key;
    }
    if (key.empty() || !toggles::Find(key)) return std::nullopt;
    return On(key);
}

void QuickPanel::SetEditing(bool value) {
    if (!drag.key.empty()) EndDrag(true);
    if (contents) SetContents(false);
    if (value) expanded = false;
    editing = value;
    OpenPicker(false);
    ResetPresses();
    StartEditorMotion();
    ResizeReference();
}

void QuickPanel::SetContents(bool value) {
    if (!drag.key.empty()) EndDrag(true);
    contents = value && editing;
    expanded = contents;
    groupScroll = 0;
    ResetPresses();
    StartEditorMotion();
    ResizeReference();
}

void QuickPanel::OpenPicker(bool value) {
    if (picking == value) return;
    picking = value;
    pickScroll = 0;
    HWND window = surface.Handle();
    search.Clear();
    search.Focus(window, value);
    if (value) SetTimer(window, kBlinkTimer, TextField::BlinkMilliseconds(), nullptr);
    else KillTimer(window, kBlinkTimer);
    ResetPresses();
    StartEditorMotion();
    ResizeReference();
}

void QuickPanel::ProbeEdit(int stage) {
    probing = true;
    SetEditing(true);
    if (stage == 2) SetContents(true);
    if (stage == 3) OpenPicker(true);
    Render();
}

void QuickPanel::DrawEditHint(ID2D1DeviceContext* context, float top) {
    Label(context, L"메뉴 드래그 · 모서리로 크기 조절 · 기능 토글 안의 편집", 10.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
          D2D1::RectF(kLeft + 3, top + 2, width - kRight, top + 18), material::Muted(), false, true);
    float x = kLeft + 3;
    const std::pair<int, const wchar_t*> tools[] = {{kAddItem, L"항목 추가"}, {kResetBoard, L"배치 초기화"}};
    for (const auto& [id, name] : tools) {
        float w = TextWidth(name, 12, DWRITE_FONT_WEIGHT_NORMAL) + 24;
        D2D1_RECT_F key = D2D1::RectF(x, top + 24, x + w, top + 54);
        Press(context, id, key, [&] {
            material::Card(context, key, 15);
            Label(context, name, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, key, material::Text(), false);
        });
        x += w + 6;
    }
}

void QuickPanel::DrawEditFrame(ID2D1DeviceContext* context, const QuickSlot& slot, int index, const D2D1_RECT_F& rect) {
    float w = rect.right - rect.left, h = rect.bottom - rect.top;
    float corner = slot.columns == 1 || slot.rows == 1 ? std::min(w, h) / 2 : std::min(32.f, std::min(w, h) / 2);
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Argb(0x88, 255, 255, 255), brush.Put());
    context->DrawRoundedRectangle(D2D1::RoundedRect(draw::Inset(rect, 1, 1), std::max(0.f, corner - 1), std::max(0.f, corner - 1)), brush.Get(), 2);
    // QuickResizeGrip: "M 7,28 C 17,26 26,17 28,7" in its 32 box, 3 wide with round ends.
    D2D1_RECT_F grip = GripRect(rect);
    Com<ID2D1PathGeometry> curve;
    Com<ID2D1GeometrySink> sink;
    Com<ID2D1StrokeStyle> round;
    auto factory = Graphics::Instance().D2DFactory();
    factory->CreatePathGeometry(curve.Put());
    factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND), nullptr, 0, round.Put());
    if (curve && SUCCEEDED(curve->Open(sink.Put()))) {
        sink->BeginFigure(D2D1::Point2F(grip.left + 7, grip.top + 28), D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(grip.left + 17, grip.top + 26), D2D1::Point2F(grip.left + 26, grip.top + 17),
                                            D2D1::Point2F(grip.left + 28, grip.top + 7)));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->Close();
        brush->SetColor(Argb(0xFF, 0xF4, 0xF8, 0xF5));
        context->DrawGeometry(curve.Get(), brush.Get(), 3, round.Get());
    }
    D2D1_RECT_F remove = RemoveRect(rect);
    auto minus = [&] {
        Fill(context, remove, 11.5f, Argb(0xFF, 0xF4, 0xF8, 0xF5));
        Label(context, L"−", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, remove, Argb(0xFF, 0xF6, 0x6C, 0x77), false);
    };
    // While the group's contents are edited the other widgets take nothing.
    if (contents) minus();
    else Press(context, kRemove + index, remove, minus);
    if (slot.key == L"toggles" && !contents) {
        D2D1_RECT_F edit = ContentsRect(rect);
        Press(context, kContentEdit, edit, [&] {
            Fill(context, edit, 14, Argb(0xC7, 0x2D, 0x35, 0x3A));
            Label(context, L"편집", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, edit, Argb(0xFF, 0xF4, 0xF8, 0xF5), false);
        });
    }
}

void QuickPanel::DrawPickItem(ID2D1DeviceContext* context, size_t i, float itemTop, float y, float left, float right, const D2D1_COLOR_F& ink) {
    const auto item = D2D1::RectF(left, itemTop, right, itemTop + 60);
    const std::wstring& key = pickable[i];
    std::wstring title = TitleOf(key);
    const toggles::Spec* spec = toggles::Find(key);
    const char* glyph = spec ? spec->icon : key == L"brightness" ? "brightness" : key == L"volume" ? "volume" : key == L"media" ? "play" : "apps";
    D2D1_RECT_F hit = item;
    hit.top = std::max(hit.top, y);
    hit.bottom = std::min(hit.bottom, y + pickView);
    auto body = [&] {
        material::Card(context, item, 22);
        glyphs::Draw(context, glyph, ink, D2D1::Point2F(left + 29, itemTop + 30), 22);
        Label(context, title, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
              D2D1::RectF(left + 54, itemTop + 7, right - 90, itemTop + 31), ink, false);
        if (const auto* slot = board.Find(key)) {
            const auto size = order.Contains(key) ? L"1 × 1" :
                std::to_wstring(slot->columns) + L" × " + std::to_wstring(slot->rows);
            Label(context, size, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(left + 54, itemTop + 30, right - 90, itemTop + 51), material::Muted(), false);
        }
        auto button = D2D1::RectF(right - 80, itemTop + 13, right - 12, itemTop + 47);
        Fill(context, button, 17, material::OnFace());
        Label(context, L"추가", 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, button, material::OnInk(), false);
    };
    if (hit.bottom > hit.top) Press(context, kPick + int(i), hit, body);
    else body();
}

void QuickPanel::DrawPickerSearch(ID2D1DeviceContext*& context, bool& any, float& left, float& top) {
    const float right = width - left;
    const auto ink = material::Text();
    Press(context, kPickClose, D2D1::RectF(left - 6, top, left + 36, top + 42), [&] {
        glyphs::Draw(context, "back", ink, D2D1::Point2F(left + 14, top + 21), 20);
    });
    Label(context, L"항목 추가", 20, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
          D2D1::RectF(left + 42, top, right, top + 42), ink, false);
    searchBox = D2D1::RectF(left, top + 52, right, top + 96);
    material::Card(context, searchBox, 22);
    glyphs::Draw(context, "search", material::Muted(), D2D1::Point2F(left + 23, top + 74), 18);
    search.Draw(context, D2D1::RectF(left + 42, top + 62, right - 16, top + 86), 14, ink, L"항목 검색", material::Muted());
    const float y = top + 110;
    if (pickable.empty()) {
        Label(context, any ? L"검색 결과가 없습니다" : L"추가할 수 있는 항목이 없습니다", 13, DWRITE_FONT_WEIGHT_NORMAL,
              Align::Center, D2D1::RectF(left, y, right, y + pickView), material::Muted(), true);
        return;
    }
    context->PushAxisAlignedClip(D2D1::RectF(left, y, right, y + pickView), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (size_t i = 0; i < pickable.size(); ++i) {
        const float itemTop = y + i * 68.f - pickScroll;
        if (itemTop + 60 < y || itemTop > y + pickView) continue;
        DrawPickItem(context, i, itemTop, y, left, right, ink);
    }
    context->PopAxisAlignedClip();
}

void QuickPanel::DrawPicker(ID2D1DeviceContext* context) {
    std::wstring query = search.Shown();
    while (!query.empty() && query.back() == L' ') query.pop_back();
    while (!query.empty() && query.front() == L' ') query.erase(query.begin());
    pickable.clear();
    bool any = false;
    for (const auto& slot : board.Items()) {
        if (!slot.hidden) continue;
        any = true;
        std::wstring title = TitleOf(slot.key);
        if (query.empty() || FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | LINGUISTIC_IGNORECASE, title.c_str(), -1, query.c_str(), -1, nullptr, nullptr,
                                             nullptr, 0) >= 0)
            pickable.push_back(slot.key);
    }
    float left = 18, top = 14;
    pickRows = pickable.size() * 68.f;
    pickView = std::max(1.f, height - top - 126);
    pickScroll = std::clamp(pickScroll, 0.f, std::max(0.f, pickRows - pickView));
    pickBox = D2D1::RectF(0, 0, width, height);
    return DrawPickerSearch(context, any, left, top);
}

bool QuickPanel::HandleToggleDrag(float& x, float& y) {
    Drag next;
    if (contents) {
        for (const auto& [key, rect] : memberRects)
            if (Inside(rect, x, y)) {
                next.key = key;
                next.member = true;
            }
    } else {
        for (const auto& slot : Presented()) {
            auto found = frames.find(slot.key);
            if (found == frames.end()) continue;
            D2D1_RECT_F rect = found->second.now;
            rect.top += boardTop - scroll;
            rect.bottom += boardTop - scroll;
            if (!Inside(rect, x, y)) continue;
            // The "−" and the group's "편집" are buttons.
            if (Inside(RemoveRect(rect), x, y) || (slot.key == L"toggles" && Inside(ContentsRect(rect), x, y))) return false;
            const QuickSlot* saved = board.Find(slot.key);
            if (!saved) return false;
            next.key = slot.key;
            next.sizing = Inside(GripRect(rect), x, y);
            next.original = *saved;
            next.before = board.Items();
        }
    }
    if (next.key.empty()) return false;
    next.origin = D2D1::Point2F(x, y + scroll);
    next.at = D2D1::Point2F(x, y);
    drag = next;
    SetCapture(surface.Handle());
    if (!drag.member) SetTimer(surface.Handle(), kScrollTimer, 35, nullptr);
    Render();
    return true;
}

bool QuickPanel::EditPointer(UINT message, float x, float y) {
    if (picking) {
        if (message == WM_LBUTTONDOWN && !Inside(pickBox, x, y)) {
            OpenPicker(false);
            Render();
            return true;
        }
        return false;
    }
    if (!drag.key.empty()) {
        if (message == WM_MOUSEMOVE) {
            DragTo(x, y);
            Render();
            return true;
        }
        if (message == WM_LBUTTONUP) {
            DragTo(x, y);
            EndDrag(false);
            Render();
            return true;
        }
        return true;
    }
    if (message != WM_LBUTTONDOWN || y < boardTop || y >= boardBottom) return false;
    return HandleToggleDrag(x, y);
}

void QuickPanel::DragTo(float x, float y) {
    if (drag.key.empty()) return;
    drag.at = D2D1::Point2F(x, y);
    float dx = x - drag.origin.x, dy = y + scroll - drag.origin.y;
    if (std::abs(dx) > 4 || std::abs(dy) > 4) drag.moved = true;
    if (drag.member) return;
    const QuickSlot* current = board.Find(drag.key);
    if (!current) return;
    QuickSlot previous = *current;
    const QuickSlot& original = drag.original;
    int w = original.columns, h = original.rows, column = original.x, row = original.y;
    bool upright = false;
    if (drag.sizing) {
        w = Snap(original.columns + dx / step, previous.columns, 4);
        h = Snap(original.rows + dy / rowStep, previous.rows, 5);
        if (drag.key == L"media") {
            w = std::max(2, w);
            h = std::max(2, h);
        }
        if (QuickLayout::Slider(drag.key)) {
            upright = (w == 1 && h > 1) || (h > 1 && std::abs(dy / rowStep) > std::abs(dx / step));
            if (upright) w = 1;
            else h = 1;
        }
        column = std::min(column, 4 - w);
    } else {
        column = std::clamp(column + int(std::lround(dx / step)), 0, 4 - w);
        row = std::clamp(row + int(std::lround(dy / rowStep)), 0, QuickLayout::kMaximumRow);
    }
    if (previous.x == column && previous.y == row && previous.columns == w && previous.rows == h) return;
    board.Restore(drag.before);
    if (drag.sizing) board.Resize(drag.key, w, h, upright);
    else board.Move(drag.key, column, row);
}

void QuickPanel::EndDrag(bool cancelled) {
    if (drag.key.empty()) return;
    Drag done = drag;
    drag = Drag{};
    KillTimer(surface.Handle(), kScrollTimer);
    if (GetCapture() == surface.Handle()) ReleaseCapture();
    if (!done.member) {
        if (cancelled) board.Restore(done.before);
        else if (done.moved) board.Save();
        ResizeReference();
        return;
    }
    if (cancelled || !done.moved) return;
    auto found = frames.find(L"toggles");
    if (found == frames.end()) return;
    D2D1_RECT_F group = found->second.now;
    group.top += boardTop - scroll;
    group.bottom += boardTop - scroll;
    if (!Inside(group, done.at.x, done.at.y)) {
        // Dropped on the board: out of the group, to that cell.
        if (done.at.y >= boardTop && done.at.y < boardBottom) ExtractMember(done.key, &done.at);
        return;
    }
    for (const auto& [key, rect] : memberRects) {
        if (key == done.key || !Inside(rect, done.at.x, done.at.y)) continue;
        order.Move(done.key, key, done.at.x > (rect.left + rect.right) / 2);
        members = order.Members();
        return;
    }
}

void QuickPanel::ExtractMember(const std::wstring& key, const D2D1_POINT_2F* at) {
    if (!order.Extract(key)) return;
    members = order.Members();
    const QuickSlot* slot = board.Find(key);
    bool wasHidden = !slot || slot->hidden;
    if (contents) SetContents(false);
    board.SetHidden(key, false);
    if (wasHidden) {
        board.Resize(key, 1, 1, false);
        board.PlaceFirst(key);
    }
    if (at)
        board.Move(key, int(std::max(0.f, std::floor((at->x - kLeft) / step))), int(std::max(0.f, std::floor((at->y - boardTop + scroll) / rowStep))));
    board.Save();
    ResizeReference();
}

void QuickPanel::Regroup(const std::wstring& key) {
    if (!order.Contains(key) && !order.Regroup(key)) return;
    members = order.Members();
    if (contents) SetContents(false);
    board.SetHidden(key, true);
    board.SetHidden(L"toggles", false);
    board.Save();
    ResizeReference();
}

bool QuickPanel::Back() {
    if (picking) {
        OpenPicker(false);
        ResizeReference();
    }
    else if (!drag.key.empty()) EndDrag(true);
    else if (editing) SetEditing(false);
    else return false;
    Render();
    return true;
}

void QuickPanel::Leaving() {
    if (!drag.key.empty()) EndDrag(true);
    OpenPicker(false);
    FrameClock::Instance().Stop(&editorMotion);
    FrameClock::Instance().Stop(&heightMotion);
    heightMotion.duration = heightMotion.elapsed = 0;
    editorMotion = Tween{};
}

}  // namespace otb
