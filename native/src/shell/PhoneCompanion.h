#pragma once
#include <windows.h>
#include <wincodec.h>

#include <map>
#include <string>

#include "core/Com.h"

namespace otb {

// What Phone Link puts on the Windows Start menu card (LocalState\StartMenu\StartMenuCompanion.json in the Phone Link
// package): the phone's name, connection, Bluetooth, battery, picture and its generic shortcuts. Only the header and
// shortcuts are read, as in the C# PhoneCompanion: no messages, contacts, calls or anything sent anywhere.
struct PhoneSnapshot {
    std::wstring name = L"휴대폰 연결", status = L"휴대폰과 연결 앱에서 기기를 연결해 주세요.", battery;
    bool available = false;
    int connected = -1, bluetooth = -1, charging = -1;  // -1 unknown, 0 no, 1 yes
    FILETIME updated{};
    Com<IWICBitmapSource> image;
    std::map<std::wstring, std::wstring> actions;  // route ("messages", "calling", "photos", "filetransfer", "open", "screen") -> uri
};

// Reads the card; cached by file time unless `force`.
PhoneSnapshot ReadPhone(bool force = false);
// Drops the cached card (its picture is a COM object) before COM shuts down.
void ClearPhone();

}  // namespace otb
