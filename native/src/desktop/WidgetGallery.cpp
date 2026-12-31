#include "desktop/WidgetGallery.h"
#include "gfx/GradientStops.h"
#include "desktop/WidgetCatalog.h"

#include <windowsx.h>

#include <algorithm>
#include <cwctype>

#include "ui/Draw.h"
#include "ui/Loc.h"
#include "ui/Material.h"
#include "ui/Readability.h"

namespace otb {

namespace {

constexpr float kWidth = 540, kHeight = 680, kMargin = 22, kRadius = 28, kKey = 128, kGap = 6;
constexpr float kColumn = (kWidth - kMargin * 2) / 3;
const D2D1_RECT_F kDone{kWidth - kMargin - 66, 22, kWidth - kMargin, 56};
const D2D1_RECT_F kScreenKey{kMargin, 74, kWidth - kMargin, 112};

bool Inside(const D2D1_RECT_F& box, float x, float y) { return x >= box.left && x < box.right && y >= box.top && y < box.bottom; }

std::wstring Lowered(std::wstring text) {
    for (auto& c : text) c = wchar_t(towlower(c));
    return text;
}

// The search box and the list's top move down when the monitor key shows.
D2D1_RECT_F SearchBox(bool monitors) {
    float top = monitors ? 124.f : 74.f;
    return D2D1::RectF(kMargin, top, kWidth - kMargin, top + 40);
}
float ChipTop(bool monitors) { return SearchBox(monitors).bottom + 10; }
D2D1_RECT_F List(bool monitors) { return D2D1::RectF(kMargin, ChipTop(monitors) + 40, kWidth - kMargin, kHeight - 62); }

void Round(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(colour, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

}  // namespace

WidgetGallery::WidgetGallery(std::vector<Choice> list) : choices(std::move(list)) {
    surface.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });
    search.changed = [this] {
        scroll = 0;
        Render();
    };
    search.redraw = [this] { Render(); };
}

void WidgetGallery::Open(std::vector<WidgetScreen> monitors, std::optional<POINT> at) {
    screens = std::move(monitors);
    anchor = at;
    screen = anchor && !screens.empty() ? WidgetScreenAt(screens, *anchor) : 0;
    status = L"";
    if (!surface.Visible()) {
        search.Clear();
        scroll = 0;
        hovered = -1;
        category = -1;
        tiles.clear();
        MONITORINFO info{sizeof(info)};
        HMONITOR monitor = MonitorFromPoint(anchor.value_or(POINT{0, 0}), MONITOR_DEFAULTTOPRIMARY);
        GetMonitorInfoW(monitor, &info);
        surface.UseMonitorDpi(monitor);
        float scale = surface.Scale();
        float height = std::min(kHeight, (info.rcWork.bottom - info.rcWork.top) / scale);
        int width = int(kWidth * scale + .5f), tall = int(height * scale + .5f);
        surface.Place((info.rcWork.left + info.rcWork.right - width) / 2, (info.rcWork.top + info.rcWork.bottom - tall) / 2, width, tall);
        surface.SetInputArea(D2D1::RectF(0, 0, kWidth, kHeight));
        surface.SetGlassShape(D2D1::RectF(0, 0, kWidth, kHeight), kRadius);
    }
    Render();
    surface.Show();
    SetForegroundWindow(surface.Handle());
}

void WidgetGallery::Hide() {
    search.Focus(surface.Handle(), false);
    surface.Hide();
}

std::vector<int> WidgetGallery::Shown() const {
    std::vector<int> result;
    std::wstring query = Lowered(search.Shown());
    while (!query.empty() && query.back() == L' ') query.pop_back();
    while (!query.empty() && query.front() == L' ') query.erase(query.begin());
    for (size_t i = 0; i < choices.size(); ++i)
        if ((category < 0 || choices[i].category == category) && (query.empty() || Lowered(choices[i].title).find(query) != std::wstring::npos))
            result.push_back(int(i));
    return result;
}

std::vector<std::pair<D2D1_RECT_F, int>> WidgetGallery::Chips() const {
    std::vector<std::pair<D2D1_RECT_F, int>> chips;
    const auto& names = widgets::Categories();
    float top = ChipTop(screens.size() > 1), total = 0;
    std::vector<float> widths;
    for (int i = -1; i < int(names.size()); ++i) {
        widths.push_back(draw::TextWidth(i < 0 ? L"전체" : names[size_t(i)], 12, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 1);
        total += widths.back();
    }
    // The same padding in every chip, filling the row.
    float pad = std::max(6.f, (kWidth - kMargin * 2 - total - 6 * float(widths.size() - 1)) / float(widths.size())), x = kMargin;
    for (size_t i = 0; i < widths.size(); ++i) {
        chips.push_back({D2D1::RectF(x, top, x + widths[i] + pad, top + 30), int(i) - 1});
        x += widths[i] + pad + 6;
    }
    return chips;
}

std::vector<WidgetGallery::Item> WidgetGallery::Layout(const D2D1_RECT_F& list) const {
    std::vector<Item> items;
    float y = list.top;
    int column = 0, last = -1;
    bool headings = category < 0 && search.Shown().empty();
    for (int index : Shown()) {
        const Choice& choice = choices[size_t(index)];
        if (headings && choice.category != last) {
            if (column) y += kKey + kGap;
            column = 0;
            items.push_back({D2D1::RectF(list.left, y, list.right, y + 30), -1, choice.category});
            y += 30;
            last = choice.category;
        }
        float x = list.left + float(column) * kColumn;
        items.push_back({D2D1::RectF(x + 3, y + 3, x + kColumn - 3, y + 3 + kKey), index, choice.category});
        if (++column == 3) {
            column = 0;
            y += kKey + kGap;
        }
    }
    return items;
}

void WidgetGallery::Tile(ID2D1DeviceContext* context, int index, const D2D1_RECT_F& key) {
    const Choice& choice = choices[size_t(index)];
    if (tiles.size() != choices.size()) tiles.resize(choices.size());
    WidgetTile& tile = tiles[size_t(index)];
    tile.family = choice.family;
    tile.columns = choice.span[0] - L'0';
    tile.rows = choice.span[2] - L'0';
    tile.preview = true;
    tile.squircle = squircle;
    // Viewbox: 66 high, at most 136 wide, 10 under the key's top.
    float fit = std::min(66.f / tile.Height(), std::min(136.f, key.right - key.left - 12) / tile.Width());
    float w = tile.Width() * fit, h = tile.Height() * fit;
    float x = (key.left + key.right - w) / 2, y = key.top + 12 + (66 - h) / 2;
    float radius = (tile.Pill() ? std::min(tile.Width(), tile.Height()) / 2 : 28.f) * fit;
    D2D1_RECT_F card = D2D1::RectF(x, y, x + w, y + h);
    const widgets::Kind* kind = coloured ? widgets::Find(choice.family) : nullptr;
    Com<ID2D1LinearGradientBrush> own;
    if (kind) {
        D2D1_GRADIENT_STOP stops[] = {{0.f, widgets::Rgb(kind->top)}, {1.f, widgets::Rgb(kind->bottom)}};
        Com<ID2D1GradientStopCollection> collection;
        if ((collection = gradient::Stops(context, stops, 2)))
            context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y), D2D1::Point2F(x + w, y + h)), collection.Get(), own.Put());
    }
    if (own) context->FillRoundedRectangle(D2D1::RoundedRect(card, radius, radius), own.Get());
    else Round(context, card, radius, scheme.surface);
    D2D1_MATRIX_3X2_F before;
    context->GetTransform(&before);
    context->SetTransform(D2D1::Matrix3x2F::Scale(fit, fit) * D2D1::Matrix3x2F::Translation(x, y) * before);
    SYSTEMTIME now;
    GetLocalTime(&now);
    tile.Draw(context, own ? TileScheme::Coloured() : scheme, now);
    context->SetTransform(before);
    draw::Label(context, choice.title, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(key.left + 4, key.top + 85, key.right - 4, key.bottom - 4),
                material::Text(), true);
}

