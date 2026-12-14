#include "custom/ClipboardPanel.h"

#include <algorithm>
#include <mutex>
#include <atomic>
#include <memory>
#include <map>
#include <thread>

#include "custom/Look.h"
#include "ui/Draw.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/Style.h"

namespace otb {

using draw::Label;
using draw::TextHeight;

namespace clipboard_history {
namespace {
constexpr size_t kLimit = 40, kMaxLength = 20000;
std::vector<Entry> items;
std::wstring ignore;
HWND listener = nullptr, lastForeground = nullptr;
HWINEVENTHOOK foregroundHook = nullptr;
UINT privateFormat = 0;
std::map<UINT_PTR, HWND> pasteTargets;

void Add(const std::wstring& text) {
    auto existing = std::find_if(items.begin(), items.end(), [&](const Entry& e) { return e.text == text; });
    if (existing != items.end()) {
        Entry moved = *existing;
        moved.time = GetTickCount64();
        items.erase(existing);
        items.insert(items.begin(), moved);
        return;
    }
    items.insert(items.begin(), Entry{text, false, GetTickCount64()});
    while (items.size() > kLimit) {
        auto last = std::find_if(items.rbegin(), items.rend(), [](const Entry& e) { return !e.pinned; });
        if (last == items.rend()) break;
        items.erase(std::next(last).base());
    }
}

constexpr UINT kReadDone = WM_APP + 71;
std::atomic<bool> reading{false};
std::thread reader;

// Runs on a worker: an app that renders its clipboard text on request (Excel, for one) answers GetClipboardData only
// when it gets to it, and the dock's thread must not wait for that. The text comes back with kReadDone.
void ReadOnWorker() {
    std::wstring* text = new std::wstring;
    bool open = false;
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (OpenClipboard(nullptr)) {
            open = true;
            break;
        }
        Sleep(30);
    }
    if (!open) {
        delete text;
        reading = false;
        return;
    }
    bool skip = privateFormat && IsClipboardFormatAvailable(privateFormat);
    if (!skip && IsClipboardFormatAvailable(CF_UNICODETEXT))
        if (HANDLE data = GetClipboardData(CF_UNICODETEXT))
            if (auto* chars = static_cast<const wchar_t*>(GlobalLock(data))) {
                size_t length = wcsnlen(chars, kMaxLength + 1);
                if (length <= kMaxLength) text->assign(chars, length);
                GlobalUnlock(data);
            }
    if (open) CloseClipboard();
    if (!PostMessageW(listener, kReadDone, 0, reinterpret_cast<LPARAM>(text))) delete text;
    reading = false;
}

void Read() {
    if (reading.exchange(true)) return;
    if (reader.joinable()) reader.join();
    reader = std::thread(ReadOnWorker);
}

void Take(const std::wstring& text) {
    if (text.find_first_not_of(L" \t\r\n") == std::wstring::npos) return;
    if (!ignore.empty() && ignore == text) {
        ignore.clear();
        return;
    }
    Add(text);
}

[[maybe_unused]] void ReadNow() {
    if (!OpenClipboard(listener)) return;
    std::wstring text;
    bool skip = privateFormat && IsClipboardFormatAvailable(privateFormat);
    if (!skip && IsClipboardFormatAvailable(CF_UNICODETEXT))
        if (HANDLE data = GetClipboardData(CF_UNICODETEXT))
            if (auto* chars = static_cast<const wchar_t*>(GlobalLock(data))) {
                size_t length = wcsnlen(chars, kMaxLength + 1);
                if (length <= kMaxLength) text.assign(chars, length);
                GlobalUnlock(data);
            }
    CloseClipboard();
    if (text.find_first_not_of(L" \t\r\n") == std::wstring::npos) return;
    if (!ignore.empty() && ignore == text) {
        ignore.clear();
        return;
    }
    Add(text);
}

LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_CLIPBOARDUPDATE) {
        Read();
        return 0;
    }
    if (message == kReadDone) {
        std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(l));
        if (text) Take(*text);
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

void CALLBACK Foreground(HWINEVENTHOOK, DWORD, HWND window, LONG, LONG, DWORD, DWORD) {
    DWORD process = 0;
    if (window) GetWindowThreadProcessId(window, &process);
    if (window && process != GetCurrentProcessId()) lastForeground = window;
}
}  // namespace

