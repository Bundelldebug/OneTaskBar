#pragma once
#include <windows.h>

#include <string>
#include <vector>

namespace otb {

// The Windows power mode (the overlay scheme Settings > Power shows), as the C# "전력 절약" toggle uses it: on means
// "best power efficiency"; turning it off goes back to the mode that was on before.
namespace powermode {
bool Available();
bool Efficient();
// Returns false when Windows did not take the change.
bool SetEfficient(bool on);

// The power page (C# Native.PerformanceModes / ReadPerformanceMode / SetPerformanceMode / PowerPlans / SetPowerPlan):
// the three Windows performance modes, which is selected, and the power plans with the active one.
struct Choice {
    GUID id;
    std::wstring name;
    bool current = false;
};
std::vector<Choice> Modes();           // 최고 전력 효율, 균형 조정, 최고 성능
bool ReadMode(GUID& selected);         // false when this Windows has no performance modes
bool SetMode(const GUID& mode);        // checks that Windows took it
std::vector<Choice> Plans();
bool SetPlan(const GUID& plan);
}  // namespace powermode

}  // namespace otb
