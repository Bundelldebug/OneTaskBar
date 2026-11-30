#include "system/TrayIcons.h"

#include <objbase.h>
#include <shellapi.h>
#include <uiautomation.h>

#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <cwctype>
#include <deque>
#include <mutex>
#include <thread>

#include "core/Com.h"
#include "core/Log.h"
#include "shell/Takeover.h"

namespace otb {

// Named, not anonymous: GCC devirtualises calls through COM interfaces it believes are local to this file.
namespace tray_detail {

HWND Overflow() {
    for (const wchar_t* name : {L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow"}) {
        HWND found = FindWindowW(name, nullptr);
        if (found && IsWindowVisible(found)) return found;
    }
    return nullptr;
}

// The overflow is made transparent before and as it opens, so only this app's panel is seen.
void MaskOverflow() {
    for (const wchar_t* name : {L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow"})
        if (HWND found = FindWindowW(name, nullptr)) takeover::MaskWindow(found);
}

void UnmaskOverflow() {
    for (const wchar_t* name : {L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow"})
        if (HWND found = FindWindowW(name, nullptr)) takeover::UnmaskWindow(found);
}

std::wstring Taken(BSTR value) {
    std::wstring text = value ? value : L"";
    SysFreeString(value);
    return text;
}

bool Has(const std::wstring& text, const wchar_t* part) {
    std::wstring lower = text, wanted = part;
    for (auto& c : lower) c = wchar_t(std::towlower(c));
    for (auto& c : wanted) c = wchar_t(std::towlower(c));
    return lower.find(wanted) != std::wstring::npos;
}

// TrayButtonAction.IsChevron.
bool Chevron(const std::wstring& id, const std::wstring& name) {
    return Has(id, L"Chevron") || Has(id, L"Overflow") || Has(name, L"숨겨진") || Has(name, L"오버플로") || Has(name, L"더 많은 아이콘") ||
           Has(name, L"hidden") || Has(name, L"overflow");
}

std::vector<Com<IUIAutomationElement>> Buttons(IUIAutomation* automation, HWND window) {
    std::vector<Com<IUIAutomationElement>> found;
    Com<IUIAutomationElement> root;
    Com<IUIAutomationCondition> condition;
    Com<IUIAutomationElementArray> all;
    VARIANT type;
    VariantInit(&type);
    type.vt = VT_I4;
    type.lVal = UIA_ButtonControlTypeId;
    if (!window || FAILED(automation->ElementFromHandle(window, root.Put())) || !root ||
        FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, type, condition.Put())) ||
        FAILED(root->FindAll(TreeScope_Descendants, condition.Get(), all.Put())) || !all)
        return found;
    int count = 0;
    all->get_Length(&count);
    for (int i = 0; i < std::min(count, 128); ++i) {
        Com<IUIAutomationElement> element;
        if (SUCCEEDED(all->GetElement(i, element.Put())) && element) found.push_back(std::move(element));
    }
    return found;
}

std::wstring Name(IUIAutomationElement* element) {
    BSTR value = nullptr;
    return SUCCEEDED(element->get_CurrentName(&value)) ? Taken(value) : L"";
}

// TrayButtonAction.Invoke: the button's own action; the chevron may only expand or toggle.
bool Press(IUIAutomationElement* element, bool chevron) {
    Com<IUIAutomationInvokePattern> invoke;
    if (SUCCEEDED(element->GetCurrentPatternAs(UIA_InvokePatternId, __uuidof(IUIAutomationInvokePattern), invoke.PutVoid())) && invoke)
        return SUCCEEDED(invoke->Invoke());
    if (!chevron) return false;
    Com<IUIAutomationExpandCollapsePattern> expand;
    if (SUCCEEDED(element->GetCurrentPatternAs(UIA_ExpandCollapsePatternId, __uuidof(IUIAutomationExpandCollapsePattern), expand.PutVoid())) && expand) {
        ExpandCollapseState state = ExpandCollapseState_Collapsed;
        expand->get_CurrentExpandCollapseState(&state);
        return SUCCEEDED(state == ExpandCollapseState_Collapsed ? expand->Expand() : expand->Collapse());
    }
    Com<IUIAutomationTogglePattern> toggle;
    if (SUCCEEDED(element->GetCurrentPatternAs(UIA_TogglePatternId, __uuidof(IUIAutomationTogglePattern), toggle.PutVoid())) && toggle)
        return SUCCEEDED(toggle->Toggle());
    return false;
}

bool PressChevron(IUIAutomation* automation) {
    for (auto& button : Buttons(automation, FindWindowW(L"Shell_TrayWnd", nullptr))) {
        BSTR value = nullptr;
        std::wstring id = SUCCEEDED(button->get_CurrentAutomationId(&value)) ? Taken(value) : L"";
        if (id.rfind(L"Appid: ", 0) == 0) continue;
        if (Chevron(id, Name(button.Get()))) return Press(button.Get(), true);
    }
    return false;
}

bool WaitOverflow(int tries) {
    for (int i = 0; i < tries; ++i) {
        MaskOverflow();
        if (Overflow()) return true;
        Sleep(10);
    }
    return false;
}

// ExplorerBridge.OpenTray.
bool OpenOverflow(IUIAutomation* automation) {
    if (Overflow()) return true;
    MaskOverflow();
    if (PressChevron(automation) && WaitOverflow(100)) return true;
    // A taskbar that hides itself may have no chevron in its tree: it is told to stay for a moment (still transparent).
    HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
    APPBARDATA data{sizeof(data)};
    data.hWnd = bar;
    UINT state = UINT(SHAppBarMessage(ABM_GETSTATE, &data));
    if (!bar || !(state & ABS_AUTOHIDE)) return false;
    data.lParam = LPARAM(state & ~UINT(ABS_AUTOHIDE));
    SHAppBarMessage(ABM_SETSTATE, &data);
    bool pressed = false;
    for (int i = 0; i < 20 && !pressed; ++i) {
        pressed = PressChevron(automation);
        if (!pressed) Sleep(25);
    }
    bool opened = pressed && WaitOverflow(60);
    data.lParam = LPARAM(state);
    SHAppBarMessage(ABM_SETSTATE, &data);
    takeover::Maintain();
    return opened;
}

// TrayFrame.Read: the overflow's own pixels, not what is behind it.
struct Frame {
    RECT bounds{};
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;

    bool Read(HWND window) {
        if (!window || !GetWindowRect(window, &bounds)) return false;
        width = bounds.right - bounds.left;
        height = bounds.bottom - bounds.top;
        if (width < 1 || height < 1 || width > 2048 || height > 2048) return false;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        HDC dc = CreateCompatibleDC(nullptr);
        HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        bool read = false;
        if (bitmap) {
            HGDIOBJ before = SelectObject(dc, bitmap);
            read = PrintWindow(window, dc, 2 /* PW_RENDERFULLCONTENT */) != FALSE;
            GdiFlush();
            if (read) pixels.assign(static_cast<uint32_t*>(bits), static_cast<uint32_t*>(bits) + size_t(width) * height);
            SelectObject(dc, before);
            DeleteObject(bitmap);
        }
        DeleteDC(dc);
        return read;
    }
};

int Spread(uint32_t a, uint32_t b) {
    int blue = std::abs(int(a & 255) - int(b & 255)), green = std::abs(int(a >> 8 & 255) - int(b >> 8 & 255)),
        red = std::abs(int(a >> 16 & 255) - int(b >> 16 & 255));
    return std::max(blue, std::max(green, red));
}

// TrayIconPixels.RemoveBackground: the connected background goes, and the edge pixels get a soft transparency from how far
// each is from the background colour. `pixels` leaves as straight-alpha BGRA.
void RemoveBackground(std::vector<uint32_t>& pixels, int side) {
    const uint32_t back = pixels[0];
    std::vector<char> seen(pixels.size()), cleared(pixels.size());
    std::deque<int> queue;
    for (int i = 0; i < side; ++i) {
        queue.push_back(i);
        queue.push_back((side - 1) * side + i);
        queue.push_back(i * side);
        queue.push_back(i * side + side - 1);
    }
    auto around = [side](int pixel, int (&next)[4]) {
        int x = pixel % side, y = pixel / side;
        next[0] = x > 0 ? pixel - 1 : -1;
        next[1] = x + 1 < side ? pixel + 1 : -1;
        next[2] = y > 0 ? pixel - side : -1;
        next[3] = y + 1 < side ? pixel + side : -1;
    };
    std::vector<uint32_t> source = pixels;
    for (auto& pixel : pixels) pixel |= 0xFF000000u;
    while (!queue.empty()) {
        int pixel = queue.front();
        queue.pop_front();
        if (seen[pixel]) continue;
        seen[pixel] = 1;
        if (Spread(source[pixel], back) > 6) continue;
        pixels[pixel] = 0;
        cleared[pixel] = 1;
        int next[4];
        around(pixel, next);
        for (int other : next)
            if (other >= 0) queue.push_back(other);
    }
    // How far solid artwork sits from the background: the upper quartile of what is left.
    std::vector<int> distances;
    for (size_t pixel = 0; pixel < pixels.size(); ++pixel) {
        if (cleared[pixel]) continue;
        int distance = Spread(source[pixel], back);
        if (distance > 40) distances.push_back(distance);
    }
    if (distances.size() < 4) return;
    std::sort(distances.begin(), distances.end());
    double reference = std::max(48, distances[distances.size() * 3 / 4]);
    // Two pixels deep from the cleared area is where the shell's smoothing lies.
    std::vector<int> depth(pixels.size());
    std::deque<int> frontier;
    for (int pixel = 0; pixel < int(pixels.size()); ++pixel)
        if (cleared[pixel]) frontier.push_back(pixel);
    while (!frontier.empty()) {
        int pixel = frontier.front();
        frontier.pop_front();
        int reached = cleared[pixel] ? 0 : depth[pixel];
        if (reached >= 2) continue;
        int next[4];
        around(pixel, next);
        for (int other : next) {
            if (other < 0 || cleared[other] || depth[other]) continue;
            depth[other] = reached + 1;
            frontier.push_back(other);
        }
    }
    for (size_t pixel = 0; pixel < pixels.size(); ++pixel) {
        if (!depth[pixel] || cleared[pixel]) continue;
        double alpha = std::min(1.0, Spread(source[pixel], back) / reference);
        if (alpha >= .97) continue;
        if (alpha < .05) {
            pixels[pixel] = 0;
            continue;
        }
        // The background taken back out of the blended colour.
        uint32_t result = uint32_t(alpha * 255 + .5) << 24;
        for (int shift = 0; shift < 24; shift += 8) {
            double value = (int(source[pixel] >> shift & 255) - int(back >> shift & 255) * (1 - alpha)) / alpha;
            result |= uint32_t(std::clamp(value, 0.0, 255.0)) << shift;
        }
        pixels[pixel] = result;
    }
}

// TrayIconPixels.Extract: the button's middle 82 %, background removed, cut to what is visible.
TrayIconImage Extract(const Frame& frame, const RECT& button) {
    TrayIconImage image;
    int width = button.right - button.left, height = button.bottom - button.top;
    if (button.left < frame.bounds.left || button.top < frame.bounds.top || button.right > frame.bounds.right || button.bottom > frame.bounds.bottom)
        return image;
    int side = int(std::min(width, height) * .82);
    if (side < 8 || side > 256) return image;
    int left = int(button.left - frame.bounds.left + (width - side) / 2.0 + .5), top = int(button.top - frame.bounds.top + (height - side) / 2.0 + .5);
    if (left < 0 || top < 0 || left + side > frame.width || top + side > frame.height) return image;
    std::vector<uint32_t> pixels(size_t(side) * side);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) pixels[size_t(y) * side + x] = frame.pixels[size_t(top + y) * frame.width + left + x] & 0xFFFFFFu;
    RemoveBackground(pixels, side);
    int l = side, t = side, r = -1, b = -1, visible = 0;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x)
            if (pixels[size_t(y) * side + x] >> 24) {
                ++visible;
                l = std::min(l, x);
                r = std::max(r, x);
                t = std::min(t, y);
                b = std::max(b, y);
            }
    if (visible < 4) return image;
    image.width = r - l + 1;
    image.height = b - t + 1;
    for (int y = t; y <= b; ++y)
        for (int x = l; x <= r; ++x) {
            uint32_t pixel = pixels[size_t(y) * side + x], alpha = pixel >> 24, result = alpha << 24;
            for (int shift = 0; shift < 24; shift += 8) result |= ((pixel >> shift & 255) * alpha / 255) << shift;
            image.pixels.push_back(result);
        }
    return image;
}

std::wstring Normalize(const std::wstring& value) {
    std::wstring result;
    for (wchar_t c : value)
        if (std::iswalnum(c) || (c >= 0xAC00 && c <= 0xD7A3)) result += wchar_t(std::towlower(c));
    return result;
}

struct Saved {
    std::wstring tooltip, path;
};

// The programs Explorer remembers icons for (HKCU\Control Panel\NotifyIconSettings).
std::vector<Saved> ReadSaved() {
    std::vector<Saved> result;
    HKEY root;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\NotifyIconSettings", 0, KEY_READ, &root) != ERROR_SUCCESS) return result;
    for (DWORD i = 0; i < 1024; ++i) {
        wchar_t name[256];
        DWORD length = 256;
        if (RegEnumKeyExW(root, i, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        auto text = [&](const wchar_t* value) {
            wchar_t data[1024] = L"";
            DWORD size = sizeof(data);
            return RegGetValueW(root, name, value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, data, &size) == ERROR_SUCCESS ? std::wstring(data)
                                                                                                                                : std::wstring();
        };
        Saved saved{text(L"InitialTooltip"), text(L"ExecutablePath")};
        if (!saved.path.empty()) result.push_back(saved);
    }
    RegCloseKey(root);
    return result;
}

// TrayIcons.Score, without the icon id (Explorer's buttons carry none that matches).
int Score(const std::wstring& name, const Saved& saved) {
    if (name.empty()) return 0;
    std::wstring label = Normalize(saved.tooltip);
    if (label.size() > 1 && (name == label || name.rfind(label, 0) == 0 || label.rfind(name, 0) == 0)) return 1000 + int(std::min<size_t>(500, label.size()));
    if (label.size() > 3 && (name.find(label) != std::wstring::npos || label.find(name) != std::wstring::npos))
        return 500 + int(std::min<size_t>(400, label.size()));
    size_t slash = saved.path.find_last_of(L"\\/");
    std::wstring file = saved.path.substr(slash == std::wstring::npos ? 0 : slash + 1);
    file = file.substr(0, file.find_last_of(L'.'));
    std::wstring whole = Normalize(file);
    if (whole.size() > 2 && name.find(whole) != std::wstring::npos) return 100 + int(whole.size());
    std::wstring prefix = Normalize(file.substr(0, file.find_first_of(L"-._ ")));
    return prefix.size() > 3 && name.find(prefix) != std::wstring::npos ? 50 + int(prefix.size()) : 0;
}

// TrayWake: KakaoTalk keeps one instance and does not always answer its tray button; if no window came, starting it
// again brings it up.
void Wake(const std::wstring& executable) {
    if (!Has(executable, L"\\KakaoTalk.exe")) return;
    Sleep(700);
    struct Search {
        const std::wstring* executable;
        bool found = false;
    } search{&executable};
    EnumWindows(
        [](HWND window, LPARAM value) -> BOOL {
            auto* search = reinterpret_cast<Search*>(value);
            RECT box;
            if (!IsWindowVisible(window) || IsIconic(window) || !GetWindowRect(window, &box) || box.right - box.left < 200 || box.bottom - box.top < 200)
                return TRUE;
            DWORD id = 0;
            GetWindowThreadProcessId(window, &id);
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
            if (!process) return TRUE;
            wchar_t path[1024];
            DWORD size = 1024;
            if (QueryFullProcessImageNameW(process, 0, path, &size) && _wcsicmp(path, search->executable->c_str()) == 0) search->found = true;
            CloseHandle(process);
            return !search->found;
        },
        reinterpret_cast<LPARAM>(&search));
    if (!search.found) ShellExecuteW(nullptr, L"open", executable.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// SystemPanels.ContextMenu: Shift+F10 at the focused button.
void ContextMenuKeys() {
    for (int key : {VK_SHIFT, VK_CONTROL, VK_MENU, VK_LWIN, VK_RWIN})
        if (GetAsyncKeyState(key) & 0x8000) return;
    INPUT inputs[4]{};
    WORD keys[4] = {VK_SHIFT, VK_F10, VK_F10, VK_SHIFT};
    for (int i = 0; i < 4; ++i) {
        inputs[i].type = INPUT_KEYBOARD;
        inputs[i].ki.wVk = keys[i];
        if (i >= 2) inputs[i].ki.dwFlags = KEYEVENTF_KEYUP;
    }
    SendInput(4, inputs, sizeof(INPUT));
}

}  // namespace tray_detail

void ToggleWindowsTray() {
    AllowSetForegroundWindow(ASFW_ANY);
    std::thread([] {
        HRESULT ready = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        tray_detail::UnmaskOverflow();
        if (HWND open = tray_detail::Overflow()) {
            ShowWindow(open, SW_HIDE);
        } else {
            IUIAutomation* automation = nullptr;
            CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), reinterpret_cast<void**>(&automation));
            // Opened the way the native panel opens it, then shown again.
            if (!automation || !tray_detail::OpenOverflow(automation)) Log("tray", "Windows overflow did not open");
            tray_detail::UnmaskOverflow();
            if (automation) automation->Release();
        }
        if (SUCCEEDED(ready)) CoUninitialize();
    }).detach();
}

struct TraySession::State {
    HWND notify = nullptr;
    UINT message = 0;
    LPARAM id = 0;
    std::mutex gate;
    std::condition_variable wake;
    std::deque<std::function<void()>> tasks;
    std::vector<TrayIconItem> items;
    bool ended = false, keep = false;

    // Only the worker touches these.
    IUIAutomation* automation = nullptr;
    std::vector<Com<IUIAutomationElement>> elements;

    void Post(std::function<void()> task) {
        std::lock_guard<std::mutex> lock(gate);
        if (ended) return;
        tasks.push_back(std::move(task));
        wake.notify_one();
    }

    // Names and pictures as they are now; true when something changed.
    bool ReadPictures() {
        tray_detail::Frame frame;
        if (!frame.Read(tray_detail::Overflow())) return false;
        bool changed = false;
        for (size_t i = 0; i < elements.size(); ++i) {
            RECT box{};
            if (FAILED(elements[i]->get_CurrentBoundingRectangle(&box))) continue;
            std::wstring name = tray_detail::Name(elements[i].Get());
            TrayIconImage image = tray_detail::Extract(frame, box);
            std::lock_guard<std::mutex> lock(gate);
            if (i >= items.size()) break;
            if (!name.empty() && name != items[i].name) {
                items[i].name = name;
                changed = true;
            }
            if (image.width && !(image == items[i].image)) {
                items[i].image = std::move(image);
                changed = true;
            }
        }
        return changed;
    }

    void Read() {
        if (!automation || !tray_detail::OpenOverflow(automation)) {
            PostMessageW(notify, message, kFailed, id);
            return;
        }
        // The flyout fills a moment after it shows.
        for (int tries = 0; tries < 30 && elements.empty(); ++tries) {
            tray_detail::MaskOverflow();
            for (auto& button : tray_detail::Buttons(automation, tray_detail::Overflow()))
                if (!tray_detail::Name(button.Get()).empty()) elements.push_back(std::move(button));
            if (elements.empty()) Sleep(20);
        }
        if (elements.empty()) {
            PostMessageW(notify, message, kFailed, id);
            return;
        }
        auto saved = tray_detail::ReadSaved();
        {
            std::lock_guard<std::mutex> lock(gate);
            for (auto& element : elements) {
                TrayIconItem item;
                item.name = tray_detail::Name(element.Get());
                std::wstring plain = tray_detail::Normalize(item.name);
                int best = 0;
                for (const auto& entry : saved) {
                    int score = tray_detail::Score(plain, entry);
                    if (score > best) {
                        best = score;
                        item.executable = entry.path;
                    }
                }
                items.push_back(std::move(item));
            }
        }
        // Its opening animation over, so the pictures are whole.
        Sleep(120);
        tray_detail::MaskOverflow();
        ReadPictures();
        PostMessageW(notify, message, kOpened, id);
    }
};

TraySession::TraySession(HWND notify, UINT message, LPARAM id) : state(std::make_shared<State>()) {
    state->notify = notify;
    state->message = message;
    state->id = id;
    std::thread([shared = state] {
        HRESULT ready = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), reinterpret_cast<void**>(&shared->automation));
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(shared->gate);
                shared->wake.wait(lock, [&] { return !shared->tasks.empty() || shared->ended; });
                if (shared->tasks.empty()) break;
                task = std::move(shared->tasks.front());
                shared->tasks.pop_front();
            }
            task();
        }
        // The overflow closes with the session, except under a menu the user is on.
        if (!shared->keep) {
            if (HWND overflow = tray_detail::Overflow()) ShowWindow(overflow, SW_HIDE);
            tray_detail::UnmaskOverflow();
        }
        shared->elements.clear();
        if (shared->automation) shared->automation->Release();
        if (SUCCEEDED(ready)) CoUninitialize();
    }).detach();
}

