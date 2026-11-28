#pragma once
#include <windows.h>
#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>

#include <functional>
#include <string>
#include <utility>

#include "core/Com.h"

namespace otb {

// The few Windows Runtime pieces MinGW does not declare, shared by the hand-declared WinRT clients (MediaSession,
// Radios). Interfaces live in a named namespace: GCC devirtualised calls through ones in an anonymous namespace and
// crashed Release builds (see native/README.md). Parameterized IIDs come from native/tools/PinterfaceIid.ps1.
namespace winrt {

inline const IID IID_Agile = {0x94EA2B94, 0xE9CC, 0x49E0, {0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90}};

struct EventToken {
    INT64 value;
};

struct IAsyncOperation : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(IInspectable** result) = 0;
};

// IVectorView<T> of a runtime class.
struct IVectorView : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetAt(UINT32 index, IInspectable** item) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(UINT32* size) = 0;
};

// Takes the HSTRING and frees it.
inline std::wstring Text(HSTRING value) {
    UINT32 length = 0;
    const wchar_t* raw = WindowsGetStringRawBuffer(value, &length);
    std::wstring result(raw ? raw : L"", length);
    WindowsDeleteString(value);
    return result;
}

// A WinRT delegate: AsyncOperationCompletedHandler<T> (Invoke(operation, status)) or TypedEventHandler<A,B>
// (Invoke(sender, args)). Both are IUnknown with one Invoke of two arguments; the IID decides which it is. Agile, as
// the callbacks come on system threads.
class Delegate : public IUnknown {
public:
    using Fn = std::function<void(IInspectable*, IInspectable*)>;
    Delegate(const IID& iid, Fn fn) : iid(iid), fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID wanted, void** result) override {
        if (wanted == __uuidof(IUnknown) || wanted == iid || wanted == IID_Agile) {
            *result = this;
            AddRef();
            return S_OK;
        }
        *result = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&references); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = InterlockedDecrement(&references);
        if (left == 0) delete this;
        return left;
    }
    // Slot 3. The second argument is an enum (status) for completion handlers; only pointers are read here.
    virtual HRESULT STDMETHODCALLTYPE Invoke(IInspectable* first, IInspectable* second) {
        if (fn) fn(first, second);
        return S_OK;
    }

private:
    IID iid;
    Fn fn;
    LONG references = 1;
};

// Completion handler: status arrives as a 32-bit enum in the second argument register.
class Completion : public IUnknown {
public:
    using Fn = std::function<void(IAsyncOperation*, int)>;
    Completion(const IID& iid, Fn fn) : iid(iid), fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID wanted, void** result) override {
        if (wanted == __uuidof(IUnknown) || wanted == iid || wanted == IID_Agile) {
            *result = this;
            AddRef();
            return S_OK;
        }
        *result = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&references); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = InterlockedDecrement(&references);
        if (left == 0) delete this;
        return left;
    }
    virtual HRESULT STDMETHODCALLTYPE Invoke(IAsyncOperation* operation, int status) {
        if (fn) fn(operation, status);
        return S_OK;
    }

private:
    IID iid;
    Fn fn;
    LONG references = 1;
};

constexpr int kCompleted = 1;

// Calls `done` with the operation's result object (null when it failed or was cancelled), on a system thread.
inline void Await(IAsyncOperation* operation, const IID& handler, std::function<void(IInspectable*)> done) {
    if (!operation) return;
    Com<IUnknown> completion(new Completion(handler, [done](IAsyncOperation* op, int status) {
        Com<IInspectable> result;
        if (status == kCompleted && op && SUCCEEDED(op->GetResults(result.Put()))) done(result.Get());
        else done(nullptr);
    }));
    operation->put_Completed(completion.Get());
}

// The activation factory (statics) of a runtime class.
template <typename T>
Com<T> Statics(const wchar_t* className, const IID& iid) {
    HSTRING_HEADER header;
    HSTRING name;
    WindowsCreateStringReference(className, UINT32(wcslen(className)), &header, &name);
    Com<T> statics;
    if (FAILED(RoGetActivationFactory(name, iid, statics.PutVoid()))) statics.Reset();
    return statics;
}

}  // namespace winrt

}  // namespace otb
