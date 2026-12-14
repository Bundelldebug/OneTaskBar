#include "system/LinkedApps.h"

#include <cfgmgr32.h>
#include <shlobj.h>

#include <algorithm>
#include <condition_variable>
#include <cwctype>
#include <mutex>
#include <thread>

#include "system/DeviceLevels.h"

namespace otb {
namespace {
std::wstring Trim(std::wstring value) {
    const auto first = value.find_first_not_of(L" \r\n\t");
    if (first == std::wstring::npos) return L"";
    return value.substr(first, value.find_last_not_of(L" \r\n\t") - first + 1);
}
std::wstring Upper(std::wstring value) {
    for (auto& c : value) c = wchar_t(towupper(c));
    return value;
}
std::wstring Property(DEVINST node, ULONG key) {
    wchar_t text[2048]{};
    ULONG size = sizeof(text), type = 0;
    if (CM_Get_DevNode_Registry_PropertyW(node, key, &type, text, &size, 0) != CR_SUCCESS || type != REG_SZ) return L"";
    return std::wstring(text, wcsnlen(text, ARRAYSIZE(text)));
}
std::vector<linked::Node> Nodes() {
    std::vector<linked::Node> nodes;
    ULONG size = 0;
    if (CM_Get_Device_ID_List_SizeW(&size, nullptr, CM_GETIDLIST_FILTER_PRESENT) != CR_SUCCESS || size < 2 || size > 1048576) return nodes;
    std::wstring ids(size, L'\0');
    if (CM_Get_Device_ID_ListW(nullptr, ids.data(), size, CM_GETIDLIST_FILTER_PRESENT) != CR_SUCCESS) return nodes;
    for (size_t offset = 0, count = 0; offset < ids.size() && ids[offset] && count < 4096; ++count) {
        const auto end = ids.find(L'\0', offset);
        if (end == std::wstring::npos) break;
        std::wstring id = ids.substr(offset, end - offset);
        offset = end + 1;
        DEVINST instance = 0;
        if (CM_Locate_DevNodeW(&instance, id.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) continue;
        auto kind = Property(instance, CM_DRP_CLASS);
        auto name = Property(instance, CM_DRP_FRIENDLYNAME);
        if (name.empty()) name = Property(instance, CM_DRP_DEVICEDESC);
        if (!name.empty() && (kind == L"Miracast" || kind == L"Camera" || Upper(name).find(L"(SECONDSCREEN)") != std::wstring::npos)) {
            nodes.push_back({std::move(name), std::move(kind), std::move(id)});
        }
    }
    return nodes;
}
std::wstring PackageLog(const wchar_t* marker, const wchar_t* file) {
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return L"";
    std::wstring root = std::wstring(local) + L"\\Packages\\";
    CoTaskMemFree(local);
    WIN32_FIND_DATAW found{};
    const auto pattern = root + L"SAMSUNGELECTRONICSCoLtd." + marker + L"_*";
    HANDLE scan = FindFirstFileW(pattern.c_str(), &found);
    if (scan == INVALID_HANDLE_VALUE) return L"";
    std::wstring path;
    do {
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            path = root + found.cFileName + L"\\LocalState\\Logs\\" + file;
            if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) break;
            path.clear();
        }
    } while (FindNextFileW(scan, &found));
    FindClose(scan);
    return path;
}
}  // namespace

std::wstring linked::State::Name(const std::wstring& key) const {
    if (key == L"second-screen") return second;
    if (key == L"storage-share") return storage;
    if (key == L"camera-share") return camera;
    if (key == L"buds") return buds;
    return L"";
}

bool linked::CameraConnected(const std::wstring& text) {
    size_t last = 0;
    bool found = false, active = false;
    for (const auto& [token, on] : {std::pair{L"New state = Opened", true}, {L"New state = Closing", false},
                                  {L"New state = Closed", false}, {L"Gracefully Shutting Down", false}}) {
        auto at = text.rfind(token);
        if (at != std::wstring::npos && (!found || at > last)) {
            last = at;
            found = true;
            active = on;
        }
    }
    for (const auto* token : {L"connection state = ", L"Toggle state: "}) {
        auto at = text.rfind(token);
        if (at == std::wstring::npos || (found && at <= last)) continue;
        auto digit = at + wcslen(token);
        if (digit >= text.size() || text[digit] < L'0' || text[digit] > L'9') continue;
        last = at;
        found = true;
        active = text[digit] != L'0';
    }
    return found && active;
}

std::wstring linked::StorageDevice(const std::wstring& text) {
    const std::wstring token = L"Updating system tray tooltip to: ";
    auto at = text.rfind(token);
    if (at == std::wstring::npos) return L"";
    at += token.size();
    auto line = text.substr(at, text.find_first_of(L"\r\n", at) - at);
    auto dash = line.find(L"-"), end = line.rfind(L"에 연결됨");
    if (dash == std::wstring::npos || end == std::wstring::npos || end <= dash + 1) return L"";
    auto name = Trim(line.substr(dash + 1, end - dash - 1));
    return name.size() <= 256 ? name : L"";
}

