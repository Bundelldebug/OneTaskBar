#include "system/AppVolumes.h"

#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <winver.h>

#include <algorithm>
#include <utility>

namespace otb {

namespace {

// FileVersionInfo.FileDescription of the first translation, else the file's name.
std::wstring FriendlyName(const std::wstring& path) {
    DWORD ignored = 0, size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    std::vector<BYTE> data(size);
    if (size && GetFileVersionInfoW(path.c_str(), 0, size, data.data())) {
        struct Translation {
            WORD language, codepage;
        }* translations = nullptr;
        UINT bytes = 0;
        if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &bytes) && bytes >= sizeof(Translation)) {
            wchar_t key[64];
            wsprintfW(key, L"\\StringFileInfo\\%04x%04x\\FileDescription", translations->language, translations->codepage);
            wchar_t* text = nullptr;
            UINT length = 0;
            if (VerQueryValueW(data.data(), key, reinterpret_cast<void**>(&text), &length) && length > 1 && text[0] != L' ') return text;
        }
    }
    size_t slash = path.find_last_of(L'\\');
    std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    size_t dot = name.find_last_of(L'.');
    return dot == std::wstring::npos ? name : name.substr(0, dot);
}

}  // namespace

void AppVolume::Apply(float next, bool silent) {
    level = next;
    muted = silent;
    for (auto& session : sessions) {
        session->SetMasterVolume(level, nullptr);
        session->SetMute(muted, nullptr);
    }
}

static void ReadVolumeControl(auto& result, auto& sessions, int& count) {
    for (int i = 0; i < count; ++i) {
        Com<IAudioSessionControl> control;
        Com<IAudioSessionControl2> details;
        if (FAILED(sessions->GetSession(i, control.Put())) || !control) continue;
        if (FAILED(control->QueryInterface(__uuidof(IAudioSessionControl2), details.PutVoid()))) continue;
        AudioSessionState state = AudioSessionStateInactive;
        details->GetState(&state);
        // Expired sessions are gone; the system sounds session belongs to Windows itself.
        if (state == AudioSessionStateExpired || details->IsSystemSoundsSession() == S_OK) continue;
        DWORD pid = 0;
        details->GetProcessId(&pid);
        if (!pid || pid == GetCurrentProcessId()) continue;
        Com<ISimpleAudioVolume> volume;
        if (FAILED(control->QueryInterface(__uuidof(ISimpleAudioVolume), volume.PutVoid()))) continue;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) continue;
        wchar_t path[1024];
        DWORD length = 1024;
        BOOL known = QueryFullProcessImageNameW(process, 0, path, &length);
        CloseHandle(process);
        if (!known) continue;
        auto app = std::find_if(result.begin(), result.end(), [&](const AppVolume& item) { return lstrcmpiW(item.path.c_str(), path) == 0; });
        if (app == result.end()) {
            AppVolume next;
            next.path = path;
            next.name = FriendlyName(path);
            BOOL muted = FALSE;
            volume->GetMasterVolume(&next.level);
            volume->GetMute(&muted);
            next.muted = muted != FALSE;
            result.push_back(std::move(next));
            app = result.end() - 1;
        }
        app->sessions.push_back(std::move(volume));
        if (state == AudioSessionStateActive) app->active = true;
    }
}

std::vector<AppVolume> AppVolumes() {
    std::vector<AppVolume> result;
    Com<IMMDeviceEnumerator> enumerator;
    Com<IMMDevice> device;
    Com<IAudioSessionManager2> manager;
    Com<IAudioSessionEnumerator> sessions;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), enumerator.PutVoid()))) return result;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.Put())) || !device) return result;
    if (FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, manager.PutVoid())) || !manager) return result;
    if (FAILED(manager->GetSessionEnumerator(sessions.Put())) || !sessions) return result;
    int count = 0;
    sessions->GetCount(&count);
    ReadVolumeControl(result, sessions, count);
    std::stable_sort(result.begin(), result.end(), [](const AppVolume& a, const AppVolume& b) {
        if (a.active != b.active) return a.active;
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, a.name.c_str(), -1, b.name.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
    });
    if (result.size() > 8) result.erase(result.begin() + 8, result.end());
    return result;
}

}  // namespace otb
