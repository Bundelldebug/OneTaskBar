#include "launcher/StartMenu.h"

#define SECURITY_WIN32
#include <security.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <powrprof.h>

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "gfx/FrameClock.h"
#include "shell/AppWindows.h"
#include "shell/Icons.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Text.h"

namespace otb {

namespace {

// DIPs, from the C# StartWindow (Width 940, root margin 24 23 24 16, phone column 278).
constexpr float kWidth = 940, kMinHeight = 620, kRadius = 32, kPhoneWidth = 278;
constexpr float kLeft = 24, kTop = 23, kBottomMargin = 16;
constexpr float kSearchHeight = 44, kSearchGap = 22, kFooterHeight = 52, kFooterGap = 14;
constexpr float kHeading = 34, kGridGap = 7, kTileHeight = 91, kRecentRow = 59, kRecentHeadingTop = 14, kRecentHeadingGap = 9;
constexpr float kPagination = 28;
constexpr int kColumns = 6, kPerPage = 18, kRecentShown = 8;
constexpr UINT kThumbMessage = WM_APP + 51, kCloseMessage = WM_APP + 52;

StartMenu* hooked = nullptr;

std::wstring DisplayName(const std::wstring& source) {
    Com<IShellItem> item;
    if (FAILED(SHCreateItemFromParsingName(source.c_str(), nullptr, IID_IShellItem, item.PutVoid()))) return {};
    wchar_t* name = nullptr;
    std::wstring result;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) && name) result = name;
    CoTaskMemFree(name);
    return result;
}

std::wstring AccountName() {
    wchar_t name[256];
    ULONG size = ARRAYSIZE(name);
    // NameDisplay: the name Windows shows on the sign-in screen (AccountName.Display in C#).
    if (GetUserNameExW(NameDisplay, name, &size) && name[0]) return name;
    DWORD length = ARRAYSIZE(name);
    if (GetUserNameW(name, &length)) return name;
    return L"";
}

bool Aumid(const std::wstring& id) { return AppsFolderId(id); }

void ShellOpen(const std::wstring& file) {
    if (file.empty()) return;
    ShellExecuteW(nullptr, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

std::wstring KnownFolder(REFKNOWNFOLDERID id) {
    wchar_t* path = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path)) && path) result = path;
    CoTaskMemFree(path);
    return result;
}

// Text in the message font: wrapped and cut with an ellipsis when it does not fit the box.
void Label(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, Align align,
           const D2D1_RECT_F& box, D2D1_COLOR_F color, bool wrap, bool top = false) {
    if (text.empty()) return;
    auto* format = Text::Message(size, weight, align, top);
    Com<IDWriteTextLayout> layout;
    if (!format || FAILED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), format, box.right - box.left,
                                                                         box.bottom - box.top, layout.Put())))
        return;
    layout->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    Com<IDWriteInlineObject> ellipsis;
    Graphics::Instance().Write()->CreateEllipsisTrimmingSign(format, ellipsis.Put());
    layout->SetTrimming(&trimming, ellipsis.Get());
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(color, brush.Put());
    context->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_ALIASED);
    context->DrawTextLayout(D2D1::Point2F(box.left, box.top), layout.Get(), brush.Get());
    context->PopAxisAlignedClip();
}

float TextWidth(const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight) {
    Com<IDWriteTextLayout> layout;
    auto* format = Text::Message(size, weight, Align::Leading);
    if (!format || FAILED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), format, 2000, 100, layout.Put())))
        return 0;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    return metrics.widthIncludingTrailingWhitespace;
}

float TextHeight(const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, float width, float maxHeight) {
    Com<IDWriteTextLayout> layout;
    auto* format = Text::Message(size, weight, Align::Center, true);
    if (text.empty() || !format ||
        FAILED(Graphics::Instance().Write()->CreateTextLayout(text.c_str(), UINT32(text.size()), format, width, maxHeight, layout.Put())))
        return 0;
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    return std::min(maxHeight, metrics.height);
}

D2D1_RECT_F Inset(const D2D1_RECT_F& r, float x, float y) { return D2D1::RectF(r.left + x, r.top + y, r.right - x, r.bottom - y); }

}  // namespace

StartMenu::StartMenu() : surface(L"One TaskBar · Native start menu", false, true) {
    surface.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); });
    account = AccountName();
}

StartMenu::~StartMenu() {
    FrameClock::Instance().Stop(this);
    if (outside) UnhookWindowsHookEx(outside);
    if (hooked == this) hooked = nullptr;
}

void StartMenu::Toggle() {
    if (Visible()) Close();
    else Open();
}

