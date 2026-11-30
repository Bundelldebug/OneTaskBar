#pragma once
#include <string>

namespace otb {

// The C# SoftwareUpdate check. Nothing is fetched until "업데이트 확인" is pressed, and nothing is installed: the
// release installer sets up the C# app, so a newer release is only named.
namespace update {

// "10.0.2", or "9.5.12b" for a lettered re-release; from the native product version (CMakeLists.txt).
std::wstring Current();
// With the build code: "10.0.2 A1A1".
std::wstring Detail();
bool Beta();
// Availability follows the product major version; a saved Fluid choice survives a stable run unchanged.
bool FluidAvailable();
int EffectiveUi(int requested);
// A new GitHub issue with the build details filled in; nothing is sent until Submit is pressed there.
std::wstring FeedbackAddress(int uiVersion);
// Asks GitHub for the newest release (betas too when chosen) and returns the line to show. Blocks: call on a worker.
std::wstring Check(bool betas);

}  // namespace update

}  // namespace otb