linked::State linked::Resolve(const std::vector<Node>& nodes, const std::wstring& cameraLog, const std::wstring& storageLog) {
    State state;
    bool monitor = false;
    std::wstring tablet, camera;
    for (const auto& node : nodes) {
        auto name = Upper(node.name), kind = Upper(node.kind), id = Upper(node.id);
        if (name.find(L"(SECONDSCREEN)") != std::wstring::npos) monitor = true;
        if (kind == L"MIRACAST" && id.ends_with(L"#MIRACAST") && tablet.empty()) tablet = node.name;
        if (kind == L"CAMERA" && id.starts_with(L"ROOT\\CAMERASHAREDRIVERSOURCE")) {
            camera = Trim(node.name.substr(0, node.name.rfind(L" (")));
        }
    }
    state.second = monitor ? tablet.empty() ? L"연결됨" : tablet : L"";
    state.camera = !camera.empty() && CameraConnected(cameraLog) ? camera : L"";
    state.storage = StorageDevice(storageLog);
    return state;
}

std::wstring linked::Tail(const std::wstring& path, unsigned limit) {
    if (path.empty() || limit == 0 || limit > 6000000) return L"";
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return L"";
    LARGE_INTEGER size{}, start{};
    std::string bytes;
    bool skipped = false, utf16 = false;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0) {
        BYTE bom[3]{};
        DWORD read = 0;
        ReadFile(file, bom, 3, &read, nullptr);
        utf16 = read >= 2 && bom[0] == 0xff && bom[1] == 0xfe;
        start.QuadPart = std::max<LONGLONG>(0, size.QuadPart - limit);
        if (utf16) start.QuadPart &= ~LONGLONG(1);
        skipped = start.QuadPart > 0;
        if (SetFilePointerEx(file, start, nullptr, FILE_BEGIN)) {
            bytes.resize(size_t(size.QuadPart - start.QuadPart));
            if (ReadFile(file, bytes.data(), DWORD(bytes.size()), &read, nullptr)) bytes.resize(read);
            else bytes.clear();
        }
    }
    CloseHandle(file);
    std::wstring text;
    if (utf16) {
        text.resize(bytes.size() / 2);
        for (size_t i = 0; i < text.size(); ++i) text[i] = wchar_t(BYTE(bytes[2 * i]) | (BYTE(bytes[2 * i + 1]) << 8));
    } else if (!bytes.empty()) {
        const int count = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), nullptr, 0);
        text.resize(std::max(0, count));
        MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), text.data(), count);
    }
    if (skipped) {
        auto line = text.find(L'\n');
        text = line == std::wstring::npos ? L"" : text.substr(line + 1);
    } else if (!text.empty() && text.front() == 0xfeff) {
        text.erase(text.begin());
    }
    return text;
}

linked::State linked::Read() {
    const auto camera = Tail(PackageLog(L"16297BCCB59BC", L"CameraShare.log"), 600000);
    const auto path = PackageLog(L"4438638898209", L"StorageShare.log");
    auto storage = Tail(path, 600000);
    if (!path.empty() && storage.find(L"Updating system tray tooltip to: ") == std::wstring::npos) storage = Tail(path, 6000000);
    State state = Resolve(Nodes(), camera, storage);
    const auto names = ConnectedCaptions();
    state.bluetooth = names.all;
    state.buds = names.buds;
    return state;
}

struct LinkedApps::Shared {
    HWND target = nullptr;
    mutable std::mutex gate;
    std::condition_variable wake;
    std::thread worker;
    bool stop = false, requested = false, busy = false;
    ULONGLONG checked = 0;
    unsigned reads = 0;
    linked::State state;
};

LinkedApps::LinkedApps(HWND target) : shared(new Shared) {
    shared->target = target;
    auto* s = shared.get();
    s->worker = std::thread([s] {
        for (;;) {
            {
                std::unique_lock lock(s->gate);
                s->wake.wait(lock, [s] { return s->stop || s->requested; });
                if (s->stop) return;
                s->requested = false;
                s->busy = true;
            }
            auto state = linked::Read();
            std::lock_guard lock(s->gate);
            s->busy = false;
            s->checked = GetTickCount64();
            ++s->reads;
            if (s->stop) return;
            const bool changed = s->reads == 1 || state != s->state;
            s->state = std::move(state);
            if (changed && s->target) PostMessageW(s->target, kChanged, 0, 0);
        }
    });
}
LinkedApps::~LinkedApps() {
    {
        std::lock_guard lock(shared->gate);
        shared->stop = true;
    }
    shared->wake.notify_one();
    if (shared->worker.joinable()) shared->worker.join();
}
bool LinkedApps::Refresh() {
    std::lock_guard lock(shared->gate);
    if (shared->stop || shared->busy || shared->requested || (shared->checked && GetTickCount64() - shared->checked < 4500)) return false;
    shared->requested = true;
    shared->wake.notify_one();
    return true;
}
linked::State LinkedApps::Read() const {
    std::lock_guard lock(shared->gate);
    return shared->state;
}
unsigned LinkedApps::Reads() const {
    std::lock_guard lock(shared->gate);
    return shared->reads;
}
}  // namespace otb
