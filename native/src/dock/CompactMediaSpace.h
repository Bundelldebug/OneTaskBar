#pragma once
#include "ui/Motion.h"
namespace otb::compact_media {
// 32 DIP round source + 6 DIP clear separation for each occupied compact slot.
// In the full media design 61 * (34 / 44) DIP belong to artwork and padding;
// less than ~62 DIP for the actual title is no longer useful as a media face.
constexpr float height=34.f,source=32.f,gap=6.f,stride=source+gap,readable=110.f;
struct Plan {float width;bool artwork;};
inline Plan Budget(float natural,float limit,int slots){
    const float solo=std::min(std::max(186.f,natural),std::max(height,limit));
    const float available=solo-stride*std::clamp(slots,0,4);
    return available<readable?Plan{height,true}:Plan{available,false};
}
struct Space {
    Tween count,width;
    bool initialized=false, media=false, artwork=false;
    static void Rest(Tween& t,float v){t={};t.value=t.to=t.from=v;}
    static void To(Tween& t,float v,bool animate){
        if(!animate)Rest(t,v);
        else if(std::abs(t.to-v)>.01f)t.Start(v,.26,1.);
    }
    void Observe(bool primary,float natural,float limit,int slots,bool animate){
        slots=std::clamp(slots,0,4);
        const auto plan=Budget(natural,limit,slots);
        const bool canMove=initialized&&animate;
        To(count,float(slots),canMove);
        To(width,plan.width,canMove && primary && media);
        artwork=primary&&plan.artwork;
        initialized=true;media=primary;
    }
    bool Moving()const{return count.Moving()||width.Moving();}
    void Step(double dt){if(count.Moving())count.Step(dt);if(width.Moving())width.Step(dt);}
    float Cover(unsigned index)const{return std::clamp(count.value-float(index),0.f,1.f);}
    float Reach(bool left)const{return stride*(Cover(left?0:1)+Cover(left?2:3));}
};
}
