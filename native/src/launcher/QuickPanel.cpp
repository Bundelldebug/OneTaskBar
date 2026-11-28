#include "launcher/QuickPanel.h"

#include <powrprof.h>

#include <algorithm>
#include <cmath>
#include <set>

#include "core/Json.h"
#include "core/Log.h"
#include "search/SearchData.h"
#include "shell/AppWindows.h"
#include "shell/Pins.h"
#include "system/AudioWatcher.h"
#include "system/Brightness.h"
#include "system/DoNotDisturb.h"
#include "system/Radios.h"
#include "system/PowerMode.h"
#include "shell/Icons.h"
#include "ui/ArtworkPalette.h"
#include "ui/BatteryPill.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"

namespace otb {

using draw::Label;
using draw::TextWidth;

namespace {

// DIPs, from the C# QuickWindow / QuickGridSurface / QuickWidgetBoard (UI 9.5, non-Dex).
constexpr float kWidth = 380, kHeight = 650, kRadius = 30;
constexpr float kLeft = 18, kTop = 19, kRight = 18, kBottom = 14;
constexpr float kHeader = 47, kHeaderGap = 12, kFooter = 31, kFooterGap = 9;
constexpr float kGap = 10, kControl = 60;
constexpr UINT_PTR kClockTimer = 81, kWaveTimer = 82;
constexpr double kPi = 3.14159265358979323846;

D2D1_COLOR_F Argb(int a, int r, int g, int b) { return D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }
// Glass95.FlatCard (the 9.5 tiles are flat glass), FlatInactive (an off toggle), ControlWhite / OnLight (an on one).
D2D1_COLOR_F FlatCard() { return Argb(0x3A, 0x1C, 0x2B, 0x3B); }
D2D1_COLOR_F FlatInactive() { return Argb(0x47, 0x18, 0x26, 0x34); }
D2D1_COLOR_F ControlWhite() { return Argb(0xFF, 0xF4, 0xF8, 0xF5); }
D2D1_COLOR_F OnLight() { return Argb(0xFF, 25, 34, 30); }

struct Spec {
    const wchar_t* key;
    const char* icon;
    const wchar_t* title;
};
// QuickActionCatalog.BaseSpecs.
const Spec kSpecs[] = {
    {L"mute", "volume", L"음소거"},          {L"theme", "moon", L"다크 모드"},           {L"dnd", "dnd", L"방해 금지"},
    {L"efficiency", "leaf", L"전력 절약"},   {L"awake", "window", L"화면 유지"},          {L"wifi", "wifi", L"Wi-Fi"},
    {L"bluetooth", "bluetooth", L"블루투스"}, {L"animations", "play", L"독 애니메이션"},   {L"startup", "startup", L"자동 실행"},
    {L"slider-scroll", "scroll", L"스크롤 조절"}, {L"buds", "bluetooth", L"Galaxy Buds"}, {L"devices", "devices", L"주변 기기 연결"},
    {L"windows", "windows-settings", L"Windows 설정"}, {L"capture", "screenshot", L"화면 캡처"}, {L"manager", "task-manager", L"작업 관리자"},
    {L"ai-select", "smart-select", L"AI 셀렉트"}, {L"quick-share", "quick-share", L"퀵 쉐어"}, {L"second-screen", "second-screen", L"세컨드 스크린"},
    {L"storage-share", "storage-share", L"저장공간 공유"}, {L"camera-share", "camera-share", L"카메라 공유"}, {L"night-light", "night-light", L"야간 모드"},
};

const Spec* Find(const std::wstring& key) {
    for (const auto& spec : kSpecs)
        if (key == spec.key) return &spec;
    return nullptr;
}

}  // namespace

QuickPanel::QuickPanel() : LauncherPanel(L"One TaskBar · Native quick settings", kRadius, Style::Appear) {}

QuickPanel::~QuickPanel() = default;

void QuickPanel::LoadLayout() {
    layout.clear();
    Json saved = Json::ReadFile(LegacyDataFolder() + L"\\quick-layout-9.json");
    for (const auto& row : saved.Items()) {
        if (row["Hidden"].Bool()) continue;
        Slot slot;
        slot.key = row["Key"].String();
        slot.x = int(row["X"].Number());
        slot.y = int(row["Y"].Number());
        slot.columns = std::max(1, int(row["Columns"].Number(1)));
        slot.rows = std::max(1, int(row["Rows"].Number(1)));
        if (!slot.key.empty()) layout.push_back(slot);
    }
    if (layout.empty()) {
        // QuickWidgetLayout.Defaults, the arrangement a new installation starts with.
        layout = {{L"wifi", 0, 0, 2, 1},       {L"bluetooth", 2, 0, 2, 1}, {L"toggles", 0, 1, 4, 1}, {L"brightness", 0, 2, 3, 1},
                  {L"theme", 3, 2, 1, 1},      {L"volume", 0, 3, 3, 1},    {L"mute", 3, 3, 1, 1},    {L"media", 0, 4, 4, 2},
                  {L"devices", 0, 6, 2, 1},    {L"buds", 2, 6, 2, 1},      {L"windows", 0, 7, 2, 1}, {L"capture", 2, 7, 2, 1}};
    }
    // The toggle group: the saved order without the ones taken out of it.
    members.clear();
    Json order = Json::ReadFile(LegacyDataFolder() + L"\\quick-toggle-order-9.json");
    std::set<std::wstring> outside;
    for (const auto& key : order["Outside"].Items()) outside.insert(key.String());
    for (const auto& key : order["Order"].Items())
        if (!outside.count(key.String()) && Find(key.String())) members.push_back(key.String());
    if (members.empty()) members = {L"mute", L"theme", L"dnd", L"efficiency", L"manager", L"awake", L"startup", L"animations"};
}

std::vector<QuickPanel::Slot> QuickPanel::Presented() const {
    // QuickWidgetBoard.PresentLayout: an idle 4x2 media row shrinks to one row and what is below moves up; the
    // expanded toggle group takes four rows.
    std::vector<Slot> shown = layout;
    for (auto& media : shown) {
        if (media.key != L"media" || this->media.active || media.columns != 4 || media.rows != 2) continue;
        int below = media.y + 2;
        media.rows = 1;
        for (auto& other : shown)
            if (other.y >= below) --other.y;
        break;
    }
    if (expanded)
        for (auto& toggles : shown) {
            if (toggles.key != L"toggles") continue;
            int grow = 4 - toggles.rows, from = toggles.y + toggles.rows;
            toggles.rows = 4;
            for (auto& other : shown)
                if (&other != &toggles && other.y >= from) other.y += grow;
            break;
        }
    return shown;
}

void QuickPanel::Load() {
    LoadLayout();
    expanded = false;
    scroll = 0;
    HWND window = surface.Handle();
    if (!audio) audio.reset(new AudioWatcher(window));
    audio->Read(volume, muted);
    if (!brightness) brightness.reset(new Brightness(window));
    brightness->Refresh();
    light = brightness->Last();
    if (!session) session.reset(new MediaSession(window));
    if (!probeMedia) media = session->Read();
    // The wave starts flat each time the panel opens and grows in once it shows (the first timer tick).
    waveStrength = waveFrom = waveTarget = 0;
    if (media.active && media.playing && !waveRunning) {
        waveStart = GetTickCount64();
        SetTimer(window, kWaveTimer, 33, nullptr);
        waveRunning = true;
    }
    if (!wifi) wifi.reset(new WifiWatcher(window));
    network = wifi->Read();
    if (!radios) radios.reset(new Radios(window));
    radio = radios->Read();
    if (!disturb) disturb.reset(new DoNotDisturb(window));
    quiet = disturb->Read();
    disturb->Refresh();
    // The Samsung settings key shows only when the app is installed (QuickGridState: samsung.Visibility).
    samsungSettings.clear();
    for (const auto& app : LoadCatalog())
        if (app.appId.rfind(L"SAMSUNGELECTRONICSCO.LTD.SamsungSettings", 0) == 0) {
            samsungSettings = app.appId;
            break;
        }
    SetTimer(window, kClockTimer, 1000 - GetTickCount() % 1000 + 10, nullptr);
}

D2D1_SIZE_F QuickPanel::Preferred() {
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float sh = (info.rcMonitor.bottom - info.rcMonitor.top) / surface.Scale();
    // ToggleQuick: 380 wide, min(650, max(320, screen - 100)) high.
    return D2D1::SizeF(kWidth, std::min(kHeight, std::max(320.f, sh - 100)));
}

D2D1_POINT_2F QuickPanel::Position(float w, float h, float sw, float sh, const D2D1_RECT_F&) {
    // DockGeometry.Popup (bottom edge): 12 from the right, PopupInset (dock band 68 + 8) above the bottom.
    float x = sw - w - 12, y = sh - h - 76;
    return D2D1::Point2F(std::max(12.f, std::min(sw - w - 12, x)), std::max(12.f, std::min(sh - h - 12, y)));
}

bool QuickPanel::On(const std::wstring& key) const {
    if (key == L"mute") return muted;
    if (key == L"efficiency") return powermode::Efficient();
    if (key == L"wifi") return radio.known ? radio.wifiOn : network.connected;
    if (key == L"bluetooth") return radio.known && radio.bluetoothOn;
    if (key == L"dnd") return quiet.enabled;
    return false;
}

void QuickPanel::Content(ID2D1DeviceContext* context) {
    float right = width - kRight;
    // Header: the time (23 semibold, H:mm:ss) over the date (11, M월 d일 dddd); the keys at the right (32, glyph 21).
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t time[32], date[64], day[32] = L"";
    swprintf(time, ARRAYSIZE(time), L"%d:%02d:%02d", now.wHour, now.wMinute, now.wSecond);
    GetDateFormatEx(L"ko-KR", 0, &now, L"dddd", day, ARRAYSIZE(day), nullptr);
    swprintf(date, ARRAYSIZE(date), L"%d월 %d일 %ls", now.wMonth, now.wDay, day);
    float headerTop = kTop, headerLeft = kLeft + 4, headerRight = right - 2;
    float timeHeight = draw::TextHeight(time, 23, DWRITE_FONT_WEIGHT_SEMI_BOLD, 300, 60), dateHeight = draw::TextHeight(date, 11, DWRITE_FONT_WEIGHT_NORMAL, 300, 40);
    float blockTop = headerTop + (kHeader - timeHeight - dateHeight) / 2;
    D2D1_RECT_F clock = D2D1::RectF(headerLeft, headerTop, headerLeft + std::max(TextWidth(time, 23, DWRITE_FONT_WEIGHT_SEMI_BOLD), TextWidth(date, 11, DWRITE_FONT_WEIGHT_NORMAL)),
                                    headerTop + kHeader);
    Press(context, kClock, clock, [&] {
        Label(context, time, 23, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(headerLeft, blockTop, headerRight, blockTop + timeHeight),
              material::Text(), false, true);
        Label(context, date, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(headerLeft, blockTop + timeHeight, headerRight, blockTop + timeHeight + dateHeight), material::Muted(), false, true);
    });
    std::vector<std::pair<int, const char*>> tools;
    if (!samsungSettings.empty()) tools.emplace_back(kSamsung, "settings");
    tools.emplace_back(kPower, "power");
    tools.emplace_back(kHome, "home");
    float x = headerRight - 32 * tools.size();
    for (const auto& [id, glyph] : tools) {
        D2D1_RECT_F key = D2D1::RectF(x, headerTop + (kHeader - 32) / 2, x + 32, headerTop + (kHeader + 32) / 2);
        Press(context, id, key, [&] { glyphs::Draw(context, glyph, material::Text(), D2D1::Point2F(key.left + 16, key.top + 16), 21); });
        x += 32;
    }

    // Footer: the battery (62 x 25), "배치 편집" (11 pt, padding 10 3, card face) in the middle, "알림  ›" at the right.
    float footer = height - kBottom - kFooter;
    bool connected = false;
    int level = BatteryLevel(connected);
    if (level >= 0) {
        D2D1_RECT_F pill = D2D1::RectF(kLeft + 3, footer + 3, kLeft + 3 + 62, footer + 28);
        Press(context, kBattery, pill, [&] { DrawBatteryPill(context, pill, level, connected); });
    }
    std::wstring editText = L"배치 편집";
    float editWidth = TextWidth(editText, 11, DWRITE_FONT_WEIGHT_NORMAL) + 20;
    D2D1_RECT_F edit = D2D1::RectF((width - editWidth) / 2, footer, (width + editWidth) / 2, footer + kFooter);
    Press(context, kEdit, edit, [&] {
        material::Card(context, edit, kFooter / 2);
        Label(context, editText, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, edit, material::Text(), false);
    });
    std::wstring noticeText = L"알림  ›";
    float noticeWidth = TextWidth(noticeText, 13, DWRITE_FONT_WEIGHT_NORMAL) + 8;
    D2D1_RECT_F notices = D2D1::RectF(right - 3 - noticeWidth, footer, right - 3, footer + kFooter);
    Press(context, kNotices, notices, [&] {
        Label(context, noticeText, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(notices.left + 8, notices.top, notices.right + 4, notices.bottom),
              material::Text(), false);
    });

    // The board, scrolled between the header and the footer: four columns (step (344 + 10) / 4), rows of 60 + 10.
    float boardTop = kTop + kHeader + kHeaderGap, boardBottom = footer - kFooterGap;
    float inner = width - kLeft - kRight, step = (inner + kGap) / 4, rowStep = std::min(kControl, step - kGap) + kGap;
    auto shown = Presented();
    int rows = 0;
    for (const auto& slot : shown) rows = std::max(rows, slot.y + slot.rows);
    boardHeight = std::max(0.f, rows * rowStep - kGap);
    viewHeight = boardBottom - boardTop;
    scroll = std::clamp(scroll, 0.f, std::max(0.f, boardHeight - viewHeight));
    context->PushAxisAlignedClip(D2D1::RectF(0, boardTop, width, boardBottom), D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t i = 0; i < shown.size(); ++i) {
        const Slot& slot = shown[i];
        float w = slot.columns == 1 ? std::min(step - kGap, rowStep - kGap) : slot.columns * step - kGap;
        float left = kLeft + slot.x * step + (slot.columns == 1 ? (step - kGap - w) / 2 : 0);
        float top = boardTop + slot.y * rowStep - scroll;
        D2D1_RECT_F rect = D2D1::RectF(left, top, left + w, top + slot.rows * rowStep - kGap);
        if (rect.bottom < boardTop || rect.top > boardBottom) continue;
        if (slot.key == L"brightness" || slot.key == L"volume") {
            DrawSlider(context, slot.key, rect);
            continue;
        }
        // QuickWidgetFrame: flat card, round ends for one row or one column, else at most 32.
        float h = rect.bottom - rect.top, corner = slot.columns == 1 || slot.rows == 1 ? std::min(w, h) / 2 : std::min(32.f, std::min(w, h) / 2);
        Com<ID2D1SolidColorBrush> card;
        context->CreateSolidColorBrush(FlatCard(), card.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(rect, corner, corner), card.Get());
        if (slot.key == L"toggles") DrawToggles(context, rect);
        else if (slot.key == L"media") DrawMedia(context, rect);
        else DrawTile(context, slot, int(i), rect);
    }
    context->PopAxisAlignedClip();
}

void QuickPanel::DrawTile(ID2D1DeviceContext* context, const Slot& slot, int index, const D2D1_RECT_F& rect) {
    const Spec* spec = Find(slot.key);
    if (!spec) return;
    float w = rect.right - rect.left, h = rect.bottom - rect.top;
    bool solo = slot.columns == 1 && slot.rows == 1, tall = slot.rows > 1;
    // QuickWidgetTile.Place: a solo tile is all toggle (min(w, h) - 2, glyph 25); a wide one has a 42 toggle 7 in from
    // the left (glyph 22) and the words 18 after it.
    float size = solo ? std::max(28.f, std::min(w, h) - 2) : std::min(42.f, std::max(28.f, std::min(w - 12, h - 10)));
    float cx = solo ? (rect.left + rect.right) / 2 : rect.left + (tall ? 5 : 7) + size / 2;
    float cy = tall ? rect.top + 7 + size / 2 : (rect.top + rect.bottom) / 2;
    bool on = On(slot.key);
    std::wstring title = spec->title, caption;
    // QuickGridState: the network's name, else "연결 안 됨" while on and "꺼짐" while off; Bluetooth "연결 안 됨" / "꺼짐"
    // once its radio is known (the Buds caption is not native yet), else "연결 설정".
    bool wifiOn = radio.known ? radio.wifiOn : network.present;
    if (slot.key == L"wifi") caption = network.connected ? network.network : wifiOn ? L"연결 안 됨" : L"꺼짐";
    else if (slot.key == L"bluetooth") caption = !radio.known || !radio.bluetoothPresent ? L"연결 설정" : radio.bluetoothOn ? L"연결 안 됨" : L"꺼짐";
    if (!solo) {
        Press(context, kTiles + index, rect, [&] {
            float wordsLeft = rect.left + size + 18, wordsRight = rect.right - 8;
            float nameHeight = draw::TextHeight(title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, 300, 40);
            float captionHeight = caption.empty() ? 0 : draw::TextHeight(caption, 10.5f, DWRITE_FONT_WEIGHT_NORMAL, 300, 40);
            float top = (rect.top + rect.bottom - nameHeight - captionHeight) / 2;
            Label(context, title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(wordsLeft, top, wordsRight, top + nameHeight), material::Text(),
                  false, true);
            if (!caption.empty())
                Label(context, caption, 10.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                      D2D1::RectF(wordsLeft, top + nameHeight, wordsRight, top + nameHeight + captionHeight), material::Muted(), false, true);
        });
    }
    D2D1_RECT_F circle = D2D1::RectF(cx - size / 2, cy - size / 2, cx + size / 2, cy + size / 2);
    Press(context, (solo ? kTiles : kCircles) + index, circle, [&] {
        Com<ID2D1SolidColorBrush> fill;
        context->CreateSolidColorBrush(on ? ControlWhite() : FlatInactive(), fill.Put());
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), size / 2, size / 2), fill.Get());
        std::string glyph = spec->icon;
        if (slot.key == L"mute") glyph = muted ? "mute" : "volume";
        WifiMark mark;
        mark.bars = network.quality >= 75 ? 3 : network.quality >= 40 ? 2 : network.quality > 0 ? 1 : 0;
        glyphs::Draw(context, glyph, on ? OnLight() : material::Text(), D2D1::Point2F(cx, cy), solo ? 25.f : 22.f, slot.key == L"wifi" ? &mark : nullptr);
    });
}

