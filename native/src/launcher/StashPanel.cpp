#include "launcher/StashPanel.h"
#include "gfx/Colours.h"

#include <windowsx.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdlib>

#include "activity/OrielActivities.h"
#include "core/RustFeatures.h"
#include "shell/Icons.h"
#include "ui/Draw.h"
#include "ui/FileDrop.h"
#include "ui/GlassMenu.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Material.h"
#include "ui/Readability.h"

namespace otb {

namespace {
constexpr float kPad = 12, kHeader = 40, kRow = 44, kRadius = 24;
constexpr size_t kShown = 8;
StashPanel* hooked = nullptr;

std::wstring Leaf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

D2D1_COLOR_F White(float alpha = 1) { return D2D1::ColorF(colour::kWhite, alpha); }
}  // namespace

StashPanel::StashPanel() : surface(L"One TaskBar · 보관함", false, true) {
    surface.OnMessage([this](UINT message, WPARAM w, LPARAM l, LRESULT& result) { return Message(message, w, l, result); });
}

StashPanel::~StashPanel() {
    Hide();
    file_drop::Forget(surface.Handle());
}

void StashPanel::Read() {
    rows.clear();
    auto paths = activity::oriel::Stash();
    std::reverse(paths.begin(), paths.end());  // the newest first
    if (paths.size() > kShown) paths.resize(kShown);
    float y = kHeader;
    for (const auto& path : paths) {
        Row row;
        row.path = path;
        row.facts = rust::Take(otb_stash_words(path.data(), path.size(), rust::Lang(), &row.missing));
        row.box = D2D1::RectF(kPad - 4, y, width - kPad + 4, y + kRow);
        row.remove = D2D1::RectF(row.box.right - 38, y + 6, row.box.right - 6, y + kRow - 6);
        rows.push_back(row);
        y += kRow;
    }
    height = y + (rows.empty() ? 52 : 10);
    clear = D2D1::RectF(width - kPad - 90, 8, width - kPad, kHeader - 8);
}

void StashPanel::Place() {
    POINT at{};
    GetCursorPos(&at);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &info);
    surface.UseMonitorDpi(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST));
    const float scale = surface.Scale();
    const int w = int(width * scale + .5f), h = int(height * scale + .5f);
    // Above the pointer when it is low on the screen (the bar), else below it (the pill at the top).
    const bool low = at.y > (info.rcWork.top + info.rcWork.bottom) / 2;
    int x = std::clamp(int(at.x - w / 2), int(info.rcWork.left + 8), int(info.rcWork.right - w - 8));
    int y = low ? at.y - h - int(18 * scale) : at.y + int(18 * scale);
    y = std::clamp(y, int(info.rcWork.top + 8), int(info.rcWork.bottom - h - 8));
    surface.Place(x, y, w, h);
    // The launcher panels' glass; a file held over it lightens the face.
    const D2D1_RECT_F shape = D2D1::RectF(0, 0, width, height);
    surface.SetGlassShape(shape, kRadius);
    const int legibility = readability::At(surface.Handle(), scale);
    surface.DrawPlate([&](ID2D1DeviceContext* context) { material::GlassPlate(context, shape, kRadius, true, legibility); });
}

void StashPanel::Toggle() {
    if (Visible()) {
        Hide();
        return;
    }
    Read();
    Place();
    Render();
    surface.Show();
    file_drop::Accept(surface.Handle(), [this](const std::vector<std::wstring>& paths) {
        activity::oriel::StashAdd(paths);
        Read();
        Place();
        Render();
    }, [this](bool over) {
        dropping = over;
        Render();
    });
    hooked = this;
    if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, &StashPanel::OutsideHook, GetModuleHandleW(nullptr), 0);
    SetForegroundWindow(surface.Handle());
}

void StashPanel::Hide() {
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    if (hooked == this) hooked = nullptr;
    hover = pressed = -1;
    if (GetCapture() == surface.Handle()) ReleaseCapture();
    if (surface.Visible()) surface.Hide();
}

