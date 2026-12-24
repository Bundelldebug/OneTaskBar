#pragma once

#include "core/Com.h"
#include <wincodec.h>
#include <string>

namespace otb::icon_loader {
struct DecodedIcon {
    Com<IWICBitmap> bitmap;
    std::wstring backingPath;
    FILETIME mtime{};
    ULONGLONG fileSize = 0;
};
// The UI takes decoded WIC pixels (with off-thread file stamp) and creates device-specific artwork itself.
bool Take(const std::wstring& source, int pixels, bool thumbnail, HWND notify, DecodedIcon& out);
bool Take(const std::wstring& source, int pixels, bool thumbnail, HWND notify, Com<IWICBitmap>& bitmap);
void Prefetch(const std::wstring& source, int pixels);
void Invalidate(const std::wstring& source);
void InvalidateAll();
void Forget(HWND window);
void Clear();
void Stop();
}
