// The dock without a pointer: Win+T puts the keyboard on its apps and Win+B on the status area, as on Windows' taskbar.
// Arrows go along all of it, Enter or Space presses, Shift+F10 opens an app's menu, Escape gives the keyboard back.
// Screen readers are told the same parts.
#include <algorithm>

#include "dock/Dock.h"
#include "gfx/Colours.h"
#include "core/RustFeatures.h"
#include "shell/AppWindows.h"
#include "ui/Access.h"
#include "ui/Loc.h"

namespace otb {

namespace {
constexpr int kStartStop = 1, kAppStops = 1000, kStatusStops = 2000;  // + the slot (negative ones too), + the status part
}

// Start, what is left of the apps, the apps, "more", then the status parts, as they stand along the dock.
std::vector<Dock::Stop> Dock::Stops() const {
    std::vector<Stop> stops;
    if (displayApps && !style::dexStyle && !style::companionBar) stops.push_back({kStartStop, start.Handle(), D2D1::RectF(0, 0, 40, 40), loc::T(L"시작")});
    if (displayApps) {
        // Found as a press would find them: the same places in every kind of dock.
        const float step = 2, end = appsWidth;
        int last = -1;
        for (float dip = 1; dip < end; dip += step) {
            const int slot = HitItem(int(dip * apps.Scale()));
            const bool line = slot >= 0 && slot < int(items.size()) && PlaceOf(items[size_t(slot)].pin) == Place::Divider;
            if (line || slot == -1 || slot == last) {
                if (!line && slot == last && slot != -1) stops.back().at.right = dip + step;
                last = slot;
                continue;
            }
            last = slot;
            stops.push_back({kAppStops + slot, apps.Handle(), D2D1::RectF(dip - 1, 1, dip + step, 43), SlotName(slot)});
        }
    }
    if (displayStatus && status.Visible()) {
        int last = -1;
        const float length = style::DockVertical() ? float(status.PixelHeight()) / status.Scale() : statusWidth;
        for (float dip = 1; dip < length; dip += 2) {
            const int part = HitStatus(int(dip * status.Scale()));
            if (part == -1 || part == last) {
                if (part == last && part != -1) stops.back().at.right = dip + 2;
                last = part;
                continue;
            }
            last = part;
            const std::wstring name = PartName(part);
            if (name.empty()) {
                last = -1;
                continue;
            }
            stops.push_back({kStatusStops + part, status.Handle(), D2D1::RectF(dip - 1, 1, dip + 2, 43), name});
        }
    }
    return stops;
}

std::wstring Dock::SlotName(int slot) const {
    if (slot >= 0 && slot < int(items.size())) {
        const Item& item = items[size_t(slot)];
        std::wstring name = item.width > 0 ? LabelOf(item) : item.pin.name;
        if (item.windows.size() > 1) {
            wchar_t count[48];
            swprintf(count, 48, loc::Say(L", 창 %d개", L", %d windows", L"、ウィンドウ %d 個", L"，%d 个窗口"), int(item.windows.size()));
            name += count;
        } else if (!item.windows.empty()) {
            name += loc::Say(L", 실행 중", L", running", L"、実行中", L"，正在运行");
        }
        return name;
    }
    switch (slot) {
    case kSearchSlot: return loc::T(L"검색");
    case kDesktopsSlot: return loc::Say(L"작업 보기", L"Task view", L"タスクビュー", L"任务视图");
    case kDexStartSlot: return loc::T(L"시작");
    case kDexAppsSlot: return loc::T(L"모든 앱");
    case kDexShowSlot: return loc::Say(L"바탕화면 보기", L"Show desktop", L"デスクトップの表示", L"显示桌面");
    case kDexBackSlot: return loc::T(L"뒤로");
    case kMoreSlot: return loc::T(L"더 보기");
    default: return {};
    }
}

std::wstring Dock::PartName(int part) const {
    const std::wstring words = StatusWords(part);
    if (part == kTray) return loc::Say(L"숨겨진 아이콘", L"Hidden icons", L"隠れているインジケーター", L"隐藏的图标");
    if (part == kClock) return std::wstring(loc::Say(L"알림 센터, ", L"Notification center, ", L"通知センター、", L"通知中心，")) + words;
    if (part == kQuick || part == kPower) return std::wstring(loc::Say(L"빠른 설정, ", L"Quick settings, ", L"クイック設定、", L"快捷设置，")) + words;
    if (part == kInput) return std::wstring(loc::Say(L"입력 언어 ", L"Input language ", L"入力言語 ", L"输入语言 ")) + inputLabel;
    if (part == kDesktopStrip) return loc::Say(L"바탕화면 보기", L"Show desktop", L"デスクトップの表示", L"显示桌面");
    if (part >= kExtra && part - kExtra < int(extras.size()) && words.empty()) return ShortcutName(extras[size_t(part - kExtra)]);
    return words;
}

void Dock::OfferAccess() {
    for (Surface* piece : {&start, &apps, &status}) {
        const HWND window = piece->Handle();
        access::Offer(
            window,
            [this, window, piece] {
                std::vector<access::Part> parts;
                RECT frame{};
                GetWindowRect(window, &frame);
                const float s = piece->Scale();
                for (const Stop& stop : Stops()) {
                    if (stop.window != window) continue;
                    const D2D1_RECT_F at = window == start.Handle() ? stop.at : AppRect(stop.at);
                    parts.push_back({stop.id, access::kButton, stop.id == stopAt ? access::kFocused : 0,
                                     RECT{frame.left + LONG(at.left * s), frame.top + LONG(at.top * s), frame.left + LONG(at.right * s), frame.top + LONG(at.bottom * s)}, stop.name});
                }
                return parts;
            },
            [this](int id) { PressStop(id); });
    }
}

void Dock::PressStop(int id) {
    Select();
    if (id == kStartStop) {
        if (startAction) startAction();
        else SendStartKeys();
    } else if (id >= kStatusStops) {
        ClickStatus(id - kStatusStops);
    } else {
        Click(id - kAppStops);
    }
}

void Dock::TakeKeyboard(bool onStatus) {
    const auto stops = Stops();
    if (stops.empty()) return;
    if (autoHide) Reveal();
    const bool again = stopAt && GetForegroundWindow() == apps.Handle();
    if (!again) keyboardFrom = GetForegroundWindow();
    const auto first = std::find_if(stops.begin(), stops.end(), [onStatus](const Stop& stop) { return onStatus ? stop.id >= kStatusStops : stop.id >= kAppStops && stop.id < kStatusStops; });
    // Pressed again it goes on to the next one, as on Windows' taskbar.
    if (again && (stopAt >= kStatusStops) == onStatus) return StepStop(1);
    stopAt = first == stops.end() ? stops.front().id : first->id;
    otb_may_activate();
    SetForegroundWindow(apps.Handle());
    SetFocus(apps.Handle());
    DrawStops();
    access::Tell(first == stops.end() ? stops.front().window : first->window, stopAt);
}

void Dock::StepStop(int by) {
    const auto stops = Stops();
    if (stops.empty()) return;
    auto at = std::find_if(stops.begin(), stops.end(), [this](const Stop& stop) { return stop.id == stopAt; });
    int index = at == stops.end() ? 0 : int(at - stops.begin()) + by;
    index = (index + int(stops.size())) % int(stops.size());
    stopAt = stops[size_t(index)].id;
    DrawStops();
    access::Tell(stops[size_t(index)].window, stopAt);
}

void Dock::LeaveKeyboard(bool giveBack) {
    if (!stopAt) return;
    stopAt = 0;
    DrawStops();
    if (giveBack && IsWindow(keyboardFrom)) SetForegroundWindow(keyboardFrom);
    keyboardFrom = nullptr;
}

void Dock::DrawStops() {
    DrawApps();
    DrawStatus();
    if (displayApps && start.Visible()) DrawStart();
}

void Dock::DrawStop(ID2D1DeviceContext* context, HWND window) const {
    if (!stopAt) return;
    for (const Stop& stop : Stops()) {
        if (stop.id != stopAt || stop.window != window) continue;
        const D2D1_RECT_F place = window == start.Handle() ? stop.at : AppRect(stop.at);
        const D2D1_RECT_F box = D2D1::RectF(place.left + 2, place.top + 2, place.right - 2, place.bottom - 2);
        const float round = window == start.Handle() ? 18.f : 12.f;
        Com<ID2D1SolidColorBrush> line;
        context->CreateSolidColorBrush(D2D1::ColorF(colour::kBlack, .45f), line.Put());
        if (!line) return;
        context->DrawRoundedRectangle(D2D1::RoundedRect(box, round, round), line.Get(), 3.5f);
        line->SetColor(D2D1::ColorF(colour::kFocusBlue));
        context->DrawRoundedRectangle(D2D1::RoundedRect(box, round, round), line.Get(), 2);
    }
}

bool Dock::StopKey(UINT message, WPARAM key) {
    if (message == WM_KILLFOCUS || (message == WM_ACTIVATE && LOWORD(key) == WA_INACTIVE)) {
        LeaveKeyboard(false);
        return false;
    }
    if (!stopAt || (message != WM_KEYDOWN && message != WM_SYSKEYDOWN)) return false;
    switch (key) {
    case VK_LEFT:
    case VK_UP: StepStop(-1); return true;
    case VK_RIGHT:
    case VK_DOWN: StepStop(1); return true;
    case VK_TAB: StepStop(GetKeyState(VK_SHIFT) < 0 ? -1 : 1); return true;
    case VK_HOME:
    case VK_END: {
        const auto stops = Stops();
        if (stops.empty()) return true;
        stopAt = key == VK_HOME ? stops.back().id : stops.front().id;
        StepStop(key == VK_HOME ? 1 : -1);
        return true;
    }
    case VK_ESCAPE: LeaveKeyboard(true); return true;
    case VK_RETURN:
    case VK_SPACE: {
        const int id = stopAt;
        LeaveKeyboard(false);
        PressStop(id);
        return true;
    }
    case VK_APPS:
    case VK_F10: {
        if (key == VK_F10 && GetKeyState(VK_SHIFT) >= 0) return false;
        const int slot = stopAt - kAppStops;
        if (stopAt == kStartStop) OpenStartMenu();
        else if (slot >= 0 && slot < int(items.size())) AppMenu(items[size_t(slot)]);
        return true;
    }
    default: return false;
    }
}

}  // namespace otb
