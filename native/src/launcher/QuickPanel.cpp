#include "launcher/QuickPanel.h"
#include "core/RustFeatures.h"
#include "shell/SamsungSelect.h"

#include "launcher/ActivityChips.h"
#include "custom/Power.h"
#include <cmath>
#include "ui/Loc.h"
#include "ui/FluidLook.h"

#include "system/DeviceLevels.h"

#include <powrprof.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <set>

#include "gfx/FrameClock.h"
#include "launcher/QuickToggles.h"
#include "launcher/DetailPanel.h"

#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"
#include "search/SearchData.h"
#include "shell/AppWindows.h"
#include "shell/Pins.h"
#include "system/AudioWatcher.h"
#include "system/Brightness.h"
#include "system/DoNotDisturb.h"
#include "system/Radios.h"
#include "system/PowerMode.h"
#include "system/WindowsUpdate.h"
#include "shell/Icons.h"
#include "ui/GlassMenu.h"
#include "ui/ArtworkPalette.h"
#include "ui/BatteryPill.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/OutputKind.h"
#include "ui/PillSlider.h"
#include "ui/QuickLook.h"
#include "ui/TileOptics.h"
#include "ui/Style.h"

namespace otb {

using draw::Label;
using draw::TextWidth;

namespace {

// DIPs, from the C# QuickWindow / QuickGridSurface / QuickWidgetBoard (UI 9.5, non-Dex).
constexpr float kRadius = quick_look::kPanelRadius;
constexpr float kLeft = 18, kTop = 19, kRight = 18;
constexpr float kGap=quick_look::kGap,kControl=quick_look::kControl;

// Glass95.FlatCard (the 9.5 tiles are flat glass), FlatInactive (an off toggle), material::OnFace / OnInk (an on one).
// Before 9.5: QuickPanel.Card and Inactive.
using quick_look::FlatCard;
using quick_look::FlatInactive;

}  // namespace

QuickPanel::QuickPanel() : LauncherPanel(L"One TaskBar · quick settings", kRadius, Style::Appear) {
    search.redraw = search.changed = [this] {
        pickScroll = 0;
        if (surface.Visible()) Render();
    };
}

QuickPanel::~QuickPanel() {
    linkedApps.reset();
    FrameClock::Instance().Stop(&frames);
    FrameClock::Instance().Stop(&expandFrom);
    FrameClock::Instance().Stop(&editorMotion);
    FrameClock::Instance().Stop(&heightMotion);
}

void QuickPanel::LoadLayout() {
    board.Load();
    order.Load();
    members = order.Members();
}

int QuickPanel::GroupRows() const { return std::clamp((int(members.size()) + 3) / 4 + 1, 2, 5); }

void QuickPanel::ToggleExpanded() {
    expandFrom = memberCentres;
    expanded = !expanded;
    groupScroll = 0;
    expandMotion = Tween{};
    expandMotion.value = 0;
    expandMotion.Start(1, .3, 1);
    ResetPresses();
    Render();
    FrameClock::Instance().Run(&expandFrom, [this](double seconds) {
        expandMotion.Step(seconds * style::Pace());
        RenderSoon();
        return expandMotion.Moving() && surface.Visible();
    });
    ResizeReference();
}

std::vector<QuickSlot> QuickPanel::Presented() const {
    // PresentLayout: an idle 4x2 media row shrinks to one row (not while editing) and the expanded group grows.
    QuickLayout presented = board.Presented(!media.active && !editing, expanded ? GroupRows() : 0);
    std::vector<QuickSlot> visible;
    for (const auto& slot : presented.Items())
        if (!slot.hidden) visible.push_back(slot);
    return visible;
}

D2D1_RECT_F QuickPanel::FrameRect(const std::wstring& key, const D2D1_RECT_F& target) {
    auto same = [](const D2D1_RECT_F& a, const D2D1_RECT_F& b) { return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom; };
    auto found = frames.find(key);
    if (found == frames.end() || !animateFrames) {
        FrameMotion& frame = frames[key];
        if (found == frames.end() || !same(frame.to, target)) {
            frame.from = frame.to = frame.now = target;
            frame.t = Tween{};
        }
        return frame.now;
    }
    FrameMotion& frame = found->second;
    if (!same(frame.to, target)) {
        // QuickWidgetBoard.Reflow: 180 ms from where it is.
        frame.from = frame.now;
        frame.to = target;
        frame.t = Tween{};
        frame.t.value = 0;
        frame.t.Start(1, .18, 1);
        FrameClock::Instance().Run(&frames, [this](double seconds) {
            bool moving = false;
            for (auto& [name, item] : frames) {
                if (!item.t.Moving()) continue;
                item.t.Step(seconds * style::Pace());
                moving = moving || item.t.Moving();
            }
            RenderSoon();
            return moving && surface.Visible();
        });
    }
    float t = frame.t.Moving() || frame.t.duration > 0 ? frame.t.value : 1;
    auto mix = [t](float a, float b) { return a + (b - a) * t; };
    frame.now = D2D1::RectF(mix(frame.from.left, frame.to.left), mix(frame.from.top, frame.to.top), mix(frame.from.right, frame.to.right),
                            mix(frame.from.bottom, frame.to.bottom));
    return frame.now;
}

void QuickPanel::Load() {
    DetailPanel::WarmPower();  // its battery key opens the power page
    FrameClock::Instance().Stop(&heightMotion);
    heightMotion = Tween{};
    LoadLayout();
    LoadClassic();
    toggles::Reload();
    expanded = false;
    scroll = 0;
    editing = contents = picking = false;
    drag = Drag{};
    frames.clear();
    animateFrames = false;
    groupScroll = 0;
    HWND window = surface.Handle();
    if (!audio) audio.reset(new AudioWatcher(window));
    audio->Read(volume, muted);
    if (!brightness) brightness.reset(new Brightness(window));
    brightness->Refresh();
    light = brightness->Last();
    if (!session) session.reset(new MediaSession(window));
    if (!probeMedia) media = session->Read();
    // The wave starts flat each time the panel opens and grows in once it shows (the first timer tick).
    player.Reset(.5);
    player.Update(window, true, media);
    if (!wifi) wifi.reset(new WifiWatcher(window));
    network = wifi->Read();
    if (!radios) radios.reset(new Radios(window));
    radio = radios->Read();
    if (!disturb) disturb.reset(new DoNotDisturb(window));
    quiet = disturb->Read();
    disturb->Refresh();
    ReadBluetooth();
    // The Samsung settings key shows only when the app is installed (QuickGridState: samsung.Visibility).
    samsungSettings = toggles::AppFor(L"samsung-settings");
    SetTimer(window, kClockTimer, 1000 - GetTickCount() % 1000 + 10, nullptr);
}

companion_home::QuickSnapshot QuickPanel::SnapshotForHome() {
    const auto now=GetTickCount64();
    if(now>=nextHomeRead){
        nextHomeRead=now+5000;
        ReadBluetooth();
    }
    return {bluetoothNames}; // Same name or connected-device count as Quick Settings.
}

void QuickPanel::ReadBluetooth() {
    bluetoothAge = 0;
    if (!linkedApps) linkedApps = std::make_unique<LinkedApps>(surface.Handle());
    linkedApps->Refresh();
}

D2D1_SIZE_F QuickPanel::Preferred() {
    if (AutoHeight())
        return D2D1::SizeF(kWidth, heightMotion.Moving() ? heightMotion.value : ReferenceHeight());
    HMONITOR monitor = style::DockMonitor();
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float sh = (info.rcMonitor.bottom - info.rcMonitor.top) / surface.Scale();
    // ToggleQuick: 380 wide, min(650, max(320, screen - 100)) high.
    return D2D1::SizeF(kWidth, std::min(style::Glass95() ? kHeight : 650.f, std::max(kLeast, sh - 100)));
}

D2D1_POINT_2F QuickPanel::Position(float w, float h, float sw, float sh, const D2D1_RECT_F&) {
    // DockGeometry.Popup (bottom edge): 12 from the right, PopupInset (dock band 68 + 8) above the bottom.
    float x = sw - w - 12, y = sh - h - (style::DockVertical() ? 0.f : style::DockReserved()) - 8;
    return D2D1::Point2F(std::max(12.f, std::min(sw - w - 12, x)), std::max(12.f, std::min(sh - h - 12, y)));
}

bool QuickPanel::On(const std::wstring& key) const {
    if (key == L"buds") return !budsNames.empty() || BudsOutput();
    if (key == L"second-screen" || key == L"storage-share" || key == L"camera-share") return !linkedState.Name(key).empty();
    if (toggles::Handles(key)) return toggles::On(key);
    // a level of 0 is silence too: the mute toggle shows on then, as Windows' own speaker icon does.
    if (key == L"mute") return muted || volume <= 0;
    if (key == L"efficiency") return powermode::Efficient();
    if (key == L"wifi") return radio.known ? radio.wifiOn : network.connected;
    if (key == L"bluetooth") return radio.known && radio.bluetoothOn;
    if (key == L"dnd") return quiet.enabled;
    return false;
}

void QuickPanel::DrawFooterPill(ID2D1DeviceContext*& context, float& footer, bool& connected, int& level) {
    D2D1_RECT_F pill = D2D1::RectF(kLeft + 3, footer + 3, kLeft + 3 + (level < 0 ? 70 : 62), footer + 28);
    // live watts (QuickPowerMode) and, with a battery, the % / W / ⚡W switch right of the pill.
    PillOptions options;
    if (level >= 0) {
        if (custom::QuickShowsWatts(connected)) {
            // the watts the laptop uses now, also on the charger (bypass) where the battery itself reads about 0.
            double used = custom::LaptopDraw(connected, desktopWatts);
            if (used >= 0) options.watts = used;
        }
    } else {
        options.watts = custom::DesktopDraw(desktopWatts);
    }
    Press(context, kBattery, pill, [&] { Element(context, elementCount + 2.4f, pill, 12.5f, [&] { DrawBatteryPill(context, pill, level, connected, nullptr, &options); }); });
    if (level >= 0) {
        std::wstring mode = custom::QuickLabel();
        float modeWidth = TextWidth(mode, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 14;
        D2D1_RECT_F button = D2D1::RectF(pill.right + 4, footer + 3, pill.right + 4 + modeWidth, footer + 28);
        Press(context, kPowerMode, button, [&] {
            Element(context, elementCount + 2.6f, button, 12.5f, [&] {
                Label(context, mode, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, button, material::Text(), false);
            });
        });
    }
}

void QuickPanel::PlaceQuickFooter(ID2D1DeviceContext*& context, float& kHeader, float& kHeaderGap, float& right,
    bool& reference, float& headerTop, bool& classic, float& footer) {
    // Older styles keep their only layout editor here;95+ uses the header pencil.
    if (!reference) {
        std::wstring editText = editing ? L"완료" : L"배치 편집";
        float editWidth = TextWidth(editText, 11, DWRITE_FONT_WEIGHT_NORMAL) + 20;
        D2D1_RECT_F edit = D2D1::RectF((width - editWidth) / 2, footer, (width + editWidth) / 2, footer + kFooter);
        Press(context, kEdit, edit, [&] {
            Element(context, elementCount + 3.f, edit, kFooter / 2, [&] {
                material::Card(context, edit, kFooter / 2);
                Label(context, editText, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, edit, material::Text(), false);
            });
        });
    }
    std::wstring noticeText = L"알림  ›";
    float noticeWidth = std::max(reference ? 80.f : 0.f, TextWidth(noticeText, 13, DWRITE_FONT_WEIGHT_NORMAL) + 20);
    D2D1_RECT_F notices = D2D1::RectF(right - 3 - noticeWidth, footer, right - 3, footer + kFooter);
    Press(context, kNotices, notices, [&] {
        // Keep the filled light/dark card face with a wider, centred touch target.
        Element(context, elementCount + 3.6f, notices, kFooter / 2, [&] {
            material::Card(context, notices, kFooter / 2);
            Label(context, noticeText, 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, notices, material::Text(), false);
        });
    });

    // The board, scrolled between the header and the footer: four columns (step (344 + 10) / 4), rows of 60 + 10.
    boardTop = headerTop + kHeader + kHeaderGap;
    boardBottom = footer - kFooterGap;
    if (classic) {
        DrawClassic(context, boardTop, boardBottom);
        return;
    }
    if (editing) {
        DrawEditHint(context, boardTop);
        boardTop += kHintHeight;
    }
    DrawBoard(context);

}

void QuickPanel::DrawMiddleAction(ID2D1DeviceContext*& context, auto& tools, bool& classic, float& tool, auto& id,
    auto& glyph, D2D1_RECT_F& key) {
    Bare(context, elementCount + 1 + float(tools.size() - 1 - (id == kPower ? 0 : id == kClipboard ? 1 : id == kHome ? 2 : 3)) * .6f, key, [&] {
        D2D1_POINT_2F middle = D2D1::Point2F(key.left + tool / 2, key.top + tool / 2);
        // The Samsung settings key carries the app's own icon at 24 (QuickGridState.SamsungIcon).
        if (id == kSamsung && !classic) {
            if (auto* icon = Icons::Get(context, L"shell:AppsFolder\\" + samsungSettings, int(24 * surface.Scale() + .5f), samsungSettings)) {
                context->DrawBitmap(icon, D2D1::RectF(middle.x - 12, middle.y - 12, middle.x + 12, middle.y + 12), 1, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
                return;
            }
        }
        glyphs::Draw(context, glyph, material::Text(), middle, classic ? 20.f : 21.f);
    });
}

void QuickPanel::BuildQuickTools(auto& tools) {
    if (!samsungSettings.empty()) tools.emplace_back(kSamsung, "settings");
    tools.emplace_back(kHome, "home");
    // the clipboard panel, between the home key and power (as the C# header).
    if (openClipboard) tools.emplace_back(kClipboard, "clipboard");
    tools.emplace_back(kPower, "power");
}

void QuickPanel::DrawQuickTool(ID2D1DeviceContext*& context, float& kHeader, float& headerRight, float& headerTop,
    auto& tools, bool& classic) {
    float tool = classic ? 34.f : 32.f;
    float x = headerRight - tool * tools.size();
    for (const auto& [id, glyph] : tools) {
        D2D1_RECT_F key = D2D1::RectF(x, headerTop + (kHeader - tool) / 2, x + tool, headerTop + (kHeader + tool) / 2);
        Press(context, id, key, [&] {
            DrawMiddleAction(context, tools, classic, tool, id, glyph, key);
        });
        x += tool;
    }
}

void QuickPanel::DrawFooterBattery(ID2D1DeviceContext*& context, float& footer) {
    bool connected = false;
    int level = BatteryLevel(connected);
    if (level >= 0 || desktopWatts > 0) {
        DrawFooterPill(context, footer, connected, level);
    }
}

// Match NoticePanel: H:mm:ss at28 semibold, localized date at12 below, centred in a66-DIP header.
void QuickPanel::DrawQuickClock(ID2D1DeviceContext* context, float headerTop, float kHeader, float clockRight) {
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t time[32];
    swprintf(time, ARRAYSIZE(time), L"%d:%02d:%02d", now.wHour, now.wMinute, now.wSecond);
    const std::wstring date = loc::Date(now, L"M월 d일 dddd");
    const float headerLeft = 25;
    float clockHeight = draw::TextHeight(time, quick_look::kClockSize, DWRITE_FONT_WEIGHT_SEMI_BOLD, 300, 60);
    float dateHeight = draw::TextHeight(date, quick_look::kDateSize, DWRITE_FONT_WEIGHT_NORMAL, 300, 40);
    float blockTop = quick_look::HeaderStart(headerTop,kHeader,clockHeight,dateHeight);
    float clockWidth = std::max(TextWidth(time, quick_look::kClockSize, DWRITE_FONT_WEIGHT_SEMI_BOLD), TextWidth(date, quick_look::kDateSize, DWRITE_FONT_WEIGHT_NORMAL)) + 2;
    D2D1_RECT_F clock = D2D1::RectF(headerLeft, blockTop, std::min(clockRight, headerLeft + clockWidth), blockTop + clockHeight + dateHeight);
    Press(context, kClock, clock, [&] {
        Label(context, time, quick_look::kClockSize, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading,
              D2D1::RectF(headerLeft, blockTop, clockRight, blockTop + clockHeight), material::Text(), false, true);
        Label(context, date, quick_look::kDateSize, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
              D2D1::RectF(headerLeft, blockTop + clockHeight, clockRight, blockTop + clockHeight + dateHeight), material::Muted(), false, true);
    });
}

void QuickPanel::Content(ID2D1DeviceContext* context) {
    if (picking) {
        DrawPicker(context);
        return;
    }
    if (Reference95() && editing) {
        DrawReferenceEditor(context);
        return;
    }
    float kHeader = kHeaderHeight, kHeaderGap = HeaderGap();
    float right = width - kRight;
    bool reference = style::Glass95();
    float headerTop = kHeaderTop, headerRight = right - 2;
    float actionsWidth = (reference ? 3.f : 2.f) * 32 + (samsungSettings.empty() ? 0.f : 32.f);
    DrawQuickClock(context, headerTop, kHeader, headerRight - actionsWidth - 4);
    std::vector<std::pair<int, const char*>> tools;
    if (reference) tools.emplace_back(kEdit, "edit");
    BuildQuickTools(tools);
    // QuickWindow (8.5): 34 keys with a 20 glyph; QuickGridSurface: 32 with 21.
    bool classic = style::Version() < 90;
    DrawQuickTool(context, kHeader, headerRight, headerTop, tools, classic);

    // Footer: battery at the left and a wider notification action at the right.
    float footer = height - kBottom - kFooter;
    DrawFooterBattery(context, footer);
    return PlaceQuickFooter(context, kHeader, kHeaderGap, right, reference, headerTop, classic, footer);
}

void QuickPanel::DrawBoardSlot(ID2D1DeviceContext*& context, auto& shown) {
    // The widget being dragged is drawn last (SetZIndex 5).
    std::vector<size_t> spatial(shown.size());
    for (size_t i = 0; i < spatial.size(); ++i) spatial[i] = i;
    std::sort(spatial.begin(), spatial.end(), [&](size_t a, size_t b) { return shown[a].y != shown[b].y ? shown[a].y < shown[b].y : shown[a].x < shown[b].x; });
    std::vector<int> turns(shown.size());
    int visibleElements = 0;
    for (size_t i : spatial) {
        turns[i] = visibleElements;
        if (shown[i].y * rowStep - scroll < viewHeight) ++visibleElements;
    }
    elementCount = float(visibleElements);
    for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i < shown.size(); ++i) {
            const QuickSlot& slot = shown[i];
            if ((pass == 1) != (!drag.member && slot.key == drag.key)) continue;
            float w = slot.columns == 1 ? std::min(step - kGap, rowStep - kGap) : slot.columns * step - kGap;
            float left = kLeft + slot.x * step + (slot.columns == 1 ? (step - kGap - w) / 2 : 0);
            float top = slot.y * rowStep;
            D2D1_RECT_F rect = FrameRect(slot.key, D2D1::RectF(left, top, left + w, top + slot.rows * rowStep - kGap));
            rect.top += boardTop - scroll;
            rect.bottom += boardTop - scroll;
            if (rect.bottom < boardTop || rect.top > boardBottom) continue;
            if (editing) {
                DrawWidget(context, slot, int(i), rect);
                continue;
            }
            float rw = rect.right - rect.left, rh = rect.bottom - rect.top;
            bool round = QuickLayout::Slider(slot.key) || slot.columns == 1 || slot.rows == 1;
            currentTurn = float(turns[i]);
            Element(context, currentTurn, rect, round ? std::min(rw, rh) / 2 : 32.f, [&] { DrawWidget(context, slot, int(i), rect); });
        }
    viewer.End(context);
}

void QuickPanel::DrawBoard(ID2D1DeviceContext* context) {
    float inner = width - kLeft - kRight;
    step = (inner + kGap) / 4;
    rowStep = std::min(kControl, step - kGap) + kGap;
    auto shown = Presented();
    int rows = 0;
    for (const auto& slot : shown) rows = std::max(rows, slot.y + slot.rows);
    boardHeight = std::max(0.f, rows * rowStep - kGap);
    viewHeight = boardBottom - boardTop;
    scroll = std::clamp(scroll, 0.f, std::max(0.f, boardHeight - viewHeight));
    sliderRects[0] = sliderRects[1] = D2D1_RECT_F{};
    memberRects.clear();
    const size_t scrolled = SpotCount();
    const D2D1_RECT_F scrolledView = D2D1::RectF(0, boardTop, width, boardBottom);
    viewer.Begin(context, scrolledView, scroll, boardHeight);
    DrawBoardSlot(context, shown);
    ClipSpots(scrolled, scrolledView);
    animateFrames = surface.Visible();
}

void QuickPanel::DrawWidget(ID2D1DeviceContext* context, const QuickSlot& slot, int index, const D2D1_RECT_F& rect) {
    float w = rect.right - rect.left, h = rect.bottom - rect.top;
    // QuickWidgetFrame.Editing: the body dims to 72 % and takes no clicks; the group stays itself while its contents
    // are edited.
    bool frame = editing && !(contents && slot.key == L"toggles");
    if (frame) {
        context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), .72f), nullptr);
        inert = true;
    }
    if (QuickLayout::Slider(slot.key)) {
        DrawSlider(context, slot, rect);
    } else {
        // QuickWidgetFrame: flat card, round ends for one row or one column, else at most 32.
        float corner = slot.columns == 1 || slot.rows == 1 ? std::min(w, h) / 2 : std::min(32.f, std::min(w, h) / 2);
        Com<ID2D1SolidColorBrush> card;
        context->CreateSolidColorBrush(FlatCard(), card.Put());
        context->FillRoundedRectangle(D2D1::RoundedRect(rect, corner, corner), card.Get());
        material::GlassEdge(context, rect, corner);
        if (slot.key == L"toggles") DrawToggles(context, rect);
        else if (slot.key == L"media") DrawMedia(context, rect);
        else DrawTile(context, slot, index, rect);
    }
    if (frame) {
        inert = false;
        context->PopLayer();
        DrawEditFrame(context, slot, index, rect);
    }
}