TraySession::~TraySession() { End(); }

void TraySession::Open() {
    state->Post([shared = state.get()] { shared->Read(); });
}

void TraySession::Refresh() {
    state->Post([shared = state.get()] {
        if (!tray_detail::Overflow()) {
            PostMessageW(shared->notify, shared->message, kGone, shared->id);
            return;
        }
        if (shared->ReadPictures()) PostMessageW(shared->notify, shared->message, kUpdated, shared->id);
    });
}

void TraySession::Invoke(size_t index, bool context) {
    if (context) AllowSetForegroundWindow(ASFW_ANY);
    state->Post([shared = state.get(), index, context] {
        if (index >= shared->elements.size()) return;
        std::wstring executable;
        {
            std::lock_guard<std::mutex> lock(shared->gate);
            if (index < shared->items.size()) executable = shared->items[index].executable;
        }
        IUIAutomationElement* element = shared->elements[index].Get();
        if (context) {
            // The menu belongs to Explorer's overflow, so that is shown again for it.
            shared->keep = true;
            tray_detail::UnmaskOverflow();
            if (SUCCEEDED(element->SetFocus())) tray_detail::ContextMenuKeys();
        } else {
            AllowSetForegroundWindow(ASFW_ANY);
            if (!tray_detail::Press(element, false)) Log("tray", "icon could not be pressed");
            tray_detail::Wake(executable);
        }
    });
}

void TraySession::End() {
    std::lock_guard<std::mutex> lock(state->gate);
    state->ended = true;
    state->wake.notify_one();
}

std::vector<TrayIconItem> TraySession::Items() const {
    std::lock_guard<std::mutex> lock(state->gate);
    return state->items;
}

}  // namespace otb
