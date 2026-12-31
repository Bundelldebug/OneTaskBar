// The dock's shortcuts beyond a plain click: the middle button, the wheel, Win+number, files dropped on an app, the
// window entries of its menu and the status readings. What they do is written in Rust (core/RustFeatures.h); here the
// dock's items and pointer are handed over and the result is drawn.
#include "dock/Dock.h"
#include "gfx/Colours.h"

#include <objbase.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <utility>

#include "core/Background.h"
#include "core/Json.h"
#include "core/Log.h"
#include "core/RustFeatures.h"
#include "shell/StartKey.h"
#include "custom/LiveSources.h"
#include "custom/Look.h"
#include "desktop/CityClock.h"
#include "launcher/AppMenu.h"
#include "shell/AdminSupport.h"
#include "shell/AppWindows.h"
#include "shell/SamsungSelect.h"
#include "system/AudioWatcher.h"
#include "ui/Draw.h"
#include "ui/FileDrop.h"
#include "ui/GlassMenu.h"
#include "ui/Loc.h"
#include "ui/Tip.h"

namespace otb {

namespace {

constexpr int kVolumeStep = 2;
constexpr UINT_PTR kDropTimer = 9, kStatusTipTimer = 12;
constexpr size_t kOwnKeys = 0x4F54424B;  // the mark StartKey's hook leaves alone
enum MenuId { kMini = 1400, kSizes = 1410, kSeeThrough = 1500, kManage = 19, kLocation, kTopmost, kNextMonitor, kMinimizeAll, kEndTask, kAppSound, kSideBySide, kRecent = 1999, kRecentFirst, kTaskFirst = 3000 };
enum StatusAction { kMuteSound = 20, kSoundPage, kMixerPage, kNetworkPage, kPowerPage, kDatePage, kCopyDate, kTasks, kUpdatePage };

bool RegularFile(const std::wstring& path) {
    const DWORD attributes = path.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// Files opened with the app, whatever they usually open with.
void OpenWith(const Pin& pin, HWND window, const std::vector<std::wstring>& paths) {
    background::Run("open-with", [pin, window, paths] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const std::wstring program = ResolveElevationTarget(pin.appId, pin.target, pin.executable, window), all = rust::Joined(paths);
        const bool opened = otb_open_files(pin.appId.data(), pin.appId.size(), program.data(), program.size(), all.data(), all.size());
        Log("dock", std::string(opened ? "opened " : "could not open ") + std::to_string(paths.size()) + " file(s) with an app");
        if (SUCCEEDED(com)) CoUninitialize();
    });
}

std::wstring MeterText(const std::wstring& key, bool& high) { return rust::Take(otb_meter_text(key.data(), key.size(), &high)); }

}  // namespace

bool Dock::IsMeter(const std::wstring& key) { return key == L"cpu" || key == L"memory" || key == L"network"; }

// ---- windows ----

void Dock::CycleWindows(const Item& item, int step) {
    if (item.windows.empty()) return;
    // A switch still on its way counts, so quick notches do not stop at the same window.
    HWND front = otb_window_on_top(item.windows.data(), item.windows.size());
    if (GetTickCount64() - cycledAt < 400 && std::find(item.windows.begin(), item.windows.end(), cycled) != item.windows.end()) front = cycled;
    HWND next = otb_window_next(item.windows.data(), item.windows.size(), front, step);
    if (!next) next = item.windows.front();
    if (next == front && next == GetForegroundWindow()) return;
    cycled = next;
    cycledAt = GetTickCount64();
    otb_may_activate();
    ActivateWindow(next);
}

void Dock::LastWindow(const Item& item) {
    if (std::find(item.windows.begin(), item.windows.end(), GetForegroundWindow()) != item.windows.end()) CycleWindows(item, 1);
    else if (const HWND last = otb_window_last(item.windows.data(), item.windows.size())) ActivateWindow(last);
}

void Dock::OpenAnother(const Item& item) {
    if (IsOwnProcessItem(item) || ai_select::IsApp(item.pin.appId) || item.windows.empty()) {
        ClickItem(item);
        return;
    }
    Log("dock", "open another window");
    LaunchApp(item.pin.appId, item.pin.target.empty() ? item.pin.executable : item.pin.target);
}

// Shift+click: one more window. Ctrl+click: straight to the window used last, again for the next one.
bool Dock::ModifiedClick(const Item& item) {
    const auto down = [](int key) { return (GetKeyState(key) & 0x8000) != 0; };
    const bool shift = down(VK_SHIFT), control = down(VK_CONTROL);
    if (item.windows.empty() || shift == control || down(VK_LWIN) || down(VK_RWIN)) return false;
    if (shift) OpenAnother(item);
    else LastWindow(item);
    return true;
}

bool Dock::MiddleButton(UINT message, LPARAM point) {
    const int at = HitItem(Along(point));
    if (message == WM_MBUTTONDOWN) {
        middle = at;
        previews.Close();
        HideTip();
        return true;
    }
    const int was = std::exchange(middle, -1);
    if (at < 0 || at != was || at >= int(items.size()) || middleClick == 2) return true;
    Select();
    const Item item = items[size_t(at)];
    if (middleClick == 0) {
        OpenAnother(item);
        return true;
    }
    for (HWND window : item.windows)
        if (IsWindow(window)) admin::Close(window);
    return true;
}

bool Dock::WheelOverApps(WPARAM w, LPARAM point) {
    const bool sound = wheelVolume && (GET_KEYSTATE_WPARAM(w) & MK_CONTROL);
    if (!wheelWindows && !sound) return true;
    POINT at{GET_X_LPARAM(point), GET_Y_LPARAM(point)};
    ScreenToClient(apps.Handle(), &at);
    const int index = HitItem(Along(MAKELPARAM(at.x, at.y)));
    if (index == kDesktopsSlot && !wheelWindows) return true;
    if (index != kDesktopsSlot && (index < 0 || index >= int(items.size()))) return true;
    const int notches = otb_wheel_notches(&appWheel, GET_WHEEL_DELTA_WPARAM(w));
    if (!notches) return true;
    if (sound && index != kDesktopsSlot) {
        const Item& item = items[size_t(index)];
        const std::wstring program = ProgramOf(item), &shown = item.pin.name;
        otb_app_volume_step(program.data(), program.size(), shown.data(), shown.size(), notches, rust::Lang());
        return true;
    }
    previews.Close();
    if (index == kDesktopsSlot) otb_step_desktop(notches > 0 ? -1 : 1, kOwnKeys);
    else CycleWindows(items[size_t(index)], notches > 0 ? -1 : 1);
    return true;
}

bool Dock::WheelOverStatus(WPARAM w) {
    const int notches = wheelVolume && audio ? otb_wheel_notches(&statusWheel, GET_WHEEL_DELTA_WPARAM(w)) : 0;
    if (!notches) return true;
    // The level bar shows by itself: it watches the volume.
    volume = std::clamp(volume + notches * kVolumeStep, 0, 100);
    if (muted && notches > 0) audio->SetMuted(false);
    audio->SetVolume(volume);
    return true;
}

bool Dock::MiddleOverStatus(UINT message) {
    const bool pressedBefore = std::exchange(statusMiddle, message == WM_MBUTTONDOWN);
    if (message == WM_MBUTTONUP && pressedBefore && wheelVolume && audio) audio->SetMuted(!muted);
    return true;
}

void Dock::OpenByNumber(int index, bool another) {
    // Win+1 is the first app of the row, also one that has no room in it.
    std::vector<size_t> apps_;
    for (size_t i = 0; i < all.size(); ++i)
        if (PlaceOf(all[i].pin) != Place::Divider) apps_.push_back(i);
    if (index < 0 || index >= int(apps_.size())) return;
    const Item item = all[apps_[size_t(index)]];
    otb_may_activate();
    if (another) OpenAnother(item);
    else if (item.windows.size() > 1) CycleWindows(item, 1);
    else ClickItem(item);
}

// ---- files dragged onto an app ----

void Dock::AcceptFiles() {
    file_drop::Accept(
        apps.Handle(), [this](const std::vector<std::wstring>& paths) { DropFiles(paths); },
        [this](bool over) {
            if (!over) DropOver(-1);
        },
        [this](POINT at) {
            ScreenToClient(apps.Handle(), &at);
            const int along = Along(MAKELPARAM(at.x, at.y)), index = HitItem(along), gap = GapAt(along);
            DropOver(index, gap);
            // A file kept on the dock takes no others.
            return gap >= 0 || (index >= 0 && index < int(items.size()) && PlaceOf(items[size_t(index)].pin) != Place::File && PlaceOf(items[size_t(index)].pin) != Place::Group && PlaceOf(items[size_t(index)].pin) != Place::Divider);
        });
}

void Dock::DropOver(int index, int gap) {
    if (gap >= 0) index = -1;
    if (index == dropOver && gap == dropGap) return;
    dropGap = gap;
    if (dropOver >= 0) presses[PressKey(dropOver)].Leave();
    dropOver = index >= 0 && index < int(items.size()) ? index : -1;
    KillTimer(apps.Handle(), kDropTimer);
    if (dropOver >= 0) {
        presses[PressKey(dropOver)].Enter();
        // Held a moment over a running app, its window comes forward to take the files itself.
        if (!items[size_t(dropOver)].windows.empty()) SetTimer(apps.Handle(), kDropTimer, 700, nullptr);
    }
    AnimateApps();
}

bool Dock::DropTimer(WPARAM id) {
    if (id != kDropTimer) return false;
    KillTimer(apps.Handle(), kDropTimer);
    if (dropOver >= 0 && dropOver < int(items.size()) && !items[size_t(dropOver)].windows.empty()) {
        otb_may_activate();
        ActivateWindow(items[size_t(dropOver)].windows.front());
    }
    return true;
}

void Dock::DropFiles(const std::vector<std::wstring>& paths) {
    POINT at{};
    GetCursorPos(&at);
    ScreenToClient(apps.Handle(), &at);
    const int along = Along(MAKELPARAM(at.x, at.y)), index = HitItem(along);
    if (const int gap = GapAt(along); gap >= 0) return PinPaths(paths, gap);
    if (index < 0 || index >= int(items.size()) || paths.empty()) return;
    const Item& item = items[size_t(index)];
    if (PlaceOf(item.pin) == Place::File || PlaceOf(item.pin) == Place::Group || PlaceOf(item.pin) == Place::Divider) return;
    if (PlaceOf(item.pin) == Place::Folder) {
        const std::wstring all = rust::Joined(paths);
        otb_folder_take(item.pin.target.data(), item.pin.target.size(), all.data(), all.size(), GetKeyState(VK_CONTROL) < 0);
        return;
    }
    OpenWith(item.pin, item.windows.empty() ? nullptr : item.windows.front(), paths);
}

// ---- the app menu ----

bool Dock::AddJumpList(const rust::JumpList& jump, std::vector<GlassMenuItem>& entries) {
    const size_t before = entries.size();
    for (int i = 0;; ++i) {
        std::wstring title = jump.Title(true, size_t(i));
        if (title.empty()) break;
        entries.push_back({kTaskFirst + i, std::move(title), "window"});
    }
    const bool tasks = entries.size() > before;
    GlassMenuItem recent{kRecent, L"최근 항목", "history"};
    for (int i = 0;; ++i) {
        std::wstring title = jump.Title(false, size_t(i));
        if (title.empty()) break;
        recent.children.push_back({kRecentFirst + i, std::move(title), "history"});
    }
    if (!recent.children.empty()) entries.push_back(std::move(recent));
    if (entries.size() > before) entries.push_back({});
    return tasks;
}

void Dock::AddWindowActions(const Item& item, const std::wstring& program, bool endTask, std::vector<GlassMenuItem>& entries) {
    if (RegularFile(program)) entries.push_back({kLocation, L"파일 위치 열기", "folder"});
    if (item.windows.empty()) return;
    // Only for an app that has a sound session.
    const std::wstring name = ProgramOf(item);
    if (const int sound = otb_mute_look(name.data(), name.size(), 250))
        entries.push_back(sound == 2 ? GlassMenuItem{kAppSound, L"이 앱 음소거 해제", "volume"} : GlassMenuItem{kAppSound, L"이 앱 음소거", "mute"});
    entries.push_back({kMini, L"작은 화면으로 띄우기", "second-screen"});
    if (!IsIconic(item.windows.front())) entries.push_back(SeeThroughMenu(item.windows.front(), kSeeThrough));
    GlassMenuItem manage{kManage, L"창 관리", "window"};
    manage.children.push_back({kTopmost, otb_window_topmost(item.windows.front()) ? L"항상 위에 표시 해제" : L"항상 위에 표시", "pin"});
    if (GetSystemMetrics(SM_CMONITORS) > 1) manage.children.push_back({kNextMonitor, L"다음 모니터로 이동", "second-screen"});
    if (item.windows.size() > 1) manage.children.push_back({kSideBySide, L"나란히 배치", "desktops"});
    entries.push_back(SizeMenu(item.windows.front(), kSizes));
    manage.children.push_back({kMinimizeAll, L"모두 최소화", "show-desktop"});
    // Ending Explorer or our own process would tear down the shell / dock itself.
    if (!endTask && !IsOwnProcessItem(item) && !custom::IsExplorer(item.pin.appId, program)) manage.children.push_back({kEndTask, L"작업 끝내기 (저장 안 함)", "power"});
    entries.push_back(std::move(manage));
}

void Dock::AddCloseAction(const Item& item, const std::wstring& program, bool endTask, std::vector<GlassMenuItem>& entries) {
    if (item.windows.empty()) return;
    if (endTask && !IsOwnProcessItem(item) && !custom::IsExplorer(item.pin.appId, program)) entries.push_back({kEndTask, L"작업 끝내기", "power"});
    if (item.windows.size() == 1) {
        entries.push_back({kCloseWindows, L"창 닫기", "close"});
        return;
    }
    // How many it closes, before it does.
    wchar_t text[80];
    swprintf(text, 80, loc::Say(L"창 %d개 모두 닫기", L"Close all %d windows", L"%d 個のウィンドウをすべて閉じる", L"关闭全部 %d 个窗口"), int(item.windows.size()));
    entries.push_back({kCloseWindows, text, "close"});
}

void Dock::TileWindows(const Item& item) {
    // The four used last, on the monitor of the first.
    const int count = std::min(4, int(item.windows.size()));
    for (int i = count - 1; i >= 0; --i) {
        if (otb_window_tile(item.windows[size_t(i)], item.windows.front(), count, i)) ActivateWindow(item.windows[size_t(i)]);
        else Log("dock", "side by side refused");
    }
}

GlassMenuItem SeeThroughMenu(HWND window, int first) {
    GlassMenuItem menu{first, L"투명도", "blur"};
    const int now = otb_window_opacity(window);
    for (int seen : {100, 90, 80, 70, 60, 50, 40}) menu.children.push_back({first + seen, seen == 100 ? std::wstring(L"불투명") : std::to_wstring(seen) + L"%", std::abs(now - seen) < 5 ? "check" : nullptr});
    return menu;
}

GlassMenuItem SizeMenu(HWND window, int first) {
    GlassMenuItem menu{first + 9, L"창 크기", "window"};
    for (int i = 0; i < 7; ++i)
        if (const auto name = rust::Take(otb_window_size_name(window, i, rust::Lang())); !name.empty()) menu.children.push_back({first + i, name, i ? nullptr : "smart-select"});
    return menu;
}

void Dock::RunCorner(int action) {
    Log("dock", "corner action " + std::to_string(action));
    if (action == kCornerDesktop) RunShortcut(L"desktop");
    else if (action == kCornerOverview) StartKey::SystemChord(VK_TAB);
    else if (action == kCornerStart && startAction) startAction();
    else if (action == kCornerSearch && searchAction) searchAction();
    else if (action == kCornerNotices && noticeAction) noticeAction();
    else if (action == kCornerQuick && quickAction) quickAction();
    else if (action == kCornerLock || action == kCornerScreenOff) otb_pc_task(action == kCornerLock ? 0 : 2);
}

bool Dock::RunWindowAction(int choice, const Item& item, const std::wstring& program, const rust::JumpList* jump) {
    if (jump && choice >= kTaskFirst) return jump->Run(true, size_t(choice - kTaskFirst));
    if (jump && choice >= kRecentFirst && choice < kTaskFirst) {
        const std::wstring path = jump->Path(size_t(choice - kRecentFirst));
        if (path.empty()) return jump->Run(false, size_t(choice - kRecentFirst));
        OpenWith(item.pin, item.windows.empty() ? nullptr : item.windows.front(), {path});
        return true;
    }
    if (choice > kSeeThrough && choice <= kSeeThrough + 100) {
        for (HWND window : item.windows)
            if (IsWindow(window) && !otb_window_set_opacity(window, choice - kSeeThrough)) Log("dock", "opacity refused");
        return true;
    }
    if (choice >= kSizes && choice < kSizes + 7) {
        HWND window = item.windows.front();
        if (otb_window_size(window, choice - kSizes)) ActivateWindow(window);
        else Log("dock", "size refused");
        return true;
    }
    switch (choice) {
    case kMini: otb_mini_show(item.windows.front()); return true;
    case kLocation: shell::ShowInFolder(program); return true;
    case kTopmost: {
        HWND window = item.windows.front();
        // Right under the dock, which stays reachable.
        if (!otb_window_set_topmost(window, !otb_window_topmost(window), apps.Handle())) Log("dock", "always on top refused");
        return true;
    }
    case kNextMonitor:
        if (otb_window_next_monitor(item.windows.front())) ActivateWindow(item.windows.front());
        return true;
    case kSideBySide: TileWindows(item); return true;
    case kMinimizeAll:
        for (HWND window : item.windows)
            if (IsWindow(window) && !IsIconic(window) && !admin::Minimize(window)) ShowWindowAsync(window, SW_MINIMIZE);
        return true;
    case kAppSound: {
        const std::wstring name = ProgramOf(item);
        otb_mute_toggle(name.data(), name.size());
        return true;
    }
    case kEndTask: Log("dock", "end task: " + std::to_string(otb_end_task(item.windows.data(), item.windows.size())) + " ended"); return true;
    }
    return false;
}

// ---- the status capsule ----

float Dock::ExtrasWidth(size_t count) const {
    float wide = 0;
    for (size_t i = 0; i < std::min(count, extras.size()); ++i) wide += extras[i] == L"network" ? 36.f : 24.f;
    return wide;
}

void Dock::DrawMeter(ID2D1DeviceContext* context, const std::wstring& key, D2D1_POINT_2F at, D2D1_COLOR_F ink, bool tight) const {
    const auto label = [&](const std::wstring& text, float size, float half, float top, float bottom, D2D1_COLOR_F color) {
        draw::Label(context, text, size, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Center, D2D1::RectF(at.x - half, at.y + top, at.x + half, at.y + bottom), color, false);
    };
    bool high = false;
    const std::wstring text = MeterText(key, high);
    if (key == L"network") {
        const size_t line = std::min(text.find(L'\n'), text.size());
        const float tall = tight ? 10.5f : 13.f, size = tight ? 8.5f : 9.5f;
        label(L"↓" + text.substr(0, line), size, 20, -tall, 0, ink);
        label(L"↑" + text.substr(std::min(line + 1, text.size())), size, 20, 0, tall, ink);
        return;
    }
    if (high) ink = D2D1::ColorF(style::DockDark() ? colour::kHighLoadDark : colour::kHighLoad);
    D2D1_COLOR_F faint = ink;
    faint.a *= .72f;
    label(key == L"cpu" ? L"CPU" : L"RAM", tight ? 7.5f : 8.5f, 16, tight ? -11 : -14, -2, faint);
    label(text, tight ? 11.f : 13.f, 16, -3, tight ? 10 : 14, ink);
}

void Dock::WatchMeters(bool battery) {
    if (displayStatus && std::any_of(extras.begin(), extras.end(), IsMeter)) {
        otb_meter_sample();
        SetTimer(status.Handle(), kMeterTimer, battery ? 5000 : 2000, nullptr);
    } else {
        KillTimer(status.Handle(), kMeterTimer);
    }
}

bool Dock::StatusInputTimer(WPARAM id) {
    if (id == kMeterTimer) {
        // Nothing is read for a dock no one sees.
        if (!status.Visible() || concealedFull || concealedTray || presence <= 0) return true;
        const int now = otb_meter_sample();
        if (now != std::exchange(meterSeen, now)) DrawStatus();
        return true;
    }
    if (id != kStatusTipTimer) return false;
    KillTimer(status.Handle(), kStatusTipTimer);
    ui::ShowTip(status.Handle(), StatusWords(statusHover));
    return true;
}

// What a status part stands for right now, in words.
std::wstring Dock::StatusWords(int part) const {
    using loc::Say;
    if (part == kClock) {
        const std::wstring zone = Json::ReadFile(LegacyDataFolder() + L"\\settings.json")["DualClockZone"].String();
        const std::wstring city = zone.empty() ? L"" : loc::T(city_clock::Name(zone));
        return rust::Take(otb_clock_words(zone.data(), zone.size(), city.data(), city.size(), rust::Lang()));
    }
    if (part == kUpdate) return Say(L"업데이트를 마치려면 다시 시작해야 합니다", L"Restart to finish updating", L"更新を完了するには再起動が必要です", L"需要重新启动以完成更新");
    if (part >= kExtra && part - kExtra < int(extras.size())) {
        const std::wstring& key = extras[size_t(part - kExtra)];
        return rust::Take(otb_meter_words(key.data(), key.size(), rust::Lang()));
    }
    if (part == kQuick) {
        std::wstring words;
        if (network.present && !network.connected) words = std::wstring(Say(L"Wi-Fi 연결 안 됨", L"Wi-Fi not connected", L"Wi-Fi 未接続", L"Wi-Fi 未连接")) + L"\n";
        else if (network.present) words = (network.network.empty() ? std::wstring(L"Wi-Fi") : network.network) + L" · " + std::to_wstring(std::clamp(network.quality, 0, 100)) + L"%\n";
        const std::wstring device = audio ? audio->DeviceName() : L"";
        return words + (device.empty() ? std::wstring(Say(L"소리", L"Sound", L"サウンド", L"声音")) : device) + L" · " +
               (muted ? std::wstring(Say(L"음소거", L"muted", L"消音", L"静音")) : std::to_wstring(volume) + L"%");
    }
    if (part != kPower) return L"";
    bool connected = false;
    const int level = ReadBattery(connected);
    if (level < 0) return L"";
    std::wstring words = Say(L"배터리 ", L"Battery ", L"バッテリー ", L"电池 ") + std::to_wstring(level) + L"%";
    if (connected) return words + Say(L" · 전원 연결됨", L" · plugged in", L" · 電源に接続済み", L" · 已接通电源");
    SYSTEM_POWER_STATUS power{};
    if (!GetSystemPowerStatus(&power) || power.BatteryLifeTime == DWORD(-1)) return words;
    wchar_t left[80];
    swprintf(left, 80, Say(L" · %d시간 %d분 남음", L" · %d h %d min left", L" · 残り%d時間%d分", L" · 剩余%d小时%d分钟"), int(power.BatteryLifeTime / 3600),
             int(power.BatteryLifeTime / 60 % 60));
    return words + left;
}

void Dock::StatusTip(int part) {
    KillTimer(status.Handle(), kStatusTipTimer);
    ui::HideTip(status.Handle());
    if (part == kClock || part == kQuick || part == kPower || part == kUpdate || (part >= kExtra && part - kExtra < int(extras.size())))
        SetTimer(status.Handle(), kStatusTipTimer, 500, nullptr);
}

void Dock::AddStatusActions(int part, std::vector<GlassMenuItem>& entries) const {
    if (part == kClock) {
        entries.push_back({kCopyDate, L"오늘 날짜 복사", "calendar"});
        entries.push_back({kDatePage, L"날짜 및 시간 설정", "settings"});
    } else if (part == kQuick) {
        entries.push_back({kMuteSound, muted ? L"음소거 해제" : L"음소거", muted ? "volume" : "mute"});
        entries.push_back({kMixerPage, L"볼륨 믹서", "volume"});
        entries.push_back({kSoundPage, L"소리 설정", "settings"});
        entries.push_back({kNetworkPage, L"네트워크 설정", "wifi"});
    } else if (part == kPower) {
        entries.push_back({kPowerPage, L"전원 및 배터리 설정", "settings"});
    } else if (part == kUpdate) {
        entries.push_back({kUpdatePage, L"Windows 업데이트 열기", "settings"});
    } else if (part >= kExtra && part - kExtra < int(extras.size()) && IsMeter(extras[size_t(part - kExtra)])) {
        entries.push_back({kTasks, L"작업 관리자", "task-manager"});
    }
    if (!entries.empty()) entries.push_back({});
}

bool Dock::RunStatusAction(int choice) {
    const auto open = [](const wchar_t* what) {
        ShellExecuteW(nullptr, L"open", what, nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    };
    switch (choice) {
    case kMuteSound:
        if (audio) audio->SetMuted(!muted);
        return true;
    case kCopyDate: {
        SYSTEMTIME today{};
        GetLocalTime(&today);
        wchar_t text[16];
        swprintf(text, 16, L"%04d-%02d-%02d", today.wYear, today.wMonth, today.wDay);
        shell::CopyText(text);
        return true;
    }
    case kTasks: return open(L"taskmgr.exe");
    case kSoundPage: return open(L"ms-settings:sound");
    case kMixerPage: return open(L"ms-settings:apps-volume");
    case kNetworkPage: return open(L"ms-settings:network-status");
    case kPowerPage: return open(L"ms-settings:powersleep");
    case kDatePage: return open(L"ms-settings:dateandtime");
    case kUpdatePage: return open(L"ms-settings:windowsupdate");
    }
    return false;
}

}  // namespace otb
