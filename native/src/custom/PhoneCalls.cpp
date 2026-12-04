#include "custom/PhoneCalls.h"

#include <algorithm>
#include <cwctype>

namespace otb::custom::phone_calls {
Client Identify(const std::wstring& source) {
    std::wstring lower = source;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
    const auto slash = lower.find_last_of(L"\\/");
    const auto leaf = slash == std::wstring::npos ? lower : lower.substr(slash + 1);
    auto package = [&](const wchar_t* name) {
        return lower.rfind(name, 0) == 0 || lower.find(L"\\" + std::wstring(name)) != std::wstring::npos ||
               lower.find(L"/" + std::wstring(name)) != std::wstring::npos;
    };
    // The full-trust Samsung client is ElectronDist\phone.exe. Its package identity distinguishes it
    // from unrelated programs named phone.exe; SamsungPhone.exe is its packaged companion.
    if (package(L"samsungelectronicsco.ltd.samsungphone_") || leaf == L"samsungphone.exe") return Client::Samsung;
    if (package(L"microsoft.yourphone_") || leaf == L"phoneexperiencehost.exe") return Client::PhoneLink;
    return Client::None;
}

const wchar_t* AppId(Client client) {
    if (client == Client::Samsung) return L"SAMSUNGELECTRONICSCO.LTD.SamsungPhone_3c1yjt4zspk6g!FTApp";
    if (client == Client::PhoneLink) return L"Microsoft.YourPhone_8wekyb3d8bbwe!App";
    return L"";
}
}  // namespace otb::custom::phone_calls
