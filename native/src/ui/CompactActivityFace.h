#pragma once
#include "ui/LiveActivityView.h"
namespace otb::live_view {
// The actual lower chip and the compact Home use the same color decisions, including
// contrast on notices, copied OTP state, charging cyan and quiet/paused content.
struct CompactFace { D2D1_COLOR_F background,ink,accent; bool pill,clock,copied; };
inline CompactFace CompactPalette(const activity::Item& item,bool pill,D2D1_COLOR_F ground) {
    const bool clock=item.kind==activity::Kind::Timer || item.kind==activity::Kind::Stopwatch;
    const bool copied=item.kind==activity::Kind::LoginCode&&!item.running;
    auto accent=D2D1::ColorF(item.notice?item.accent:Accent(item));
    if(item.kind==activity::Kind::Charging)accent=D2D1::ColorF(0x38C3F4);
    if(pill&&accent.r+accent.g+accent.b<.35f)accent=D2D1::ColorF(0x9AA4B8);
    if(copied)accent=D2D1::ColorF(0x2FC26B);
    const auto back=pill?D2D1::ColorF(0x0B0C10,.96f):item.notice||activity::Live(item.kind)?Background(item):ground;
    const auto ink=pill?D2D1::ColorF(0xFFFFFF,item.running?1.f:.6f):Ink(item,item.running||copied?1.f:.55f);
    return {back,ink,accent,pill,clock,copied};
}
}
