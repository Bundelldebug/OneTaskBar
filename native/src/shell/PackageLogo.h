#pragma once
#include <string>

namespace otb {

// The unplated logo a packaged app ships (Square44x44Logo.targetsize-N_altform-unplated.png), as the C# TaskbarLogo
// finds it: the package's AppxManifest names the logo of the application in the AppUserModelID; of its unplated
// target-size files, the smallest at 160 px or more wins, else the largest below. Empty when there is none.
std::wstring PackageLogoFile(const std::wstring& appUserModelId, int pixels = 160);

// The install folder of the first package in this family; empty when none is installed.
std::wstring PackageFolder(const std::wstring& family);

}  // namespace otb
