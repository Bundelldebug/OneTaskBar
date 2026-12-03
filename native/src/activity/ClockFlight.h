#pragma once
#include "desktop/MediaFlight.h"

namespace otb {
class ActivityChips;
class Island;
namespace clock_flight {
bool Active();
void Extend(MediaFlight::Hooks& hooks, std::function<std::vector<ActivityChips*>()> chips, std::function<Island*()> island);
}
}