void StartMenu::Load() {
    tiles = LoadStartTiles();
    names.clear();
    std::function<void(const std::vector<StartTile>&)> resolve = [&](const std::vector<StartTile>& list) {
        for (const auto& tile : list) {
            if (tile.Folder()) {
                resolve(tile.children);
                continue;
            }
            // The C# menu shows the catalog's name, i.e. the shell's display name of the app.
            if (Aumid(tile.appId)) {
                std::wstring name = DisplayName(L"shell:AppsFolder\\" + tile.appId);
                if (!name.empty()) names[tile.key] = name;
            }
        }
    };
    resolve(tiles);
    recent = ReadRecentItems(24);
    phone = ReadPhone();
    phoneImage = {};
    openFolder.clear();
    page = 0;
}

const std::vector<StartTile>& StartMenu::Current() const {
    if (!openFolder.empty())
        for (const auto& tile : tiles)
            if (tile.Folder() && tile.key == openFolder) return tile.children;
    return tiles;
}

void StartMenu::Measure() {
    // StartWindow.PreferredHomeHeight: the content's height, with room for at least four rows of recent items.
    const auto& list = Current();
    int pages = std::max(1, int(list.size() + kPerPage - 1) / kPerPage);
    page = std::clamp(page, 0, pages - 1);
    int shown = std::min<int>(kPerPage, int(list.size()) - page * kPerPage);
    int rows = (std::max(0, shown) + kColumns - 1) / kColumns;
    float body = kHeading + kGridGap + rows * kTileHeight + (list.size() > size_t(kPerPage) ? kPagination : 0);
    int recentRows = (std::min<int>(kRecentShown, int(recent.size())) + 1) / 2;
    float recentHeight = std::max(recentRows * kRecentRow + 3.f, 4 * (56 + 3) + 3.f);
    body += kRecentHeadingTop + kHeading + kRecentHeadingGap + recentHeight;
    if (openFolder.empty() || height < kMinHeight)
        height = std::max(kMinHeight, std::ceil(kTop + kSearchHeight + kSearchGap + body + kFooterGap + kFooterHeight + kBottomMargin));
}

void StartMenu::Place() {
    // LauncherPlacement.Fit: centred on the screen above the dock band (68 DIP), 16 / 8 DIP in from the work area.
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float scale = surface.Scale();
    float sw = (info.rcMonitor.right - info.rcMonitor.left) / scale, sh = (info.rcMonitor.bottom - info.rcMonitor.top) / scale;
    float left = std::max(0.f, (info.rcWork.left - info.rcMonitor.left) / scale), top = std::max(0.f, (info.rcWork.top - info.rcMonitor.top) / scale);
    float right = std::min(sw, (info.rcWork.right - info.rcMonitor.left) / scale);
    float bottom = std::min(sh, (info.rcWork.bottom - info.rcMonitor.top) / scale);
    bottom = std::min(bottom, sh - 68);
    float insetX = std::min(16.f, std::max(0.f, (right - left) / 8)), insetY = std::min(8.f, std::max(0.f, (bottom - top) / 8));
    left += insetX;
    right -= insetX;
    top += insetY;
    bottom -= insetY;
    width = std::min(kWidth, std::max(1.f, right - left));
    height = std::min(height, std::max(1.f, bottom - top));
    float x = left + (right - left - width) / 2, y = bottom - height;
    surface.Place(info.rcMonitor.left + int(x * scale + .5f), info.rcMonitor.top + int(y * scale + .5f), int(width * scale + .5f),
                  int(height * scale + .5f));
    surface.SetGlassShape(D2D1::RectF(0, 0, width, height), kRadius);
    surface.SetInputArea(D2D1::RectF(0, 0, width, height));
}

void StartMenu::Open() {
    if (surface.Visible() && !closing) return;
    bool reopening = surface.Visible() && closing;
    closing = false;
    if (!reopening) {
        Load();
        Measure();
        Place();
        hover = down = kNone;
        presses.clear();
        // LauncherMotion.Run(opening): from .985, 7 DIP lower and 15 % opacity.
        opacity.value = .15f;
        scale.value = .985f;
        shift.value = 7;
    }
    opacity.Start(1, .2, 1);
    scale.Start(1, .28, 1);
    shift.Start(0, .28, 1);
    Render();
    surface.SetContentMotion(opacity.value, scale.value, .5f, 1, shift.value);
    surface.Show();
    SetForegroundWindow(surface.Handle());
    hooked = this;
    if (!outside) outside = SetWindowsHookExW(WH_MOUSE_LL, &StartMenu::OutsideHook, GetModuleHandleW(nullptr), 0);
    Animate();
}

void StartMenu::Close() {
    if (!surface.Visible() || closing) return;
    closing = true;
    // LauncherMotion.Run(closing): 160 ms to 0 opacity, .99 and 7 DIP lower.
    opacity.Start(0, .16, 1);
    scale.Start(.99f, .16, 1);
    shift.Start(7, .16, 1);
    if (outside) UnhookWindowsHookEx(outside);
    outside = nullptr;
    Animate();
}

