#pragma once
#include <algorithm>
#include <cmath>

namespace otb::companion_motion {
// Advance the same curves at a calmer speed only in the companion upper band.
// The selected motion speed remains a separate factor; reduced motion never steps these curves.
inline constexpr double kUpperPace = .82;
inline constexpr double UpperDelta(double elapsed, double userPace = 1.) {
    return elapsed * userPace * kUpperPace;
}
// Closed-form, underdamped spring. Changing destination preserves both position and speed;
// no frame-count dependency and no per-frame relayout of the adjoining menu groups.
struct Spring {
    double value=0, velocity=0, goal=0, elapsed=0, inkFrom=0;
    bool moving=false;
    void Rest(double x){value=goal=x;velocity=0;elapsed=0;moving=false;}
    void Target(bool opening,bool animate,bool first=false){
        const double next=opening?1.:0.;
        if(!animate){Rest(next);return;}
        if(!first && moving && goal==next)return;
        if(!first && !moving && std::abs(value-next)<.0001)return;
        if(first)Rest(opening?0.:1.);
        inkFrom=Ink();
        if(!moving)velocity=opening?-1.35:1.2; // compress a moment before taking off
        goal=next;moving=true;elapsed=0;
    }
    bool Step(double dt){
        if(!moving)return false;
        dt=std::max(0.,dt);elapsed+=dt;
        const bool open=goal>.5;const double a=open?14.:23., w=open?19.5:22.;
        double d=value-goal,b=(velocity+a*d)/w,co=std::cos(w*dt),si=std::sin(w*dt),exp=std::exp(-a*dt);
        value=goal+exp*(d*co+b*si);velocity=exp*((w*b-a*d)*co+(-w*d-a*b)*si);
        if(elapsed>=(open?.39:.265) || (std::abs(value-goal)<.0005 && std::abs(velocity)<.02)){Rest(goal);return false;}
        return true;
    }
    double Ink()const {
        // Open: the seam leads by ~75ms. Close: typography goes first, before geometry disappears.
        if(!moving)return goal;
        double x=goal>.5?std::clamp((elapsed-.068)/.114,0.,1.):std::clamp(elapsed/.092,0.,1.);
        x=x*x*(3-2*x);return inkFrom+(goal-inkFrom)*x;
    }
};
inline float Clamp(float v,float lo,float hi){return std::max(lo,std::min(hi,v));}
// Upper seam does not travel. Height is allowed to reach into the reserved bottom pixels;
// horizontal catch-up lags height slightly, then widens and settles.
struct Pose {float x=0,y=0,w=1,h=1;};
inline Pose Panel(float fraction,float left,float compactWidth,float compactHeight,float width,float height){
    float v=Clamp(fraction,-.09f,1.085f);
    float x=v<0?v*.6f:v<=1?v*(.83f+.17f*v):1+(v-1)*.40f;
    return {left*(1-x),0,compactWidth+(width-compactWidth)*x,compactHeight+(height-compactHeight)*v};
}
// Mix physical expansion with the actual incoming ink. Even on a reversal, there
// is never an interval in which the old face has faded before the new one starts.
inline float CompactInk(float expansion,float incoming){
    const float t=.40f*Clamp(expansion,0.f,1.f)+.60f*Clamp(incoming,0.f,1.f);
    return 1.f-t*t*(3.f-2.f*t);
}
// Activity changes take place in a fixed slot; only this face briefly breathes.
struct Accent {
    double phase=1;
    float startX=1,startY=1,x=1,y=1;
    void Kick(bool enabled){startX=x;startY=y;phase=enabled?0:1;if(!enabled)x=y=1;}
    bool Step(double dt){
        phase=std::min(1.,phase+dt/.36);
        const double t=phase,u=std::min(1.,t/.19);
        const double pre=u*u*(3.-2.*u);
        const double ring=t<.19?0:std::exp(-5.6*(t-.19))*std::sin(13.5*(t-.19));
        x=float(1.+(startX-1.)*(1-pre)-.046*pre*std::exp(-8.*std::max(0.,t-.19))+.163*ring);
        y=float(1.+(startY-1.)*(1-pre)+.045*pre*std::exp(-8.*std::max(0.,t-.19))-.15*ring);
        if(t>=1)x=y=1;
        return t<1;
    }
};
}