void QuickPanel::DrawToggles(ID2D1DeviceContext* context, const D2D1_RECT_F& rect) {
    // The toggle group: a 4-column grid (inset 3) of 48 circles with a 24 glyph; folded it shows the first row, and a
    // 27 x 2.5 #88FFFFFF bar at the bottom unfolds it.
    float cell = (rect.right - rect.left - 6) / 4;
    size_t count = expanded ? members.size() : std::min<size_t>(4, members.size());
    float rowHeight = expanded ? 86 : rect.bottom - rect.top;
    float top = expanded ? rect.top + 12 : rect.top;
    for (size_t i = 0; i < count; ++i) {
        const Spec* spec = Find(members[i]);
        if (!spec) continue;
        float cx = rect.left + 3 + cell * (i % 4 + .5f), cy = top + rowHeight * (i / 4) + (expanded ? 24 : rowHeight / 2);
        bool on = On(members[i]);
        D2D1_RECT_F circle = D2D1::RectF(cx - 24, cy - 24, cx + 24, cy + 24);
        Press(context, kToggles + int(i), circle, [&] {
            Com<ID2D1SolidColorBrush> fill;
            context->CreateSolidColorBrush(on ? ControlWhite() : FlatInactive(), fill.Put());
            context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 24, 24), fill.Get());
            std::string glyph = spec->icon;
            if (members[i] == L"mute") glyph = muted ? "mute" : "volume";
            glyphs::Draw(context, glyph, on ? OnLight() : material::Text(), D2D1::Point2F(cx, cy), 24);
        });
        if (expanded)
            Label(context, spec->title, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(cx - cell / 2, cy + 26, cx + cell / 2, cy + 42), material::Muted(),
                  false, true);
    }
    float mid = (rect.left + rect.right) / 2;
    D2D1_RECT_F handle = D2D1::RectF(mid - 26, rect.bottom - 13, mid + 26, rect.bottom);
    Press(context, kExpand, handle, [&] {
        Com<ID2D1SolidColorBrush> bar;
        context->CreateSolidColorBrush(Argb(0x88, 255, 255, 255), bar.Put());
        float y = (handle.top + handle.bottom) / 2;
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(mid - 13.5f, y - 1.25f, mid + 13.5f, y + 1.25f), 1.25f, 1.25f), bar.Get());
    });
}

