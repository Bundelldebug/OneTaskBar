#pragma once

namespace otb {

// The Windows power mode (the overlay scheme Settings > Power shows), as the C# "전력 절약" toggle uses it: on means
// "best power efficiency"; turning it off goes back to the mode that was on before.
namespace powermode {
bool Available();
bool Efficient();
// Returns false when Windows did not take the change.
bool SetEfficient(bool on);
}  // namespace powermode

}  // namespace otb
