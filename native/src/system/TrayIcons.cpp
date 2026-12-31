#include "system/TrayIcons.h"
#include "system/TrayPixels.h"
#include "system/AutomationClient.h"

#include <objbase.h>
#include <shellapi.h>
#include <uiautomation.h>
#include <wincodec.h>

#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <cwctype>
#include <deque>
#include <mutex>
#include <map>
#include <sstream>
#include "shell/ExecutableIcon.h"
#include <thread>

#include "core/Background.h"
#include "core/Com.h"
#include "core/Json.h"
#include "settings/PrefSpecs.h"
#include "core/Log.h"
#include "shell/Pins.h"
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

// The overflow is made virtually invisible before and as it opens, so only this app's panel is seen.
// Alpha=1 (instead of 0) keeps Windows 11 XAML Island composition alive so PrintWindow captures tray icons.
void MaskOverflow() {
    for (const wchar_t* name : {L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow"}) {
        if (HWND found = FindWindowW(name, nullptr)) {
            takeover::MaskWindow(found);
            if (GetWindowLongPtrW(found, GWL_EXSTYLE) & WS_EX_LAYERED) {
                SetLayeredWindowAttributes(found, 0, 1, LWA_ALPHA);
            }
        }
    }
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
    std::wstring text = SUCCEEDED(element->get_CurrentName(&value)) ? Taken(value) : L"";
    if (!text.empty()) return text;
    value = nullptr;
    return SUCCEEDED(element->get_CurrentHelpText(&value)) ? Taken(value) : L"";
}

std::wstring RuntimeId(IUIAutomationElement* element) {
    SAFEARRAY* runtime = nullptr;
    if (FAILED(element->GetRuntimeId(&runtime)) || !runtime) return {};
    std::wostringstream key;
    LONG begin = 0, end = -1;
    SafeArrayGetLBound(runtime, 1, &begin);
    SafeArrayGetUBound(runtime, 1, &end);
    for (LONG i = begin; i <= end; ++i) {
        int value = 0;
        SafeArrayGetElement(runtime, &i, &value);
        key << value << L':';
    }
    SafeArrayDestroy(runtime);
    return key.str();
}

bool OverflowButtonValid(IUIAutomationElement* element, const RECT& overflowBox, const std::wstring& name) {
    BSTR idValue = nullptr;
    const std::wstring id = SUCCEEDED(element->get_CurrentAutomationId(&idValue)) ? Taken(idValue) : L"";
    if (Chevron(id, name)) return false;
    BSTR clsValue = nullptr;
    const std::wstring cls = SUCCEEDED(element->get_CurrentClassName(&clsValue)) ? Taken(clsValue) : L"";
    if (cls.find(L"NotifyIcon") != std::wstring::npos || (id == L"SystemTrayIcon" && cls.empty())) return true;
    BOOL away = FALSE;
    if (SUCCEEDED(element->get_CurrentIsOffscreen(&away)) && away) return false;
    RECT box{}, inside{};
    if (FAILED(element->get_CurrentBoundingRectangle(&box))) return false;
    if (box.right - box.left < 12 || box.bottom - box.top < 12) return false;
    if (!IsRectEmpty(&overflowBox) && (!IntersectRect(&inside, &overflowBox, &box) || inside.right - inside.left < 8 || inside.bottom - inside.top < 8))
        return false;
    return true;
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

bool PressChevron(IUIAutomation* automation, HWND root) {
    for (auto& button : Buttons(automation, root)) {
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

// Windows 10's button for the hidden icons is a window of its own. It has no text, and what UI Automation calls it does not
// say that anything is hidden ("Notification Chevron"), so it is known by its place (issue 11). None on Windows 11.
HWND ClassicChevron(HWND area) { return area ? FindWindowExW(area, nullptr, L"Button", nullptr) : nullptr; }

// Windows 10's hidden icons are buttons of an ordinary toolbar; none on Windows 11.
HWND ClassicToolbar() {
    HWND overflow = Overflow();
    return overflow ? FindWindowExW(overflow, nullptr, L"ToolbarWindow32", nullptr) : nullptr;
}

// The toolbar gets the button's own messages and passes them on to the program as from the taskbar. Through UI Automation a
// press arrives as one from the keyboard, and the context menu not at all although it is reported as shown.
bool ClassicPress(HWND toolbar, IUIAutomationElement* element, bool context, int times) {
    RECT box{};
    if (FAILED(element->get_CurrentBoundingRectangle(&box)) || IsRectEmpty(&box)) return false;
    POINT at{(box.left + box.right) / 2, (box.top + box.bottom) / 2};
    if (!ScreenToClient(toolbar, &at)) return false;
    const LPARAM place = MAKELPARAM(at.x, at.y);
    // The release of the right button only counts on the button the toolbar last saw the pointer come to.
    if (context)
        return PostMessageW(toolbar, WM_MOUSEMOVE, 0, place) && PostMessageW(toolbar, WM_RBUTTONDOWN, MK_RBUTTON, place) && PostMessageW(toolbar, WM_RBUTTONUP, 0, place);
    bool sent = true;
    for (int i = 0; i < times; ++i)
        sent = PostMessageW(toolbar, i % 2 ? WM_LBUTTONDBLCLK : WM_LBUTTONDOWN, MK_LBUTTON, place) && PostMessageW(toolbar, WM_LBUTTONUP, 0, place) && sent;
    return sent;
}

bool PressTaskbarChevron(IUIAutomation* automation) {
    HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!bar) return false;
    HWND area = FindWindowExW(bar, nullptr, L"TrayNotifyWnd", nullptr);
    if (HWND classic = ClassicChevron(area)) {
        Com<IUIAutomationElement> button;
        return SUCCEEDED(automation->ElementFromHandle(classic, button.Put())) && button && Press(button.Get(), true);
    }
    return (area && PressChevron(automation, area)) || PressChevron(automation, bar);
}

// ExplorerBridge.OpenTray.
bool OpenOverflow(IUIAutomation* automation) {
    static std::mutex one;  // sessions overlap while an old worker finishes
    std::lock_guard lock(one);
    if (Overflow()) return true;
    MaskOverflow();
    // Changing Explorer auto-hide even briefly resizes the desktop work area: first without.
    const bool probe = GetEnvironmentVariableW(L"ONETASKBAR_DATA_FOLDER", nullptr, 0) &&
                       GetEnvironmentVariableW(L"ONETASKBAR_TRAY_HOLD", nullptr, 0);
    for (int attempt = 0; attempt < 3 && !probe; ++attempt) {
        if (attempt) Sleep(35);
        if (Overflow()) return true;
        if (PressTaskbarChevron(automation)) {
            if (WaitOverflow(60)) return true;
            break;
        }
    }
    // On some PCs a hidden taskbar has no chevron, or one that does nothing (issue 40): it comes out, still
    // transparent, for as long as the press takes.
    takeover::HoldOut(true);
    bool opened = false;
    for (int i = 0; i < 20 && !opened; ++i) {
        if (i) Sleep(25);
        if (Overflow()) opened = true;
        else if (PressTaskbarChevron(automation)) {
            opened = WaitOverflow(60);
            break;
        }
    }
    takeover::HoldOut(false);
    Log("tray", opened ? "overflow opened with the taskbar held out" : "overflow did not open");
    return opened;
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

// Fallback icon extraction from the executable path when PrintWindow capture is blank or unavailable.
TrayIconImage IconFromExecutable(const std::wstring& executable) {
    TrayIconImage image;
    if (executable.empty()) return image;
    Com<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), wic.PutVoid()))) return image;
    auto wicBitmap = ExecutableIcon(wic.Get(), executable, 48);
    if (!wicBitmap) {
        HICON icon = nullptr;
        UINT id = 0;
        if (PrivateExtractIconsW(executable.c_str(), 0, 48, 48, &icon, &id, 1, 0) != 1 || !icon) {
            SHFILEINFOW sfi{};
            if (SHGetFileInfoW(executable.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON))
                icon = sfi.hIcon;
        }
        if (!icon) return image;
        wic->CreateBitmapFromHICON(icon, wicBitmap.Put());
        DestroyIcon(icon);
    }
    Com<IWICFormatConverter> converter;
    UINT w = 0, h = 0;
    if (wicBitmap &&
        SUCCEEDED(wicBitmap->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 256 && h <= 256 &&
        SUCCEEDED(wic->CreateFormatConverter(converter.Put())) &&
        SUCCEEDED(converter->Initialize(wicBitmap.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut))) {
        std::vector<uint32_t> pixels(size_t(w) * h);
        if (SUCCEEDED(converter->CopyPixels(nullptr, w * 4, UINT(pixels.size() * 4), reinterpret_cast<BYTE*>(pixels.data()))) &&
            std::any_of(pixels.begin(), pixels.end(), [](uint32_t pixel) { return (pixel >> 24) >= 16; })) {
            image.width = int(w);
            image.height = int(h);
            image.pixels = std::move(pixels);
        }
    }
    return image;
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

namespace {
struct TraySearch {
    HWND shown = nullptr, hidden = nullptr;
    std::wstring program;
};
}

static BOOL FindTrayWindow(HWND& window, LPARAM& value) {
    auto* search = reinterpret_cast<TraySearch*>(value);
    if (GetWindow(window, GW_OWNER)) return TRUE;
    DWORD id = 0;
    GetWindowThreadProcessId(window, &id);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
    if (!process) return TRUE;
    wchar_t path[1024];
    DWORD size = 1024;
    bool kakao = QueryFullProcessImageNameW(process, 0, path, &size) && Has(path, L"\\KakaoTalk.exe");
    CloseHandle(process);
    if (!kakao) return TRUE;
    search->program = path;
    wchar_t kind[128] = L"", title[256] = L"";
    GetClassNameW(window, kind, 128);
    GetWindowTextW(window, title, 256);
    RECT box{};
    GetWindowRect(window, &box);
    bool main = wcsncmp(kind, L"EVA_Window", 10) == 0 && title[0];
    if (IsWindowVisible(window) && !IsIconic(window) && box.right - box.left >= 200 && box.bottom - box.top >= 200) {
        search->shown = window;
        return FALSE;
    }
    if (main && !search->hidden) search->hidden = window;
    return TRUE;
}

// TrayWake: KakaoTalk keeps one instance and does not always answer its tray button; if no window came, starting it
// again brings it up.
// KakaoTalk keeps its main window hidden while it sits in the tray, and a press passed on through
// Explorer's overflow (UI Automation's Invoke) often does not bring it back — the C# build had the same trouble. When
// no window of it shows after the press, its hidden main window is shown and brought forward, or else the program is
// started again (it then shows its running copy). The icon is known by its program or, when that could not be read,
// by its name.
void Wake(const std::wstring& executable, const std::wstring& name) {
    bool kakao = Has(executable, L"\\KakaoTalk.exe") || Has(name, L"카카오톡") || Has(name, L"KakaoTalk");
    if (!kakao) return;
    Sleep(500);
    TraySearch search;
    EnumWindows(
        [](HWND window, LPARAM value) -> BOOL {
            return FindTrayWindow(window, value);
        },
        reinterpret_cast<LPARAM>(&search));
    if (search.shown) {
        Log("tray", "KakaoTalk opened by the press");
        return;
    }
    if (search.hidden) {
        ShowWindow(search.hidden, IsIconic(search.hidden) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(search.hidden);
        Log("tray", "KakaoTalk's hidden window shown");
        return;
    }
    std::wstring program = !executable.empty() ? executable : search.program;
    if (!program.empty()) ShellExecuteW(nullptr, L"open", program.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    Log("tray", program.empty() ? "KakaoTalk: no window and no program found" : "KakaoTalk started again to show it");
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
    background::Run("TrayIcons.ToggleWindowsTray", [] {
        HRESULT ready = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        tray_detail::UnmaskOverflow();
        if (HWND open = tray_detail::Overflow()) {
            ShowWindow(open, SW_HIDE);
        } else {
            auto automation = SUCCEEDED(ready) ? CreateAutomationClient() : nullptr;
            // Opened the way the native panel opens it, then shown again.
            if (!automation || !tray_detail::OpenOverflow(automation.Get()))
                Log("tray", "Windows overflow did not open");
            tray_detail::UnmaskOverflow();
        }
        if (SUCCEEDED(ready)) CoUninitialize();
    });
}

struct TraySession::State {
    HWND notify = nullptr;
    UINT message = 0;
    LPARAM id = 0;
    std::mutex gate;
    std::condition_variable wake;
    std::deque<std::function<void()>> tasks;
    std::vector<TrayIconItem> items;
    bool ended = false, keep = false, refresh = false;

    // Only the worker touches these.
    Com<IUIAutomation> automation;
    std::vector<Com<IUIAutomationElement>> elements;

    void Post(std::function<void()> task) {
        std::lock_guard<std::mutex> lock(gate);
        if (ended) return;
        tasks.push_back(std::move(task));
        wake.notify_one();
    }

    bool Closed() {
        std::lock_guard lock(gate);
        return ended;
    }

    // Sessions can overlap while the old worker finishes. Never associate
    // pictures by index because Explorer reorders the buttons.
    static void Remember(TrayIconItem& item) {
        static std::mutex cacheGate;
        static std::map<std::pair<std::wstring, std::wstring>, TrayIconImage> pictures;
        const std::wstring& label = !item.name.empty() ? item.name : item.id;
        if (label.empty()) return;
        std::lock_guard lock(cacheGate);
        const auto key = std::make_pair(item.executable, label);
        if (item.image.width) {
            if (pictures.size() >= 96 && !pictures.count(key)) pictures.erase(pictures.begin());
            pictures[key] = item.image;
        } else if (auto found = pictures.find(key); found != pictures.end()) {
            item.image = found->second;
        }
    }

    tray_detail::Frame frame;
    // Names and pictures as they are now; true when something changed.
    bool ReadPictures() {
        if (!frame.Read(tray_detail::Overflow())) return false;
        bool changed = false;
        for (size_t i = 0; i < elements.size(); ++i) {
            if (Closed())
                break;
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
                Remember(items[i]);
                changed = true;
            }
        }
        return changed;
    }

    // Waits for one task or refresh and does it. False when the session ended.
    bool RunNext() {
        std::function<void()> task;
        {
            std::unique_lock lock(gate);
            wake.wait(lock, [&] { return !tasks.empty() || refresh || ended; });
            // The press queued just before closing takes precedence over periodic artwork.
            if (!tasks.empty()) {
                task = std::move(tasks.front());
                tasks.pop_front();
            } else if (ended) {
                return false;
            } else {
                refresh = false;
            }
        }
        if (task)
            task();
        else if (!tray_detail::Overflow())
            PostMessageW(notify, message, kGone, id);
        else if (ReadPictures())
            PostMessageW(notify, message, kUpdated, id);
        return true;
    }

private:
    // Windows remembers each icon's program under the words it had: the best match names the item's.
    static void FindPrograms(auto& loaded) {
        auto saved = tray_detail::ReadSaved();
        for (auto& item : loaded) {
            std::wstring plain = tray_detail::Normalize(item.name);
            int best = 0;
            for (const auto& entry : saved) {
                int score = tray_detail::Score(plain, entry);
                if (score > best) {
                    best = score;
                    item.executable = entry.path;
                }
            }
        }
    }

    // Icons that PrintWindow could not capture get their program's own icon. False when the session closed meanwhile.
    bool FillMissingPictures() {
        {
            std::vector<std::wstring> missingPaths;
            {
                std::lock_guard<std::mutex> lock(gate);
                missingPaths.resize(items.size());
                for (size_t i = 0; i < items.size(); ++i) {
                    if (!items[i].image.width) Remember(items[i]);
                    if (items[i].image.width == 0 && !items[i].executable.empty()) {
                        missingPaths[i] = items[i].executable;
                    }
                }
            }
            for (size_t i = 0; i < missingPaths.size(); ++i) {
                if (Closed()) return false;
                if (missingPaths[i].empty()) continue;
                TrayIconImage fallback = tray_detail::IconFromExecutable(missingPaths[i]);
                if (fallback.width > 0) {
                    std::lock_guard<std::mutex> lock(gate);
                    if (i < items.size() && items[i].image.width == 0) {
                        items[i].image = std::move(fallback);
                    }
                }
            }
        }
        return true;
    }

    void ReadTrayItem(auto& loaded) {
        if (elements.empty()) {
            PostMessageW(notify, message, kFailed, id);
            return;
        }
        FindPrograms(loaded);
        // Reuse a complete matching set immediately. Periodic capture updates changing badges.
        for (auto& item : loaded) Remember(item);
        {
            std::lock_guard lock(gate);
            if (ended)
                return;
            items = std::move(loaded);
        }
        if (std::all_of(items.begin(), items.end(), [](const auto& item) { return item.image.width > 0; })) {
            PostMessageW(notify, message, kOpened, id);
            return;
        }
        tray_detail::MaskOverflow();
        // A cold Explorer may still be composing. Retry only while pictures are missing.
        for (int attempt = 0; attempt < 4; ++attempt) {
            if (attempt) Sleep(35 * attempt);
            if (Closed()) return;
            ReadPictures();
            if (std::all_of(items.begin(), items.end(), [](const auto& item) { return item.image.width > 0; })) break;
        }
        if (!FillMissingPictures()) return;
        if (Closed()) return;
        if (std::none_of(items.begin(), items.end(), [](const auto& item) { return item.image.width > 0; })) {
            // Keep the real overflow available instead of presenting a grid of identical placeholders.
            keep = true;
            tray_detail::UnmaskOverflow();
            PostMessageW(notify, message, kGone, id);
            return;
        }
        PostMessageW(notify, message, kOpened, id);
    }

public:

    void Read() {
        if (Closed())
            return;
        if (!automation || !tray_detail::OpenOverflow(automation.Get())) {
            PostMessageW(notify, message, kFailed, id);
            return;
        }
        // Fetch external metadata before taking the UI-facing lock, even on a slow Explorer.
        std::vector<TrayIconItem> loaded;
        bool settled = false;
        for (int tries = 0; tries < 30 && elements.empty(); ++tries) {
            if (Closed())
                return;
            tray_detail::MaskOverflow();
            HWND overflow = tray_detail::Overflow();
            RECT overflowBox{};
            if (overflow) GetWindowRect(overflow, &overflowBox);
            auto raw = tray_detail::Buttons(automation.Get(), overflow);
            if (!settled && !raw.empty()) {
                bool unlaid = IsRectEmpty(&overflowBox);
                for (auto& b : raw) {
                    RECT box{};
                    if (FAILED(b->get_CurrentBoundingRectangle(&box)) || box.right <= box.left || box.bottom <= box.top) {
                        unlaid = true;
                        break;
                    }
                }
                if (unlaid) {
                    settled = true;
                    Sleep(30);
                    continue;
                }
            }
            for (auto& button : raw) {
                if (Closed())
                    return;
                auto name = tray_detail::Name(button.Get());
                if (name.empty() && !tray_detail::OverflowButtonValid(button.Get(), overflowBox, name)) continue;
                TrayIconItem item;
                item.name = std::move(name);
                item.id = tray_detail::RuntimeId(button.Get());
                loaded.push_back(std::move(item));
                elements.push_back(std::move(button));
            }
            if (elements.empty())
                Sleep(20);
        }
        return ReadTrayItem(loaded);
    }
};

TraySession::TraySession(HWND notify, UINT message, LPARAM id) : state(std::make_shared<State>()) {
    state->notify = notify;
    state->message = message;
    state->id = id;
    background::Run("TrayIcons.TraySession", [shared = state] {
        HRESULT ready = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(ready))
            shared->automation = CreateAutomationClient();
        while (shared->RunNext()) {
        }
        // The overflow closes with the session, except under a menu the user is on.
        if (!shared->keep) {
            if (HWND overflow = tray_detail::Overflow()) ShowWindow(overflow, SW_HIDE);
            tray_detail::UnmaskOverflow();
        }
        shared->frame.Clear();
        shared->elements.clear();
        shared->automation.Reset();
        if (SUCCEEDED(ready)) CoUninitialize();
    });
}

TraySession::~TraySession() { End(); }

void TraySession::Open() {
    state->Post([shared = state.get()] { shared->Read(); });
}

void TraySession::Refresh() {
    std::lock_guard lock(state->gate);
    if (state->ended || state->refresh)
        return;
    state->refresh = true;
    state->wake.notify_one();
}

void TraySession::Invoke(size_t index, bool context, int times) {
    if (context) AllowSetForegroundWindow(ASFW_ANY);
    state->Post([shared = state.get(), index, context, times] {
        if (index >= shared->elements.size()) return;
        std::wstring executable, name;
        {
            std::lock_guard<std::mutex> lock(shared->gate);
            if (index < shared->items.size()) {
                executable = shared->items[index].executable;
                name = shared->items[index].name;
            }
        }
        IUIAutomationElement* element = shared->elements[index].Get();
        const HWND classic = tray_detail::ClassicToolbar();
        if (context) {
            const bool hideOverflow = prefs::kTrayMenuAlone.Read(Json::ReadFile(LegacyDataFolder() + L"\\settings.json"));
            shared->keep = true;
            if (classic) {
                if (hideOverflow) tray_detail::MaskOverflow();
                else tray_detail::UnmaskOverflow();
                if (!tray_detail::ClassicPress(classic, element, true, 1)) Log("tray", "icon could not be pressed");
            } else if (hideOverflow) {
                tray_detail::MaskOverflow();
                Com<IUIAutomationElement3> menu;
                bool shown = SUCCEEDED(element->QueryInterface(__uuidof(IUIAutomationElement3), menu.PutVoid())) && menu &&
                             SUCCEEDED(menu->ShowContextMenu());
                if (!shown && SUCCEEDED(element->SetFocus())) tray_detail::ContextMenuKeys();
            } else {
                // Legacy path: show Explorer's overflow window behind the app's context menu.
                tray_detail::UnmaskOverflow();
                if (SUCCEEDED(element->SetFocus())) tray_detail::ContextMenuKeys();
            }
        } else {
            AllowSetForegroundWindow(ASFW_ANY);
            if (classic) {
                if (!tray_detail::ClassicPress(classic, element, false, std::max(1, times))) Log("tray", "icon could not be pressed");
            } else {
                for (int i = 0; i < std::max(1, times); ++i)
                    if (!tray_detail::Press(element, false)) Log("tray", "icon could not be pressed");
            }
            tray_detail::Wake(executable, name);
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