void StartMenu::Animate() {
    FrameClock::Instance().Run(this, [this](double seconds) {
        opacity.Step(seconds);
        scale.Step(seconds);
        shift.Step(seconds);
        surface.SetContentMotion(opacity.value, scale.value, .5f, 1, shift.value);
        bool pressing = false;
        for (auto& [id, press] : presses) {
            press.Step(seconds);
            pressing = pressing || press.Moving();
        }
        if (pressing) Render();
        bool moving = opacity.Moving() || scale.Moving() || shift.Moving() || pressing;
        if (!moving && closing) {
            closing = false;
            surface.Hide();
            if (hooked == this) hooked = nullptr;
        }
        return moving;
    });
}

void StartMenu::Render() {
    spots.clear();
    surface.Draw([&](ID2D1DeviceContext* context) {
        material::GlassPlate(context, D2D1::RectF(0, 0, width, height), kRadius);
        float right = width - kPhoneWidth - kLeft;
        auto withPress = [&](int id, const D2D1_RECT_F& rect, const std::function<void()>& body) {
            spots.push_back(Spot{rect, id});
            auto found = presses.find(id);
            if (found == presses.end() || found->second.AtRest()) {
                body();
                return;
            }
            D2D1_MATRIX_3X2_F outer;
            context->GetTransform(&outer);
            float s = found->second.scale.value;
            D2D1_POINT_2F centre = D2D1::Point2F((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
            context->SetTransform(D2D1::Matrix3x2F::Scale(s, s, centre) * outer);
            context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(),
                                                      found->second.opacity.value),
                               nullptr);
            body();
            context->PopLayer();
            context->SetTransform(outer);
        };
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(material::Text(), brush.Put());

        // Search field (LauncherSearchField): 44 high, radius 22, #20FFFFFF over a #507F8B9B stroke.
        D2D1_RECT_F search = D2D1::RectF(kLeft, kTop, right, kTop + kSearchHeight);
        brush->SetColor(D2D1::ColorF(1, 1, 1, 0x20 / 255.f));
        context->FillRoundedRectangle(D2D1::RoundedRect(search, 22, 22), brush.Get());
        brush->SetColor(D2D1::ColorF(0x7F / 255.f, 0x8B / 255.f, 0x9B / 255.f, 0x50 / 255.f));
        context->DrawRoundedRectangle(D2D1::RoundedRect(Inset(search, .5f, .5f), 21.5f, 21.5f), brush.Get(), 1);
        glyphs::Draw(context, "search", material::Text(), D2D1::Point2F(search.left + 14 + 13, kTop + kSearchHeight / 2), 18);
        Label(context, L"앱, 설정 및 파일 검색", 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(search.left + 14 + 26 + 6, kTop, right - 40, kTop + kSearchHeight), material::Muted(), false);
        spots.push_back(Spot{search, kSearch});

        float y = kTop + kSearchHeight + kSearchGap;
        const auto& list = Current();
        if (openFolder.empty()) {
            // "고정됨" with the "모든 앱  ›" pill (Paint.Action: 11 pt text, 12 DIP sides, 31 high, card face).
            Label(context, L"고정됨", 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(kLeft + 8, y, right - 8, y + kHeading),
                  material::Text(), false);
            std::wstring all = L"모든 앱  ›";
            float pill = TextWidth(all, 11, DWRITE_FONT_WEIGHT_NORMAL) + 24;
            D2D1_RECT_F action = D2D1::RectF(right - 8 - pill, y + 1.5f, right - 8, y + 32.5f);
            withPress(kAllApps, action, [&] {
                material::Card(context, action, 15.5f);
                Label(context, all, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, action, material::Text(), false);
            });
            y += kHeading;
        } else {
            // The folder heading: a back key and the folder's name (18 pt semibold).
            D2D1_RECT_F back = D2D1::RectF(kLeft, y, kLeft + 40, y + 40);
            withPress(kFolderBack, back, [&] {
                glyphs::Draw(context, "back", material::Text(), D2D1::Point2F(kLeft + 20, y + 20), 20);
            });
            std::wstring title;
            for (const auto& tile : tiles)
                if (tile.key == openFolder) title = tile.name;
            Label(context, title, 18, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(kLeft + 46, y, right, y + 40), material::Text(),
                  false);
            y += 40;
        }
        y += kGridGap;
        float cell = (right - kLeft) / kColumns;
        int first = page * kPerPage;
        for (int i = first; i < int(list.size()) && i < first + kPerPage; ++i) {
            int slot = i - first;
            float x = kLeft + (slot % kColumns) * cell, top = y + (slot / kColumns) * kTileHeight;
            D2D1_RECT_F button = D2D1::RectF(x + 1, top + 1, x + cell - 1, top + kTileHeight - 1);
            withPress(kTiles + i, button, [&] { DrawTile(context, list[i], button); });
        }
        int shown = std::min<int>(kPerPage, int(list.size()) - first);
        y += ((std::max(0, shown) + kColumns - 1) / kColumns) * kTileHeight;
        if (list.size() > size_t(kPerPage)) {
            int pages = int(list.size() + kPerPage - 1) / kPerPage;
            Label(context, std::to_wstring(page + 1) + L" / " + std::to_wstring(pages), 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center,
                  D2D1::RectF(kLeft, y, right, y + kPagination), material::Muted(), false);
            y += kPagination;
        }
        if (openFolder.empty()) {
            y += kRecentHeadingTop;
            Label(context, L"최근 항목", 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(kLeft + 8, y, right - 8, y + kHeading),
                  material::Text(), false);
            std::wstring more = L"더 보기  ›";
            float pill = TextWidth(more, 11, DWRITE_FONT_WEIGHT_NORMAL) + 24;
            D2D1_RECT_F action = D2D1::RectF(right - 8 - pill, y + 1.5f, right - 8, y + 32.5f);
            // Enabled only with more than eight records; otherwise drawn at 45 %.
            float enabled = recent.size() > size_t(kRecentShown) ? 1.f : .45f;
            withPress(kRecentMore, action, [&] {
                material::Card(context, action, 15.5f, enabled);
                Label(context, more, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, action, material::Text(enabled), false);
            });
            y += kHeading + kRecentHeadingGap;
            float half = (right - kLeft) / 2;
            for (int i = 0; i < int(recent.size()) && i < kRecentShown; ++i) {
                float x = kLeft + (i % 2) * half, top = y + (i / 2) * kRecentRow;
                D2D1_RECT_F button = D2D1::RectF(x + 1, top + 1, x + half - 1, top + 57);
                withPress(kRecent + i, button, [&] { DrawRecent(context, recent[i], button); });
            }
            if (recent.empty())
                Label(context, L"Windows에서 기록한 최근 항목이 여기에 표시됩니다.", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                      D2D1::RectF(kLeft + 9, y + 12, right - 9, y + 40), material::Muted(), true, true);
        }

        // The phone column (278 wide, 18 from the edges) when the menu is wide enough (830 DIP).
        if (width >= 830) {
            if (phone.image && !phoneImage) {
                Com<IWICFormatConverter> converter;
                if (SUCCEEDED(Graphics::Instance().Wic()->CreateFormatConverter(converter.Put())) &&
                    SUCCEEDED(converter->Initialize(phone.image.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                                    WICBitmapPaletteTypeMedianCut)))
                    context->CreateBitmapFromWicBitmap(converter.Get(), nullptr, phoneImage.Put());
            }
            DrawPhone(context, D2D1::RectF(width - kPhoneWidth, 18, width - 18, height - 18), withPress);
        }

        // Footer: the user's name (user glyph 20 + 9 + 12 pt) on the left, four 40x40 tools on the right.
        float footer = height - kBottomMargin - kFooterHeight;
        float nameWidth = std::min(240.f - 24 - 29, TextWidth(account, 12, DWRITE_FONT_WEIGHT_NORMAL));
        D2D1_RECT_F user = D2D1::RectF(kLeft, footer, kLeft + 24 + 29 + nameWidth, footer + kFooterHeight);
        withPress(kUser, user, [&] {
            glyphs::Draw(context, "user", material::Text(), D2D1::Point2F(kLeft + 12 + 10, footer + kFooterHeight / 2), 20);
            Label(context, account, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(kLeft + 12 + 29, footer, user.right, footer + kFooterHeight), material::Text(), false);
        });
        const char* tools[] = {"folder", "phone", "home", "power"};
        for (int i = 0; i < 4; ++i) {
            float x = right - 160 + i * 40;
            D2D1_RECT_F tool = D2D1::RectF(x, footer + 6, x + 40, footer + 46);
            withPress(kTools + i, tool, [&] {
                glyphs::Draw(context, tools[i], material::Text(), D2D1::Point2F(x + 20, footer + kFooterHeight / 2), 20);
            });
        }
    });
}