void QuickPanel::DrawTile(ID2D1DeviceContext* context, const QuickSlot& slot, int index, const D2D1_RECT_F& rect) {
    const toggles::Spec* spec = toggles::Find(slot.key);
    if (!spec) return;
    bool solo = slot.columns == 1 && slot.rows == 1, tall = slot.rows > 1;
    // QuickWidgetTile.Place: a solo tile is all toggle (min(w, h) - 2, glyph 25); a wide one has a 42 toggle 7 in from
    // the left (glyph 22) and the words 18 after it.
    const auto [size,cx,cy]=quick_look::Tile(rect,solo,tall);
    bool on = On(slot.key);
    // A Samsung feature or devices app that is not installed.
    bool available = on || !toggles::Handles(slot.key) || toggles::Available(slot.key);
    if (!available) context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), .45f), nullptr);
    std::wstring title = spec->title, caption = Caption(slot.key);
    if (!solo) {
        Press(context, kTiles + index, rect, [&] {
            quick_look::Words(context,rect,size,title,caption);
        });
    }
    D2D1_RECT_F circle = D2D1::RectF(cx - size / 2, cy - size / 2, cx + size / 2, cy + size / 2);
    Press(context, (solo ? kTiles : kCircles) + index, circle, [&] {
        quick_look::Medallion(context,circle,on ? material::OnFace() : FlatInactive());
        if (style::Fluid() && !solo) fluid_look::Rim(context, circle, size / 2, 1.f, cx * .004f + cy * .002f, .6f);
        std::string glyph = spec->icon;
        if (slot.key == L"mute") glyph = muted || volume <= 0 ? "mute" : "volume";
        WifiMark mark;
        mark.bars = network.quality >= 75 ? 3 : network.quality >= 40 ? 2 : network.quality > 0 ? 1 : 0;
        if (!DrawBuds(context, slot.key, on ? material::OnInk() : material::Text(), D2D1::Point2F(cx, cy), solo ? 25.f : 22.f))
            glyphs::Draw(context, glyph, on ? material::OnInk() : material::Text(), D2D1::Point2F(cx, cy), solo ? 25.f : 22.f, slot.key == L"wifi" ? &mark : nullptr);
    });
    if (!available) context->PopLayer();
}

