#pragma once
#include <algorithm>

namespace otb::live_layout {
// Enough for the reference media capsule and compact activity chips. Narrow displays retain app/overflow room.
inline float CentreRoom(float width) { return std::min(552.f, std::max(132.f, width * .42f)); }
inline float CentreLeft(float width, float content) { return (width - content) / 2; }
}  // namespace otb::live_layout