void QuickPanel::DrawSlider(ID2D1DeviceContext* context, const std::wstring& key, const D2D1_RECT_F& rect) {
    // PillSlider.DrawGlass (LinearFill): the card film capsule, white fill from the left to the value, the soft glass
    // optics, the icon at the left end (44 % of the height) in Text over the track and #35413B over the fill.
    bool isVolume = key == L"volume";
    int value = isVolume ? (muted ? 0 : volume) : std::max(0, light);
    sliderRects[isVolume ? 1 : 0] = rect;
    Spot(isVolume ? kVolume : kBrightness, rect);
    float w = rect.right - rect.left, h = rect.bottom - rect.top, radius = h / 2;
    material::Film(context, rect, radius);
    Com<ID2D1RoundedRectangleGeometry> track;
    Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect, radius, radius), track.Put());
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), track.Get()), nullptr);
    float fillWidth = w * std::clamp(value, 0, 100) / 100.f;
    D2D1_RECT_F filled = D2D1::RectF(rect.left, rect.top, rect.left + fillWidth, rect.bottom);
    float fillRadius = std::min(fillWidth, h) / 2;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(ControlWhite(), brush.Put());
    if (fillWidth > 0) context->FillRoundedRectangle(D2D1::RoundedRect(filled, fillRadius, fillRadius), brush.Get());
    // GlassOptics.Draw(strong: false), light theme: a shade at the bottom and the .65 rim.
    D2D1_RECT_F box = draw::Inset(rect, .65f, .65f);
    D2D1_GRADIENT_STOP depthStops[] = {{0.f, Argb(0, 0, 0, 0)}, {.64f, Argb(0, 0, 0, 0)}, {1.f, Argb(19, 8, 16, 27)}};
    Com<ID2D1GradientStopCollection> depthCollection;
    Com<ID2D1LinearGradientBrush> depth;
    context->CreateGradientStopCollection(depthStops, 3, depthCollection.Put());
    if (depthCollection) context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, box.top), D2D1::Point2F(0, box.bottom)), depthCollection.Get(), depth.Put());
    if (depth) context->FillRectangle(box, depth.Get());
    D2D1_GRADIENT_STOP rimStops[] = {{0.f, Argb(180, 255, 255, 255)}, {.18f, Argb(92, 234, 245, 255)}, {.52f, Argb(12, 215, 231, 250)}, {1.f, Argb(58, 84, 108, 142)}};
    Com<ID2D1GradientStopCollection> rimCollection;
    Com<ID2D1LinearGradientBrush> rim;
    context->CreateGradientStopCollection(rimStops, 4, rimCollection.Put());
    float bw = box.right - box.left, bh = box.bottom - box.top;
    if (rimCollection)
        context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(box.left + bw * .18f, box.top), D2D1::Point2F(box.left + bw * .78f, box.bottom)),
                                           rimCollection.Get(), rim.Put());
    float r = std::min(bw, bh) / 2;
    if (rim) context->DrawRoundedRectangle(D2D1::RoundedRect(box, r, r), rim.Get(), .65f);
    std::string glyph = isVolume ? (muted || volume <= 0 ? "mute" : volume <= 33 ? "volume-low" : "volume") : "brightness";
    D2D1_POINT_2F centre = D2D1::Point2F(rect.left + h * .5f, rect.top + h / 2);
    float icon = h * .44f + 2;
    glyphs::Draw(context, glyph, material::Text(), centre, icon);
    if (fillWidth > 0) {
        Com<ID2D1RoundedRectangleGeometry> clip;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(filled, fillRadius, fillRadius), clip.Put());
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
        glyphs::Draw(context, glyph, Argb(0xFF, 0x35, 0x41, 0x3B), centre, icon);
        context->PopLayer();
    }
    context->PopLayer();
}