bool QuickPanel::BudsOutput() const { return audio && IsBudsName(audio->DeviceName()); }

bool QuickPanel::DrawBuds(ID2D1DeviceContext* context, const std::wstring& key, const D2D1_COLOR_F& ink, D2D1_POINT_2F center, float size) {
    if (key != L"buds") return false;
    return budsSymbol.Draw(context, toggles::AppFor(L"buds"), audio ? audio->DeviceName() : L"", ink, center, size);
}

std::wstring QuickPanel::Caption(const std::wstring& key) const {
    // QuickGridState: the network's name, else "연결 안 됨" while on and "꺼짐" while off; Bluetooth "연결 안 됨" / "꺼짐"
    // once its radio is known, else "연결 설정".
    bool wifiOn = radio.known ? radio.wifiOn : network.present;
    if (key == L"wifi") return network.connected ? network.network : wifiOn ? L"연결 안 됨" : L"꺼짐";
    if (key == L"buds") return !budsNames.empty() ? budsNames : BudsOutput() ? L"연결됨" : L"연결 안 됨";
    if (key == L"second-screen" || key == L"storage-share" || key == L"camera-share") {
        const auto name = linkedState.Name(key);
        return name.empty() ? L"연결 안 됨" : name;
    }
    if (toggles::Handles(key)) return toggles::Caption(key);
    if (key == L"dnd" && On(key))
        if (std::wstring left = rust::Take(otb_quiet_words(rust::Lang())); !left.empty()) return left;
    if (key == L"dnd" || key == L"efficiency" || key == L"mute") return On(key) ? L"켜짐" : L"꺼짐";
    if (key == L"bluetooth") return !radio.known || !radio.bluetoothPresent ? L"연결 설정" : radio.bluetoothOn ? bluetoothNames.empty() ? L"연결 안 됨" : bluetoothNames : L"꺼짐";
    return L"";
}

