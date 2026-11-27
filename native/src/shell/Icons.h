#pragma once
#include <string>

#include "gfx/Graphics.h"

namespace otb {

// App icons as Direct2D bitmaps, from the shell's own image factory (the same icon Explorer and Start show), cached
// per source and size. A source is "shell:AppsFolder\<AppUserModelID>" or a file path. Bitmaps belong to the shared
// Direct2D device, so any surface's context can draw them.
class Icons {
public:
    static ID2D1Bitmap* Get(ID2D1DeviceContext* context, const std::wstring& source, int pixels);
    static void Clear();
};

}  // namespace otb
