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
}
bool DeviceNotice(const NotificationFeed::Item& notice, Kind& kind, const char*& setting) {
    const auto family = Family(notice.appId);
    const bool buds = family == L"samsungelectronicsco.ltd.galaxybuds_3c1yjt4zspk6g";
    const bool settings = family == L"samsungelectronicsco.ltd.samsungsettings1.5_3c1yjt4zspk6g" ||
                          family == L"samsungelectronicsco.ltd.samsungsettings_3c1yjt4zspk6g";
    if (buds || (settings && IsBudsName(notice.title + L" " + notice.body))) {
        kind = Kind::Buds;
        setting = "LiveBuds";
        return true;
    }
    return false;
}
bool NoticeEnabled(const NotificationFeed::Item& notice, const Json& settings) {
    Kind kind;
    const char* setting = nullptr;
    return !DeviceNotice(notice, kind, setting) || settings[setting].Bool(true);
}
}
