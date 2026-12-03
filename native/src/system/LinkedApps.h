#pragma once
#include <windows.h>

#include <memory>
#include <string>
#include <vector>

namespace otb {
namespace linked {
struct Node {
    std::wstring name, kind, id;
};
struct State {
    std::wstring second, storage, camera, bluetooth, buds;
    std::wstring Name(const std::wstring& key) const;
    bool operator==(const State&) const = default;
};
// SamsungLink.cs evidence: present PnP nodes plus the newest event in the app's own log.
bool CameraConnected(const std::wstring& text);
std::wstring StorageDevice(const std::wstring& text);
State Resolve(const std::vector<Node>& nodes, const std::wstring& cameraLog, const std::wstring& storageLog);
State Read();  // Read-only; call off the UI thread. Does not discover/connect any device.
std::wstring Tail(const std::wstring& path, unsigned limit);
}  // namespace linked

// No periodic worker wakeups: Quick requests a refresh on open and its existing visible-only five-second cadence.
class LinkedApps {
public:
    static constexpr UINT kChanged = WM_APP + 94;
    explicit LinkedApps(HWND target);
    ~LinkedApps();
    bool Refresh();
    linked::State Read() const;
    unsigned Reads() const;
private:
    struct Shared;
    std::unique_ptr<Shared> shared;
};
}  // namespace otb
