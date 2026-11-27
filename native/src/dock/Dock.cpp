#include "dock/Dock.h"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cwctype>

#include "core/Log.h"
#include "shell/Icons.h"
#include "system/AudioWatcher.h"
#include "system/WifiWatcher.h"
#include "ui/Shapes.h"
#include "ui/Text.h"

namespace otb {

namespace {
// DIPs, from the C# 9.5 dock at 100 % size.
constexpr float kHeight = 52, kItem = 46, kIcon = 30, kPad = 8, kGap = 8, kBottom = 6, kStartWidth = 52, kStatusWidth = 196;
constexpr float kRadius = 18;
constexpr UINT_PTR kClockTimer = 1;
constexpr int kSearchSlot = -2;
constexpr UINT kRefreshMessage = WM_APP + 41;
constexpr UINT kAppbarMessage = WM_APP + 42;

D2D1_COLOR_F Ink(float alpha = 1) { return D2D1::ColorF(0xFFFFFF, alpha); }

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

std::wstring IconSource(const Pin& pin) {
    if (!pin.appId.empty() && pin.appId.find(L'\\') == std::wstring::npos) return L"shell:AppsFolder\\" + pin.appId;
    if (!pin.target.empty()) return pin.target;
    return pin.executable;
}

// Glass background shared by the three pieces: a dark film over the live blur and a light rim.
void Plate(ID2D1DeviceContext* context, const D2D1_RECT_F& box) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(D2D1::ColorF(0x161A22, .42f), brush.Put());
    auto shape = Squircle(box, kRadius);
    if (!shape) return;
    context->FillGeometry(shape.Get(), brush.Get());
    brush->SetColor(Ink(.16f));
    context->DrawGeometry(shape.Get(), brush.Get(), 1.f);
}

int Battery(bool& charging) {
    SYSTEM_POWER_STATUS power{};
    charging = false;
    if (!GetSystemPowerStatus(&power) || power.BatteryLifePercent > 100) return -1;
    charging = power.ACLineStatus == 1;
    return power.BatteryLifePercent;
}
}  // namespace

Dock::Dock(bool replace)
    : replace(replace),
      start(L"One TaskBar · Native start", false, true),
      apps(L"One TaskBar · Native apps", false, true),
      status(L"One TaskBar · Native status", false, true) {
    pins = LoadDockPins();
    apps.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return AppsMessage(m, w, l, r); });
    start.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return StartMessage(m, w, l, r); });
    status.OnMessage([this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return StatusMessage(m, w, l, r); });
    shellHook = RegisterWindowMessageW(L"SHELLHOOK");
    RegisterShellHookWindow(apps.Handle());
    audio.reset(new AudioWatcher(status.Handle()));
    audio->Read(volume, muted);
    wifi.reset(new WifiWatcher(status.Handle()));
    network = wifi->Read();
    Refresh();
    start.Show();
    apps.Show();
    status.Show();
    ScheduleClock();
}

Dock::~Dock() {
    DeregisterShellHookWindow(apps.Handle());
    if (appbar) {
        APPBARDATA data{sizeof(data)};
        data.hWnd = apps.Handle();
        SHAppBarMessage(ABM_REMOVE, &data);
    }
}

void Dock::Refresh() {
    foreground = GetForegroundWindow();
    auto windows = ListAppWindows();
    std::vector<Item> next;
    for (const auto& pin : pins) next.push_back(Item{pin, {}, true});
    for (const auto& window : windows) {
        Item* owner = nullptr;
        for (auto& item : next) {
            bool sameId = !item.pin.appId.empty() && !window.appId.empty() && Lower(item.pin.appId) == Lower(window.appId);
            bool sameExe = !item.pin.executable.empty() && Lower(item.pin.executable) == Lower(window.executable);
            if (sameId || sameExe) {
                owner = &item;
                break;
            }
        }
        if (!owner) {
            // A running app that is not pinned goes after the pins, one item per app.
            for (auto& item : next) {
                if (!item.pinned && Lower(item.pin.executable) == Lower(window.executable) && item.pin.appId == window.appId) {
                    owner = &item;
                    break;
                }
            }
        }
        if (!owner) {
            Pin pin;
            pin.name = window.title;
            pin.appId = window.appId;
            pin.executable = window.executable;
            pin.key = window.appId.empty() ? window.executable : window.appId;
            next.push_back(Item{pin, {}, false});
            owner = &next.back();
        }
        owner->windows.push_back(window.handle);
    }
    // The whole row follows the saved dock order, running apps included; unknown keys keep their place at the end.
    std::stable_sort(next.begin(), next.end(), [](const Item& a, const Item& b) { return DockRank(a.pin.key) < DockRank(b.pin.key); });
    items = std::move(next);
    // The row as it now stands, logged when it changes (probes find items by name from it).
    std::string order;
    for (const auto& item : items) order += Narrow(item.pin.name) + (item.windows.empty() ? "" : "*") + "|";
    if (order != loggedOrder) {
        loggedOrder = order;
        Log("dock-order", order);
    }
    Layout();
    DrawApps();
}