void QuickPanel::DrawToggleFace(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect) {
    float mid = (rect.left + rect.right) / 2;
    if (members.empty())
        Label(context, L"단독 토글에서 ‘그룹에 넣기’를 선택하세요", 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, draw::Inset(rect, 10, 10), material::Muted(), true);
    D2D1_RECT_F handle = contents ? D2D1::RectF(mid - 80, rect.bottom - 24, mid + 80, rect.bottom - 1) : D2D1::RectF(mid - 26, rect.bottom - 13, mid + 26, rect.bottom);
    Press(context, kExpand, handle, [&] {
        if (contents) {
            Label(context, L"크기 조절로 돌아가기", 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, handle, material::Text(), false);
            return;
        }
        Com<ID2D1SolidColorBrush> bar;
        context->CreateSolidColorBrush(material::Wash(0x88 / 255.f), bar.Put());
        float y = (handle.top + handle.bottom) / 2;
        context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(mid - 13.5f, y - 1.25f, mid + 13.5f, y + 1.25f), 1.25f, 1.25f), bar.Get());
    });
}

bool QuickPanel::ApplyToggleOpacity(ID2D1DeviceContext*& context, float& opacity, auto& draw) {
    if (opacity >= 1) {
        draw();
        return true;
    }
    context->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity), nullptr);
    draw();
    return false;
}

void QuickPanel::LayoutToggleCell(ID2D1DeviceContext*& context, bool& tall, float& cell, float& size, float& fading,
    auto& faded, auto& spec, float& centerX, float& centerY) {
    if (tall)
        faded(fading, [&] {
            Label(context, spec->title, 11, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(centerX - cell / 2, centerY + size / 2 + 6, centerX + cell / 2, centerY + size / 2 + 22),
                  material::Muted(), false, true);
        });
}

bool QuickPanel::DrawDraggedToggle(bool& tall, float& size, float& clipTop, float& clipBottom, int& index, float& centerX,
    float& centerY) {
    if (tall && (centerY + size / 2 < clipTop || centerY - size / 2 > clipBottom)) return true;
    if (contents && drag.member && drag.moved && drag.key == members[index]) {
        centerX = drag.at.x;
        centerY = drag.at.y;
    }
    return false;
}

void QuickPanel::DrawToggleMembers(ID2D1DeviceContext*& context, const D2D1_RECT_F& rect, bool& tall, float& cell,
    float& size, bool& unfolding, float& moved, float& fading, auto& centres, auto& faded, int& index, auto& spec, float& centerX,
    float& centerY) {
    bool on = On(members[index]);
    centres[members[index]] = D2D1::Point2F(centerX - rect.left, centerY - rect.top);
    auto before = unfolding ? expandFrom.find(members[index]) : expandFrom.end();
    bool arriving = unfolding && before == expandFrom.end();
    if (unfolding && !arriving) {
        centerX += (rect.left + before->second.x - centerX) * (1 - moved);
        centerY += (rect.top + before->second.y - centerY) * (1 - moved);
    }
    D2D1_RECT_F circle = D2D1::RectF(centerX - size / 2, centerY - size / 2, centerX + size / 2, centerY + size / 2);
    auto plain = [&] {
        quick_look::Medallion(context,circle,on ? material::OnFace() : FlatInactive());
        std::string glyph = spec->icon;
        if (members[index] == L"mute") glyph = muted || volume <= 0 ? "mute" : "volume";
        if (!DrawBuds(context, members[index], on ? material::OnInk() : material::Text(), D2D1::Point2F(centerX, centerY), size * .5f))
            glyphs::Draw(context, glyph, on ? material::OnInk() : material::Text(), D2D1::Point2F(centerX, centerY), size * .5f);
    };
    // In the Fluid UI each circle is its own piece, budding off the one before inside the card.
    auto body = [&] {
        if (contents || unfolding) {
            plain();
            if (style::Fluid()) fluid_look::Rim(context, circle, size / 2, 1.f, index * .11f, .6f);
        } else {
            Element(context, currentTurn + .5f + index * .4f, circle, size / 2, plain);
        }
    };
    faded(arriving ? fading : 1.f, [&] {
        if (contents) {
            memberRects.emplace_back(members[index], D2D1::RectF(centerX - cell / 2, centerY - size / 2, centerX + cell / 2, centerY + size / 2 + (tall ? 22 : 0)));
            body();
        } else {
            Press(context, kToggles + index, circle, body);
            if (tall) memberRects.emplace_back(members[index], circle);
        }
    });
    LayoutToggleCell(context, tall, cell, size, fading, faded, spec, centerX, centerY);
}