static std::wstring Clock(double seconds) {
    // NowBar.Clock: m:ss, h:mm:ss from an hour.
    long long total = std::max(0LL, (long long)std::floor(seconds));
    wchar_t text[32];
    if (total >= 3600) swprintf(text, ARRAYSIZE(text), L"%lld:%02lld:%02lld", total / 3600, total / 60 % 60, total % 60);
    else swprintf(text, ARRAYSIZE(text), L"%lld:%02lld", total / 60, total % 60);
    return text;
}

double QuickPanel::SeekValue() const {
    // 0..1: the dragged value, held for a second after a seek, else the track's moving position.
    if (dragging == 2 || GetTickCount64() < seekUntil) return seekShown;
    return media.duration > 0 ? media.Current() / media.duration : 0;
}

void QuickPanel::UpdateWave() {
    // PillSlider.UpdateWaveClock: the wave grows in over .26 s when playback starts and settles when it stops; a 33 ms
    // timer (the quick card's WaveInterval) redraws while it moves, which also moves the elapsed time on.
    double now = GetTickCount64() / 1000.0;
    bool playing = surface.Visible() && media.active && media.playing && media.duration > 0;
    double target = playing ? 1 : 0;
    if (target != waveTarget) {
        waveFrom = waveStrength;
        waveTarget = target;
        waveAt = now;
    }
    bool needed = playing || waveStrength > .001;
    if (needed && !waveRunning) {
        if (!waveStart) waveStart = GetTickCount64();
        SetTimer(surface.Handle(), kWaveTimer, 33, nullptr);
        waveRunning = true;
    } else if (!needed && waveRunning) {
        KillTimer(surface.Handle(), kWaveTimer);
        waveRunning = false;
    }
}

