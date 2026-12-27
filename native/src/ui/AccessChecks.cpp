#include "ui/AccessChecks.h"

#include <atomic>
#include <thread>

#include "core/Log.h"
#include "system/AutomationClient.h"

namespace otb {

// What a screen reader gets from a window, asked from another thread as another program would. With `press` the part of
// that name is pressed too.
access::Heard access::Listen(HWND window, const std::wstring& press, const std::function<void(int)>& pump) {
    Heard heard;
    std::atomic_bool done{false};
    std::thread reader([&] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            auto client = CreateAutomationClient();
            Com<IUIAutomationElement> root;
            Com<IUIAutomationCondition> every;
            Com<IUIAutomationElementArray> found;
            Com<IUIAutomationInvokePattern> invoke;  // pressed when all is read: the window shows other parts then
            int count = 0;
            if (client && SUCCEEDED(client->ElementFromHandle(window, root.Put())) && root && SUCCEEDED(client->CreateTrueCondition(every.Put())) &&
                SUCCEEDED(root->FindAll(TreeScope_Children, every.Get(), found.Put())) && found) found->get_Length(&count);
            for (int i = 0; i < count; ++i) {
                Com<IUIAutomationElement> one;
                found->GetElement(i, one.Put());
                BSTR name = nullptr;
                RECT at{};
                BOOL focused = FALSE;
                if (!one || FAILED(one->get_CurrentName(&name))) continue;
                one->get_CurrentBoundingRectangle(&at);
                one->get_CurrentHasKeyboardFocus(&focused);
                heard.focus |= focused != FALSE;
                heard.parts.emplace_back(name ? name : L"", at);
                SysFreeString(name);
                if (!press.empty() && heard.parts.back().first == press)
                    one->GetCurrentPatternAs(UIA_InvokePatternId, __uuidof(IUIAutomationInvokePattern), invoke.PutVoid());
            }
            if (invoke) heard.pressed = SUCCEEDED(invoke->Invoke());
        }
        CoUninitialize();
        done = true;
    });
    for (int i = 0; i < 100 && !done; ++i) pump(50);
    reader.join();
    std::string names;
    for (const auto& [name, at] : heard.parts) names += Narrow(name) + " [" + std::to_string(at.left) + "," + std::to_string(at.top) + " " + std::to_string(at.right - at.left) + "x" + std::to_string(at.bottom - at.top) + "] | ";
    Log("access", (std::to_string(heard.parts.size()) + (heard.focus ? " focus " : " ") + names).c_str());
    return heard;
}

}  // namespace otb
