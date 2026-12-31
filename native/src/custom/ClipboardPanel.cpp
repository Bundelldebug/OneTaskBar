#include "custom/ClipboardPanel.h"
#include "gfx/Colours.h"

#include <algorithm>
#include <mutex>
#include <memory>
#include <map>
#include <thread>

#include "core/RustFeatures.h"
#include "custom/Look.h"
#include "ui/Draw.h"
#include "ui/GlassMenu.h"
#include "ui/Glyphs.h"
#include "ui/Loc.h"
#include "ui/Material.h"
#include "ui/Style.h"
#include "ui/TouchInput.h"

namespace otb {

using draw::Label;
using draw::TextHeight;

namespace clipboard_history {
namespace {
constexpr size_t kLimit = 40, kMaxLength = 20000;
std::vector<Entry> items;
HWND listener = nullptr, lastForeground = nullptr;
HWINEVENTHOOK foregroundHook = nullptr;
UINT privateFormat = 0, historyFormat = 0;
bool keepImages = false;
unsigned imageGeneration = 0;
struct Reading {
    Entry entry;
    unsigned generation = 0;
    DWORD sequence = 0;
    bool shelf = false;
};
bool shotShelf = false;  // a new screenshot waits in the corner
struct PasteRequest {
    HWND target;
    DWORD sequence;
};
std::map<UINT_PTR, PasteRequest> pasteTargets;

bool Same(const Entry& a, const Entry& b) {
    if (a.image || b.image) return a.image == b.image;
    return a.text == b.text;
}

void Limit() {
    while (items.size() > kLimit) {
        auto last = std::find_if(items.rbegin(), items.rend(), [](const Entry& e) { return !e.pinned; });
        if (last == items.rend()) break;
        items.erase(std::next(last).base());
    }
}

void Add(const std::wstring& text) {
    auto existing = std::find_if(items.begin(), items.end(), [&](const Entry& e) { return !e.image && e.text == text; });
    if (existing != items.end()) {
        Entry moved = *existing;
        moved.time = GetTickCount64();
        items.erase(existing);
        items.insert(items.begin(), moved);
        return;
    }
    items.insert(items.begin(), Entry{text, false, GetTickCount64()});
    Limit();
}

constexpr UINT kReadDone = WM_APP + 71;
// Owned by the listener thread. Coalesce updates while a delayed renderer or
// thumbnail is busy, then read the latest clipboard once more.
bool reading = false, readAgain = false;
std::thread reader;

// Runs on a worker: an app that renders its clipboard text on request (Excel, for one) answers GetClipboardData only
// when it gets to it, and the dock's thread must not wait for that. The text comes back with kReadDone.
bool Excluded() {
    if (privateFormat && IsClipboardFormatAvailable(privateFormat)) return true;
    if (!historyFormat || !IsClipboardFormatAvailable(historyFormat)) return false;
    HANDLE value = GetClipboardData(historyFormat);
    if (!value || GlobalSize(value) < sizeof(DWORD)) return true;
    auto allowed = static_cast<const DWORD*>(GlobalLock(value));
    if (!allowed) return true;
    bool skip = *allowed != 1;
    GlobalUnlock(value);
    return skip;
}

void ReadOnWorker(bool images, unsigned generation) {
    auto result = std::make_unique<Reading>();
    result->generation = generation;
    std::vector<unsigned char> dib;
    bool open = false;
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (OpenClipboard(nullptr)) {
            open = true;
            break;
        }
        Sleep(30);
    }
    if (!open) {
        PostMessageW(listener, kReadDone, 0, 0);
        return;
    }
    bool skip = Excluded() || GetClipboardOwner() == listener;
    result->shelf = !skip && IsClipboardFormatAvailable(CF_DIB) && !IsClipboardFormatAvailable(CF_UNICODETEXT);
    if (!skip && IsClipboardFormatAvailable(CF_UNICODETEXT))
        if (HANDLE data = GetClipboardData(CF_UNICODETEXT))
            if (auto* chars = static_cast<const wchar_t*>(GlobalLock(data))) {
                size_t capacity = GlobalSize(data) / sizeof(wchar_t);
                size_t length = wcsnlen(chars, std::min(capacity, kMaxLength + 1));
                if (length < capacity && length <= kMaxLength) result->entry.text.assign(chars, length);
                GlobalUnlock(data);
            }
    if (images && result->shelf) {
        HANDLE data = GetClipboardData(CF_DIB);
        size_t count = data ? GlobalSize(data) : 0;
        if (count && count <= 33 * 1024 * 1024) {
            if (auto bytes = static_cast<const unsigned char*>(GlobalLock(data))) {
                dib.assign(bytes, bytes + count);
                GlobalUnlock(data);
            }
        }
    }
    result->sequence = GetClipboardSequenceNumber();
    CloseClipboard();
    if (!dib.empty()) {
        auto& entry = result->entry;
        if (auto image = otb_clip_image(dib.data(), dib.size(), &entry.preview)) {
            entry.image.reset(image, otb_clip_release);
            entry.text = std::to_wstring(entry.preview.width) + L" × " + std::to_wstring(entry.preview.height);
        }
    }
    if (PostMessageW(listener, kReadDone, 0, reinterpret_cast<LPARAM>(result.get()))) result.release();
}

void Read() {
    if (reading) {
        readAgain = true;
        return;
    }
    reading = true;
    if (reader.joinable()) reader.join();
    reader = std::thread(ReadOnWorker, keepImages, imageGeneration);
}

void Take(const std::wstring& text) {
    if (text.find_first_not_of(L" \t\r\n") == std::wstring::npos) return;
    Add(text);
}

LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_CLIPBOARDUPDATE) {
        if (GetClipboardOwner() != listener) Read();
        return 0;
    }
    if (message == kReadDone) {
        std::unique_ptr<Reading> read(reinterpret_cast<Reading*>(l));
        reading = false;
        const bool newer = readAgain && (!read || GetClipboardSequenceNumber() != read->sequence);
        readAgain = false;
        if (newer) Read();
        if (!read) return 0;
        if (shotShelf && read->shelf && GetClipboardSequenceNumber() == read->sequence) otb_shot_copied();
        if (read->entry.image) {
            if (keepImages && read->generation == imageGeneration) RecordImage(std::move(read->entry));
        } else {
            Take(read->entry.text);
        }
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

void ShelveShots(bool on) { shotShelf = on; }

void Start() {
    if (listener) return;
    historyFormat = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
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
    reading = readAgain = false;
    if (listener) {
        MSG message{};
        while (PeekMessageW(&message, listener, kReadDone, kReadDone, PM_REMOVE)) {
            delete reinterpret_cast<Reading*>(message.lParam);
        }
        DestroyWindow(listener);
        listener = nullptr;
    }
    if (foregroundHook) UnhookWinEvent(foregroundHook);
    foregroundHook = nullptr;
    for (const auto& [id, target] : pasteTargets) KillTimer(nullptr, id);
    pasteTargets.clear();
    items.clear();
    lastForeground = nullptr;
}

void KeepImages(bool on) {
    if (on == keepImages) return;
    keepImages = on;
    ++imageGeneration;
    if (!on) std::erase_if(items, [](const Entry& e) { return bool(e.image); });
}

void RecordImage(Entry entry) {
    if (!keepImages || !entry.image) return;
    entry.time = GetTickCount64();
    auto duplicate = std::find_if(items.begin(), items.end(), [&](const Entry& e) {
        return e.image && otb_clip_same(e.image.get(), entry.image.get());
    });
    if (duplicate != items.end()) {
        entry.image = duplicate->image;
        entry.preview = duplicate->preview;
        entry.pinned = duplicate->pinned;
        items.erase(duplicate);
    }
    // Reserve pinned originals first. A large new image must never displace them.
    constexpr size_t budget = 16 * 1024 * 1024;
    auto bytes = [](const Entry& e) {
        return otb_clip_bytes(e.image.get());
    };
    size_t used = bytes(entry);
    for (const auto& e : items) {
        if (e.image && e.pinned) used += bytes(e);
    }
    if (used > budget) return;
    std::erase_if(items, [&](const Entry& e) {
        if (!e.image || e.pinned) return false;
        if (used + bytes(e) > budget) return true;
        used += bytes(e);
        return false;
    });
    items.insert(items.begin(), std::move(entry));
    Limit();
}

void Pin(const Entry& entry) {
    for (auto& e : items)
        if (Same(e, entry)) e.pinned = !e.pinned;
}
void Remove(const Entry& entry) {
    items.erase(std::remove_if(items.begin(), items.end(), [&](const Entry& e) { return Same(e, entry); }), items.end());
}
void ClearUnpinned() {
    ++imageGeneration;
    items.erase(std::remove_if(items.begin(), items.end(), [](const Entry& e) { return !e.pinned; }), items.end());
}

// Puts the text back on the clipboard (not recorded again), brings back the app that was in front and presses Ctrl+V.
void PasteTarget();
void Paste(const std::wstring& text) {
    bool opened = false;
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (OpenClipboard(listener)) {
            opened = true;
            break;
        }
        Sleep(10);
    }
    if (!opened) return;
    if (!EmptyClipboard()) {
        CloseClipboard();
        return;
    }
    bool copied = false;
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* target = GlobalLock(memory)) {
            memcpy(target, text.c_str(), bytes);
            GlobalUnlock(memory);
            copied = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
            if (!copied) GlobalFree(memory);
        } else {
            GlobalFree(memory);
        }
    }
    CloseClipboard();
    if (copied) PasteTarget();
}

