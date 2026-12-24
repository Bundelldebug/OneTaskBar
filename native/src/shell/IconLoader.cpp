#include "shell/IconLoader.h"
#include "shell/Icons.h"
#include <shobjidl.h>
#include <algorithm>
#include <condition_variable>
#include <cwctype>
#include <list>
#include <map>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>
#include <tuple>

namespace otb::icon_loader {
namespace {
using Key = std::tuple<std::wstring, int, bool>;
constexpr size_t kLimit = 256;

std::wstring Lower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return text;
}

Com<IWICBitmap> Thumbnail(const std::wstring& path, int pixels) {
    Com<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), wic.PutVoid())) || !wic)
        return {};
    Com<IShellItemImageFactory> factory;
    Com<IWICBitmap> bitmap;
    HBITMAP handle = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, __uuidof(IShellItemImageFactory), factory.PutVoid())) &&
        SUCCEEDED(factory->GetImage(SIZE{pixels, pixels}, SIIGBF_BIGGERSIZEOK | SIIGBF_THUMBNAILONLY, &handle)) && handle) {
        wic->CreateBitmapFromHBITMAP(handle, nullptr, WICBitmapUseAlpha, bitmap.Put());
        DeleteObject(handle);
    }
    return bitmap;
}

struct Request {
    std::list<Key>::iterator position;
    std::set<HWND> watchers;
    bool retried = false;
};

class Loader {
public:
    ~Loader() { Stop(); }

    bool Read(Key key, HWND window, DecodedIcon* into) {
        std::lock_guard lock(gate);
        auto decoded = ready.find(key);
        if (decoded != ready.end()) {
            if (into) {
                *into = std::move(decoded->second.icon);
                readyOrder.erase(decoded->second.position);
                ready.erase(decoded);
            }
            return true;
        }
        // A synchronous caller only checks for a completed prefetch.
        if (!window && into)
            return false;
        auto found = pending.find(key);
        if (found == pending.end()) {
            if (pending.size() >= kLimit) {
                if (!window || jobs.empty() || !pending.at(jobs.back()).watchers.empty())
                    return false;
                pending.erase(jobs.back());
                jobs.pop_back();
            }
            if (!worker.joinable()) {
                try {
                    worker = std::thread(&Loader::Run, this);
                } catch (const std::system_error&) {
                    // A failed background start must not unwind the window procedure.
                    return false;
                }
            }
            auto position = jobs.insert(jobs.end(), key);
            found = pending.emplace(std::move(key), Request{position, {}, false}).first;
            wake.notify_one();
        }
        // Fetch visible icons before speculative prefetches. Never enqueue a duplicate in-flight decode.
        auto& request = found->second;
        if (window && request.watchers.insert(window).second && request.position != jobs.end())
            jobs.splice(jobs.begin(), jobs, request.position);
        return false;
    }

    void Invalidate(const std::wstring& source) {
        if (source.empty()) return;
        std::wstring lower = Lower(source);
        std::lock_guard lock(gate);
        ++sourceVersion[lower];
        if (sourceVersion.size() > 1024) sourceVersion.clear();
        for (auto it = readyOrder.begin(); it != readyOrder.end();) {
            if (Lower(std::get<0>(*it)) == lower) {
                ready.erase(*it);
                it = readyOrder.erase(it);
            } else {
                ++it;
            }
        }
    }

    void InvalidateAll() {
        std::lock_guard lock(gate);
        ++staleGeneration;
        ready.clear();
        readyOrder.clear();
    }

    void Forget(HWND window) {
        std::lock_guard lock(gate);
        for (auto it = pending.begin(); it != pending.end();) {
            auto& request = it->second;
            if (request.watchers.erase(window) && request.watchers.empty() && request.position != jobs.end()) {
                jobs.erase(request.position);
                it = pending.erase(it);
            } else {
                ++it;
            }
        }
    }

    void Clear() {
        std::lock_guard lock(gate);
        ++generation;
        ++staleGeneration;
        sourceVersion.clear();
        jobs.clear();
        pending.clear();
        ready.clear();
        readyOrder.clear();
    }

