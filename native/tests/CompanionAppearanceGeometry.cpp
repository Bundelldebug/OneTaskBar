// Headless regression: no HWND, desktop input, providers or settings reads.
#include "dock/CompanionAppearance.h"
#include "ui/CompanionMotion.h"
#include <cstdio>
#include <cmath>

int main() {
    int cases=0;
    for(const float available:{480.f,600.f,768.f,1024.f,1280.f,1920.f,3440.f})
        for(const float clock:{65.f,121.f,186.f})
            for(const float scale:{1.f,1.25f,1.5f,2.f}) {
                const auto l=otb::companion_look::Arrange(available,clock);
                const auto px=[&](float x){return -1920+int(std::lround(x*scale));};
                if(px(l.leftEnd)-px(l.leftBegin)<int(40*scale) || px(l.rightEnd)-px(l.rightBegin)<int(40*scale))
                    return std::printf("FAIL physical drop lane at %.0f DIP\n",available),1;
                for(const float f:{0.f,.18f,.5f,.96f,1.f,1.085f})
                    for(const float chip:{42.f,118.f,l.compact}) {
                        const auto shape=otb::companion_motion::Panel(f,0,chip,34,l.home,255);
                        const float d=std::max(0.f,(shape.w-l.compact)*.5f);
                        if(px(l.leftEnd)>px(l.clockX-d) || px(l.rightBegin)<px(l.quickX+l.quickWidth+d) ||
                           px(l.clockX+l.status-d)>px((available-shape.w)*.5f) ||
                           px(l.quickX+d)<px((available+shape.w)*.5f))
                            return std::printf("FAIL collision: %.0f DIP x%.2f frame %.2f\n",available,scale,f),2;
                        ++cases;
                    }
            }
    for(float w:{183.f,275.f,305.f,396.f})for(bool media:{false,true})for(bool stash:{false,true}){
        otb::companion_look::HomeFace h(w,media,stash);
        for(int i=0;i<3;++i) if(h.HitMedia(h.MediaX(i),h.MediaY())!=(media?i:-1))return 3;
        const float fx=h.stacked?w*.5f:w*.75f,fy=h.controls+(h.stacked?90:30);
        if(h.HitAction(fx,fy)!=1 || h.HitAction(w*.25f,h.controls+30)!=0 ||
           h.HitAction(w*.25f,h.StashY())!=-1 || (stash && h.StashY()+46>h.height))return 4;
    }
    std::puts("PASS 16 narrow and wide home faces use their drawn transport, timer and focus targets");
    std::printf("PASS %d motion, empty drop lane, scale and negative-origin geometry cases\n",cases);
    return 0;
}
