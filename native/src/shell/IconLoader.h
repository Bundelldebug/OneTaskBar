#pragma once

#include "core/Com.h"
#include <wincodec.h>
#include <string>

namespace otb::icon_loader {
// The UI takes decoded WIC pixels and creates device-specific artwork itself.
bool Take(const std::wstring& source, int pixels, bool thumbnail, HWND notify, Com<IWICBitmap>& bitmap);
void Prefetch(const std::wstring& source, int pixels);
void Forget(HWND window);
void Clear();
void Stop();
}
