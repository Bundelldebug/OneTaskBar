#pragma once
#include <windows.h>
#include <wincodec.h>

#include <string>

#include "core/Com.h"

namespace otb::notification_images {

// The picture a notification brought along, as Windows shows it: its appLogoOverride (round when it asks for that),
// else its hero or inline image, cut to a square with soft corners. Null when it has none or the file is out of reach.
// Reads Windows' notification database; call off the UI thread.
Com<IWICBitmapSource> Read(const std::wstring& appId, UINT32 id, Com<IWICBitmapSource>* artwork = nullptr);
Com<IWICBitmapSource> ReadXml(const std::wstring& appId, const std::wstring& xml, Com<IWICBitmapSource>* artwork = nullptr);
// Full authored aspect ratio, at most 512 pixels on the long side; no icon crop or corner mask.
Com<IWICBitmapSource> ReadArtworkFile(const std::wstring& path);

}  // namespace otb::notification_images
