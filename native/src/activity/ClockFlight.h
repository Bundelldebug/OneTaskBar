#pragma once
#include "desktop/MediaFlight.h"
#include "activity/Activities.h"

namespace otb {
class ActivityChips;
class Island;
namespace clock_flight {
using KeyTarget = std::function<bool(const std::wstring&, HMONITOR, RECT&, HWND&)>;
KeyTarget Targets(std::function<std::vector<ActivityChips*>()> chips, std::function<Island*()> island, KeyTarget top);
void Extend(MediaFlight::Hooks& hooks, std::function<std::vector<ActivityChips*>()> chips, std::function<Island*()> island,
            KeyTarget keyed, std::function<bool()> hasMedia, std::function<std::vector<activity::Item>()> sources = activity::List);
bool OpenBound(const activity::Item& item, const KeyTarget& target, bool motion);
}
}