void Restore(const Entry& entry, bool paste) {
    if (entry.image && otb_clip_restore(entry.image.get(), listener) && paste) PasteTarget();
}

void PasteTarget() {
    const DWORD sequence = GetClipboardSequenceNumber();
    HWND target = lastForeground;
    if (target && IsWindow(target)) SetForegroundWindow(target);
    UINT_PTR timer = SetTimer(nullptr, 0, 160, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        auto found = pasteTargets.find(id);
        if (found == pasteTargets.end()) return;
        const auto [target, expected] = found->second;
        pasteTargets.erase(found);
        if (GetClipboardSequenceNumber() != expected) return;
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
    if (timer) pasteTargets[timer] = {target, sequence};
}

// For a field that takes no pasting: the keys of the text itself. The clipboard stays as it is.
void TypeOut(const std::wstring& text) {
    HWND target = lastForeground;
    if (!target || !IsWindow(target)) return;
    SetForegroundWindow(target);
    otb_type_out(text.data(), text.size(), target);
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
    if (first == std::wstring::npos) return {};
    size_t count = std::min<size_t>(400, last - first + 1);
    if (count && IS_HIGH_SURROGATE(text[first + count - 1])) --count;
    return text.substr(first, count);
}
}  // namespace

namespace {
constexpr UINT_PTR kBlink = 93;

std::wstring Link(const std::wstring& text) { return rust::Take(otb_clip_link(text.data(), text.size())); }

bool Blank(const std::wstring& text) { return text.find_first_not_of(L" \t\r\n") == std::wstring::npos; }
}  // namespace

