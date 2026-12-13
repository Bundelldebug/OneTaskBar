#include "system/Radios.h"

#include <mutex>
#include <string>

#include "core/Log.h"
#include "system/WinRt.h"

namespace otb {

namespace radios {

using winrt::EventToken;
using winrt::IAsyncOperation;

// Windows.Devices.Radios, slot order from the metadata (IRadioStatics, IRadio).
const IID IID_RadioStatics = {0x5FB6A12E, 0x67CB, 0x46AE, {0xAA, 0xE9, 0x65, 0x91, 0x9F, 0x86, 0xEF, 0xF4}};
// AsyncOperationCompletedHandler<IVectorView<Radio>>
const IID IID_RadiosHandler = {0xD30691E6, 0x60A0, 0x59C9, {0x89, 0x65, 0x5B, 0xBE, 0x28, 0x2E, 0x82, 0x08}};
// TypedEventHandler<Radio, Object>
const IID IID_StateHandler = {0xFC6AA329, 0xB586, 0x5EBB, {0x9E, 0x85, 0x3F, 0x6B, 0x84, 0xEB, 0xDF, 0x18}};

struct IRadioStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetRadiosAsync(IAsyncOperation** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceSelector(HSTRING* selector) = 0;
    virtual HRESULT STDMETHODCALLTYPE FromIdAsync(HSTRING id, IAsyncOperation** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestAccessAsync(IAsyncOperation** operation) = 0;
};
struct IRadio : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE SetStateAsync(INT32 state, IAsyncOperation** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_StateChanged(IUnknown* handler, EventToken* token) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_StateChanged(EventToken token) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_State(INT32* state) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Name(HSTRING* name) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Kind(INT32* kind) = 0;
};

constexpr INT32 kOn = 1, kOff = 2;          // RadioState
constexpr INT32 kWifi = 1, kBluetooth = 3;  // RadioKind

}  // namespace radios

using namespace radios;

struct Radios::Shared {
    HWND target;
    mutable std::mutex gate;
    State state;
    bool alive = true;
    Com<IRadio> wifi, bluetooth;
    EventToken wifiToken{}, bluetoothToken{};

    void Post() {
        if (alive) PostMessageW(target, kRadioMessage, 0, 0);
    }
};

namespace {

void ReadStates(const std::shared_ptr<Radios::Shared>& shared) {
    std::lock_guard<std::mutex> lock(shared->gate);
    Radios::State next;
    next.known = true;
    INT32 state = 0;
    next.wifiPresent = bool(shared->wifi);
    next.wifiOn = shared->wifi && SUCCEEDED(shared->wifi->get_State(&state)) && state == kOn;
    next.bluetoothPresent = bool(shared->bluetooth);
    state=0;
    next.bluetoothStateKnown = shared->bluetooth && SUCCEEDED(shared->bluetooth->get_State(&state)) && (state==kOn || state==kOff || state==3);
    next.bluetoothOn = next.bluetoothStateKnown && state==kOn;
    const auto& old = shared->state;
    if (old.known && old.bluetoothStateKnown==next.bluetoothStateKnown && old.wifiPresent == next.wifiPresent && old.wifiOn == next.wifiOn && old.bluetoothPresent == next.bluetoothPresent &&
        old.bluetoothOn == next.bluetoothOn)
        return;
    shared->state = next;
    Log("radios", std::string("wifi ") + (next.wifiPresent ? (next.wifiOn ? "on" : "off") : "none") + ", bluetooth " +
                      (next.bluetoothPresent ? (next.bluetoothOn ? "on" : "off") : "none"));
    shared->Post();
}

}  // namespace

void Radios::CollectRadios(auto& result, auto& wifi, auto& bluetooth) {
    auto* list = reinterpret_cast<winrt::IVectorView*>(result);
    UINT32 count = 0;
    list->get_Size(&count);
    for (UINT32 i = 0; i < count; ++i) {
        Com<IInspectable> item;
        if (FAILED(list->GetAt(i, item.Put())) || !item) continue;
        auto* radio = reinterpret_cast<IRadio*>(item.Get());
        INT32 kind = 0;
        radio->get_Kind(&kind);
        Com<IRadio>& slot = kind == kWifi ? wifi : kind == kBluetooth ? bluetooth : wifi;
        if ((kind == kWifi || kind == kBluetooth) && !slot) {
            radio->AddRef();
            slot = Com<IRadio>(radio);
        }
    }
}

Radios::Radios(HWND target,bool requestSwitchAccess) : shared(std::make_shared<Shared>()) {
    shared->target = target;
    auto statics = winrt::Statics<IRadioStatics>(L"Windows.Devices.Radios.Radio", IID_RadioStatics);
    if (!statics) {
        Log("radios", "radio statics unavailable");
        return;
    }
    // C# asks for access before switching; a desktop app is normally allowed. The answer (an enum) is not read.
    Com<IAsyncOperation> access;
    if(requestSwitchAccess)statics->RequestAccessAsync(access.Put());
    Com<IAsyncOperation> listing;
    if (FAILED(statics->GetRadiosAsync(listing.Put()))) return;
    std::weak_ptr<Shared> weak = shared;
    winrt::Await(listing.Get(), IID_RadiosHandler, [weak](IInspectable* result) {
        auto s = weak.lock();
        if (!s) return;
        Com<IRadio> wifi, bluetooth;
        if (result) {
            CollectRadios(result, wifi, bluetooth);
        }
        EventToken wifiToken{}, bluetoothToken{};
        for (auto* radio : {wifi.Get(), bluetooth.Get()}) {
            if (!radio) continue;
            Com<IUnknown> handler(new winrt::Delegate(IID_StateHandler, [weak](IInspectable*, IInspectable*) {
                if (auto again = weak.lock()) ReadStates(again);
            }));
            radio->add_StateChanged(handler.Get(), radio == wifi.Get() ? &wifiToken : &bluetoothToken);
        }
        {
            std::lock_guard<std::mutex> lock(s->gate);
            s->wifi = wifi;
            s->bluetooth = bluetooth;
            s->wifiToken = wifiToken;
            s->bluetoothToken = bluetoothToken;
        }
        ReadStates(s);
    });
}

Radios::~Radios() {
    std::lock_guard<std::mutex> lock(shared->gate);
    shared->alive = false;
    if (shared->wifi) shared->wifi->remove_StateChanged(shared->wifiToken);
    if (shared->bluetooth) shared->bluetooth->remove_StateChanged(shared->bluetoothToken);
    shared->wifi.Reset();
    shared->bluetooth.Reset();
}

Radios::State Radios::Read() const {
    std::lock_guard<std::mutex> lock(shared->gate);
    return shared->state;
}

void Radios::Toggle(bool wifi) {
    Com<IRadio> radio;
    bool on;
    {
        std::lock_guard<std::mutex> lock(shared->gate);
        radio = wifi ? shared->wifi : shared->bluetooth;
        on = wifi ? shared->state.wifiOn : shared->state.bluetoothOn;
    }
    if (!radio) return;
    Com<IAsyncOperation> operation;
    if (FAILED(radio->SetStateAsync(on ? kOff : kOn, operation.Put()))) Log("radios", "set state refused");
}

}  // namespace otb