namespace {

// MediaWave.Height: a sine bump (sin^2 envelope) carrying a travelling ripple, and its slope for the cubic handles.
double WaveHeight(double t, double phase, int layer, double& slope) {
    double angle = kPi * t, frequency = kPi * (4.2 + layer * .6);
    double oscillation = frequency * t - phase * (1 + layer * .12) + layer * 1.8;
    double envelope = std::sin(angle), level = .71 + .29 * std::sin(oscillation);
    slope = kPi * std::sin(2 * angle) * level + envelope * envelope * .29 * frequency * std::cos(oscillation);
    return envelope * envelope * level;
}

// MediaWave.Shape: the filled wave over the elapsed part, from `left` along `length`, resting on `baseline`.
Com<ID2D1PathGeometry> WaveShape(float left, double length, double baseline, double amplitude, double phase, int layer) {
    Com<ID2D1PathGeometry> path;
    Graphics::Instance().D2DFactory()->CreatePathGeometry(path.Put());
    Com<ID2D1GeometrySink> sink;
    if (!path || FAILED(path->Open(sink.Put()))) return path;
    int samples = std::max(16, std::min(64, int(std::ceil(length / 20))));
    double step = 1.0 / samples, previousSlope;
    WaveHeight(0, phase, layer, previousSlope);
    D2D1_POINT_2F previous = D2D1::Point2F(left, float(baseline));
    sink->BeginFigure(previous, D2D1_FIGURE_BEGIN_FILLED);
    for (int i = 1; i <= samples; ++i) {
        double t = i * step, slope, level = WaveHeight(t, phase, layer, slope);
        D2D1_POINT_2F next = D2D1::Point2F(float(left + length * t), float(baseline - amplitude * level));
        double firstY = std::clamp(previous.y - amplitude * previousSlope * step / 3, baseline - amplitude, baseline);
        double secondY = std::clamp(next.y + amplitude * slope * step / 3, baseline - amplitude, baseline);
        sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(float(previous.x + length * step / 3), float(firstY)),
                                            D2D1::Point2F(float(next.x - length * step / 3), float(secondY)), next));
        previous = next;
        previousSlope = slope;
    }
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    return path;
}

D2D1_COLOR_F WithAlpha(D2D1_COLOR_F color, float alpha) {
    color.a = alpha;
    return color;
}

}  // namespace

void QuickPanel::DrawWave(ID2D1DeviceContext* context, const D2D1_RECT_F& bar, double value, bool enabled) {
    // PillSlider.DrawWave: a 3.2 track (#608E9695) 12 in from both ends, the elapsed part in the progress colour (3.6)
    // with three wave layers above it while playing, and the dot (three glow rings, white 6, colour 4.4).
    constexpr float kInset = 12;
    float width = bar.right - bar.left, height = bar.bottom - bar.top;
    float y = bar.top + std::max(6.f, height - 7), span = std::max(0.f, width - 2 * kInset);
    float length = span * float(std::clamp(value, 0.0, 1.0)), x = bar.left + kInset + length;
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(Argb(0x60, 0x8E, 0x96, 0x95), brush.Put());
    context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bar.left + kInset, y - 1.6f, bar.left + kInset + span, y + 1.6f), 1.6f, 1.6f), brush.Get());
    D2D1_COLOR_F accent = progressColor;
    if (waveStrength > .001 && length > 0) {
        double phase = (GetTickCount64() - waveStart) / 1000.0 * 2.7;
        D2D1_COLOR_F light = D2D1::ColorF((accent.r + 1) / 2, (accent.g + 1) / 2, (accent.b + 1) / 2, 112 / 255.f);
        D2D1_COLOR_F layers[] = {light, Argb(144, 255, 255, 255), WithAlpha(accent, 144 / 255.f)};
        for (int layer = 0; layer < 3; ++layer) {
            auto shape = WaveShape(bar.left + kInset, length, y, std::max(0.f, y - bar.top - 3) * (1 - layer * .14) * waveStrength, phase, layer);
            brush->SetColor(layers[layer]);
            if (shape) context->FillGeometry(shape.Get(), brush.Get());
        }
    }
    if (length > 0) {
        brush->SetColor(accent);
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bar.left + kInset, y - 1.8f, bar.left + kInset + length, y + 1.8f), 1.8f, 1.8f), brush.Get());
    }
    if (!enabled) return;
    const float glow[] = {15, 36, 64};
    for (int i = 0; i < 3; ++i) {
        brush->SetColor(WithAlpha(accent, glow[i] / 255.f));
        context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 10.f - i * 2, 10.f - i * 2), brush.Get());
    }
    brush->SetColor(ControlWhite());
    context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 6, 6), brush.Get());
    brush->SetColor(accent);
    context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 4.4f, 4.4f), brush.Get());
}