void StartMenu::DrawPhone(ID2D1DeviceContext* context, const D2D1_RECT_F& pane,
                          const std::function<void(int, const D2D1_RECT_F&, const std::function<void()>&)>& withPress) {
    // PhonePane: radius 27, the card film, padding 16 15.
    material::Film(context, pane, 27);
    D2D1_RECT_F inner = D2D1::RectF(pane.left + 16, pane.top + 15, pane.right - 16, pane.bottom - 15);
    float w = inner.right - inner.left, cx = (inner.left + inner.right) / 2;
    // Heading: "Windows와 연결" (14 semibold) and a 29x29 reload key.
    Label(context, L"Windows와 연결", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
          D2D1::RectF(inner.left, inner.top, inner.right - 30, inner.top + 30), material::Text(), false);
    D2D1_RECT_F reload = D2D1::RectF(inner.right - 29, inner.top + .5f, inner.right, inner.top + 29.5f);
    withPress(kPhoneReload, reload, [&] {
        glyphs::Draw(context, "rotation", material::Text(), D2D1::Point2F((reload.left + reload.right) / 2, (reload.top + reload.bottom) / 2), 15);
    });
    // Footer, from the bottom: the open button (38 high, #18FFFFFF with the rim, 12 pt, left aligned), above it the
    // last-received line (10 pt, 5 in, 8 above the button).
    D2D1_RECT_F open = D2D1::RectF(inner.left, inner.bottom - 38, inner.right, inner.bottom);
    std::wstring openText = phone.available ? L"휴대폰과 연결 열기  ›" : L"휴대폰 연결하기  ›";
    withPress(kPhoneOpen, open, [&] {
        Com<ID2D1SolidColorBrush> fill;
        context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0x18 / 255.f), fill.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(open, 19, 19), fill.Get());
        material::Rim(context, open, 19);
        Label(context, openText, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(open.left + 12, open.top, open.right - 12, open.bottom), material::Text(), false);
    });
    std::wstring updated = L"연결 후 기기 상태와 바로가기가 표시됩니다.";
    if (phone.available) {
        FILETIME local;
        SYSTEMTIME when{};
        FileTimeToLocalFileTime(&phone.updated, &local);
        FileTimeToSystemTime(&local, &when);
        wchar_t stamp[96];
        swprintf(stamp, ARRAYSIZE(stamp), L"최근 수신 · %d-%d %d:%02d", when.wMonth, when.wDay, when.wHour, when.wMinute);
        updated = stamp;
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER a, b;
        a.LowPart = now.dwLowDateTime;
        a.HighPart = now.dwHighDateTime;
        b.LowPart = phone.updated.dwLowDateTime;
        b.HighPart = phone.updated.dwHighDateTime;
        if (a.QuadPart > b.QuadPart && (a.QuadPart - b.QuadPart) / 10000000ull > 180) updated += L"\n휴대폰과 연결에서 갱신할 수 있습니다.";
    }
    float updatedHeight = TextHeight(updated, 10, DWRITE_FONT_WEIGHT_NORMAL, w - 5, 200);
    float footerTop = open.top - 8 - updatedHeight;
    Label(context, updated, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(inner.left + 5, footerTop, inner.right, open.top - 8),
          material::Muted(), true, true);
    float limit = footerTop - 10;
    context->PushAxisAlignedClip(D2D1::RectF(inner.left - 4, inner.top + 30, inner.right + 4, limit), D2D1_ANTIALIAS_MODE_ALIASED);

    // Body: the phone (108 high, 18 above, 12 below), name, status, state icons, shortcuts, phone screen.
    float y = inner.top + 30 + 18;
    if (phoneImage) {
        // A 52x108 frame (radius 9, #101713 with a 1.5 #65FFFFFF edge) around the 46x100 picture.
        D2D1_RECT_F frame = D2D1::RectF(cx - 26, y, cx + 26, y + 108);
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(D2D1::ColorF(0x10 / 255.f, 0x17 / 255.f, 0x13 / 255.f), brush.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(frame, 9, 9), brush.Get());
        D2D1_RECT_F picture = D2D1::RectF(cx - 23, y + 4, cx + 23, y + 104);
        auto size = phoneImage->GetSize();
        float fill = std::max(46 / size.width, 100 / size.height);
        float iw = size.width * fill, ih = size.height * fill;
        Com<ID2D1RoundedRectangleGeometry> clip;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(picture, 6, 6), clip.Put());
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
        context->DrawBitmap(phoneImage.Get(), D2D1::RectF(cx - iw / 2, y + 54 - ih / 2, cx + iw / 2, y + 54 + ih / 2), 1,
                            D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        context->PopLayer();
        brush->SetColor(D2D1::ColorF(1, 1, 1, 0x65 / 255.f));
        context->DrawRoundedRectangle(D2D1::RoundedRect(Inset(frame, .75f, .75f), 8.25f, 8.25f), brush.Get(), 1.5f);
    } else {
        glyphs::Draw(context, "phone", material::Text(), D2D1::Point2F(cx, y + 54), 76);
    }
    y += 108 + 12;
    float nameHeight = TextHeight(phone.name, 18, DWRITE_FONT_WEIGHT_SEMI_BOLD, w, 62);
    Label(context, phone.name, 18, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(inner.left, y, inner.right, y + nameHeight + 1),
          material::Text(), true, true);
    y += nameHeight + 9;
    float statusHeight = TextHeight(phone.status, 12, DWRITE_FONT_WEIGHT_NORMAL, w, 400);
    Label(context, phone.status, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(inner.left, y, inner.right, y + statusHeight + 1),
          material::Muted(), true, true);
    y += statusHeight + 8;
    // State row, centred: connection (14), Bluetooth (15), battery icon (17) and level (12 pt).
    if (phone.available) {
        float batteryText = phone.battery.empty() ? 0 : TextWidth(phone.battery, 12, DWRITE_FONT_WEIGHT_NORMAL);
        float row = 14 + 12 + (phone.bluetooth >= 0 ? 15 + 12 : 0) + (phone.battery.empty() ? 0 : 17 + 5 + batteryText);
        float x = cx - row / 2, mid = y + 9;
        D2D1_COLOR_F linked = phone.connected == 1 ? D2D1::ColorF(0x9B / 255.f, 0xE4 / 255.f, 0xC1 / 255.f) : material::Muted();
        glyphs::Draw(context, "network", linked, D2D1::Point2F(x + 7, mid), 14);
        x += 14 + 12;
        if (phone.bluetooth >= 0) {
            glyphs::Draw(context, "bluetooth", material::Text(phone.bluetooth == 1 ? 1.f : .4f), D2D1::Point2F(x + 7.5f, mid), 15);
            x += 15 + 12;
        }
        if (!phone.battery.empty()) {
            glyphs::Draw(context, phone.charging == 1 ? "battery" : "battery-plain", material::Text(), D2D1::Point2F(x + 8.5f, mid), 17);
            x += 17 + 5;
            Label(context, phone.battery, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(x, mid - 9, x + batteryText + 2, mid + 9),
                  material::Text(), false);
        }
        y += 18;
    }
    // Shortcuts (22 below): 43-high rows with a 20 glyph, 14 apart from the 13 pt label.
    y += 22;
    static const char* glyphNames[] = {"message", "call", "photo", "send"};
    static const wchar_t* labels[] = {L"메시지", L"통화", L"사진", L"파일 보내기"};
    for (int i = 0; i < 4; ++i) {
        D2D1_RECT_F row = D2D1::RectF(inner.left, y, inner.right, y + 43);
        float top = y;
        withPress(kPhoneShortcut + i, row, [&] {
            glyphs::Draw(context, glyphNames[i], material::Text(), D2D1::Point2F(inner.left + 12 + 10, top + 21.5f), 20);
            Label(context, labels[i], 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(inner.left + 12 + 20 + 14, top, inner.right, top + 43), material::Text(), false);
        });
        y += 46;
    }
    if (phone.actions.count(L"screen")) {
        // "휴대폰 화면  ›": 35 high, transparent with the rim, 12 pt, left aligned.
        D2D1_RECT_F screen = D2D1::RectF(inner.left, y, inner.right, y + 35);
        withPress(kPhoneScreen, screen, [&] {
            material::Rim(context, screen, 17.5f);
            Label(context, L"휴대폰 화면  ›", 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                  D2D1::RectF(screen.left + 12, screen.top, screen.right - 12, screen.bottom), material::Text(), false);
        });
    }
    context->PopAxisAlignedClip();
}

