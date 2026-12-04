#pragma once
#include <algorithm>
#include <cstddef>

namespace otb::dex {
// Measured from the owner's 1920 x 1080 DeX reference. Units are DIPs.
constexpr float Bar = 42, Band = 36, PillWidth = 120, PillHeight = 28;
constexpr float ReferenceBand = 26;
constexpr float GridLeft = 134, AppsStart = 172, Pitch = 38, GroupGap = 20, TrailingPad = 4;
constexpr float NavKey = 38, NavEnd = 12;
inline float GroupLeft(float screenWidth, size_t count, bool separate) {
    float width = AppsStart + Pitch * float(count) + (separate ? GroupGap : 0) + TrailingPad;
    return std::max(0.f, (screenWidth - width) / 2);
}
}  // namespace otb::dex