void Dock::Layout() {
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    float scale = apps.Scale();
    // The search button leads the row, as on the C# dock.
    appsWidth = kPad * 2 + kItem * float(items.size() + 1);
    float total = kStartWidth + kGap + appsWidth;
    int height = int(kHeight * scale + .5f);
    int bottom = replace ? info.rcMonitor.bottom - int(kBottom * scale) : info.rcWork.bottom - int(kBottom * scale);
    int top = bottom - height;
    int left = info.rcMonitor.left + (info.rcMonitor.right - info.rcMonitor.left - int(total * scale)) / 2;
    if (replace && !appbar) Reserve(height + int(kBottom * 2 * scale));
    start.Place(left, top, int(kStartWidth * scale + .5f), height);
    apps.Place(left + int((kStartWidth + kGap) * scale), top, int(appsWidth * scale + .5f), height);
    status.Place(info.rcMonitor.right - int((kStatusWidth + 12) * scale), top, int(kStatusWidth * scale + .5f), height);
    start.SetGlassShape(D2D1::RectF(0, 0, kStartWidth, kHeight), kRadius);
    apps.SetGlassShape(D2D1::RectF(0, 0, appsWidth, kHeight), kRadius);
    status.SetGlassShape(D2D1::RectF(0, 0, kStatusWidth, kHeight), kRadius);
    apps.SetInputArea(D2D1::RectF(0, 0, appsWidth, kHeight));
    start.SetInputArea(D2D1::RectF(0, 0, kStartWidth, kHeight));
    status.SetInputArea(D2D1::RectF(0, 0, kStatusWidth, kHeight));
    DrawStart();
    DrawStatus();
}

void Dock::Reserve(int heightPixels) {
    // The bottom band of the primary display, kept clear of maximised windows like the Windows taskbar's.
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    APPBARDATA data{sizeof(data)};
    data.hWnd = apps.Handle();
    data.uCallbackMessage = kAppbarMessage;
    if (!SHAppBarMessage(ABM_NEW, &data)) return;
    data.uEdge = ABE_BOTTOM;
    data.rc = info.rcMonitor;
    data.rc.top = data.rc.bottom - heightPixels;
    SHAppBarMessage(ABM_QUERYPOS, &data);
    data.rc.top = data.rc.bottom - heightPixels;
    SHAppBarMessage(ABM_SETPOS, &data);
    appbar = true;
}

void Dock::DrawStart() {
    start.Draw([&](ID2D1DeviceContext* context) {
        Plate(context, D2D1::RectF(0, 0, kStartWidth, kHeight));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Ink(), brush.Put());
        // The apps grid glyph, as the C# start piece shows.
        Text::Draw(context, L"", Text::Symbols(18), D2D1::RectF(0, 0, kStartWidth, kHeight), brush.Get());
    });
}

