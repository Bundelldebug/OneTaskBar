#pragma once
#include <windows.h>
#include <unknwn.h>
#include <cstddef>
#include <utility>

namespace otb {

// Owns one COM reference. Small on purpose: the project builds with MinGW, without WRL.
template<class T>
class Com {
public:
    Com() = default;
    Com(std::nullptr_t) {}
    explicit Com(T* raw) : p(raw) {}
    Com(const Com& other) : p(other.p) { if (p) p->AddRef(); }
    Com(Com&& other) noexcept : p(other.p) { other.p = nullptr; }
    ~Com() { Reset(); }
    Com& operator=(Com other) noexcept { std::swap(p, other.p); return *this; }

    void Reset() { if (p) { p->Release(); p = nullptr; } }
    T* Get() const { return p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
    // For out-parameters: releases what it held first.
    T** Put() { Reset(); return &p; }
    void** PutVoid() { Reset(); return reinterpret_cast<void**>(&p); }

    template<class U>
    Com<U> As() const {
        Com<U> result;
        if (p) p->QueryInterface(__uuidof(U), result.PutVoid());
        return result;
    }

private:
    T* p = nullptr;
};

// Throws on a failed HRESULT so set-up code reads straight; the caller logs what failed.
struct HrError { HRESULT hr; const char* what; };
inline void Check(HRESULT hr, const char* what) { if (FAILED(hr)) throw HrError{hr, what}; }

}  // namespace otb