void QuickPanel::DrawToggles(ID2D1DeviceContext* context, const D2D1_RECT_F& rect) {
    // The toggle group (PresentToggles): folded, its slot's rows of its slot's columns (one row never wider than the
    // members); expanded, four columns of 86-high rows with the names, scrolling past 16. 48 circles with a 24 glyph;
    // the 27 x 2.5 bar at the bottom unfolds it, and while its contents are edited a word goes back.
    const QuickSlot* slot = board.Find(L"toggles");
    bool tall = expanded;
    int count = int(members.size());
    int slotColumns = slot ? slot->columns : 4, slotRows = slot ? slot->rows : 1;
    int across = tall ? 4 : slotRows == 1 ? std::max(1, std::min(slotColumns, count)) : slotColumns;
    int visible = tall ? count : std::min(count, slotColumns * slotRows);
    float padding = tall ? 10.f : 3.f, cell = (rect.right - rect.left - padding * 2) / across;
    float inset = tall ? 12.f : slotRows == 1 ? 0.f : 7.f;
    float rowHeight = tall ? 86 : (rect.bottom - rect.top - inset * 2) / slotRows;
    float size = std::clamp((width - kLeft - kRight - 30) / 4 - 8, 28.f, 48.f);
    if (tall) context->PushAxisAlignedClip(D2D1::RectF(rect.left, rect.top + 4, rect.right, rect.bottom - (contents ? 28.f : 18.f)), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    float clipTop = tall ? rect.top : rect.top, clipBottom = rect.bottom - (contents ? 28.f : tall ? 18.f : 0.f);
    bool unfolding = expandMotion.Moving();
    float moved = unfolding ? expandMotion.value : 1.f;
    // The 220 ms fade inside the 300 ms move.
    float fading = unfolding ? float(SpringPosition(std::min(1.0, expandMotion.elapsed / .22), 1)) : 1.f;
    std::map<std::wstring, D2D1_POINT_2F> centres;
    auto faded = [&](float opacity, const std::function<void()>& draw) {
        if (ApplyToggleOpacity(context, opacity, draw)) return;
        context->PopLayer();
    };
    for (int i = 0; i < visible; ++i) {
        const toggles::Spec* spec = toggles::Find(members[i]);
        if (!spec) continue;
        float cx = rect.left + padding + cell * (i % across + .5f);
        float top = rect.top + inset + rowHeight * (i / across) - (tall ? groupScroll : 0);
        float cy = top + (tall ? size / 2 : rowHeight / 2);
        if (DrawDraggedToggle(tall, size, clipTop, clipBottom, i, cx, cy)) continue;
        DrawToggleMembers(context, rect, tall, cell, size, unfolding, moved, fading, centres, faded, i, spec, cx, cy);
    }
    if (tall) context->PopAxisAlignedClip();
    memberCentres = std::move(centres);
    DrawToggleFace(context, rect);
}

void QuickPanel::DrawSlider(ID2D1DeviceContext* context, const QuickSlot& slot, const D2D1_RECT_F& rect) {
    bool isVolume = slot.key == L"volume";
    int which = isVolume ? 1 : 0;
    int value = isVolume ? (muted ? 0 : volume) : std::max(0, light);
    // A slider resized to one column and more rows stands upright.
    vertical[which] = slot.rows > 1;
    if (!editing) {
        sliderRects[which] = rect;
        Spot(isVolume ? kVolume : kBrightness, rect);
    }
    quick_look::Level(context,rect,isVolume,value,muted,vertical[which],isVolume&&audio?audio->DeviceName():std::wstring());
}

void QuickPanel::DrawMedia(ID2D1DeviceContext* context, const D2D1_RECT_F& rect) {
    if (media.active && rect.bottom - rect.top > 90) {
        float w = rect.right - rect.left, h = rect.bottom - rect.top;
        MediaCard::Hooks hooks;
        hooks.press = [&](int id, const D2D1_RECT_F& box, const std::function<void()>& body) { Press(context, id, box, body); };
        hooks.spot = [&](int id, const D2D1_RECT_F& box) { Spot(id, box); };
        if (!editing && drag.key.empty() && viewer.Whole(rect)) hooks.over = Unveiled(rect);
        player.Draw(context, rect, std::min(32.f, std::min(w, h) / 2), media, audio ? audio->DeviceName() : L"", surface.Scale(), hooks);
        return;
    }
    // The one-row media widget (miniMedia, margin 10 5 8 5): a 36 cover (radius 10) in a 46 column, the title at 12 pt,
    // play/pause (35) while something plays, and the output key (28) when the widget is three columns or more.
    float cy = (rect.top + rect.bottom) / 2, left = rect.left + 10, rightEdge = rect.right - 8;
    D2D1_RECT_F art = D2D1::RectF(left + 5, cy - 18, left + 41, cy + 18);
    Press(context, kMediaArt, art, [&] {
        // No cover: only the glyph (miniArt stays transparent).
        if (media.active && media.cover) {
            if (miniCoverSource.Get() != media.cover.Get() || miniCoverContext != context) {
                miniCoverSource = media.cover;
                miniCoverContext = context;
                miniCoverBitmap.Reset();
                context->CreateBitmapFromWicBitmap(media.cover.Get(), nullptr, reinterpret_cast<ID2D1Bitmap1**>(miniCoverBitmap.Put()));
            }
        } else {
            miniCoverSource.Reset();
            miniCoverContext = nullptr;
            miniCoverBitmap.Reset();
        }
        if (miniCoverBitmap) draw::Cover(context, miniCoverBitmap.Get(), art, 10);
        else glyphs::Draw(context, "volume", material::Text(), D2D1::Point2F((art.left + art.right) / 2, cy), 22);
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

void QuickPanel::InvokeAction(const std::wstring& key) {
    toggles::Reload();
    if (key == L"mute") {
        if (!audio) audio = std::make_unique<AudioWatcher>(surface.Handle());
        audio->Read(volume, muted);
    } else if (key == L"wifi" || key == L"bluetooth") {
        if (!radios) radios = std::make_unique<Radios>(surface.Handle());
        radio = radios->Read();
    } else if (key == L"dnd" && !disturb) {
        disturb = std::make_unique<DoNotDisturb>(surface.Handle());
    }
    Toggle(key);
}

void QuickPanel::Toggle(const std::wstring& key) {
    if (toggles::Handles(key)) {
        // QuickActionCatalog.Commands run; the rest switch in place.
        const toggles::Spec* spec = toggles::Find(key);
        bool switches = spec && (spec->preference || key == L"theme" || key == L"awake" || key == L"startup" || key == L"microphone");
        if (!switches) {
            Shortcut(key);
            return;
        }
        std::string changed = toggles::Invoke(key);
        if (!changed.empty() && preferenceChanged) preferenceChanged(changed);
        Render();
        return;
    }
    if (key == L"mute") {
        if (audio) {
            // at level 0 the toggle is on though nothing is muted: pressing it brings the sound back.
            if (volume <= 0) {
                audio->SetMuted(false);
                audio->SetVolume(30);
            } else {
                audio->SetMuted(!muted);
            }
        }
    } else if (key == L"efficiency") {
        if (!powermode::SetEfficient(!powermode::Efficient())) Log("quick", "power mode did not change");
        Render();
    } else if (key == L"wifi" || key == L"bluetooth") {
        // C# ToggleRadio: the radio itself; without one (or before the list is read) Windows settings opens.
        bool isWifi = key == L"wifi";
        if (radios && radio.known && (isWifi ? radio.wifiPresent : radio.bluetoothPresent)) radios->Toggle(isWifi);
        else shell::Open(isWifi ? L"ms-settings:network-wifi" : L"ms-settings:bluetooth");
    } else if (key == L"dnd") {
        otb_quiet_for(0);
        if (disturb) disturb->Toggle();
    } else {
        Shortcut(key);
    }
}

void QuickPanel::ResolveShortcut(const std::wstring& key) {
    // QuickActionCatalog.Invoke for the shortcuts; the panels the C# app opens for some of them are not native yet,
    // so those open the matching Windows page.
    // The pages that are native already open in place of the panel (Shell.ShowDetail).
    if ((key == L"wifi" || key == L"bluetooth") && showDetail) {
        showDetail(key);
        return;
    }
    // The Samsung apps (OpenSamsungFeature / OpenQuickDevices).
    if (std::wstring app = toggles::AppFor(key); !app.empty()) {
        Close();
        MediaCard::OpenApp(app);
        return;
    }
    std::wstring target;
    if (key == L"windows") target = L"ms-settings:";
    else if (key == L"capture") target = L"ms-screenclip:";
    else if (key == L"manager") target = L"taskmgr.exe";
    else if (key == L"night-light") target = L"ms-settings:nightlight";
    else if (key == L"wifi") target = L"ms-settings:network-wifi";
    else if (key == L"bluetooth") target = L"ms-settings:bluetooth";
    if (target.empty()) {
        Log("quick", "not native yet: " + Narrow(key));
        return;
    }
    Close();
    shell::Open(target);
}

void QuickPanel::Shortcut(const std::wstring& key) {
    if(key==L"ai-select"){
        // Unlike a media player its running result window is not a new selection.
        // Retire our composited menu before Samsung snapshots the physical screen.
        ai_select::FromQuick(toggles::AppFor(key),[this]{HideNow();},[]{ai_select::Start();});
        return;
    }
    // The live activities come from the Clock app: both keys open it.
    if (key == L"timer" || key == L"stopwatch") {
        Close();
        activity::OpenClock();
        return;
    }
    if (key == L"media-screen") {
        Close();
        if (openFullscreen) openFullscreen();
        return;
    }
    return ResolveShortcut(key);
}

static std::vector<GlassMenuItem> PowerItems() {
    std::vector<GlassMenuItem> items;
    if (winupdate::RestartPending()) {
        items.push_back({6, loc::T(L"업데이트 후 종료"), "windows-update"});
        items.push_back({7, loc::T(L"업데이트 후 다시 시작"), "windows-update"});
        items.push_back({});
    }
    items.push_back({3, L"전원 끄기", "power"});
    items.push_back({4, L"다시 시작", "rotation"});
    items.push_back({2, L"절전", "moon"});
    items.push_back({1, L"잠금", "lock"});
    items.push_back({});
    items.push_back({5, L"배터리 및 전원", "battery"});
    return items;
}

// Windows asks for the privilege to be switched on first.
static void EndWindows(UINT flags) {
    HANDLE token;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        TOKEN_PRIVILEGES privileges{};
        privileges.PrivilegeCount = 1;
        LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &privileges.Privileges[0].Luid);
        privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr);
        CloseHandle(token);
    }
    ExitWindowsEx(flags, SHTDN_REASON_FLAG_PLANNED);
}

void QuickPanel::PowerMenu() {
    // QuickWindow.BuildPowerMenu: shut down, restart, sleep, lock, then "배터리 및 전원" (the power page).
    // Include update-and-shutdown / update-and-restart when Windows Update requires a restart.
    POINT at;
    input::PointerPosition(&at);
    int choice = glass_menu::Run(PowerItems(), at);
    if (!choice) return;
    if (choice == 5) {
        if (showDetail) showDetail(L"power");
        return;
    }
    Close();
    if (choice == 1) {
        LockWorkStation();
    } else if (choice == 2) {
        SetSuspendState(FALSE, FALSE, FALSE);
    } else if (choice == 6) {
        winupdate::ShutdownWithUpdate();
    } else if (choice == 7) {
        winupdate::RestartWithUpdate();
    } else {
        EndWindows(choice == 3 ? EWX_SHUTDOWN | EWX_POWEROFF : EWX_REBOOT);
    }
}

void QuickPanel::ProbeMedia() {
    probeMedia = true;
    media = MediaCard::Sample();
}

bool QuickPanel::Enabled(int id) const {
    // MediaPlayerView: the keys follow what the playing app allows.
    return player.Enabled(id, media);
}

void QuickPanel::AddPicked(size_t index) {
    if (index >= pickable.size()) return;
    // QuickGridSurface.CreatePicker: a grouped toggle comes out of the group; anything else is shown again.
    std::wstring key = pickable[index];
    int bottom = 0;
    for (const auto& slot : board.Items())
        if (!slot.hidden) bottom = std::max(bottom, slot.y + slot.rows);
    OpenPicker(false);
    if (order.Contains(key)) {
        ExtractMember(key, nullptr);
    } else {
        board.SetHidden(key, false);
    }
    board.Move(key, 0, bottom);
    board.Save();
    scroll = (bottom + QuickLayout::kMaximumHeight) * rowStep; // Clamped after layout.
    if (style::Animations()) {
        auto& frame = frames[key];
        frame = FrameMotion{};
        frame.now = frame.to = D2D1::RectF(width / 2 - 12, bottom * rowStep + 36,
                                           width / 2 + 12, bottom * rowStep + 60);
        animateFrames = true;
    }
    ResizeReference();
    Render();
}

bool QuickPanel::SelectBoardItem(int& id, auto& shown) {
    if (id >= kPick) {
        AddPicked(size_t(id - kPick));
        return true;
    }
    if (id >= kRemove) {
        size_t index = id - kRemove;
        if (id == kContentEdit) {
            SetContents(true);
        } else if (id == kAddItem) {
            OpenPicker(true);
        } else if (id == kPickClose) {
            OpenPicker(false);
        } else if (id == kResetBoard) {
            if (contents) SetContents(false);
            board.Reset();
            board.Save();
        } else if (index < shown.size()) {
            board.SetHidden(shown[index].key, true);
            board.Save();
        }
        ResizeReference();
        Render();
        return true;
    }
    return false;
}

bool QuickPanel::SelectVisibleItem(int& id, auto& shown) {
    if (id >= kToggles) {
        size_t index = id - kToggles;
        if (index < members.size()) Toggle(members[index]);
        return true;
    }
    if (id >= kTiles && id < kToggles) {
        bool circle = id >= kCircles;
        size_t index = circle ? id - kCircles : id - kTiles;
        if (index >= shown.size()) return true;
        const auto& key = shown[index].key;
        bool solo = shown[index].columns == 1 && shown[index].rows == 1;
        if (circle || solo) Toggle(key);
        else Shortcut(key);
        return true;
    }
    return false;
}

void QuickPanel::SelectQuickKey(int& id) {
    size_t index = id - kClassic;
    if (index >= classicKeys.size()) return;
    auto [key, toggle] = classicKeys[index];
    if (toggle) Toggle(key);
    else Shortcut(key);
    return;
}

bool QuickPanel::HandleHeaderPress(int& id) {
    switch (id) {
    case kExpand:
        if (contents) {
            SetContents(false);
            Render();
            break;
        }
        ToggleExpanded();
        break;
    case kEdit:
        SetEditing(!editing);
        Render();
        break;
    case kClock:
        if (openCalendar) openCalendar(surface.Handle());
        break;
    case kSamsung:
        Close();
        LaunchApp(samsungSettings, L"");
        break;
    case kPower:
        PowerMenu();
        break;
    case kNotices:
        if (openNotices) openNotices();
        break;
    default: return false;
    }
    return true;
}

bool QuickPanel::HandleShortcutPress(int& id) {
    switch (id) {
    case kMediaArt:
        // ArtworkButton: only with a cover and a known app, it opens the playing app.
        if (MediaCard::CanOpen(media)) {
            std::wstring app = media.appId;
            Close();
            MediaCard::OpenApp(app);
        }
        break;
    case kHome:
        if (openSettings) {
            Close();
            openSettings();
        }
        break;
    case kClipboard:
        if (openClipboard) openClipboard(surface.Handle());
        break;
    case kPowerMode:
        custom::QuickNext();
        Render();
        break;
    case kBattery:
        if (showDetail) {
            showDetail(L"power");
            break;
        }
        Close();
        shell::Open(L"ms-settings:batterysaver");
        break;
    default: return false;
    }
    return true;
}

void QuickPanel::Pressed(int id) {
    auto shown = Presented();
    if (id >= kClassic) {
        return SelectQuickKey(id);
    }
    if (SelectBoardItem(id, shown)) return;
    if (SelectVisibleItem(id, shown)) return;
    if (!HandleHeaderPress(id) &&
        !HandleShortcutPress(id)) {
        switch (id) {
        case kMediaPrevious:
        case kMediaNext:
        case kMediaShuffle:
        case kMediaPlay:
            player.Run(id, session.get());
            break;
        case kMediaOutput:
            if (showDetail) {
                showDetail(L"sound");
                break;
            }
            Close();
            shell::Open(L"ms-settings:sound");
            break;
        default:
            Log("quick", "not native yet: " + std::to_string(id));
            break;
        }
    }
}

void QuickPanel::SliderAt(int which, float x) {
    if (which == 2) {
        player.Move(x);
        Render();
        return;
    }
    const D2D1_RECT_F& rect = sliderRects[which];
    float span = vertical[which] ? rect.bottom - rect.top : rect.right - rect.left;
    if (span <= 0) return;
    // A tall slider fills from the bottom; `x` is then the pointer's height.
    float part = vertical[which] ? (rect.bottom - x) / span : (x - rect.left) / span;
    int value = int(std::lround(std::clamp(part, 0.f, 1.f) * 100));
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

bool QuickPanel::HandleSoundPointer(float& x, float& y, auto& along) {
    for (int i = 0; i < 2; ++i) {
        const auto& r = sliderRects[i];
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom && r.right > r.left) {
            if (i == 0 && light < 0) return true;  // no software brightness on this display
            // PillSlider.WithOutputAction: the volume bar's icon end (a square of its height) opens the sound page.
            if (i == 1 && showDetail && (vertical[i] ? y >= r.bottom - (r.right - r.left) : x < r.left + (r.bottom - r.top))) {
                showDetail(L"sound");
                return true;
            }
            dragging = i;
            SetCapture(surface.Handle());
            SliderAt(i, along(i, x, y));
            return true;
        }
    }
    if (!editing && player.Down(x, y, media)) {
        dragging = 2;
        SetCapture(surface.Handle());
        Render();
        return true;
    }
    return false;
}

bool QuickPanel::Pointer(UINT message, float x, float y) {
    if (message == WM_CANCELMODE) {
        if (!drag.key.empty())
            EndDrag(true);
        dragging = -1;
        player.CancelSeek();
        return true;
    }
    if ((editing || picking) && style::Version() >= 90 && EditPointer(message, x, y)) return true;
    if (picking) return false;
    auto along = [this](int which, float px, float py) { return which < 2 && vertical[which] ? py : px; };
    if (message == WM_LBUTTONDOWN) {
        return HandleSoundPointer(x, y, along);
    }
    if (dragging < 0) return false;
    if (message == WM_MOUSEMOVE) {
        SliderAt(dragging, along(dragging, x, y));
        return true;
    }
    if (message == WM_LBUTTONUP) {
        SliderAt(dragging, along(dragging, x, y));
        if (dragging == 2) player.Up(x, session.get());
        dragging = -1;
        if (GetCapture() == surface.Handle()) ReleaseCapture();
        return true;
    }
    return false;
}

void QuickPanel::ScrollToggleGroup(int& delta, auto& over) {
    // QuickSliderScroll: the wheel over a slider changes it.
    if (toggles::SliderScroll() && !editing && !input::TouchPanning())
        for (int i = 0; i < 2; ++i) {
            if (!over(sliderRects[i]) || (i == 0 && light < 0)) continue;
            int value = std::clamp((i == 0 ? light : volume) + (delta > 0 ? 2 : -2), 0, 100);
            if (i == 0) {
                light = value;
                if (brightness) brightness->Set(value);
            } else if (audio) {
                volume = value;
                audio->SetVolume(value);
                if (muted && value > 0) audio->SetMuted(false);
            }
            Render();
            return;
        }
    // The expanded group scrolls its own rows before the board does.
    if (expanded && !memberRects.empty()) {
        auto found = frames.find(L"toggles");
        if (found != frames.end()) {
            D2D1_RECT_F group = found->second.now;
            group.top += boardTop - scroll;
            group.bottom += boardTop - scroll;
            float overflow = ((int(members.size()) + 3) / 4) * 86.f + 34 - (group.bottom - group.top);
            float next = std::clamp(groupScroll - delta / 120.f * 48, 0.f, std::max(0.f, overflow));
            if (over(group) && next != groupScroll) {
                groupScroll = next;
                Render();
                return;
            }
        }
    }
    scroll = std::clamp(scroll - delta / 120.f * 48, 0.f, std::max(0.f, boardHeight - viewHeight));
    Render();
}

void QuickPanel::Wheel(int delta) {
    if (picking) {
        pickScroll = std::clamp(pickScroll - delta / 120.f * 48, 0.f, std::max(0.f, pickRows - pickView));
        Render();
        return;
    }
    POINT cursor;
    input::PointerPosition(&cursor);
    ScreenToClient(surface.Handle(), &cursor);
    float x = cursor.x / surface.Scale(), y = cursor.y / surface.Scale() - originY;
    auto over = [x, y](const D2D1_RECT_F& r) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; };
    return ScrollToggleGroup(delta, over);
}