ClipboardPanel::ClipboardPanel() : LauncherPanel(L"One TaskBar · 클립보드", 30, Style::Rise) {
    find.redraw = [this] {
        if (surface.Visible()) Render();
    };
    find.changed = [this] {
        scroll = 0;
        chosen = -1;
        Filter();
        ResetPresses();
        if (surface.Visible()) Render();
    };
}

void ClipboardPanel::Filter() {
    auto next = clipboard_history::Snapshot();
    const std::wstring asked = Preview(find.Shown());
    if (!asked.empty()) {
        std::erase_if(next, [&](const auto& entry) {
            return !otb_clip_matches(entry.text.data(), entry.text.size(), bool(entry.image), entry.pinned, asked.data(), asked.size());
        });
    }
    // Reuse only thumbnails still visible in this panel. History never owns a device bitmap.
    for (auto& entry : next) {
        if (!entry.image) continue;
        const auto prior = std::find_if(shown.begin(), shown.end(), [&](const auto& old) {
            return old.image == entry.image;
        });
        if (prior != shown.end()) entry.thumb = prior->thumb;
    }
    shown.swap(next);
}

int ClipboardPanel::Aimed() const { return chosen >= 0 ? chosen : !shown.empty() && !Blank(find.Shown()) ? 0 : -1; }