void WidgetGallery::DrawGalleryCard(bool& monitors, ID2D1DeviceContext*& context) {
    draw::Label(context, loc::T(L"바탕화면 위젯"), 23, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(kMargin, 22, kDone.left - 8, 56),
                material::Text(), false);
    Round(context, kDone, 17, material::Wash(.14f));
    draw::Label(context, loc::T(L"완료"), 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, kDone, material::Text(), false);
    if (monitors) {
        Round(context, kScreenKey, 19, material::Wash(.10f));
        std::wstring label = loc::T(L"디스플레이") + L" " + std::to_wstring(screen + 1) + (screen == 0 ? L" · " + loc::T(L"기본") : L"") + (anchor ? L"" : L"  ›");
        draw::Label(context, label, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(kScreenKey.left + 16, kScreenKey.top, kScreenKey.right - 12, kScreenKey.bottom),
                    material::Text(), false);
    }
    D2D1_RECT_F box = SearchBox(monitors);
    Round(context, box, 20, material::Wash(.12f));
    search.Draw(context, D2D1::RectF(box.left + 16, box.top + 10, box.right - 14, box.bottom - 10), 14, material::Text(), loc::T(L"위젯 검색"), material::Muted());
    for (const auto& [chip, which] : Chips()) {
        bool on = which == category;
        Round(context, chip, 15, on ? material::OnFace() : material::Wash(.10f));
        draw::Label(context, which < 0 ? loc::T(L"전체") : loc::T(widgets::Categories()[size_t(which)]), 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, chip,
                    on ? material::OnInk() : material::Text(), false);
    }
    D2D1_RECT_F list = List(monitors);
    std::vector<Item> items = Layout(list);
    float extent = items.empty() ? 0 : items.back().box.bottom - list.top + kGap;
    scroll = std::clamp(scroll, 0.f, std::max(0.f, extent - (list.bottom - list.top)));
    context->PushAxisAlignedClip(list, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (const Item& item : items) {
        D2D1_RECT_F key = D2D1::RectF(item.box.left, item.box.top - scroll, item.box.right, item.box.bottom - scroll);
        if (key.bottom < list.top || key.top > list.bottom) continue;
        if (item.choice < 0) {
            draw::Label(context, widgets::Categories()[size_t(item.category)], 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                        D2D1::RectF(key.left + 8, key.top, key.right, key.bottom), material::Muted(), false);
            continue;
        }
        Round(context, key, 22, material::Wash(item.choice == hovered ? .16f : .07f));
        Tile(context, item.choice, key);
    }
    context->PopAxisAlignedClip();
}

void WidgetGallery::Render() {
    bool monitors = screens.size() > 1;
    D2D1_RECT_F all = D2D1::RectF(0, 0, kWidth, kHeight);
    int legibility = readability::At(surface.Handle(), surface.Scale());
    surface.DrawPlate([&](ID2D1DeviceContext* context) { material::GlassPlate(context, all, kRadius, true, legibility); });
    surface.Draw([&](ID2D1DeviceContext* context) {
        DrawGalleryCard(monitors, context);
        draw::Label(context, status, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(kMargin, kHeight - 54, kWidth - kMargin, kHeight - 36),
                    material::Text(), false);
        draw::Label(context, L"위젯을 끌면 옮기고, 빈 곳에서 끌면 여러 개를 고릅니다. 우클릭하면 크기·색을 바꿉니다.", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                    D2D1::RectF(kMargin, kHeight - 34, kWidth - kMargin, kHeight - 14), material::Muted(), false);
    });
}

bool WidgetGallery::FindGalleryItem(float& x, float& y, bool& monitors, auto& at) {
    if (Inside(kDone, x, y)) {
        Hide();
        return true;
    }
    for (const auto& [chip, which] : Chips())
        if (Inside(chip, x, y)) {
            category = which;
            scroll = 0;
            Render();
            return true;
        }
    // Opened from the desktop, the monitor is the one under the menu (C#).
    if (monitors && !anchor && Inside(kScreenKey, x, y)) {
        screen = (screen + 1) % int(screens.size());
    } else {
        int index = at(x, y);
        if (index >= 0 && add) status = add(choices[size_t(index)].family, choices[size_t(index)].span, screen, anchor);
    }
    Render();
    return true;
}

bool WidgetGallery::TrackGallerySelection(float& x, float& y, auto& at) {
    if (!tracking) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
        TrackMouseEvent(&track);
        tracking = true;
    }
    int index = at(x, y);
    if (index != hovered) {
        hovered = index;
        Render();
    }
    return true;
}

