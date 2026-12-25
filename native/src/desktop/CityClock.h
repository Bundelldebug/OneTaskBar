#pragma once
#include <string>

namespace otb::city_clock {

// The city a Windows time zone is shown as (WidgetClockTiles.cpp).
std::wstring Name(const std::wstring& zone);

}  // namespace otb::city_clock
