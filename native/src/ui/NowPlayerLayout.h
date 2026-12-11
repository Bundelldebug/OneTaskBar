#pragma once
#include <algorithm>
namespace otb::now_player {
inline constexpr float compact=130, controls=178, radius=22;
inline float Poster(bool useLarge,bool cover,float width,float room){
    const float p=useLarge&&cover?std::min({288.f,width-56,room-controls}):0;
    return p>=120?p:0;
}
inline float Body(float edge){return edge?edge+controls:compact;}
}
