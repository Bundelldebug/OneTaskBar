#pragma once
#include <uiautomation.h>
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
}
