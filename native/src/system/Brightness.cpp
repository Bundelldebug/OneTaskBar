#include "system/Brightness.h"

#include <wbemidl.h>

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "core/Com.h"
#include "core/Log.h"

namespace otb {

struct Brightness::Shared {
    HWND target;
    std::mutex gate;
    std::condition_variable wake;
    bool stop = false, refresh = true;
    int wanted = -1;  // a level to apply, -1 for none
    int last = -1;
    std::thread worker;
};

namespace {

struct Bstr {
    BSTR value;
    explicit Bstr(const wchar_t* text) : value(SysAllocString(text)) {}
    ~Bstr() { SysFreeString(value); }
    operator BSTR() const { return value; }
};

int ReadLevel(IWbemServices* services) {
    Com<IEnumWbemClassObject> rows;
    if (FAILED(services->ExecQuery(Bstr(L"WQL"), Bstr(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE"),
                                   WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, rows.Put())))
        return -1;
    Com<IWbemClassObject> row;
    ULONG count = 0;
    if (FAILED(rows->Next(2000, 1, row.Put(), &count)) || count == 0) return -1;
    VARIANT value;
    VariantInit(&value);
    int level = -1;
    if (SUCCEEDED(row->Get(L"CurrentBrightness", 0, &value, nullptr, nullptr))) level = value.vt == VT_UI1 ? value.bVal : value.vt == VT_I4 ? value.lVal : -1;
    VariantClear(&value);
    return level;
}

void WriteLevel(IWbemServices* services, int level) {
    Com<IEnumWbemClassObject> rows;
    if (FAILED(services->ExecQuery(Bstr(L"WQL"), Bstr(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE"),
                                   WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, rows.Put())))
        return;
    Com<IWbemClassObject> row;
    ULONG count = 0;
    if (FAILED(rows->Next(2000, 1, row.Put(), &count)) || count == 0) return;
    VARIANT path;
    VariantInit(&path);
    if (FAILED(row->Get(L"__PATH", 0, &path, nullptr, nullptr)) || path.vt != VT_BSTR) return;
    Com<IWbemClassObject> type, signature, input;
    BSTR className = SysAllocString(L"WmiMonitorBrightnessMethods"), method = SysAllocString(L"WmiSetBrightness");
    if (SUCCEEDED(services->GetObject(className, 0, nullptr, type.Put(), nullptr)) &&
        SUCCEEDED(type->GetMethod(method, 0, signature.Put(), nullptr)) && SUCCEEDED(signature->SpawnInstance(0, input.Put()))) {
        VARIANT timeout, value;
        VariantInit(&timeout);
        VariantInit(&value);
        timeout.vt = VT_I4;
        timeout.lVal = 0;
        value.vt = VT_UI1;
        value.bVal = BYTE(level);
        input->Put(L"Timeout", 0, &timeout, 0);
        input->Put(L"Brightness", 0, &value, 0);
        services->ExecMethod(path.bstrVal, method, 0, nullptr, input.Get(), nullptr, nullptr);
    }
    SysFreeString(className);
    SysFreeString(method);
    VariantClear(&path);
}

void Work(std::shared_ptr<Brightness::Shared> shared) {
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Com<IWbemLocator> locator;
    Com<IWbemServices> services;
    BSTR space = SysAllocString(L"ROOT\\WMI");
    if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, locator.PutVoid())) &&
        SUCCEEDED(locator->ConnectServer(space, nullptr, nullptr, nullptr, 0, nullptr, nullptr, services.Put())))
        CoSetProxyBlanket(services.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr,
                          EOAC_NONE);
    SysFreeString(space);
    while (true) {
        int wanted;
        bool refresh;
        {
            std::unique_lock<std::mutex> lock(shared->gate);
            shared->wake.wait(lock, [&] { return shared->stop || shared->refresh || shared->wanted >= 0; });
            if (shared->stop) break;
            wanted = shared->wanted;
            refresh = shared->refresh;
            shared->wanted = -1;
            shared->refresh = false;
        }
        if (!services) {
            PostMessageW(shared->target, Brightness::kBrightnessMessage, WPARAM(-1), 0);
            continue;
        }
        if (wanted >= 0) WriteLevel(services.Get(), wanted);
        if (refresh || wanted >= 0) {
            int level = ReadLevel(services.Get());
            {
                std::lock_guard<std::mutex> lock(shared->gate);
                shared->last = level;
            }
            PostMessageW(shared->target, Brightness::kBrightnessMessage, WPARAM(level), 0);
        }
    }
    services = {};
    locator = {};
    if (SUCCEEDED(init)) CoUninitialize();
}

}  // namespace

Brightness::Brightness(HWND target) : shared(std::make_shared<Shared>()) {
    shared->target = target;
    shared->worker = std::thread(Work, shared);
}

Brightness::~Brightness() {
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        shared->stop = true;
    }
    shared->wake.notify_all();
    if (shared->worker.joinable()) shared->worker.join();
}

void Brightness::Refresh() {
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        shared->refresh = true;
    }
    shared->wake.notify_all();
}

void Brightness::Set(int level) {
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        shared->wanted = std::max(0, std::min(100, level));
        shared->last = shared->wanted;
    }
    shared->wake.notify_all();
}

int Brightness::Last() const {
    std::lock_guard<std::mutex> lock(shared->gate);
    return shared->last;
}

}  // namespace otb