void ClipboardPanel::Choose(int index) {
    chosen = shown.empty() ? -1 : std::clamp(index, 0, int(shown.size()) - 1);
    if (chosen >= 0 && chosen < int(rows.size()) && viewHeight > 0) {
        const auto row = rows[size_t(chosen)];
        scroll = std::max(0.f, std::clamp(scroll, std::min(row.x, row.y - viewHeight), row.x));
    }
    Render();
}

bool ClipboardPanel::Back() {
    if (find.Shown().empty()) return false;
    find.Clear();
    return true;
}

void ClipboardPanel::Leaving() { KillTimer(surface.Handle(), kBlink); }

bool ClipboardPanel::Extra(UINT message, WPARAM w, LPARAM l, LRESULT& result) {
    if (message == WM_SHOWWINDOW && !w) {
        shown.clear();
        chosen = -1;
        return false;
    }
    if (message == WM_TIMER) {
        if (w != kBlink) return false;
        if (find.Focused()) Render();
        return true;
    }
    if (message == WM_KEYDOWN && !find.Composing()) {
        if (w == VK_RETURN) {
            if (Aimed() >= 0) Pressed(kEntries + Aimed());
            return true;
        }
        if (w == VK_DOWN || w == VK_UP) {
            const int step = w == VK_DOWN ? 1 : -1;
            Choose(chosen < 0 ? (step > 0 ? 0 : int(shown.size()) - 1) : chosen + step);
            return true;
        }
        if (w == VK_PRIOR || w == VK_NEXT) {
            static_assert(sizeof(D2D1_POINT_2F) == 2 * sizeof(float));
            Choose(otb_clip_page(rows.data(), rows.size(), Aimed(), viewHeight, w == VK_NEXT));
            return true;
        }
        if ((w == VK_HOME || w == VK_END) && find.Shown().empty()) {
            Choose(w == VK_HOME ? 0 : int(shown.size()) - 1);
            return true;
        }
        if (w == VK_F2 && Aimed() >= 0 && Aimed() < int(shown.size())) {
            if (l & (1LL << 30)) return true;
            const int index = Aimed();
            const auto entry = shown[size_t(index)];
            clipboard_history::Pin(entry);
            Filter();
            ResetPresses();
            const auto moved = std::find_if(shown.begin(), shown.end(), [&](const auto& item) {
                return clipboard_history::Same(entry, item);
            });
            const int target = moved == shown.end() ? index : int(moved - shown.begin());
            chosen = -1;
            Render();
            Choose(target);
            return true;
        }
        if (w == VK_DELETE && chosen >= 0) {
            const int at = chosen;
            Pressed(kRemoves + at);
            Choose(at);
            return true;
        }
    }
    return find.Message(surface.Handle(), message, w, l, result);
}

