#include "shell/DesktopMenuEntry.h"

#include <windows.h>

#include "core/Log.h"
#include "shell/OutsideRun.h"

namespace otb::menu_entry {

namespace {
constexpr wchar_t kKey[] = L"Software\\Classes\\DesktopBackground\\Shell\\OneTaskBar.Widgets";

std::wstring Executable() {
    wchar_t path[MAX_PATH];
    return GetModuleFileNameW(nullptr, path, MAX_PATH) ? std::wstring(path) : std::wstring();
}

std::wstring Command() { return L"\"" + Executable() + L"\" --open-panel widgets"; }

bool Write(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(), DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
}  // namespace

bool Present() {
    wchar_t value[1024];
    DWORD size = sizeof(value);
    std::wstring command = std::wstring(kKey) + L"\\command";
    if (RegGetValueW(HKEY_CURRENT_USER, command.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS) return false;
    return Command() == value;
}

bool Apply(bool on) {
    bool done;
    if (on) {
        std::wstring key = kKey;
        done = Write(key, L"MUIVerb", L"위젯 추가") && Write(key, L"Icon", L"\"" + Executable() + L"\",0") && Write(key, L"Position", L"Bottom") &&
               Write(key + L"\\command", nullptr, Command());
    } else {
        LSTATUS status = RegDeleteTreeW(HKEY_CURRENT_USER, kKey);
        done = status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
    }
    Log("desktop-menu", std::string(on ? "write " : "remove ") + (done ? "done" : "failed"));
    return done;
}

std::wstring Set(bool on) {
    if (outside::Run(on ? L"--desktop-menu on" : L"--desktop-menu off", 20) != outside::Result::kDone) return L"우클릭 메뉴를 바꾸지 못했습니다";
    return on ? L"바탕화면 우클릭 메뉴에 위젯 추가를 넣었습니다" : L"바탕화면 우클릭 메뉴에서 뺐습니다";
}

}  // namespace otb::menu_entry