void QuickPanel::DrawPlayer(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float corner) {
    // The modern dense MediaPlayerView (MediaPlayerModern, CompactMedia, no poster) in the 4 x 2 widget: margin 14 8;
    // rows {16, 24, 30, 28} plus a share of the height over 98 (.125, 0, .375, .5): the output route, the centred
    // "title · artist", the wave timeline with times under it, and shuffle at the left of previous / play / next.
    // Behind it the cover fills the card under a tone made from it (ArtworkPalette.PlayerSurface, .94).
    float w = rect.right - rect.left, h = rect.bottom - rect.top;
    if (coverSource.Get() != media.cover.Get() || coverContext != context) {
        coverSource = media.cover;
        coverContext = context;
        coverBitmap.Reset();
        if (media.cover) context->CreateBitmapFromWicBitmap(media.cover.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(coverBitmap.Put()));
        ArtworkPalette palette = ArtworkPalette::Read(media.cover.Get());
        progressColor = palette.progress;
        toneColor = palette.background;
    }
    if (coverBitmap) {
        Com<ID2D1RoundedRectangleGeometry> shape;
        Graphics::Instance().D2DFactory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect, corner, corner), shape.Put());
        context->PushLayer(D2D1::LayerParameters1(rect, shape.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), .94f), nullptr);
        D2D1_SIZE_F size = coverBitmap->GetSize();
        float scale = std::max(w / size.width, h / size.height);
        float sw = w / scale, sh = h / scale;
        D2D1_RECT_F source = D2D1::RectF((size.width - sw) / 2, (size.height - sh) / 2, (size.width + sw) / 2, (size.height + sh) / 2);
        context->DrawBitmap(coverBitmap.Get(), rect, 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, &source);
        D2D1_COLOR_F tone = D2D1::ColorF(std::round(toneColor.r * 255 * .2f) / 255, std::round(toneColor.g * 255 * .2f) / 255, std::round(toneColor.b * 255 * .2f) / 255);
        D2D1_GRADIENT_STOP stops[] = {{0.f, WithAlpha(tone, 176 / 255.f)}, {1.f, WithAlpha(tone, 196 / 255.f)}};
        Com<ID2D1GradientStopCollection> collection;
        Com<ID2D1LinearGradientBrush> tint;
        context->CreateGradientStopCollection(stops, 2, collection.Put());
        if (collection)
            context->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, rect.top), D2D1::Point2F(0, rect.bottom)), collection.Get(), tint.Put());
        if (tint) context->FillRectangle(rect, tint.Get());
        context->PopLayer();
    }
    D2D1_COLOR_F ink = ControlWhite();
    float contentHeight = std::max(98.f, std::min(196.f, h - 16)), extra = std::max(0.f, contentHeight - 98);
    float rows[] = {16 + extra * .125f, 24, 30 + extra * .375f, 28 + extra * .5f};
    float left = rect.left + 14, right = rect.right - 14, width = right - left;
    float y0 = rect.top + 8 + (h - 16 - contentHeight) / 2, y1 = y0 + rows[0], y2 = y1 + rows[1], y3 = y2 + rows[2];

    // The route: device glyph (14) in a 22 column, the output's name (10, semibold), the output key (28, glyph 19) in 36.
    std::wstring output = audio ? audio->DeviceName() : L"";
    if (output.empty()) output = L"오디오 출력";
    bool phones = output.find(L"Buds") != std::wstring::npos || output.find(L"buds") != std::wstring::npos || output.find(L"헤드") != std::wstring::npos ||
                  output.find(L"이어") != std::wstring::npos;
    float routeY = y0 + rows[0] / 2;
    glyphs::Draw(context, phones ? "headphones" : "volume", ink, D2D1::Point2F(left + 11, routeY), 14);
    Label(context, output, 10, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left + 22, y0 - 2, right - 36, y0 + rows[0] + 2), ink, false);
    D2D1_RECT_F outputKey = D2D1::RectF(right - 32, routeY - 14, right - 4, routeY + 14);
    Press(context, kMediaOutput, outputKey, [&] { glyphs::Draw(context, "audio-output", ink, D2D1::Point2F(right - 18, routeY), 19); });

    // The title line: the source app's logo (font + 5 wide, 4 before the words) and "title · artist", centred, 13 semibold.
    std::wstring title = media.artist.empty() ? media.title : media.title + L" · " + media.artist;
    if (media.title.empty()) title = L"미디어";
    float room = std::max(1.f, width - 8), symbol = 0;
    ID2D1Bitmap* logo = media.appId.empty() ? nullptr : Icons::Get(context, L"shell:AppsFolder\\" + media.appId, int(std::lround(14 * surface.Scale())));
    if (logo) symbol = 13 + 5;
    float titleWidth = std::min(TextWidth(title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 1, std::max(1.f, room - symbol));
    float lineLeft = left + (width - symbol - titleWidth) / 2, titleY = y1 + rows[1] / 2;
    if (logo) context->DrawBitmap(logo, D2D1::RectF(lineLeft, titleY - 7, lineLeft + 14, titleY + 7), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    Label(context, title, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(lineLeft + symbol, y1, lineLeft + symbol + titleWidth, y1 + rows[1]), ink, false);

    // The timeline: the wave bar (the row less 2 above and the 10-high times), the times under it (10, white).
    float times = 10, barHeight = std::max(16.f, rows[2] - times - 2);
    seekRect = D2D1::RectF(left, y2 + 2, right, y2 + 2 + barHeight);
    bool seekable = media.canSeek && media.duration > 0;
    if (seekable) Spot(kMediaSeek, seekRect);
    double value = SeekValue();
    DrawWave(context, seekRect, value, seekable);
    std::wstring elapsed = media.duration > 0 ? Clock(value * media.duration) : L"실시간";
    std::wstring total = media.duration > 0 ? Clock(media.duration) : L"";
    float timesTop = y2 + rows[2] - times;
    Label(context, elapsed, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left, timesTop - 1, left + width / 2, timesTop + 14), ink, false, true);
    if (!total.empty())
        Label(context, total, 10, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing, D2D1::RectF(left + width / 2, timesTop - 1, right, timesTop + 14), ink, false, true);

    // The transport: previous 28, play 32 and next 28 (#24FFFFFF circles, 16 apart) centred; shuffle (18 to 26, glyph
    // 18) at the left, #54FFFFFF while shuffling; a key the app does not allow at .35.
    float cy = y3 + rows[3] / 2, small = 28, big = 32, gap = 16;
    if (h < 128) {
        small = 24;
        big = 26;
    }
    float shuffle = std::max(18.f, std::min(26.f, (width - (small * 2 + big + gap * 2)) / 2));
    float mid = (left + right) / 2;
    Com<ID2D1SolidColorBrush> face;
    context->CreateSolidColorBrush(Argb(0x24, 255, 255, 255), face.Put());
    auto key = [&](int id, const char* glyph, float cx, float size, float glyphSize, bool allowed, bool selected, bool round) {
        D2D1_RECT_F box = D2D1::RectF(cx - size / 2, cy - size / 2, cx + size / 2, cy + size / 2);
        Press(context, id, box, [&] {
            float alpha = allowed ? 1 : .35f;
            if (round) {
                face->SetColor(Argb(0x24, 255, 255, 255));
                face->SetOpacity(alpha);
                context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), size / 2, size / 2), face.Get());
            } else if (selected) {
                face->SetColor(Argb(0x54, 255, 255, 255));
                face->SetOpacity(alpha);
                context->FillRoundedRectangle(D2D1::RoundedRect(box, 13, 13), face.Get());
            }
            face->SetOpacity(1);
            glyphs::Draw(context, glyph, WithAlpha(ink, alpha), D2D1::Point2F(cx, cy), glyphSize);
        });
    };
    key(kMediaShuffle, "shuffle", left + shuffle / 2, shuffle, 18, media.canShuffle, media.shuffling, false);
    key(kMediaPrevious, "previous", mid - big / 2 - gap - small / 2, small, 18, media.canPrevious, false, true);
    key(kMediaPlay, media.playing ? "pause" : "play", mid, big, 20, media.canPlay, false, true);
    key(kMediaNext, "next", mid + big / 2 + gap + small / 2, small, 18, media.canNext, false, true);
}