void ClipboardPanel::Context(int id) {
    if (id < kEntries || id - kEntries >= int(shown.size())) return;
    enum { kPaste = 1, kCopy, kPin, kDelete, kQr, kNote, kType, kShapes = 10 };
    static const wchar_t* const names[] = {L"한 줄로 붙여넣기", L"대문자로 붙여넣기", L"소문자로 붙여넣기", L"추적 정보 떼고 붙여넣기"};
    const auto entry = shown[size_t(id - kEntries)];
    std::vector<GlassMenuItem> menu{{kPaste, L"붙여넣기", "clipboard"}, {kCopy, L"복사만 하기", "clipboard"}, {}};
    std::wstring shapes[4];
    for (int i = 0; !entry.image && i < 4; ++i) {
        shapes[i] = rust::Take(otb_clip_shape(entry.text.data(), entry.text.size(), i));
        const bool useful = shapes[i] != entry.text && (i || entry.text.find(L'\n') != std::wstring::npos);
        if (useful) menu.push_back({kShapes + i, names[i], i == 3 ? "internet" : "edit"});
    }
    if (!entry.image && otb_type_out_can(entry.text.data(), entry.text.size())) menu.push_back({kType, L"키보드로 입력하듯 붙여넣기", "edit"});
    // One line that fits the search field: anything else would come out as another code.
    if (!entry.image && showQr && entry.text.size() <= 117 && entry.text.find_first_of(L"\r\n\t") == std::wstring::npos) menu.push_back({kQr, L"QR 코드로 보기", "smart-select"});
    menu.push_back({kNote, entry.image ? L"화면에 이미지 고정" : L"화면에 메모로 붙이기", "pin"});
    menu.push_back({});
    menu.push_back({kPin, entry.pinned ? L"고정 해제" : L"고정", "pin"});
    menu.push_back({kDelete, L"삭제", "close"});
    POINT at;
    input::PointerPosition(&at);
    const int choice = glass_menu::Run(menu, at);
    if (!choice) return;
    if (choice == kPin || choice == kDelete) {
        choice == kPin ? clipboard_history::Pin(entry) : clipboard_history::Remove(entry);
        chosen = -1;
        Filter();
        ResetPresses();
        Render();
        return;
    }
    HideNow();
    if (entry.image) {
        if (choice == kNote) otb_clip_display(entry.image.get(), at.x, at.y);
        else clipboard_history::Restore(entry, choice == kPaste);
        return;
    }
    if (choice == kNote) otb_pin_text(entry.text.data(), entry.text.size(), style::Dark());
    else if (choice == kQr) showQr(entry.text);
    else if (choice == kType) clipboard_history::TypeOut(entry.text);
    else if (choice == kCopy) shell::CopyText(entry.text);
    else clipboard_history::Paste(choice >= kShapes ? shapes[choice - kShapes] : entry.text);
}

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
    find.Clear();
    find.Focus(surface.Handle(), true);
    SetTimer(surface.Handle(), kBlink, TextField::BlinkMilliseconds(), nullptr);
    chosen = -1;
    Filter();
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
    float listTop = top + 98, listBottom = height - 16;
    viewHeight = listBottom - listTop;
    rows.clear();
    if (shown.empty()) {
        listHeight = 0;
        Label(context, Blank(find.Shown()) ? L"복사한 항목이 여기에 표시됩니다" : L"검색 결과가 없습니다", 14, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, D2D1::RectF(left, listTop + 50, right, listTop + 90), soft, false);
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
        float textHeight = entry.image ? 72.f : std::min(62.f, TextHeight(text, 13.5f, DWRITE_FONT_WEIGHT_NORMAL, textWidth, 62));
        float cardHeight = std::max(72.f, 12 + textHeight + 6 + 16 + 12);
        D2D1_RECT_F card = D2D1::RectF(left, y, right, y + cardHeight);
        rows.push_back(D2D1::Point2F(y + scroll - listTop, y + scroll - listTop + cardHeight));
        if (card.bottom > listTop && card.top < listBottom) {
            const int colour = entry.image ? -1 : otb_clip_colour(entry.text.data(), entry.text.size());
            const float textLeft = card.left + 16 + (colour >= 0 ? 34 : 0);
            const std::wstring extent = entry.image ? entry.text : rust::Take(otb_clip_extent(entry.text.data(), entry.text.size(), rust::Lang()));
            Press(context, kEntries + int(i), card, [&] {
                material::Card(context, card, 22);
                if (int(i) == Aimed()) {
                    Com<ID2D1SolidColorBrush> mark;
                    context->CreateSolidColorBrush(ink.r < .5f ? D2D1::ColorF(colour::kBlue, .92f) : D2D1::ColorF(colour::kFieldFocus, .95f), mark.Put());
                    if (mark) context->DrawRoundedRectangle(D2D1::RoundedRect(draw::Inset(card, 1, 1), 21, 21), mark.Get(), 2);
                }
                if (colour >= 0) {
                    Com<ID2D1SolidColorBrush> swatch;
                    context->CreateSolidColorBrush(D2D1::ColorF(UINT32(colour)), swatch.Put());
                    const auto face = D2D1::RoundedRect(D2D1::RectF(card.left + 16, card.top + 12, card.left + 40, card.top + 36), 8, 8);
                    context->FillRoundedRectangle(face, swatch.Get());
                    swatch->SetColor(material::Wash(.5f));
                    context->DrawRoundedRectangle(face, swatch.Get(), 1);
                }
                if (entry.image) {
                    const auto& view = entry.preview;
                    if (!entry.thumb) {
                        context->CreateBitmap(D2D1::SizeU(view.thumbWidth, view.thumbHeight), view.pixels, view.thumbWidth * 4,
                            D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE)), entry.thumb.Put());
                    }
                    if (entry.thumb) {
                        const float fit = std::min(textWidth / view.thumbWidth, textHeight / view.thumbHeight);
                        float y0 = card.top + 12 + (textHeight - fit * view.thumbHeight) / 2;
                        context->DrawBitmap(entry.thumb.Get(), D2D1::RectF(textLeft, y0, textLeft + fit * view.thumbWidth, y0 + fit * view.thumbHeight),
                                            1, D2D1_INTERPOLATION_MODE_LINEAR);
                    }
                } else {
                    draw::VerbatimLabel(context, text, 13.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                                        D2D1::RectF(textLeft, card.top + 12, card.left + 16 + textWidth, card.top + 12 + textHeight), ink, true);
                }
                const auto age = Ago(entry.time);
                Label(context, age, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                      D2D1::RectF(card.left + 16, card.top + 12 + textHeight + 6, card.right - 50, card.top + 12 + textHeight + 22), soft, false);
                if (!extent.empty())
                    draw::VerbatimLabel(context, L"·  " + extent, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Leading,
                                        D2D1::RectF(card.left + 24 + draw::TextWidth(age, 11.5f, DWRITE_FONT_WEIGHT_NORMAL), card.top + 12 + textHeight + 6, card.right - 50,
                                                    card.top + 12 + textHeight + 22),
                                        soft);
            }, 22);
            if (!entry.image && !Link(entry.text).empty()) {
                const float chip = draw::TextWidth(L"링크 열기", 11.5f, DWRITE_FONT_WEIGHT_NORMAL) + 22;
                const auto open = D2D1::RectF(card.right - 48 - chip, card.bottom - 32, card.right - 48, card.bottom - 8);
                Press(context, kLinks + int(i), open, [&] {
                    material::Card(context, open, 12);
                    Label(context, L"링크 열기", 11.5f, DWRITE_FONT_WEIGHT_NORMAL, Align::Center, open, ink, false);
                }, 12);
            }
            D2D1_RECT_F pin = D2D1::RectF(card.right - 40, card.top + 6, card.right - 10, card.top + 36);
            D2D1_RECT_F remove = D2D1::RectF(card.right - 40, card.top + 36, card.right - 10, card.top + 66);
            Press(context, kPins + int(i), pin, [&] { glyphs::Draw(context, "pin", entry.pinned ? ink : soft, D2D1::Point2F(pin.left + 15, pin.top + 15), 16); });
            Press(context, kRemoves + int(i), remove, [&] { glyphs::Draw(context, "close", soft, D2D1::Point2F(remove.left + 15, remove.top + 15), 16); });
        } else if (entry.thumb && (card.bottom < listTop - viewHeight || card.top > listBottom + viewHeight)) {
            entry.thumb.Reset();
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
    DrawFind(context, D2D1::RectF(left, top + 48, right, top + 86), ink, soft);
    return DrawClipboardCards(context, soft, ink, top, left, right);
}

