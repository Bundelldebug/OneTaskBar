#pragma once
#include <string>

namespace otb::wallpaper {
// Blocking Windows operations; call from a worker. Empty paths leave that image alone.
std::wstring Apply(const std::wstring& desktop, const std::wstring& lockScreen);
// Checks the real WinRT factories and file resolution without changing either image.
bool CheckApis();
}