bool WidgetGallery::HandleGalleryPointer(UINT& message, WPARAM& wParam, float& x, float& y, bool& monitors, auto& at) {
    switch (message) {
    case WM_LBUTTONDOWN:
        SetFocus(surface.Handle());
        search.Focus(surface.Handle(), Inside(SearchBox(monitors), x, y));
        Render();
        return true;
    case WM_LBUTTONUP: {
        return FindGalleryItem(x, y, monitors, at);
    }
    case WM_MOUSEMOVE: {
        return TrackGallerySelection(x, y, at);
    }
    case WM_MOUSELEAVE:
        tracking = false;
        hovered = -1;
        Render();
        return true;
    case WM_MOUSEWHEEL:
        scroll -= GET_WHEEL_DELTA_WPARAM(wParam) / 120.f * 80;
        Render();
        return true;
    case WM_KEYDOWN:
        if (wParam != VK_ESCAPE) return false;
        Hide();
        return true;
    case WM_TIMER:
        Render();
        return true;
    case WM_CLOSE:
        Hide();
        return true;
    default:
        return false;
    }
}

bool WidgetGallery::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (search.Focused() && search.Message(surface.Handle(), message, w, l, result)) {
        Render();
        return true;
    }
    float scale = surface.Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    bool monitors = screens.size() > 1;
    D2D1_RECT_F list = List(monitors);
    // The widget key under (x, y), as an index into `choices`.
    auto at = [&](float px, float py) {
        if (!Inside(list, px, py)) return -1;
        for (const Item& item : Layout(list))
            if (item.choice >= 0 && Inside(item.box, px, py + scroll)) return item.choice;
        return -1;
    };
    return HandleGalleryPointer(message, w, x, y, monitors, at);
}

}  // namespace otb