    void Stop() {
        if (!worker.joinable())
            return;
        {
            std::lock_guard lock(gate);
            stopping = true;
            wake.notify_one();
        }
        worker.join();
        Clear();
        stopping = false;
    }

private:
    unsigned VersionOf(const std::wstring& lowerSource) const {
        auto it = sourceVersion.find(lowerSource);
        return it == sourceVersion.end() ? 0 : it->second;
    }

    void Run() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        // Shell icon extraction (SHCreateItemFromParsingName / IShellItemImageFactory / SHGetFileInfo)
        // requires an STA apartment; MTA causes intermittent E_FAIL / RPC_E_WRONG_THREAD misses.
        const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        for (;;) {
            std::unique_lock lock(gate);
            wake.wait(lock, [&] { return stopping || !jobs.empty(); });
            if (stopping)
                break;
            auto key = std::move(jobs.front());
            jobs.pop_front();
            pending.at(key).position = jobs.end();
            const auto version = generation;
            const auto startStale = staleGeneration;
            const std::wstring lowerSource = Lower(std::get<0>(key));
            const auto startSrcVer = VersionOf(lowerSource);
            lock.unlock();

            const auto& [source, pixels, thumbnail] = key;
            DecodedIcon icon;
            if (SUCCEEDED(init)) {
                if (thumbnail) icon.bitmap = Thumbnail(source, pixels);
                else icon = Icons::OriginalWithStamp(source, pixels);
            }

            lock.lock();
            if (stopping || generation != version)
                continue;
            auto completed = pending.find(key);
            if (completed == pending.end())
                continue;
            const bool invalidated = startStale != staleGeneration || startSrcVer != VersionOf(lowerSource);
            if (invalidated && !completed->second.retried) {
                completed->second.retried = true;
                completed->second.position = jobs.insert(jobs.begin(), key);
                wake.notify_one();
                continue;
            }
            if (ready.size() >= kLimit) {
                ready.erase(readyOrder.front());
                readyOrder.pop_front();
            }
            readyOrder.push_back(key);
            ready.emplace(key, Decoded{std::move(icon), std::prev(readyOrder.end())});
            for (HWND target : completed->second.watchers)
                PostMessageW(target, Icons::kReady, 0, 0);
            pending.erase(completed);
        }
        if (SUCCEEDED(init))
            CoUninitialize();
    }

    std::mutex gate;
    std::condition_variable wake;
    std::thread worker;
    bool stopping = false;
    unsigned generation = 0;
    unsigned staleGeneration = 0;
    std::map<std::wstring, unsigned> sourceVersion;
    std::list<Key> jobs;
    std::map<Key, Request> pending;
    struct Decoded {
        DecodedIcon icon;
        std::list<Key>::iterator position;
    };
    std::list<Key> readyOrder;
    std::map<Key, Decoded> ready;
};

Loader& Reader(bool thumbnail = false) {
    // Slow document thumbnail providers must not block visible app icons.
    static Loader reader, previews;
    return thumbnail ? previews : reader;
}
}

bool Take(const std::wstring& source, int pixels, bool thumbnail, HWND notify, DecodedIcon& out) {
    return Reader(thumbnail).Read({source, pixels, thumbnail}, notify, &out);
}

bool Take(const std::wstring& source, int pixels, bool thumbnail, HWND notify, Com<IWICBitmap>& bitmap) {
    DecodedIcon out;
    if (!Take(source, pixels, thumbnail, notify, out)) return false;
    bitmap = std::move(out.bitmap);
    return true;
}

void Prefetch(const std::wstring& source, int pixels) {
    Reader().Read({source, pixels, false}, nullptr, nullptr);
}

void Invalidate(const std::wstring& source) { Reader().Invalidate(source); }
void InvalidateAll() { Reader().InvalidateAll(); }
void Forget(HWND window) { Reader().Forget(window); Reader(true).Forget(window); }
void Clear() { Reader().Clear(); Reader(true).Clear(); }
void Stop() { Reader().Stop(); Reader(true).Stop(); }
}