void QuickPanel::DrawMedia(ID2D1DeviceContext* context, const D2D1_RECT_F& rect) {
    if (media.active && rect.bottom - rect.top > 90) {
        float w = rect.right - rect.left, h = rect.bottom - rect.top;
        DrawPlayer(context, rect, std::min(32.f, std::min(w, h) / 2));
        return;
    }
    // The one-row media widget (miniMedia, margin 10 5 8 5): a 36 cover (radius 10) in a 46 column, the title at 12 pt,
    // play/pause (35) while something plays, and the output key (28) when the widget is three columns or more.
    float cy = (rect.top + rect.bottom) / 2, left = rect.left + 10, rightEdge = rect.right - 8;
    D2D1_RECT_F art = D2D1::RectF(left + 5, cy - 18, left + 41, cy + 18);
    Press(context, kMediaArt, art, [&] {
        Com<ID2D1SolidColorBrush> blank;
        context->CreateSolidColorBrush(FlatInactive(), blank.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(art, 10, 10), blank.Get());
        glyphs::Draw(context, "volume", material::Text(), D2D1::Point2F((art.left + art.right) / 2, cy), 22);
    });
    float outputLeft = rightEdge - 28, playLeft = media.active ? outputLeft - 35 : outputLeft;
    std::wstring title = media.active ? (media.artist.empty() ? media.title : media.title + L" · " + media.artist) : L"재생 중인 미디어 없음";
    Label(context, title, 12, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(left + 46, rect.top, playLeft - 4, rect.bottom), material::Text(), false);
    if (media.active) {
        D2D1_RECT_F play = D2D1::RectF(playLeft, cy - 16, playLeft + 35, cy + 16);
        Press(context, kMediaPlay, play, [&] { glyphs::Draw(context, media.playing ? "pause" : "play", material::Text(), D2D1::Point2F(playLeft + 17.5f, cy), 22); });
    }
    D2D1_RECT_F output = D2D1::RectF(outputLeft - 2, cy - 16, outputLeft + 30, cy + 16);
    Press(context, kMediaOutput, output, [&] { glyphs::Draw(context, "audio-output", material::Text(), D2D1::Point2F(outputLeft + 14, cy), 21); });
}

void QuickPanel::Toggle(const std::wstring& key) {
    if (key == L"mute") {
        if (audio) audio->SetMuted(!muted);
    } else if (key == L"efficiency") {
        if (!powermode::SetEfficient(!powermode::Efficient())) Log("quick", "power mode did not change");
        Render();
    } else if (key == L"wifi" || key == L"bluetooth") {
        // C# ToggleRadio: the radio itself; without one (or before the list is read) Windows settings opens.
        bool isWifi = key == L"wifi";
        if (radios && radio.known && (isWifi ? radio.wifiPresent : radio.bluetoothPresent)) radios->Toggle(isWifi);
        else shell::Open(isWifi ? L"ms-settings:network-wifi" : L"ms-settings:bluetooth");
    } else if (key == L"dnd") {
        if (disturb) disturb->Toggle();
    } else {
        Shortcut(key);
    }
}

void QuickPanel::Shortcut(const std::wstring& key) {
    // QuickActionCatalog.Invoke for the shortcuts; the panels the C# app opens for some of them are not native yet,
    // so those open the matching Windows page.
    std::wstring target;
    if (key == L"windows") target = L"ms-settings:";
    else if (key == L"capture") target = L"ms-screenclip:";
    else if (key == L"manager") target = L"taskmgr.exe";
    else if (key == L"night-light") target = L"ms-settings:nightlight";
    else if (key == L"devices" || key == L"buds") target = L"ms-settings:bluetooth";
    else if (key == L"wifi") target = L"ms-settings:network-wifi";
    else if (key == L"bluetooth") target = L"ms-settings:bluetooth";
    if (target.empty()) {
        Log("quick", "not native yet: " + Narrow(key));
        return;
    }
    Close();
    shell::Open(target);
}

void QuickPanel::PowerMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"잠금");
    AppendMenuW(menu, MF_STRING, 2, L"절전");
    AppendMenuW(menu, MF_STRING, 3, L"전원 끄기");
    AppendMenuW(menu, MF_STRING, 4, L"다시 시작");
    POINT at;
    GetCursorPos(&at);
    int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_TOPALIGN | TPM_RIGHTALIGN, at.x, at.y, 0, surface.Handle(), nullptr);
    DestroyMenu(menu);
    if (!choice) return;
    Close();
    if (choice == 1) {
        LockWorkStation();
    } else if (choice == 2) {
        SetSuspendState(FALSE, FALSE, FALSE);
    } else {
        HANDLE token;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
            TOKEN_PRIVILEGES privileges{};
            privileges.PrivilegeCount = 1;
            LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &privileges.Privileges[0].Luid);
            privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr);
            CloseHandle(token);
        }
        ExitWindowsEx(choice == 3 ? EWX_SHUTDOWN | EWX_POWEROFF : EWX_REBOOT, SHTDN_REASON_FLAG_PLANNED);
    }
}

