#pragma once
#include "gfx/Graphics.h"
#include <string>

namespace otb {
// Per-player source lookup. Decoded/themed bitmap ownership stays in Icons.
class MediaLogo {
public:
    ID2D1Bitmap* Get(ID2D1DeviceContext* context, const std::wstring& appId, float edge);
    static int PixelSize(ID2D1DeviceContext* context, float edge);
    static bool Check();
    void Reset() { wanted.clear(); source.clear(); retry = 0; }
private:
    std::wstring wanted, source;
    ULONGLONG retry = 0;

    static void DrawLogoGallery(std::wstring& inert, auto& record, auto& logo);
    static bool CheckMissingLogo(std::wstring& inert, bool& passed, auto& checks, auto& record);
};
}  // namespace otb