void Start() {
    if (listener) return;
    privateFormat = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    WNDCLASSEXW type{sizeof(type)};
    type.lpfnWndProc = &Procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"OneTaskBar.ClipboardHistory";
    RegisterClassExW(&type);
    listener = CreateWindowExW(0, type.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);
    if (listener) AddClipboardFormatListener(listener);
    foregroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, &Foreground, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

std::vector<Entry> Snapshot() {
    std::vector<Entry> ordered;
    for (const auto& e : items)
        if (e.pinned) ordered.push_back(e);
    for (const auto& e : items)
        if (!e.pinned) ordered.push_back(e);
    return ordered;
}

void Stop() {
    if (listener) RemoveClipboardFormatListener(listener);
    if (reader.joinable()) reader.join();
    if (listener) {
        MSG message{};
        while (PeekMessageW(&message, listener, kReadDone, kReadDone, PM_REMOVE)) {
            delete reinterpret_cast<std::wstring*>(message.lParam);
        }
        DestroyWindow(listener);
        listener = nullptr;
    }
    if (foregroundHook) UnhookWinEvent(foregroundHook);
    foregroundHook = nullptr;
    for (const auto& [id, target] : pasteTargets) KillTimer(nullptr, id);
    pasteTargets.clear();
    items.clear();
    ignore.clear();
    lastForeground = nullptr;
}

void Pin(const std::wstring& text) {
    for (auto& e : items)
        if (e.text == text) e.pinned = !e.pinned;
}
void Remove(const std::wstring& text) {
    items.erase(std::remove_if(items.begin(), items.end(), [&](const Entry& e) { return e.text == text; }), items.end());
}
void ClearUnpinned() {
    items.erase(std::remove_if(items.begin(), items.end(), [](const Entry& e) { return !e.pinned; }), items.end());
}

// Puts the text back on the clipboard (not recorded again), brings back the app that was in front and presses Ctrl+V.
void Paste(const std::wstring& text) {
    if (!OpenClipboard(listener)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* target = GlobalLock(memory)) {
            memcpy(target, text.c_str(), bytes);
            GlobalUnlock(memory);
            ignore = text;
            if (!SetClipboardData(CF_UNICODETEXT, memory)) {
                GlobalFree(memory);
                ignore.clear();
            }
        } else {
            GlobalFree(memory);
        }
    }
    CloseClipboard();
    HWND target = lastForeground;
    if (target && IsWindow(target)) SetForegroundWindow(target);
    UINT_PTR timer = SetTimer(nullptr, 0, 160, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        auto found = pasteTargets.find(id);
        if (found == pasteTargets.end()) return;
        HWND target = found->second;
        pasteTargets.erase(found);
        if (!IsWindow(target) || GetForegroundWindow() != target) return;
        INPUT keys[4]{};
        for (auto& key : keys) key.type = INPUT_KEYBOARD;
        keys[0].ki.wVk = VK_CONTROL;
        keys[1].ki.wVk = 'V';
        keys[2].ki.wVk = 'V';
        keys[2].ki.dwFlags = KEYEVENTF_KEYUP;
        keys[3].ki.wVk = VK_CONTROL;
        keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, keys, sizeof(INPUT));
    });
    if (timer) pasteTargets[timer] = target;
}
}  // namespace clipboard_history

namespace {
std::wstring Ago(ULONGLONG time) {
    ULONGLONG minutes = (GetTickCount64() - time) / 60000;
    if (minutes < 1) return L"방금";
    if (minutes < 60) return std::to_wstring(minutes) + L"분 전";
    if (minutes < 60 * 24) return std::to_wstring(minutes / 60) + L"시간 전";
    return std::to_wstring(minutes / 60 / 24) + L"일 전";
}
std::wstring Preview(const std::wstring& text) {
    size_t first = text.find_first_not_of(L" \t\r\n"), last = text.find_last_not_of(L" \t\r\n");
    std::wstring trimmed = first == std::wstring::npos ? L"" : text.substr(first, last - first + 1);
    return trimmed.size() > 400 ? trimmed.substr(0, 400) : trimmed;
}
}  // namespace

ClipboardPanel::ClipboardPanel() : LauncherPanel(L"One TaskBar · 클립보드", 30, Style::Rise) {}

void ClipboardPanel::ToggleBeside(HWND window) {
    if (Visible()) {
        Close();
        return;
    }
    anchor = RECT{};
    if (window) GetWindowRect(window, &anchor);
    FromTop(0);
    Open();
}

void ClipboardPanel::ToggleFromTopCapsule(const RECT& source,TopBar* bar) {
    if (Visible()) { Close(); return; }
    if (IsRectEmpty(&source)) return;
    anchor = {};
    if(bar)FromFixedCapsule(*bar,9,source);else FromStatusCapsule(source);
    Open();
}

void ClipboardPanel::Load() {
    shown = clipboard_history::Snapshot();
    scroll = 0;
}

D2D1_POINT_2F ClipboardPanel::Position(float w, float h, float, float, const D2D1_RECT_F& work) {
    // 12 left of the panel that opened it with the same top; right of it when there is no room; inside the work area by 8.
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(style::DockMonitor(), &info);
    float scale = surface.Scale();
    bool known = anchor.right > anchor.left;
    float left = known ? (anchor.left - info.rcMonitor.left) / scale : work.right, right = known ? (anchor.right - info.rcMonitor.left) / scale : work.right;
    float top = known ? (anchor.top - info.rcMonitor.top) / scale : work.bottom - h;
    float x = left - w - 12;
    if (x < work.left + 8) x = right + 12;
    x = std::max(work.left + 8, std::min(work.right - w - 8, x));
    float y = std::max(work.top + 8, std::min(work.bottom - h - 8, top));
    return D2D1::Point2F(x, y);
}

