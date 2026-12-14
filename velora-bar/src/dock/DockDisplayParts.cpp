#include "dock/DockDisplays.h"

#include <algorithm>

namespace otb {
std::vector<DockDisplays::Parts> DockDisplays::Plan(const std::vector<Display>& screens, const std::wstring& dock,
                                                 const std::wstring& media, const std::wstring& status) {
    const auto docks = Resolve(screens, dock);
    auto component = [&](const std::wstring& selection) {
        return selection.empty() ? docks : Resolve(screens, selection == L"@all" ? L"" : selection);
    };
    const auto bars = component(media), pills = component(status);
    auto has = [](const auto& list, const Display& screen) {
        return std::any_of(list.begin(), list.end(), [&](const auto& value) { return _wcsicmp(value.device.c_str(), screen.device.c_str()) == 0; });
    };
    std::vector<Parts> plan;
    for (const auto& screen : screens) {
        Parts parts{screen, has(docks, screen), has(bars, screen), has(pills, screen)};
        if (parts.apps || parts.media || parts.status) plan.push_back(std::move(parts));
    }
    return plan;
}
}  // namespace otb