void Dock::DrawApps() {
    float scale = apps.Scale();
    apps.Draw([&](ID2D1DeviceContext* context) {
        Plate(context, D2D1::RectF(0, 0, appsWidth, kHeight));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Ink(), brush.Put());
        if (hover == kSearchSlot) {
            brush->SetColor(Ink(.14f));
            if (auto spot = Squircle(D2D1::RectF(kPad + 3, 5, kPad + kItem - 3, kHeight - 5), 12)) context->FillGeometry(spot.Get(), brush.Get());
            brush->SetColor(Ink());
        }
        Text::Draw(context, L"", Text::Symbols(17), D2D1::RectF(kPad, 0, kPad + kItem, kHeight), brush.Get());
        for (size_t i = 0; i < items.size(); ++i) {
            const auto& item = items[i];
            float x = kPad + kItem * float(i + 1);
            if (int(i) == hover) {
                brush->SetColor(Ink(.14f));
                if (auto spot = Squircle(D2D1::RectF(x + 3, 5, x + kItem - 3, kHeight - 5), 12)) context->FillGeometry(spot.Get(), brush.Get());
            }
            D2D1_RECT_F box = D2D1::RectF(x + (kItem - kIcon) / 2, (kHeight - kIcon) / 2 - 2, x + (kItem + kIcon) / 2, (kHeight + kIcon) / 2 - 2);
            if (auto* icon = Icons::Get(context, IconSource(item.pin), int(kIcon * scale + .5f))) {
                context->DrawBitmap(icon, box, 1.f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            } else {
                brush->SetColor(Ink(.3f));
                if (auto blank = Squircle(box, 9)) context->FillGeometry(blank.Get(), brush.Get());
            }
            if (!item.windows.empty()) {
                bool front = std::find(item.windows.begin(), item.windows.end(), foreground) != item.windows.end();
                float width = front ? 14 : 4;
                brush->SetColor(Ink(front ? .95f : .6f));
                D2D1_ROUNDED_RECT dot{D2D1::RectF(x + (kItem - width) / 2, kHeight - 7, x + (kItem + width) / 2, kHeight - 4), 1.5f, 1.5f};
                context->FillRoundedRectangle(dot, brush.Get());
            }
        }
    });
}

void Dock::DrawStatus() {
    status.Draw([&](ID2D1DeviceContext* context) {
        Plate(context, D2D1::RectF(0, 0, kStatusWidth, kHeight));
        Com<ID2D1SolidColorBrush> brush;
        context->CreateSolidColorBrush(Ink(), brush.Put());
        // Wi-Fi bars by signal quality; a faint full fan when there is no connection.
        if (network.present) {
            const wchar_t* bars = !network.connected ? L"" : network.quality >= 75 ? L"" : network.quality >= 50 ? L""
                                                                    : network.quality >= 25 ? L"" : L"";
            brush->SetColor(Ink(network.connected ? 1.f : .35f));
            Text::Draw(context, bars, Text::Symbols(15), D2D1::RectF(10, 0, 34, kHeight), brush.Get());
            brush->SetColor(Ink());
        }
        const wchar_t* sound = muted || volume == 0 ? L"" : volume < 34 ? L"" : volume < 67 ? L"" : L"";
        Text::Draw(context, sound, Text::Symbols(15), D2D1::RectF(36, 0, 60, kHeight), brush.Get());
        bool charging = false;
        int battery = Battery(charging);
        if (battery >= 0) {
            Text::Draw(context, charging ? L"" : L"", Text::Symbols(15), D2D1::RectF(62, 0, 86, kHeight), brush.Get());
            Text::Draw(context, std::to_wstring(battery) + L"%", Text::Format(12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading),
                       D2D1::RectF(88, 0, 124, kHeight), brush.Get());
        }
        wchar_t time[32] = L"", date[32] = L"";
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, time, ARRAYSIZE(time));
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, nullptr, L"M/d", date, ARRAYSIZE(date), nullptr);
        Text::Draw(context, time, Text::Format(12, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Trailing), D2D1::RectF(120, 6, kStatusWidth - 12, 28),
                   brush.Get());
        brush->SetColor(Ink(.7f));
        Text::Draw(context, date, Text::Format(11, DWRITE_FONT_WEIGHT_NORMAL, Align::Trailing), D2D1::RectF(120, 25, kStatusWidth - 12, 46),
                   brush.Get());
    });
}

void Dock::ScheduleClock() {
    // Wakes once at the next minute, then again each minute; nothing runs between.
    SYSTEMTIME now;
    GetLocalTime(&now);
    UINT wait = (60 - now.wSecond) * 1000 - now.wMilliseconds + 50;
    SetTimer(status.Handle(), kClockTimer, wait, nullptr);
}

int Dock::HitItem(int x) const {
    float dip = float(x) / apps.Scale() - kPad;
    if (dip < 0) return -1;
    int slot = int(dip / kItem);
    if (slot == 0) return kSearchSlot;
    return slot - 1 < int(items.size()) ? slot - 1 : -1;
}

