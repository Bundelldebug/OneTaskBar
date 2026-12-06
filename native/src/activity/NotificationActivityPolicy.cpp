#include "activity/NotificationActivityPolicy.h"

#include <cwctype>
#include "ui/BudsSymbol.h"

namespace otb::activity {
namespace {
std::wstring Family(std::wstring id) {
    id.resize(id.find(L'!') == std::wstring::npos ? id.size() : id.find(L'!'));
    for (auto& c : id) c = wchar_t(towlower(c));
    return id;
}
struct Source {
    Kind kind;
    const wchar_t* family;
    const wchar_t* package;
    const wchar_t* executable;
    const char* setting;
};
constexpr Source sources[] = {
    {Kind::GalaxyConnect, L"samsungelectronicscoltd.samsungcontinuityservice_wyx1vj98g3asy", L"\\windowsapps\\samsungelectronicscoltd.samsungcontinuityservice_", L"galaxyconnectwinui.exe", "LiveGalaxyConnect"},
    {Kind::QuickShare, L"samsungelectronicscoltd.samsungquickshare_wyx1vj98g3asy", L"\\windowsapps\\samsungelectronicscoltd.samsungquickshare_", L"quickshare.exe", "LiveQuickShare"},
    {Kind::InternetHelper, L"samsungelectronicsco.ltd.samsungaccountpluginforsa_3c1yjt4zspk6g", L"\\windowsapps\\samsungelectronicsco.ltd.samsungaccountpluginforsa_", L"samsunginternetuwpcomponent.exe", "LiveInternetHelper"}
};
bool ContainsInsensitive(const std::wstring& text, const wchar_t* part) {
    return FindStringOrdinal(FIND_FROMSTART, text.c_str(), -1, part, -1, TRUE) >= 0;
}
}
bool SamsungSource(const std::wstring& appId, const std::wstring& executable, Kind& kind, const char*& setting) {
    const auto family = Family(appId);
    auto path = executable;
    for (auto& c : path) c = wchar_t(towlower(c));
    const auto leaf = path.substr(path.find_last_of(L"\\/") + 1);
    for (const auto& source : sources) {
        const bool packagedExecutable = path.find(source.package) != std::wstring::npos &&
                                        (leaf == source.executable || (source.kind == Kind::InternetHelper && leaf == L"samsung.browser.broker.exe"));
        if (family != source.family && !packagedExecutable) continue;
        kind = source.kind;
        setting = source.setting;
        return true;
    }
    return false;
}
bool DeviceNotice(const NotificationFeed::Item& notice, Kind& kind, const char*& setting) {
    if (SamsungSource(notice.appId, L"", kind, setting)) return true;
    const auto family = Family(notice.appId);
    const bool buds = family == L"samsungelectronicsco.ltd.galaxybuds_3c1yjt4zspk6g";
    const bool settings = family == L"samsungelectronicsco.ltd.samsungsettings1.5_3c1yjt4zspk6g" ||
                          family == L"samsungelectronicsco.ltd.samsungsettings_3c1yjt4zspk6g";
    const std::wstring combined = notice.title + L" " + notice.body;
    if (buds || (settings && IsBudsName(combined))) {
        kind = Kind::Buds;
        setting = "LiveBuds";
        return true;
    }
    if (ContainsInsensitive(notice.appId, L"SamsungBrowserHelper") || ContainsInsensitive(notice.app, L"Browser Helper")) {
        kind = Kind::InternetHelper;
        setting = "LiveInternetHelper";
        return true;
    }
    if (settings || ContainsInsensitive(notice.appId, L"SAMSUNGELECTRONICS")) {
        for (const wchar_t* part : {L"저장공간", L"카메라 공유", L"카메라를 공유", L"Storage sharing", L"Camera sharing", L"Share storage", L"Share camera"}) {
            if (ContainsInsensitive(combined, part)) {
                kind = Kind::GalaxyConnect;
                setting = "LiveGalaxyConnect";
                return true;
            }
        }
    }
    return false;
}
}
