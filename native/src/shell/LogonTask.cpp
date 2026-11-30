#include "shell/LogonTask.h"

#include <windows.h>
#include <sddl.h>
#include <taskschd.h>

#include <string>

#include "core/Com.h"
#include "core/Log.h"

namespace otb::logon {

namespace {

constexpr wchar_t kTask[] = L"OneTaskBar.Native";

struct Bstr {
    BSTR value;
    explicit Bstr(const std::wstring& text) : value(SysAllocString(text.c_str())) {}
    ~Bstr() { SysFreeString(value); }
};

std::wstring UserSid() {
    std::wstring result;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return result;
    BYTE buffer[256];
    DWORD length = 0;
    if (GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &length)) {
        LPWSTR text = nullptr;
        if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid, &text)) {
            result = text;
            LocalFree(text);
        }
    }
    CloseHandle(token);
    return result;
}

std::wstring Xml(const std::wstring& text) {
    std::wstring out;
    for (wchar_t c : text) {
        if (c == L'&') out += L"&amp;";
        else if (c == L'<') out += L"&lt;";
        else if (c == L'>') out += L"&gt;";
        else out += c;
    }
    return out;
}

// LogonStartup.Definition: this user's sign-in, least privilege, no delay, on battery too, no time limit.
std::wstring Definition(bool replace) {
    wchar_t path[MAX_PATH];
    std::wstring user = UserSid();
    if (user.empty() || !GetModuleFileNameW(nullptr, path, MAX_PATH)) return L"";
    std::wstring executable = path, folder = executable.substr(0, executable.find_last_of(L'\\'));
    return L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
           L"<RegistrationInfo><Source>OneTaskBar.Native.v1|" + user +
           L"</Source><Description>One TaskBar sign-in startup, managed by the app's automatic startup setting.</Description></RegistrationInfo>"
           L"<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>" + user + L"</UserId><Delay>PT0S</Delay></LogonTrigger></Triggers>"
           L"<Principals><Principal id=\"CurrentUser\"><UserId>" + user +
           L"</UserId><LogonType>InteractiveToken</LogonType><RunLevel>LeastPrivilege</RunLevel></Principal></Principals>"
           L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
           L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><AllowHardTerminate>false</AllowHardTerminate>"
           L"<StartWhenAvailable>true</StartWhenAvailable><Enabled>true</Enabled><ExecutionTimeLimit>PT0S</ExecutionTimeLimit>"
           L"<Priority>5</Priority></Settings>"
           L"<Actions Context=\"CurrentUser\"><Exec><Command>" + Xml(executable) + L"</Command>" +
           (replace ? L"<Arguments>--replace</Arguments>" : L"") + L"<WorkingDirectory>" + Xml(folder) + L"</WorkingDirectory></Exec></Actions></Task>";
}

// The root task folder, or empty.
Com<ITaskFolder> Root() {
    Com<ITaskService> service;
    Com<ITaskFolder> root;
    VARIANT none{};
    if (FAILED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService, service.PutVoid()))) return root;
    if (FAILED(service->Connect(none, none, none, none))) return root;
    Bstr path(L"\\");
    if (FAILED(service->GetFolder(path.value, root.Put()))) root.Reset();
    return root;
}

HRESULT Register(ITaskFolder* root, const std::wstring& xml, LONG flags) {
    VARIANT none{};
    Bstr name(kTask), text(xml);
    Com<IRegisteredTask> task;
    return root->RegisterTask(name.value, text.value, flags, none, none, TASK_LOGON_INTERACTIVE_TOKEN, none, task.Put());
}

Com<IRegisteredTask> Find(ITaskFolder* root) {
    Bstr name(kTask);
    Com<IRegisteredTask> task;
    if (FAILED(root->GetTask(name.value, task.Put()))) task.Reset();
    return task;
}

}  // namespace

bool Enabled() {
    Com<ITaskFolder> root = Root();
    if (!root) return false;
    Com<IRegisteredTask> task = Find(root.Get());
    VARIANT_BOOL enabled = VARIANT_FALSE;
    return task && SUCCEEDED(task->get_Enabled(&enabled)) && enabled != VARIANT_FALSE;
}

bool Set(bool on, bool replace) {
    Com<ITaskFolder> root = Root();
    if (!root) return false;
    HRESULT result;
    if (on) {
        std::wstring xml = Definition(replace);
        result = xml.empty() ? E_FAIL : Register(root.Get(), xml, TASK_CREATE_OR_UPDATE);
    } else {
        Bstr name(kTask);
        result = Find(root.Get()) ? root->DeleteTask(name.value, 0) : S_OK;
    }
    Log("startup", std::string(on ? "task registered " : "task removed ") + std::to_string(result));
    return SUCCEEDED(result);
}

void Update(bool replace) {
    if (Enabled()) Set(true, replace);
}

bool Validate(bool replace) {
    Com<ITaskFolder> root = Root();
    std::wstring xml = Definition(replace);
    HRESULT result = root && !xml.empty() ? Register(root.Get(), xml, TASK_VALIDATE_ONLY) : E_FAIL;
    Log("startup", "task definition check " + std::to_string(result) + (Enabled() ? ", task on" : ", task off"));
    return SUCCEEDED(result);
}

}  // namespace otb::logon