void StartMenu::DrawFolderIcon(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& icon) {
    // StartWindow.FolderIcon at 40: a #32FFFFFF square (radius 11), four apps at 13 in a 32 grid.
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0x32 / 255.f), brush.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(icon, 11, 11), brush.Get());
    float inner = 32, left = icon.left + 4, top = icon.top + 4;
    for (size_t i = 0; i < tile.children.size() && i < 4; ++i) {
        float cx = left + (i % 2) * 16 + 8, cy = top + (i / 2) * 16 + 8;
        D2D1_RECT_F box = D2D1::RectF(cx - 6.5f, cy - 6.5f, cx + 6.5f, cy + 6.5f);
        if (auto* bitmap = Icons::Get(context, tile.children[i].IconSource(), int(13 * surface.Scale() + .5f)))
            context->DrawBitmap(bitmap, box, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
    (void)inner;
}

void StartMenu::DrawTile(ID2D1DeviceContext* context, const StartTile& tile, const D2D1_RECT_F& button) {
    // Tile: padding 4 5, icon 40 with 2 above and 7 below, the name at 11 pt, centred, two lines at most (30 DIP).
    float cx = (button.left + button.right) / 2;
    D2D1_RECT_F icon = D2D1::RectF(cx - 20, button.top + 7, cx + 20, button.top + 47);
    if (tile.Folder()) {
        DrawFolderIcon(context, tile, icon);
    } else if (auto* bitmap = Icons::Get(context, tile.IconSource(), int(40 * surface.Scale() + .5f))) {
        context->DrawBitmap(bitmap, icon, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
    auto found = names.find(tile.key);
    const std::wstring& name = found != names.end() ? found->second : tile.name;
    Label(context, name, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(button.left + 4, icon.bottom + 7, button.right - 4, icon.bottom + 37),
          material::Text(), true, true);
}

void StartMenu::DrawRecent(ID2D1DeviceContext* context, const RecentItem& item, const D2D1_RECT_F& button) {
    // Row: padding 9; a 48x36 thumbnail (radius 6) or the file's icon at 30 in a 58 column; the name at 12 pt and
    // "최근 열람 · M월 d일  H:mm" at 10 pt below it.
    D2D1_RECT_F inner = Inset(button, 9, 9);
    float cy = (inner.top + inner.bottom) / 2;
    D2D1_RECT_F thumb = D2D1::RectF(inner.left, cy - 18, inner.left + 48, cy + 18);
    float scale = surface.Scale();
    if (auto* picture = Icons::Thumbnail(context, item.path, 128, surface.Handle(), kThumbMessage)) {
        // UniformToFill: cover the 48x36 box, centred, clipped to its rounded corners.
        auto size = picture->GetSize();
        float fill = std::max(48 / size.width, 36 / size.height);
        float w = size.width * fill, h = size.height * fill;
        D2D1_RECT_F image = D2D1::RectF(thumb.left + (48 - w) / 2, cy - h / 2, thumb.left + (48 + w) / 2, cy + h / 2);
        Com<ID2D1RoundedRectangleGeometry> clip;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(thumb, 6, 6), clip.Put());
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
        context->DrawBitmap(picture, image, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        context->PopLayer();
    } else if (auto* icon = Icons::Get(context, item.path, int(30 * scale + .5f))) {
        context->DrawBitmap(icon, D2D1::RectF(thumb.left, cy - 15, thumb.left + 30, cy + 15), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    }
    FILETIME local;
    SYSTEMTIME when{};
    FileTimeToLocalFileTime(&item.time, &local);
    FileTimeToSystemTime(&local, &when);
    wchar_t stamp[64];
    swprintf(stamp, ARRAYSIZE(stamp), L"최근 열람 · %d월 %d일  %d:%02d", when.wMonth, when.wDay, when.wHour, when.wMinute);
    float textLeft = inner.left + 58;
    Label(context, item.name, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(textLeft, cy - 17, inner.right, cy + 1), material::Text(),
          false);
    Label(context, stamp, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(textLeft, cy + 1, inner.right, cy + 16), material::Muted(),
          false);
}

bool StartMenu::Enabled(int id) const {
    if (id >= kPhoneShortcut && id < kPhoneShortcut + 4) {
        static const wchar_t* routes[] = {L"messages", L"calling", L"photos", L"filetransfer"};
        return phone.actions.count(routes[id - kPhoneShortcut]) > 0;
    }
    if (id == kRecentMore) return recent.size() > size_t(kRecentShown);
    return true;
}

int StartMenu::HitTest(float x, float y) const {
    for (auto it = spots.rbegin(); it != spots.rend(); ++it)
        if (x >= it->rect.left && x < it->rect.right && y >= it->rect.top && y < it->rect.bottom) return it->id;
    return kNone;
}

void StartMenu::Pressed(int id) {
    const auto& list = Current();
    if (id >= kTiles && id < kRecent) {
        int index = id - kTiles;
        if (index >= int(list.size())) return;
        const StartTile& tile = list[index];
        if (tile.Folder()) {
            openFolder = tile.key;
            page = 0;
            presses.clear();
            Render();
            return;
        }
        Close();
        LaunchApp(Aumid(tile.appId) ? tile.appId : L"", tile.target.empty() ? tile.executable : tile.target);
        return;
    }
    if (id >= kRecent) {
        int index = id - kRecent;
        if (index < int(recent.size())) {
            Close();
            ShellOpen(recent[index].path);
        }
        return;
    }
    if (id >= kPhoneShortcut && id < kPhoneShortcut + 4) {
        static const wchar_t* routes[] = {L"messages", L"calling", L"photos", L"filetransfer"};
        auto found = phone.actions.find(routes[id - kPhoneShortcut]);
        if (found == phone.actions.end()) return;
        Close();
        ShellOpen(found->second);
        return;
    }
    switch (id) {
    case kFolderBack:
        openFolder.clear();
        page = 0;
        presses.clear();
        Render();
        break;
    case kPhoneReload:
        phone = ReadPhone(true);
        phoneImage = {};
        Render();
        break;
    case kPhoneScreen:
    case kPhoneOpen: {
        auto found = phone.actions.find(id == kPhoneScreen ? L"screen" : L"open");
        Close();
        ShellOpen(found != phone.actions.end() ? found->second : std::wstring(L"ms-settings:mobile-devices-addphone-direct"));
        break;
    }
    case kUser:
        Close();
        ShellOpen(KnownFolder(FOLDERID_Profile));
        break;
    case kTools:
        Close();
        ShellOpen(KnownFolder(FOLDERID_Documents));
        break;
    case kTools + 1:
        Close();
        ShellOpen(L"ms-settings:mobile-devices-addphone-direct");
        break;
    case kTools + 3: {
        // The C# power menu: lock, sleep, shut down, restart.
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, 1, L"잠금");
        AppendMenuW(menu, MF_STRING, 2, L"절전");
        AppendMenuW(menu, MF_STRING, 3, L"전원 끄기");
        AppendMenuW(menu, MF_STRING, 4, L"다시 시작");
        POINT at;
        GetCursorPos(&at);
        int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_CENTERALIGN, at.x, at.y, 0, surface.Handle(), nullptr);
        DestroyMenu(menu);
        if (choice) Close();
        if (choice == 1) LockWorkStation();
        if (choice == 2) SetSuspendState(FALSE, FALSE, FALSE);
        else if (choice == 3 || choice == 4) {
            HANDLE token;
            if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
                TOKEN_PRIVILEGES privileges{1};
                LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &privileges.Privileges[0].Luid);
                privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
                AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr);
                CloseHandle(token);
            }
            ExitWindowsEx(choice == 3 ? EWX_SHUTDOWN | EWX_POWEROFF : EWX_REBOOT, SHTDN_REASON_FLAG_PLANNED);
        }
        break;
    }
    case kSearch: {
        // Until the native finder exists, the field opens Windows search (Win+S), as the dock's search button does.
        Close();
        INPUT keys[4]{};
        for (auto& key : keys) key.type = INPUT_KEYBOARD;
        keys[0].ki.wVk = VK_LWIN;
        keys[1].ki.wVk = 'S';
        keys[2].ki.wVk = 'S';
        keys[2].ki.dwFlags = KEYEVENTF_KEYUP;
        keys[3].ki.wVk = VK_LWIN;
        keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, keys, sizeof(INPUT));
        break;
    }
    default:
        break;
    }
}

