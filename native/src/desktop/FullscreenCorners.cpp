#include "desktop/FullscreenCorners.h"
#include "gfx/Colours.h"
#include <windowsx.h>
#include <algorithm>
#include <set>
#include "core/Json.h"
#include "search/SearchData.h"
#include "shell/DataStore.h"
#include "shell/Icons.h"
#include "shell/Pins.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"

namespace otb {
namespace {
constexpr UINT_PTR kCaret = 303;
constexpr int kLeft = 1, kRight = 2, kClose = 3, kClear = 4, kSearch = 5, kBackdrop = 6, kApp = 100;
bool Inside(D2D1_RECT_F r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
void Round(ID2D1DeviceContext* c, D2D1_RECT_F r, float radius, D2D1_COLOR_F color) {
    Com<ID2D1SolidColorBrush> brush;
    c->CreateSolidColorBrush(color, brush.Put());
    if (brush)
        c->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush.Get());
}
std::wstring Lower(std::wstring s) {
    CharLowerBuffW(s.data(), DWORD(s.size()));
    return s;
}
}  // namespace

void FullscreenCorners::Load(HWND window) {
    host = window;
    Json settings = Json::ReadFile(LegacyDataFolder() + L"\\settings.json");
    leftKey = settings["FullscreenAppLeft"].String();
    rightKey = settings["FullscreenAppRight"].String();
    apps.clear();
    std::set<std::wstring> keys;
    std::function<void(const std::vector<StartTile>&)> flatten = [&](const auto& tiles) {
        for (const auto& tile : tiles) {
            if (tile.Folder())
                flatten(tile.children);
            else if (keys.insert(tile.key).second)
                apps.push_back(tile);
        }
    };
    flatten(LoadAppScreen());
    for (const auto& app : LoadCatalog())
        if (keys.insert(app.appId).second)
            apps.push_back({app.appId, app.name, app.appId, L"", L"", {}});
    std::sort(apps.begin(), apps.end(), [](const auto& a, const auto& b) { return Lower(a.name) < Lower(b.name); });
    search.redraw = [this] {
        if (redraw)
            redraw();
    };
    search.changed = [this] {
        scroll = 0;
        if (redraw)
            redraw();
    };
}

const StartTile* FullscreenCorners::Resolve(const std::wstring& key) const {
    for (const auto& app : apps)
        if (app.key == key)
            return &app;
    return nullptr;
}

void FullscreenCorners::Retire() {
    picking = false;
    pressed = -1;
    if (host) {
        search.Focus(host, false);
        KillTimer(host, kCaret);
    }
    spots.clear();
    shown.clear();
    apps.clear();
    host = nullptr;
}

void FullscreenCorners::DrawCornerApps(ID2D1DeviceContext*& context, float& x, float& y, float& wide, float& tall,
    D2D1_COLOR_F& ink) {
    D2D1_RECT_F list = D2D1::RectF(x + 16, y + 108, x + wide - 16, y + tall - 62);
    shown.clear();
    std::wstring query = Lower(search.Shown());
    for (const auto& app : apps)
        if (query.empty() || Lower(app.name).find(query) != std::wstring::npos)
            shown.push_back(&app);
    scroll = std::clamp(scroll, 0.f, std::max(0.f, shown.size() * 42.f - (list.bottom - list.top)));
    context->PushAxisAlignedClip(list, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (size_t i = 0; i < shown.size(); ++i) {
        float t = list.top + i * 42 - scroll;
        if (t + 42 < list.top || t >= list.bottom)
            continue;
        const auto& app = *shown[i];
        auto icon = Icons::Get(context, app.IconSource(), 32, app.Identity());
        if (icon)
            context->DrawBitmap(icon, D2D1::RectF(list.left + 8, t + 7, list.left + 36, t + 35));
        draw::Label(context, app.name, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                    D2D1::RectF(list.left + 46, t, list.right - 8, t + 42), ink, false);
        spots.push_back({D2D1::RectF(list.left, std::max(t, list.top), list.right, std::min(t + 42, list.bottom)), kApp + int(i)});
    }
    context->PopAxisAlignedClip();
    D2D1_RECT_F clear = D2D1::RectF(x + 16, y + tall - 52, x + wide - 16, y + tall - 12);
    draw::Label(context, L"바로가기 비우기", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, clear, ink, false);
    spots.push_back({clear, kClear});
}

void FullscreenCorners::Draw(ID2D1DeviceContext* c, float width, float height, bool visible, const TileScheme& scheme) {
    spots.clear();
    if (!visible || width < 380 + 2 * (56 + 66 + 16)) {
        return;
    }
    auto corner = [&](bool left) {
        float x = left ? 56 : width - 122, y = height - 24 - 42 - 33;
        D2D1_RECT_F box = D2D1::RectF(x, y, x + 66, y + 66);
        Round(c, box, 33, scheme.surface);
        const StartTile* app = Resolve(left ? leftKey : rightKey);
        auto icon = app ? Icons::Get(c, app->IconSource(), 48, app->Identity()) : nullptr;
        if (icon)
            c->DrawBitmap(icon, draw::Inset(box, 14, 14));
        else
            draw::Label(c, L"+", 28, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, box, scheme.ink, false);
        spots.push_back({box, left ? kLeft : kRight});
    };
    corner(true);
    corner(false);
    if (!picking)
        return;
    float wide = std::min(380.f, width - 24), tall = std::min(520.f, height - 120), x = (width - wide) / 2, y = (height - tall) / 2;
    D2D1_RECT_F box = D2D1::RectF(x, y, x + wide, y + tall);
    Round(c, box, 28, colour::Of(colour::kCornerPanel, .97f));
    D2D1_COLOR_F ink = D2D1::ColorF(colour::kWhite), muted = D2D1::ColorF(colour::kWhite, .65f);
    spots.clear();
    spots.push_back({D2D1::RectF(0, 0, width, height), kBackdrop});
    draw::Label(c, pickingLeft ? L"왼쪽 바로가기" : L"오른쪽 바로가기", 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                D2D1::RectF(x + 18, y + 12, x + wide - 50, y + 48), ink, false);
    glyphs::Draw(c, "close", ink, D2D1::Point2F(x + wide - 30, y + 30), 16);
    spots.push_back({D2D1::RectF(x + wide - 48, y + 12, x + wide - 12, y + 48), kClose});
    D2D1_RECT_F field = D2D1::RectF(x + 16, y + 56, x + wide - 16, y + 96);
    Round(c, field, 12, D2D1::ColorF(colour::kWhite, .16f));
    search.Draw(c, draw::Inset(field, 12, 4), 14, ink, L"앱 검색", muted);
    spots.push_back({field, kSearch});
    DrawCornerApps(c, x, y, wide, tall, ink);
}

void FullscreenCorners::Pick(bool left) {
    picking = true;
    pickingLeft = left;
    scroll = 0;
    search.Clear();
    search.Focus(host, true);
    SetTimer(host, kCaret, TextField::BlinkMilliseconds(), nullptr);
    if (redraw)
        redraw();
}
void FullscreenCorners::ProbePicker() { Pick(true); }
void FullscreenCorners::Choose(const std::wstring& key) {
    if (data::EditPreferences([&](Json& settings) { settings.Set(pickingLeft ? "FullscreenAppLeft" : "FullscreenAppRight", Json::Of(key)); })) {
        (pickingLeft ? leftKey : rightKey) = key;
    }
    Escape();
    if (redraw)
        redraw();
}
bool FullscreenCorners::Escape() {
    if (!picking)
        return false;
    picking = false;
    search.Focus(host, false);
    KillTimer(host, kCaret);
    return true;
}

bool FullscreenCorners::HandleCornerSelection(int& hit) {
    int id = pressed;
    pressed = -1;
    if (id != hit)
        return true;
    if (id == kLeft || id == kRight) {
        const auto* app = Resolve(id == kLeft ? leftKey : rightKey);
        if (!app)
            Pick(id == kLeft);
        else if (launch) {
            StartTile copy = *app;
            launch(copy);
        }
    } else if (id == kClose || id == kBackdrop)
        Escape();
    else if (id == kClear)
        Choose(L"");
    else if (id >= kApp && size_t(id - kApp) < shown.size())
        Choose(shown[size_t(id - kApp)]->key);
    if (redraw)
        redraw();
    return true;
}

bool FullscreenCorners::Message(UINT m, WPARAM w, LPARAM l, float scale) {
    if (m == WM_TIMER && w == kCaret) {
        if (picking && redraw)
            redraw();
        return true;
    }
    LRESULT result = 0;
    if (picking && search.Message(host, m, w, l, result))
        return true;
    if (m == WM_MOUSEWHEEL && picking) {
        scroll -= GET_WHEEL_DELTA_WPARAM(w) / float(WHEEL_DELTA) * 84;
        if (redraw)
            redraw();
        return true;
    }
    float x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    int hit = -1;
    for (auto it = spots.rbegin(); it != spots.rend(); ++it)
        if (Inside(it->box, x, y)) {
            hit = it->id;
            break;
        }
    if (m == WM_RBUTTONUP && (hit == kLeft || hit == kRight)) {
        Pick(hit == kLeft);
        return true;
    }
    if (m == WM_LBUTTONDOWN && hit >= 0) {
        pressed = hit;
        return true;
    }
    if (m != WM_LBUTTONUP || pressed < 0)
        return false;
    return HandleCornerSelection(hit);
}
}  // namespace otb