std::wstring QuickPanel::SettingsPage(const std::wstring& key) { return rust::Take(otb_toggle_page(key.data(), key.size())); }

std::wstring QuickPanel::ToggleAt(auto& over) const {
    for (const auto& [name, rect] : memberRects)
        if (over(rect)) return name;
    if (contents) return {};
    for (const auto& slot : Presented()) {
        auto found = frames.find(slot.key);
        if (found == frames.end() || !toggles::Find(slot.key)) continue;
        D2D1_RECT_F rect = found->second.now;
        rect.top += boardTop - scroll;
        rect.bottom += boardTop - scroll;
        if (over(rect)) return slot.key;
    }
    return {};
}

void QuickPanel::KeepQuiet() {
    const std::wstring file = DataFolder() + L"\\quiet-until.txt";
    otb_quiet_open(file.data(), file.size(), surface.Handle(), kQuietOver);
}

bool QuickPanel::HitTestQuickAction(auto& over) {
    if (!editing) {
        constexpr int kAwake = 1000, kQuiet = 2000;  // and the minutes
        constexpr int kDarker = 100;
        const std::wstring toggle = ToggleAt(over);
        if (toggle.empty()) return true;
        const std::wstring page = SettingsPage(toggle);
        std::vector<GlassMenuItem> entries;
        if (!page.empty()) entries.push_back({1, L"Windows 설정에서 열기", "settings"});
        if (toggle == L"darker") {
            static const wchar_t* const levels[] = {L"약하게", L"보통", L"진하게"};
            for (int i = 0; i < 3; ++i) entries.push_back({kDarker + i, levels[i], "moon"});
            entries.push_back({});
        }
        if (toggle == L"dnd") {
            static const std::pair<int, const wchar_t*> times[] = {{30, L"30분"}, {60, L"1시간"}, {120, L"2시간"}, {240, L"4시간"}};
            for (const auto& [minutes, name] : times) entries.push_back({kQuiet + minutes, name, "timer"});
            entries.push_back({kQuiet, L"끌 때까지", "dnd"});
            entries.push_back({});
        }
        if (toggle == L"awake") {
            static const std::pair<int, const wchar_t*> times[] = {{30, L"30분"}, {60, L"1시간"}, {120, L"2시간"}, {240, L"4시간"}};
            for (const auto& [minutes, name] : times) entries.push_back({kAwake + minutes, name, "timer"});
            entries.push_back({kAwake, L"끌 때까지", "window"});
            entries.push_back({});
        }
        entries.push_back({2, L"배치 편집", "edit"});
        POINT at;
        input::PointerPosition(&at);
        const int choice = glass_menu::Run(entries, at);
        if (choice >= kDarker && choice < kDarker + 3) {
            data::SetPreferenceNumber("ScreenDarkerLevel", choice - kDarker);
            data::SetPreference("ScreenDarker", true);
            toggles::Reload();
            if (preferenceChanged) preferenceChanged("ScreenDarker");
            Render();
        } else if (choice >= kQuiet) {
            if (!disturb) disturb = std::make_unique<DoNotDisturb>(surface.Handle());
            otb_quiet_for(choice - kQuiet);
            disturb->Set(true);
            Render();
        } else if (choice >= kAwake) {
            otb_awake_set(choice == kAwake ? -1 : choice - kAwake);
            Render();
        } else if (choice == 1) {
            Close();
            shell::Open(page);
        } else if (choice == 2) {
            Pressed(kEdit);
        }
        return true;
    }
    std::wstring key;
    bool inGroup = contents;
    if (contents) {
        for (const auto& [name, rect] : memberRects)
            if (over(rect)) key = name;
    } else {
        for (const auto& slot : Presented()) {
            auto found = frames.find(slot.key);
            if (found == frames.end() || !toggles::Find(slot.key)) continue;
            D2D1_RECT_F rect = found->second.now;
            rect.top += boardTop - scroll;
            rect.bottom += boardTop - scroll;
            if (over(rect)) key = slot.key;
        }
    }
    if (key.empty()) return true;
    POINT at;
    input::PointerPosition(&at);
    int choice = glass_menu::Run({{1, inGroup ? L"단독 토글로 빼기" : L"기능 토글 그룹에 넣기", "apps"}}, at);
    if (!choice) return true;
    if (inGroup) ExtractMember(key, nullptr);
    else Regroup(key);
    Render();
    return true;
}