void StashPanel::Render() {
    surface.Draw([&](ID2D1DeviceContext* context) {
        context->Clear(D2D1::ColorF(colour::kBlack, 0));
        const D2D1_RECT_F body = D2D1::RectF(2, 2, width - 2, height - 2);
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(material::Wash(dropping ? .14f : 0.f), brush.Put());
        if (!brush) return;
        if (dropping) context->FillRoundedRectangle(D2D1::RoundedRect(body, kRadius, kRadius), brush.Get());
        glyphs::Draw(context, "folder", material::Text(), D2D1::Point2F(kPad + 10, kHeader / 2 + 2), 15);
        draw::Label(context, loc::T(L"보관함"), 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(kPad + 26, 4, width - 120, kHeader), White(), false);
        if (!rows.empty())
            draw::Label(context, loc::T(L"모두 지우기"), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, clear, White(hover == -2 ? .95f : .6f), false);
        if (rows.empty()) {
            draw::Label(context, loc::T(L"파일을 여기나 알약에 끌어 놓으세요"), 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
                        D2D1::RectF(kPad, kHeader, width - kPad, height - 12), White(.6f), false);
            return;
        }
        const float scale = surface.Scale();
        for (size_t i = 0; i < rows.size(); ++i) {
            const auto& row = rows[i];
            if (int(i) == hover) {
                brush->SetColor(White(.08f));
                context->FillRoundedRectangle(D2D1::RoundedRect(row.box, 14, 14), brush.Get());
            }
            const float middle = (row.box.top + row.box.bottom) / 2;
            if (auto* icon = Icons::Get(context, row.path, int(28 * scale + .5f), row.path, false))
                context->DrawBitmap(icon, D2D1::RectF(row.box.left + 10, middle - 14, row.box.left + 38, middle + 14), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            else glyphs::Draw(context, "folder", White(.8f), D2D1::Point2F(row.box.left + 24, middle), 16);
            draw::VerbatimLabel(context, Leaf(row.path), 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
                                D2D1::RectF(row.box.left + 48, row.box.top + 4, row.remove.left - 4, middle + 2), White());
            std::wstring folder = row.path.substr(0, row.path.size() - Leaf(row.path).size());
            draw::VerbatimLabel(context, row.facts.empty() ? folder : row.facts + L"  ·  " + folder, 10.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                                D2D1::RectF(row.box.left + 48, middle + 1, row.remove.left - 4, row.box.bottom - 4),
                                row.missing ? D2D1::ColorF(colour::kMissingRed, .95f) : White(.5f));
            if (int(i) == hover) glyphs::Draw(context, "close", White(.75f), D2D1::Point2F((row.remove.left + row.remove.right) / 2, middle), 12);
        }
    });
}

int StashPanel::Hit(float x, float y, bool& onRemove) const {
    onRemove = false;
    if (x >= clear.left && x < clear.right && y >= clear.top && y < clear.bottom && !rows.empty()) return -2;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        if (x >= row.box.left && x < row.box.right && y >= row.box.top && y < row.box.bottom) {
            onRemove = x >= row.remove.left;
            return int(i);
        }
    }
    return -1;
}