void QuickPanel::ProbeMedia() {
    probeMedia = true;
    MediaSession::State sample;
    sample.active = sample.playing = sample.canPlay = sample.canPrevious = sample.canNext = sample.canSeek = sample.canShuffle = true;
    sample.title = L"中央に表示する曲名";
    sample.artist = L"아티스트";
    sample.duration = 214;
    sample.position = 103;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    sample.sampled = (INT64(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    // ArtworkPalette.Sample(rgb(210, 38, 144)): a 16 px square of one colour.
    std::vector<BYTE> pixels(16 * 16 * 4);
    for (size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i] = 144;
        pixels[i + 1] = 38;
        pixels[i + 2] = 210;
        pixels[i + 3] = 255;
    }
    Com<IWICBitmap> cover;
    if (SUCCEEDED(Graphics::Instance().Wic()->CreateBitmapFromMemory(16, 16, GUID_WICPixelFormat32bppPBGRA, 64, UINT(pixels.size()), pixels.data(), cover.Put()))) {
        sample.cover = Com<IWICBitmapSource>(cover.Get());
        cover->AddRef();
    }
    media = sample;
}

bool QuickPanel::Enabled(int id) const {
    // MediaPlayerView: the keys follow what the playing app allows.
    switch (id) {
    case kMediaPlay:
        return !media.active || media.canPlay;
    case kMediaPrevious:
        return media.canPrevious;
    case kMediaNext:
        return media.canNext;
    case kMediaShuffle:
        return media.canShuffle;
    default:
        return true;
    }
}

void QuickPanel::Pressed(int id) {
    auto shown = Presented();
    if (id >= kToggles) {
        size_t index = id - kToggles;
        if (index < members.size()) Toggle(members[index]);
        return;
    }
    if (id >= kTiles && id < kToggles) {
        bool circle = id >= kCircles;
        size_t index = circle ? id - kCircles : id - kTiles;
        if (index >= shown.size()) return;
        const auto& key = shown[index].key;
        bool solo = shown[index].columns == 1 && shown[index].rows == 1;
        if (circle || solo) Toggle(key);
        else Shortcut(key);
        return;
    }
    switch (id) {
    case kExpand:
        expanded = !expanded;
        ResetPresses();
        Render();
        break;
    case kSamsung:
        Close();
        LaunchApp(samsungSettings, L"");
        break;
    case kPower:
        PowerMenu();
        break;
    case kBattery:
        Close();
        shell::Open(L"ms-settings:batterysaver");
        break;
    case kMediaPrevious:
        if (session) session->Previous();
        break;
    case kMediaNext:
        if (session) session->Next();
        break;
    case kMediaShuffle:
        if (session) session->Shuffle();
        break;
    case kMediaPlay:
        if (session) session->PlayPause();
        break;
    case kMediaOutput:
        Close();
        shell::Open(L"ms-settings:sound");
        break;
    default:
        Log("quick", "not native yet: " + std::to_string(id));
        break;
    }
}

void QuickPanel::SliderAt(int which, float x) {
    if (which == 2) {
        // The media position: PillSlider.PositionValue over the wave's span (12 in from both ends).
        float span = std::max(1.f, seekRect.right - seekRect.left - 24);
        seekShown = std::clamp((x - seekRect.left - 12) / span, 0.f, 1.f);
        Render();
        return;
    }
    const D2D1_RECT_F& rect = sliderRects[which];
    float w = rect.right - rect.left;
    if (w <= 0) return;
    int value = int(std::lround(std::clamp((x - rect.left) / w, 0.f, 1.f) * 100));
    if (which == 0) {
        light = value;
        if (brightness) brightness->Set(value);
    } else {
        volume = value;
        if (audio) {
            audio->SetVolume(value);
            if (muted && value > 0) audio->SetMuted(false);
        }
    }
    Render();
}

bool QuickPanel::Pointer(UINT message, float x, float y) {
    if (message == WM_LBUTTONDOWN) {
        for (int i = 0; i < 2; ++i) {
            const auto& r = sliderRects[i];
            if (x >= r.left && x < r.right && y >= r.top && y < r.bottom && r.right > r.left) {
                if (i == 0 && light < 0) return true;  // no software brightness on this display
                dragging = i;
                SetCapture(surface.Handle());
                SliderAt(i, x);
                return true;
            }
        }
        if (media.active && media.canSeek && media.duration > 0 && x >= seekRect.left && x < seekRect.right && y >= seekRect.top && y < seekRect.bottom) {
            dragging = 2;
            SetCapture(surface.Handle());
            SliderAt(2, x);
            return true;
        }
        return false;
    }
    if (dragging < 0) return false;
    if (message == WM_MOUSEMOVE) {
        SliderAt(dragging, x);
        return true;
    }
    if (message == WM_LBUTTONUP) {
        SliderAt(dragging, x);
        if (dragging == 2) {
            // MediaPlayerView.Seek: the bar keeps the chosen place for a second while the app catches up.
            seekUntil = GetTickCount64() + 1000;
            if (session) session->Seek(seekShown);
        }
        dragging = -1;
        if (GetCapture() == surface.Handle()) ReleaseCapture();
        return true;
    }
    return false;
}

void QuickPanel::Wheel(int delta) {
    scroll = std::clamp(scroll - delta / 120.f * 48, 0.f, std::max(0.f, boardHeight - viewHeight));
    Render();
}

bool QuickPanel::Extra(UINT message, WPARAM w, LPARAM l, LRESULT&) {
    switch (message) {
    case WM_TIMER:
        if (w == kClockTimer) {
            if (!surface.Visible()) {
                KillTimer(surface.Handle(), kClockTimer);
                return true;
            }
            SetTimer(surface.Handle(), kClockTimer, 1000 - GetTickCount() % 1000 + 10, nullptr);
            if (disturb) disturb->Refresh();  // C# re-reads it every second while shown
            Render();
            return true;
        }
        if (w == kWaveTimer) {
            UpdateWave();
            double t = std::min(1.0, (GetTickCount64() / 1000.0 - waveAt) / .26);
            waveStrength = waveFrom + (waveTarget - waveFrom) * t * t * (3 - 2 * t);
            if (surface.Visible() && media.active) Render();
            return true;
        }
        return false;
    case AudioWatcher::kVolumeMessage:
        volume = int(w);
        muted = l != 0;
        if (surface.Visible() && dragging != 1) Render();
        return true;
    case AudioWatcher::kDeviceMessage:
        if (audio) audio->Rebind();
        return true;
    case Brightness::kBrightnessMessage:
        if (dragging != 0) light = int(w);
        if (surface.Visible() && dragging != 0) Render();
        return true;
    case MediaSession::kMediaMessage:
        if (session && !probeMedia) media = session->Read();
        UpdateWave();
        if (surface.Visible()) {
            Replace();
        }
        return true;
    case Radios::kRadioMessage:
        if (radios) radio = radios->Read();
        if (surface.Visible()) Render();
        return true;
    case DoNotDisturb::kDisturbMessage:
        if (disturb) quiet = disturb->Read();
        if (surface.Visible()) Render();
        return true;
    case WifiWatcher::kWifiMessage:
        if (wifi) network = wifi->Read();
        if (surface.Visible()) Render();
        return true;
    default:
        return false;
    }
}

}  // namespace otb