void ClipboardPanel::DrawClipboardCards(ID2D1DeviceContext*& context, D2D1_COLOR_F& soft, D2D1_COLOR_F& ink, float& top,
    float& left, float& right) {
    float listTop = top + 50, listBottom = height - 16;
    viewHeight = listBottom - listTop;
    if (shown.empty()) {
        Label(context, L"복사한 항목이 여기에 표시됩니다", 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(left, listTop + 50, right, listTop + 90), soft, false);
        return;
    }
    D2D1_RECT_F view = D2D1::RectF(0, listTop, width, listBottom);
    context->PushAxisAlignedClip(view, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    size_t firstSpot = SpotCount();
    float y = listTop - scroll;
    for (size_t i = 0; i < shown.size() && i < 200; ++i) {
        const auto& entry = shown[i];
        std::wstring text = Preview(entry.text);
        float textWidth = right - left - 16 - 44;
        float textHeight = std::min(62.f, TextHeight(text, 13.5f, DWRITE_FONT_WEIGHT_NORMAL, textWidth, 62));
        float cardHeight = std::max(72.f, 12 + textHeight + 6 + 16 + 12);
        D2D1_RECT_F card = D2D1::RectF(left, y, right, y + cardHeight);
        if (card.bottom > listTop && card.top < listBottom) {
            Press(context, kEntries + int(i), card, [&] {
                material::Card(context, card, 22);
                Label(context, text, 13.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading, D2D1::RectF(card.left + 16, card.top + 12, card.left + 16 + textWidth, card.top + 12 + textHeight), ink,
                      true, true);
                Label(context, Ago(entry.time), 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                      D2D1::RectF(card.left + 16, card.top + 12 + textHeight + 6, card.right - 50, card.top + 12 + textHeight + 22), soft, false);
            }, 22);
            D2D1_RECT_F pin = D2D1::RectF(card.right - 40, card.top + 6, card.right - 10, card.top + 36);
            D2D1_RECT_F remove = D2D1::RectF(card.right - 40, card.top + 36, card.right - 10, card.top + 66);
            Press(context, kPins + int(i), pin, [&] { glyphs::Draw(context, "pin", entry.pinned ? ink : soft, D2D1::Point2F(pin.left + 15, pin.top + 15), 16); });
            Press(context, kRemoves + int(i), remove, [&] { glyphs::Draw(context, "close", soft, D2D1::Point2F(remove.left + 15, remove.top + 15), 16); });
        }
        y += cardHeight + 9;
    }
    listHeight = y + scroll - listTop;
    context->PopAxisAlignedClip();
    ClipSpots(firstSpot, view);
}

void ClipboardPanel::Content(ID2D1DeviceContext* context) {
    D2D1_COLOR_F ink = material::Text(), soft = material::Muted();
    float left = 18, right = width - 18, top = 18;
    // Header: "클립보드" 19 semibold and "모두 지우기" (32 high).
    Label(context, L"클립보드", 19, DWRITE_FONT_WEIGHT_SEMI_BOLD, Align::Leading, D2D1::RectF(left + 4, top, right - 110, top + 40), ink, false);
    float clearWidth = draw::TextWidth(L"모두 지우기", 13, DWRITE_FONT_WEIGHT_NORMAL) + 28;
    D2D1_RECT_F clear = D2D1::RectF(right - clearWidth, top + 4, right, top + 36);
    Press(context, kClear, clear, [&] {
        material::Card(context, clear, 16);
        Label(context, L"모두 지우기", 13, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, clear, ink, false);
    }, 16);
    return DrawClipboardCards(context, soft, ink, top, left, right);
}

void ClipboardPanel::Wheel(int delta) {
    float next = std::clamp(scroll - delta / 120.f * 60, 0.f, std::max(0.f, listHeight - viewHeight));
    if (next == scroll) return;
    scroll = next;
    Render();
}

void ClipboardPanel::Pressed(int id) {
    if (id == kClear) {
        clipboard_history::ClearUnpinned();
    } else if (id >= kRemoves && id - kRemoves < int(shown.size())) {
        clipboard_history::Remove(shown[size_t(id - kRemoves)].text);
    } else if (id >= kPins && id - kPins < int(shown.size())) {
        clipboard_history::Pin(shown[size_t(id - kPins)].text);
    } else if (id >= kEntries && id - kEntries < int(shown.size())) {
        std::wstring text = shown[size_t(id - kEntries)].text;
        HideNow();
        clipboard_history::Paste(text);
        return;
    } else {
        return;
    }
    shown = clipboard_history::Snapshot();
    ResetPresses();
    Render();
}

}  // namespace otb