void Dock::Click(int index) {
    if (index == kSearchSlot) {
        // Until the native search exists, the search button opens Windows search (Win+S).
        INPUT keys[4]{};
        for (auto& key : keys) key.type = INPUT_KEYBOARD;
        keys[0].ki.wVk = VK_LWIN;
        keys[1].ki.wVk = 'S';
        keys[2].ki.wVk = 'S';
        keys[2].ki.dwFlags = KEYEVENTF_KEYUP;
        keys[3].ki.wVk = VK_LWIN;
        keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, keys, sizeof(INPUT));
        return;
    }
    if (index < 0 || index >= int(items.size())) return;
    const auto& item = items[index];
    if (item.windows.empty()) {
        // An app takes a moment to show its first window; a second press in that time must not start it twice.
        ULONGLONG now = GetTickCount64();
        auto started = launching.find(item.pin.key);
        if (started != launching.end() && now - started->second < 6000) return;
        launching[item.pin.key] = now;
        Log("dock", "launch " + Narrow(item.pin.name));
        LaunchApp(item.pin.appId, item.pin.target.empty() ? item.pin.executable : item.pin.target);
        return;
    }
    launching.erase(item.pin.key);
    // The window in front right now, not the one seen at the last refresh: shell notices can arrive late.
    HWND now = GetForegroundWindow();
    auto front = std::find(item.windows.begin(), item.windows.end(), now);
    Log("dock", "click " + Narrow(item.pin.name) + " windows=" + std::to_string(item.windows.size()) +
                    (front != item.windows.end() ? " (in front)" : ""));
    if (front != item.windows.end()) {
        if (item.windows.size() == 1) {
            ShowWindowAsync(*front, SW_MINIMIZE);
        } else {
            // Several windows: each click brings the next one forward.
            ++front;
            ActivateWindow(front == item.windows.end() ? item.windows.front() : *front);
        }
    } else {
        ActivateWindow(item.windows.front());
    }
}

bool Dock::AppsMessage(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message == shellHook) {
        // Window created, destroyed, activated or retitled: refresh once, after the burst.
        PostMessageW(apps.Handle(), kRefreshMessage, 0, 0);
        return false;
    }
    switch (message) {
    case kRefreshMessage: {
        MSG pending;
        while (PeekMessageW(&pending, apps.Handle(), kRefreshMessage, kRefreshMessage, PM_REMOVE)) {}
        Refresh();
        return true;
    }
    case WM_MOUSEMOVE: {
        if (!tracking) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, apps.Handle(), 0};
            TrackMouseEvent(&track);
            tracking = true;
        }
        int next = HitItem(GET_X_LPARAM(l));
        if (next != hover) {
            hover = next;
            DrawApps();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        tracking = false;
        if (hover != -1) {
            hover = -1;
            DrawApps();
        }
        return true;
    case WM_LBUTTONUP:
        Click(HitItem(GET_X_LPARAM(l)));
        result = 0;
        return true;
    case kAppbarMessage:
        if (w == ABN_POSCHANGED) Layout();
        return true;
    case WM_DISPLAYCHANGE:
        Layout();
        return false;
    case WM_CLOSE:
        PostQuitMessage(0);
        return true;
    default:
        return false;
    }
}

bool Dock::StartMessage(UINT message, WPARAM, LPARAM, LRESULT&) {
    if (message == WM_LBUTTONUP) {
        // Until the native Start menu exists, the start piece opens the Windows one.
        INPUT keys[2]{};
        keys[0].type = keys[1].type = INPUT_KEYBOARD;
        keys[0].ki.wVk = keys[1].ki.wVk = VK_LWIN;
        keys[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, keys, sizeof(INPUT));
        return true;
    }
    return false;
}

bool Dock::StatusMessage(UINT message, WPARAM w, LPARAM l, LRESULT&) {
    switch (message) {
    case WM_TIMER:
        if (w == kClockTimer) {
            DrawStatus();
            SetTimer(status.Handle(), kClockTimer, 60000, nullptr);
        }
        return true;
    case AudioWatcher::kVolumeMessage:
        volume = int(w);
        muted = l != 0;
        DrawStatus();
        return true;
    case AudioWatcher::kDeviceMessage:
        audio->Rebind();
        return true;
    case WifiWatcher::kWifiMessage: {
        MSG pending;
        while (PeekMessageW(&pending, status.Handle(), WifiWatcher::kWifiMessage, WifiWatcher::kWifiMessage, PM_REMOVE)) {}
        network = wifi->Read();
        DrawStatus();
        return true;
    }
    case WM_POWERBROADCAST:
        DrawStatus();
        return false;
    default:
        return false;
    }
}

}  // namespace otb
