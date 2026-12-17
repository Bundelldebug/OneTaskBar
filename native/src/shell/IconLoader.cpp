#include "shell/IconLoader.h"
#include "shell/Icons.h"
#include <shobjidl.h>
#include <condition_variable>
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
};

class Loader {
public:
    ~Loader() { Stop(); }

    bool Read(Key key, HWND window, Com<IWICBitmap>* into) {
        std::lock_guard lock(gate);
        auto decoded = ready.find(key);
        if (decoded != ready.end()) {
            if (into) {
                *into = std::move(decoded->second.bitmap);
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
            found = pending.emplace(std::move(key), Request{position, {}}).first;
            wake.notify_one();
        }
        // Fetch visible icons before speculative prefetches. Never enqueue a duplicate in-flight decode.
        auto& request = found->second;
        if (window && request.watchers.insert(window).second && request.position != jobs.end())
            jobs.splice(jobs.begin(), jobs, request.position);
        return false;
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
            lock.unlock();

            const auto& [source, pixels, thumbnail] = key;
            Com<IWICBitmap> bitmap;
            if (SUCCEEDED(init))
                bitmap = thumbnail ? Thumbnail(source, pixels) : Icons::Original(source, pixels);

            lock.lock();
            if (stopping || generation != version)
                continue;
            if (ready.size() >= kLimit) {
                ready.erase(readyOrder.front());
                readyOrder.pop_front();
            }
            readyOrder.push_back(key);
            ready.emplace(key, Decoded{std::move(bitmap), std::prev(readyOrder.end())});
            auto completed = pending.find(key);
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
    std::list<Key> jobs;
    std::map<Key, Request> pending;
    struct Decoded {
        Com<IWICBitmap> bitmap;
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

bool Take(const std::wstring& source, int pixels, bool thumbnail, HWND notify, Com<IWICBitmap>& bitmap) {
    return Reader(thumbnail).Read({source, pixels, thumbnail}, notify, &bitmap);
}

void Prefetch(const std::wstring& source, int pixels) {
    Reader().Read({source, pixels, false}, nullptr, nullptr);
}

void Forget(HWND window) { Reader().Forget(window); Reader(true).Forget(window); }
void Clear() { Reader().Clear(); Reader(true).Clear(); }
void Stop() { Reader().Stop(); Reader(true).Stop(); }
}