bool QuickPanel::DragQuickScroll() {
    // The board scrolls while a dragged widget is near its top or bottom.
    if (drag.key.empty() || drag.member) {
        KillTimer(surface.Handle(), kScrollTimer);
        return true;
    }
    float delta = drag.at.y < boardTop + 30 ? -12.f : drag.at.y > boardBottom - 30 ? 12.f : 0.f;
    float next = std::clamp(scroll + delta, 0.f, std::max(0.f, boardHeight - viewHeight));
    if (next != scroll) {
        scroll = next;
        DragTo(drag.at.x, drag.at.y);
        Render();
    }
    return true;
}

bool QuickPanel::UpdateClockTimer() {
    if (!surface.Visible()) {
        KillTimer(surface.Handle(), kClockTimer);
        return true;
    }
    SetTimer(surface.Handle(), kClockTimer, 1000 - GetTickCount() % 1000 + 10, nullptr);
    if (disturb) disturb->Refresh();  // C# re-reads it every second while shown
    if (++bluetoothAge >= 5) ReadBluetooth();
    Render();
    return true;
}

bool QuickPanel::UpdateLinkedState() {
    if (!linkedApps) return true;
    auto state = linkedApps->Read();
    if (state == linkedState) return true;
    linkedState = std::move(state);
    bluetoothNames = linkedState.bluetooth;
    budsNames = linkedState.buds;
    if (surface.Visible()) Render();
    return true;
}