bool StartMenu::Message(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    float s = surface.Scale();
    switch (message) {
    case WM_MOUSEMOVE: {
        if (closing) return true;
        if (!tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, surface.Handle(), 0};
            TrackMouseEvent(&track);
            tracking = true;
        }
        int next = HitTest(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s);
        if (next == kSearch || !Enabled(next)) next = kNone;  // the field is not a button; disabled ones do not react
        if (next != hover) {
            if (hover != kNone) presses[hover].Leave();
            hover = next;
            if (hover != kNone) presses[hover].Enter();
            Animate();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        tracking = false;
        if (hover != kNone) {
            presses[hover].Leave();
            hover = kNone;
            Animate();
        }
        return true;
    case WM_LBUTTONDOWN:
        if (closing) return true;
        down = HitTest(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s);
        if (!Enabled(down)) down = kNone;
        if (down != kNone) {
            SetCapture(surface.Handle());
            if (down != kSearch) {
                presses[down].Down();
                Animate();
            }
        }
        return true;
    case WM_LBUTTONUP: {
        int was = down, at = HitTest(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s);
        down = kNone;
        if (GetCapture() == surface.Handle()) ReleaseCapture();
        if (was != kNone && was != kSearch) {
            presses[was].Up(was == at);
            Animate();
        }
        if (was != kNone && was == at) Pressed(at);
        return true;
    }
    case WM_MOUSEWHEEL: {
        // Pages of pins, like the C# pager arrows.
        int pages = int(Current().size() + kPerPage - 1) / kPerPage;
        int next = std::clamp(page + (GET_WHEEL_DELTA_WPARAM(w) < 0 ? 1 : -1), 0, std::max(0, pages - 1));
        if (next != page) {
            page = next;
            Render();
        }
        return true;
    }
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) {
            if (!openFolder.empty()) {
                openFolder.clear();
                Render();
            } else {
                Close();
            }
            return true;
        }
        return false;
    case WM_ACTIVATE:
        // Deactivated: a click elsewhere or another window came forward.
        if (LOWORD(w) == WA_INACTIVE && Visible()) {
            POINT cursor;
            GetCursorPos(&cursor);
            if (!(ownedArea && ownedArea(cursor))) Close();
        }
        return false;
    case kThumbMessage:
        if (surface.Visible()) Render();
        return true;
    case kCloseMessage:
        Close();
        return true;
    default:
        return false;
    }
}

LRESULT CALLBACK StartMenu::OutsideHook(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && hooked && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN)) {
        auto* data = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        RECT window;
        GetWindowRect(hooked->surface.Handle(), &window);
        bool inside = PtInRect(&window, data->pt);
        bool owned = hooked->ownedArea && hooked->ownedArea(data->pt);
        if (!inside && !owned) PostMessageW(hooked->surface.Handle(), kCloseMessage, 0, 0);
    }
    return CallNextHookEx(nullptr, code, w, l);
}

}  // namespace otb
