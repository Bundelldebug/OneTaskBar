#pragma once
#include "gfx/Graphics.h"
#include <string>
#include <functional>
#include <vector>
namespace otb::reference_local {
inline std::function<void()> onWorldCityChanged;
bool Handles(const std::string& kind);
std::wstring Compact(const std::string& kind);
const char* Glyph(const std::string& kind);
float Height(const std::string& kind);
void Refresh(const std::vector<std::string>& enabled);
void Draw(ID2D1DeviceContext* dc,const std::string& kind,float width,float height,D2D1_COLOR_F foreground);
bool Press(const std::string& kind,float x,float y,float width,HWND owner);
bool Wheel(const std::string& kind,int steps);
bool Check(std::string& report);
bool CheckImages(std::string& report);
// Painting and hit-testing are UI-thread only. Only a direct affirmative action may start a usage log.
}