std::optional<bool> QuickPanel::HandleQuickEvents(UINT& message, WPARAM& wParam, LPARAM& lParam) {
    switch (message) {
    case WM_CAPTURECHANGED:
        if (!drag.key.empty() && reinterpret_cast<HWND>(lParam) != surface.Handle()) EndDrag(true);
        return false;
    case WM_TIMER:
        if (wParam == kScrollTimer) {
            return DragQuickScroll();
        }
        if (wParam == kBlinkTimer) {
            if (picking && search.Focused()) Render();
            else KillTimer(surface.Handle(), kBlinkTimer);
            return true;
        }
        if (wParam == kClockTimer) {
            return UpdateClockTimer();
        }
        if (wParam == player.Timer()) {
            if (player.Tick(surface.Handle(), surface.Visible(), media)) RenderSoon();
            return true;
        }
        return false;
    case LinkedApps::kChanged: {
        return UpdateLinkedState();
    }
    case AudioWatcher::kVolumeMessage:
        volume = int(wParam);
        muted = lParam != 0;
        if (surface.Visible() && dragging != 1) Render();
        return true;
    }
    return std::nullopt;
}

std::optional<bool> QuickPanel::HandleQuickDeviceChange(UINT& message, WPARAM& wParam) {
    switch (message) {
    case AudioWatcher::kDeviceMessage:
        if (audio) audio->Rebind();
        if (surface.Visible()) Render();
        return true;
    case Brightness::kBrightnessMessage:
        if (dragging != 0) light = int(wParam);
        if (surface.Visible() && dragging != 0) Render();
        return true;
    case MediaSession::kMediaMessage:
        if (session && !probeMedia) media = session->Read();
        player.Update(surface.Handle(), surface.Visible(), media);
        if (surface.Visible()) {
            ResizeReference();
            Replace();
        }
        return true;
    case Radios::kRadioMessage:
        if (radios) radio = radios->Read();
        if (surface.Visible()) Render();
        return true;
    case kQuietOver:
        if (!disturb) disturb = std::make_unique<DoNotDisturb>(surface.Handle());
        disturb->Set(false);
        return true;
    case DoNotDisturb::kDisturbMessage:
        if (disturb) quiet = disturb->Read();
        if (surface.Visible()) Render();
        return true;
    case WifiWatcher::kWifiMessage:
        if (wifi) network = wifi->Read();
        if (surface.Visible()) Render();
        return true;
    }
    return std::nullopt;
}

bool QuickPanel::Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message == WM_SHOWWINDOW && !w) {
        FrameClock::Instance().Stop(&frames);
        FrameClock::Instance().Stop(&expandFrom);
        KillTimer(surface.Handle(), kScrollTimer);
        KillTimer(surface.Handle(), kClockTimer);
        player.Stop(surface.Handle());
        miniCoverBitmap.Reset();
        miniCoverSource.Reset();
        miniCoverContext = nullptr;
        session.reset();
        if (!probeMedia) media = {};
    }
    // Edit mode: a right click on a toggle that stands alone offers to put it into the group, on a grouped one to take
    // it out (the C# context menus).
    if (message == WM_RBUTTONUP && !picking) {
        float x = GET_X_LPARAM(l) / surface.Scale(), y = GET_Y_LPARAM(l) / surface.Scale() - originY;
        auto over = [x, y](const D2D1_RECT_F& r) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; };
        return HitTestQuickAction(over);
    }
    // The add picker's search field has the keyboard while it shows.
    if (picking && message != WM_TIMER && message != WM_RBUTTONUP && !(message == WM_KEYDOWN && w == VK_ESCAPE) && search.Message(surface.Handle(), message, w, l, result)) return true;
    if (auto handled = HandleQuickEvents(message, w, l)) return *handled;
    if (auto handled = HandleQuickDeviceChange(message, w)) return *handled;
    switch (message) {
    default:
        return false;
    }
}

}  // namespace otb
