#pragma once
#include <shlobj.h>

#include <string>

#include "gfx/Graphics.h"
#include "ui/Text.h"

namespace otb {

// Small drawing and shell helpers shared by the panels.
namespace draw {

// Text in the system message font (what C# TextBlocks use): optionally wrapped, cut with an ellipsis when it does not
// fit the box, and clipped to it. `top` puts the first line at the top instead of centring the block.
void Label(ID2D1DeviceContext* context, const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, Align align, const D2D1_RECT_F& box,
           D2D1_COLOR_F color, bool wrap, bool top = false);
// As Label, but never translated or retained by a UI localization cache. For transient user data.
void VerbatimLabel(ID2D1DeviceContext*, const std::wstring&, float, DWRITE_FONT_WEIGHT, Align, const D2D1_RECT_F&, D2D1_COLOR_F, bool wrap = false);
float TextWidth(const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight);
// The height of the text wrapped to `width`, at most `maxHeight`.
float TextHeight(const std::wstring& text, float size, DWRITE_FONT_WEIGHT weight, float width, float maxHeight);
// The laid out texts are kept between frames, a limited number of them, until the app rests.
void ForgetText();
size_t KeptTexts();
D2D1_RECT_F Inset(const D2D1_RECT_F& rect, float x, float y);
// Draws `bitmap` to cover `box` (UniformToFill), clipped to its rounded corners.
void Cover(ID2D1DeviceContext* context, ID2D1Bitmap* bitmap, const D2D1_RECT_F& box, float radius);

}  // namespace draw

namespace shell {
void Open(const std::wstring& file);
std::wstring KnownFolder(REFKNOWNFOLDERID id);
// Win+<key>, for the Windows panels the native ones stand in for until they exist.
void WindowsKey(WORD key = 0);
// `secret` keeps it out of the clipboard histories, this app's and Windows', and off the cloud clipboard.
void CopyText(const std::wstring& text, bool secret = false);
// The folder of a file, with the file selected.
void ShowInFolder(const std::wstring& path);
}  // namespace shell

}  // namespace otb
