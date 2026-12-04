#pragma once
#include <windows.h>
#include <memory>
#include <new>

namespace otb {
// Own nontrivial per-thread objects through Windows. With statically linked MinGW emutls, C++ TLS storage can be
// released before its destructor callback runs. An FLS value owns a separate allocation through thread teardown.
template<class T> class ThreadLocal {
public:
    ThreadLocal() : slot(FlsAlloc(Destroy)) {}
    ~ThreadLocal() {
        if (slot != FLS_OUT_OF_INDEXES) {
            FlsFree(slot);
        }
    }
    ThreadLocal(const ThreadLocal&) = delete;
    ThreadLocal& operator=(const ThreadLocal&) = delete;

    T* Peek() const {
        return slot == FLS_OUT_OF_INDEXES ? nullptr : static_cast<T*>(FlsGetValue(slot));
    }
    T& Get() {
        if (slot == FLS_OUT_OF_INDEXES) {
            throw std::bad_alloc();
        }
        if (auto* existing = Peek()) {
            return *existing;
        }
        auto value = std::make_unique<T>();
        if (!FlsSetValue(slot, value.get())) {
            throw std::bad_alloc();
        }
        return *value.release();
    }
    void Reset() {
        if (auto* value = Peek()) {
            FlsSetValue(slot, nullptr);
            delete value;
        }
    }
private:
    static void CALLBACK Destroy(void* value) {
        delete static_cast<T*>(value);
    }
    DWORD slot;
};
}
