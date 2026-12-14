#include "system/SoundFile.h"

#include <windows.h>

#include <mmsystem.h>

#include <cstring>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"

namespace otb::sound {

bool Play(const std::wstring& file, const wchar_t* alias) {
    std::wstring name = alias;
    mciSendStringW((L"close " + name).c_str(), nullptr, 0, nullptr);
    if (file.empty() || file.find(L'"') != std::wstring::npos || GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    std::wstring open = L"open \"" + file + L"\" type mpegvideo alias " + name;
    MCIERROR error = mciSendStringW(open.c_str(), nullptr, 0, nullptr);
    if (!error) error = mciSendStringW((L"play " + name).c_str(), nullptr, 0, nullptr);
    if (error) Log("sound", "play failed " + std::to_string(error));
    return !error;
}

void PlayChosen(const char* enabledKey, const char* fileKey) {
    Json settings;
    if (data::Load(L"settings.json", settings) && settings[enabledKey].Bool(false)) {
        // Each setting keeps its own player, so one cue does not cut off the other (C# has a ChargeSound each).
        std::wstring name = L"otb" + std::wstring(fileKey, fileKey + std::strlen(fileKey));
        Play(settings[fileKey].String(), name.c_str());
    }
}

}  // namespace otb::sound
