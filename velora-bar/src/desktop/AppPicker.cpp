#include "desktop/AppPicker.h"

#include <windowsx.h>

#include <algorithm>

#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/Material.h"
#include "ui/Readability.h"

namespace otb {

namespace {

constexpr float kWidth = 400, kHeight = 560, kMargin = 20, kRadius = 28, kRow = 48;
const D2D1_RECT_F kClose{kWidth - kMargin - 66, 20, kWidth - kMargin, 54};
const D2D1_RECT_F kBox{kMargin, 70, kWidth - kMargin, 110};
const D2D1_RECT_F kList{kMargin, 122, kWidth - kMargin, kHeight - 18};

bool Inside(const D2D1_RECT_F& box, float x, float y) { return x >= box.left && x < box.right && y >= box.top && y < box.bottom; }

void Round(ID2D1DeviceContext* context, const D2D1_RECT_F& box, float radius, D2D1_COLOR_F colour) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(colour, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
}

}  // namespace

AppPicker::AppPicker() {
    surface.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });
    search.changed = [this] {
        scroll = 0;
        Render();
    };
    search.redraw = [this] { Render(); };
}

void AppPicker::Open() {
    apps = LoadCatalog();
    std::stable_sort(apps.begin(), apps.end(), [](const CatalogApp& a, const CatalogApp& b) {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, a.name.c_str(), -1, b.name.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
    });
    search.Clear();
    scroll = 0;
    hovered = -1;
    POINT cursor;
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    surface.UseMonitorDpi(monitor);
    float scale = surface.Scale();
    int width = int(kWidth * scale + .5f), tall = std::min<int>(int(kHeight * scale + .5f), info.rcWork.bottom - info.rcWork.top);
    surface.Place((info.rcWork.left + info.rcWork.right - width) / 2, (info.rcWork.top + info.rcWork.bottom - tall) / 2, width, tall);
    surface.SetInputArea(D2D1::RectF(0, 0, kWidth, kHeight));
    surface.SetGlassShape(D2D1::RectF(0, 0, kWidth, kHeight), kRadius);
    Render();
    surface.Show();
    SetForegroundWindow(surface.Handle());
    SetFocus(surface.Handle());
    search.Focus(surface.Handle(), true);
    Render();
}

void AppPicker::Hide() {
    if (!surface.Visible()) return;
    search.Focus(surface.Handle(), false);
    surface.Hide();
}

std::vector<const CatalogApp*> AppPicker::Shown() const {
    std::wstring query = search.Shown();
    if (query.find_first_not_of(L' ') != std::wstring::npos) return MatchApps(apps, query);
    std::vector<const CatalogApp*> all;
    for (const auto& app : apps) all.push_back(&app);
    return all;
}

// The row under (x, y), as an index into Shown().
int AppPicker::At(float x, float y) const {
    if (!Inside(kList, x, y)) return -1;
    int row = int((y - kList.top + scroll) / kRow);
    return row >= 0 && size_t(row) < Shown().size() ? row : -1;
}

void AppPicker::Render() {
    D2D1_RECT_F all = D2D1::RectF(0, 0, kWidth, kHeight);
    int legibility = readability::At(surface.Handle(), surface.Scale());
    surface.DrawPlate([&](ID2D1DeviceContext* context) { material::GlassPlate(context, all, kRadius, true, legibility); });
    int pixels = int(32 * surface.Scale() + .5f);
    surface.Draw([&](ID2D1DeviceContext* context) {
        draw::Label(context, L"열 앱 고르기", 21, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(kMargin, 20, kClose.left - 8, 54),
                    material::Text(), false);
        Round(context, kClose, 17, material::Wash(.14f));
        draw::Label(context, L"닫기", 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, kClose, material::Text(), false);
        Round(context, kBox, 20, material::Wash(.12f));
        search.Draw(context, D2D1::RectF(kBox.left + 16, kBox.top + 10, kBox.right - 14, kBox.bottom - 10), 14, material::Text(), L"앱 검색", material::Muted());
        std::vector<const CatalogApp*> shown = Shown();
        scroll = std::clamp(scroll, 0.f, std::max(0.f, float(shown.size()) * kRow - (kList.bottom - kList.top)));
        context->PushAxisAlignedClip(kList, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        for (size_t i = 0; i < shown.size(); ++i) {
            float top = kList.top + float(i) * kRow - scroll;
            if (top + kRow < kList.top || top > kList.bottom) continue;
            if (int(i) == hovered) Round(context, D2D1::RectF(kList.left, top + 2, kList.right, top + kRow - 2), 16, material::Wash(.14f));
            if (ID2D1Bitmap* icon = Icons::Get(context, shown[i]->Source(), pixels, shown[i]->appId))
                context->DrawBitmap(icon, D2D1::RectF(kList.left + 8, top + 8, kList.left + 40, top + 40));
            draw::Label(context, shown[i]->name, 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(kList.left + 52, top, kList.right - 8, top + kRow),
                        material::Text(), false);
        }
        context->PopAxisAlignedClip();
    });
}

bool AppPicker::SelectPickerRow(float& x, float& y) {
    if (Inside(kClose, x, y)) {
        Hide();
        return true;
    }
    int row = At(x, y);
    if (row >= 0) {
        std::wstring appId = Shown()[size_t(row)]->appId;
        Hide();
        if (chosen) chosen(appId);
    }
    return true;
}

bool AppPicker::TrackPickerRow(float& x, float& y) {
    if (!tracking) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
        TrackMouseEvent(&track);
        tracking = true;
    }
    int row = At(x, y);
    if (row != hovered) {
        hovered = row;
        Render();
    }
    return true;
}

bool AppPicker::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message == WM_KEYDOWN && w == VK_ESCAPE && !search.Composing()) {
        Hide();
        return true;
    }
    if (search.Focused() && search.Message(surface.Handle(), message, w, l, result)) {
        Render();
        return true;
    }
    float scale = surface.Scale(), x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    switch (message) {
    case WM_LBUTTONUP: {
        return SelectPickerRow(x, y);
    }
    case WM_MOUSEMOVE: {
        return TrackPickerRow(x, y);
    }
    case WM_MOUSELEAVE:
        tracking = false;
        hovered = -1;
        Render();
        return true;
    case WM_MOUSEWHEEL:
        scroll -= GET_WHEEL_DELTA_WPARAM(w) / 120.f * kRow * 2;
        Render();
        return true;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) Hide();
        return false;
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

}  // namespace otb