void ClipboardPanel::DrawFind(ID2D1DeviceContext* context, const D2D1_RECT_F& box, const D2D1_COLOR_F& ink, const D2D1_COLOR_F& soft) {
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(material::Wash(0x20 / 255.f), brush.Put());
    const auto shape = D2D1::RoundedRect(draw::Inset(box, .5f, .5f), 18.5f, 18.5f);
    context->FillRoundedRectangle(shape, brush.Get());
    brush->SetColor(find.Focused() ? D2D1::ColorF(colour::kFieldFocus) : D2D1::ColorF(colour::kFieldEdge, 0x50 / 255.f));
    context->DrawRoundedRectangle(shape, brush.Get(), 1);
    glyphs::Draw(context, "search", soft, D2D1::Point2F(box.left + 20, (box.top + box.bottom) / 2), 16);
    find.Draw(context, D2D1::RectF(box.left + 38, box.top + 2, box.right - 14, box.bottom - 2), 13.5f, ink, L"복사 기록 검색", soft);
}

void ClipboardPanel::Wheel(int delta) {
    float next = std::clamp(scroll - delta / 120.f * 60, 0.f, std::max(0.f, listHeight - viewHeight));
    if (next == scroll) return;
    scroll = next;
    Render();
}

bool ClipboardPanel::Pointer(UINT message, float x, float y) {
    if (message == WM_LBUTTONDOWN) dragStart = {x, y};
    const int index = PressedId() - kEntries;
    if (message != WM_MOUSEMOVE || index < 0 || index >= int(shown.size()) || GetCapture() != surface.Handle()) return false;
    if (std::abs(x - dragStart.x) < 6 && std::abs(y - dragStart.y) < 6) return false;
    // Keep the entry alive across the OLE message loop, even if the panel closes.
    const auto entry = shown[size_t(index)];
    ResetPresses();
    ReleaseCapture();
    Render();
    bool copied = entry.image ? otb_drag_image(entry.image.get()) : otb_drag_text(entry.text.data(), entry.text.size());
    if (copied && Visible()) HideNow();
    return true;
}

void ClipboardPanel::Pressed(int id) {
    if (id == kClear) {
        clipboard_history::ClearUnpinned();
    } else if (id >= kLinks && id - kLinks < int(shown.size())) {
        const std::wstring address = Link(shown[size_t(id - kLinks)].text);
        HideNow();
        if (!address.empty()) shell::Open(address);
        return;
    } else if (id >= kRemoves && id - kRemoves < int(shown.size())) {
        clipboard_history::Remove(shown[size_t(id - kRemoves)]);
    } else if (id >= kPins && id - kPins < int(shown.size())) {
        clipboard_history::Pin(shown[size_t(id - kPins)]);
    } else if (id >= kEntries && id - kEntries < int(shown.size())) {
        const auto entry = shown[size_t(id - kEntries)];
        HideNow();
        if (entry.image) clipboard_history::Restore(entry, true);
        else clipboard_history::Paste(entry.text);
        return;
    } else {
        return;
    }
    Filter();
    chosen = -1;
    ResetPresses();
    Render();
}

}  // namespace otb
