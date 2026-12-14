#pragma once
#include <string>

#include "gfx/Graphics.h"

namespace otb::settings {

// The little pictures of the settings window.

struct Palette;
void SectionPreview(ID2D1DeviceContext*, const char* icon, const D2D1_RECT_F&, const Palette&);
// Color-coded rounded squircle icon badge (Samsung One UI Settings style) with crisp white glyph.
D2D1_COLOR_F BadgeColor(const char* icon);
void DrawColorBadge(ID2D1DeviceContext* context, const char* icon, D2D1_POINT_2F center, float size, bool filled = true);
// Infers a meaningful glyph + badge color for an individual setting row or group heading.
const char* InferRowIcon(const std::wstring& title, const char* fallback = nullptr);
// Rich visual example banner illustrating what the active settings page controls.
float PageHeroPreview(ID2D1DeviceContext* context, const char* icon, const std::wstring& pageName, const D2D1_RECT_F& box, const Palette& palette);

// UIVersionPreview: the 130 x 132 miniature of the quick settings in the chosen UI version, drawn at `box`'s corner.
void VersionPreview(ID2D1DeviceContext* context, int version, const D2D1_RECT_F& box);
// SettingsDesktopStyle.DesktopStylePreview (190 x 112) scaled into `box`; style -1 custom, 0 Windows, 1 Mac, 2 Dex.
void DesktopStylePreview(ID2D1DeviceContext* context, int style, const D2D1_RECT_F& box);
// "충전 효과 미리 보기": the battery capsule at (x, middle) and its charging run once started.
void ChargePreview(ID2D1DeviceContext* context, float x, float middle);
void ChargePreviewStart();
bool ChargePreviewRunning();
// A picture file covering `box` (UniformToFill, rounded); decoded once at a small size.
void Picture(ID2D1DeviceContext* context, const std::wstring& path, const D2D1_RECT_F& box, float radius);
// The "배경에 맞춤" dot.
D2D1_COLOR_F WallpaperAccent();

}  // namespace otb::settings
