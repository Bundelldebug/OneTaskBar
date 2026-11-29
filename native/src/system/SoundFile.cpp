#include "system/SoundFile.h"

#include <windows.h>

#include <mmsystem.h>

#include "core/Json.h"
#include "core/Log.h"
#include "shell/DataStore.h"

namespace otb::sound {

bool Play(const std::wstring& file) {
    mciSendStringW(L"close otbSound", nullptr, 0, nullptr);
    if (file.empty() || file.find(L'"') != std::wstring::npos || GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    std::wstring open = L"open \"" + file + L"\" type mpegvideo alias otbSound";
    MCIERROR error = mciSendStringW(open.c_str(), nullptr, 0, nullptr);
    if (!error) error = mciSendStringW(L"play otbSound", nullptr, 0, nullptr);
    if (error) Log("sound", "play failed " + std::to_string(error));
    return !error;
}

void PlayChosen(const char* enabledKey, const char* fileKey) {
    Json settings;
    if (data::Load(L"settings.json", settings) && settings[enabledKey].Bool(false)) Play(settings[fileKey].String());
}

}  // namespace otb::sound
