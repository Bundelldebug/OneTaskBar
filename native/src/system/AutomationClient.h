#pragma once
#include <uiautomation.h>
#include <initializer_list>
#include "core/Com.h"

namespace otb {
// Each background reader owns its client. A busy provider should only delay that reader.
inline Com<IUIAutomation> CreateAutomationClient() {
    Com<IUIAutomation> client;
    CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), client.PutVoid());
    if (!client)
        CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), client.PutVoid());
    if (auto limits = client.As<IUIAutomation2>()) {
        limits->put_ConnectionTimeout(750);
        limits->put_TransactionTimeout(1000);
    }
    return client;
}

// Buttons whose name (or automation id, for `ids`) has one of the words in it, in any case: the other app then sends back
// one or two buttons instead of every one it has. Null when this Windows cannot match parts of a text.
inline Com<IUIAutomationCondition> ButtonsNaming(IUIAutomation* client, std::initializer_list<const wchar_t*> names,
                                                 std::initializer_list<const wchar_t*> ids = {}) {
    constexpr int kAnyCasePart = 1 | 2;  // PropertyConditionFlags_IgnoreCase | _MatchSubstring (Windows 10 1809)
    Com<IUIAutomationCondition> any;
    auto add = [&](PROPERTYID property, const wchar_t* word) {
        VARIANT value{};
        value.vt = VT_BSTR;
        value.bstrVal = SysAllocString(word);
        Com<IUIAutomationCondition> one, both;
        const bool made = SUCCEEDED(client->CreatePropertyConditionEx(property, value, static_cast<PropertyConditionFlags>(kAnyCasePart), one.Put())) && one;
        VariantClear(&value);
        if (!made) return false;
        if (!any) any = std::move(one);
        else if (FAILED(client->CreateOrCondition(any.Get(), one.Get(), both.Put())) || !both) return false;
        else any = std::move(both);
        return true;
    };
    for (const wchar_t* word : names) if (!add(UIA_NamePropertyId, word)) return {};
    for (const wchar_t* word : ids) if (!add(UIA_AutomationIdPropertyId, word)) return {};
    VARIANT type{};
    type.vt = VT_I4;
    type.lVal = UIA_ButtonControlTypeId;
    Com<IUIAutomationCondition> buttons, result;
    if (!any || FAILED(client->CreatePropertyCondition(UIA_ControlTypePropertyId, type, buttons.Put())) ||
        FAILED(client->CreateAndCondition(buttons.Get(), any.Get(), result.Put()))) return {};
    return result;
}
}