void StashPanel::Menu(int index) {
    enum { kOpen = 1, kFolder, kCopy, kCopyAll, kPath, kTake };
    const Row row = rows[size_t(index)];
    std::vector<GlassMenuItem> items;
    if (!row.missing) items = {{kOpen, L"열기", "window"}, {kFolder, L"파일 위치 열기", "folder"}, {kCopy, L"파일 복사", "clipboard"}};
    std::vector<std::wstring> present;
    for (const auto& each : rows)
        if (!each.missing) present.push_back(each.path);
    if (present.size() > 1) items.push_back({kCopyAll, L"파일 모두 복사", "clipboard"});
    items.push_back({kPath, L"경로 복사", "clipboard"});
    items.push_back({});
    items.push_back({kTake, L"보관함에서 빼기", "close"});
    POINT at;
    GetCursorPos(&at);
    const int choice = glass_menu::Run(items, at);
    if (!choice) return;
    if (choice == kTake) {
        activity::oriel::StashRemove(row.path);
        Read();
        if (rows.empty()) {
            Hide();
        } else {
            Place();
            Render();
        }
        return;
    }
    Hide();
    if (choice == kOpen) shell::Open(row.path);
    else if (choice == kFolder) shell::ShowInFolder(row.path);
    else if (choice == kPath) shell::CopyText(row.path);
    else file_drop::CopyFiles(choice == kCopy ? std::vector<std::wstring>{row.path} : present);
}

bool StashPanel::InvokeStashAction(const float& x, const float& y) {
    if (GetCapture() == surface.Handle()) ReleaseCapture();
    bool onRemove = false;
    const int at = Hit(x, y, onRemove);
    const int was = pressed;
    pressed = -1;
    if (at == -2) {
        activity::oriel::StashClear();
        Hide();
    } else if (at >= 0 && at == was) {
        if (onRemove) {
            activity::oriel::StashRemove(rows[size_t(at)].path);
            Read();
            if (rows.empty()) Hide();
            else {
                Place();
                Render();
            }
        } else {
            const std::wstring path = rows[size_t(at)].path;
            Hide();
            ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    }
    return true;
}

bool StashPanel::MoveStashFile(LPARAM& lParam, const float& scale, const float& x, const float& y) {
    bool onRemove = false;
    const int at = Hit(x, y, onRemove);
    // A press held and moved takes the file out by dragging.
    if (pressed >= 0 && (GetKeyState(VK_LBUTTON) < 0) &&
        (std::abs(GET_X_LPARAM(lParam) - pressedAt.x) > 6 * scale || std::abs(GET_Y_LPARAM(lParam) - pressedAt.y) > 6 * scale)) {
        const std::wstring path = rows[size_t(pressed)].path;
        pressed = -1;
        if (GetCapture() == surface.Handle()) ReleaseCapture();
        // the outside hook would close the panel at the drop.
        if (outside) UnhookWindowsHookEx(outside);
        outside = nullptr;
        bool moved = false;
        if (file_drop::DragOut({path}, moved) && moved) activity::oriel::StashRemove(path);
        Hide();
        return true;
    }
    if (at != hover) {
        hover = at;
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
        TrackMouseEvent(&track);
        Render();
    }
    return true;
}

bool StashPanel::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    (void)result;
    const float scale = surface.Scale();
    const float x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    switch (message) {
    case WM_MOUSEMOVE: {
        return MoveStashFile(l, scale, x, y);
    }
    case WM_MOUSELEAVE:
        if (hover != -1) {
            hover = -1;
            Render();
        }
        return true;
    case WM_LBUTTONDOWN: {
        bool onRemove = false;
        pressed = Hit(x, y, onRemove);
        pressedAt = POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (pressed >= 0) SetCapture(surface.Handle());
        return true;
    }
    case WM_LBUTTONUP: {
        return InvokeStashAction(x, y);
    }
    case WM_RBUTTONUP: {
        bool onRemove = false;
        const int at = Hit(x, y, onRemove);
        if (at >= 0 && pressed < 0) Menu(at);
        return true;
    }
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) Hide();
        return true;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE && Visible() && outside) Hide();
        return false;
    case WM_APP + 1:
        Hide();
        return true;
    default:
        return false;
    }
}

LRESULT CALLBACK StashPanel::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN)) {
        RECT box;
        GetWindowRect(hooked->surface.Handle(), &box);
        const POINT at = reinterpret_cast<MSLLHOOKSTRUCT*>(l)->pt;
        if (!PtInRect(&box, at) && !glass_menu::Contains(at)) PostMessageW(hooked->surface.Handle(), WM_APP + 1, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
