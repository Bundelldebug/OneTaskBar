#pragma once
#include <string>

namespace otb::sound {

// C# ChargeSound / NotificationAudio: a chosen sound file (wav, mp3, wma, m4a, aac) played once through MCI,
// replacing the one still playing. False when it could not be played.
bool Play(const std::wstring& file, const wchar_t* alias = L"otbSound");
// Plays settings.json's file `fileKey` if the switch `enabledKey` is on.
void PlayChosen(const char* enabledKey, const char* fileKey);

}  // namespace otb::sound
