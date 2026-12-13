#include "dock/CompanionHomeContent.h"
#include <cstdio>
#include <set>
using namespace otb::companion_home;
static int CheckScaleAndRoutes(int& checked) {
    // Physical laptop scales must leave the full measured header and a reachable last row.
    for(float scale:{1.f,1.25f,1.5f,1.75f,2.f,2.5f}){
        Layout l(396,true,true,1,true);
        const float available=std::max(100.f,(1080-90-8*scale)/scale-10);
        const float view=std::min(l.height,available),overflow=l.height-view;
        if(otb::quick_look::HeaderStart(12,64,38,18)<8 || l.Area(Id::Stash).bottom-overflow>view ||
           l.Area(Id::Close).top*scale<8*scale)return 13;
    }
    std::set<std::wstring> names;
    for(auto id:{Id::Wifi,Id::Bluetooth,Id::Display,Id::Sound}){
        if(!Page(id)||!SystemPage(Page(id)))return 3;
        names.insert(SystemPage(Page(id)));
    }
    if(names.size()!=4||SystemPage(L"unknown")||Page(Id::Quick))return 4;
    for(int n=0;n<5;++n){float last=-1;
        for(int i=0;i<=100;++i){auto a=Reveal(i/100.f,n);if(a<last||a<0||a>1)return 5;last=a;}
        if(Reveal(0,n)!=0||Reveal(1,n)!=1)return 6;
    }
    if(Reveal(.42f,1)<=Reveal(.42f,4))return 7;
    std::printf("PASS %d located controls across 48 responsive states; four real routes, volume/brightness clamping, stagger and reduced-motion endpoints\n",checked);
}

int main(){
    int checked=0;
    for(float w:{124.f,183.f,240.f,304.f,305.f,396.f})
    for(bool media:{false,true})for(bool stash:{false,true})for(bool brightness:{false,true}){
        Layout l(w,media,stash,-1,brightness);
        if(l.Area(Id::Bluetooth).bottom>l.Area(Id::Level).top || l.Area(Id::Level).bottom>l.actions || l.Area(Id::Notices).top<l.actions)return 13;
        for(auto gone:{Id::Display,Id::Quick,Id::Focus,Id::Timer,Id::Sound})if(l.Area(gone).right)return 14;
        if(w>=248 && l.Area(Id::Wifi).right+otb::quick_look::kGap!=l.Area(Id::Bluetooth).left)return 9;
        if(w<248 && l.Area(Id::Wifi).bottom+otb::quick_look::kGap!=l.Area(Id::Bluetooth).top)return 10;
        for(Id id:{Id::Close,Id::Wifi,Id::Bluetooth,Id::Mute,Id::Level,Id::Stash,Id::Brightness,Id::Theme}){
            if(!stash&&id==Id::Stash)continue;
            if(!brightness&&(id==Id::Brightness||id==Id::Theme))continue;
            const Box b=l.Area(id);
            if(!(b.left>=0&&b.top>=0&&b.right<=w&&b.bottom<=l.height&&b.right>b.left&&
                l.Hit(Mid(b.left,b.right),Mid(b.top,b.bottom))==id))return 1;
            ++checked;
        }
        if(l.SliderBox().bottom-l.SliderBox().top!=l.Row() || (w>=310 && l.Row()!=60))return 16;
        if(l.Hit(l.pad,l.noticeTop+3)==Id::Notices)return 17; // native inline inbox handles its own rows
        auto circle=l.Area(Id::Mute);
        if(circle.right-circle.left!=circle.bottom-circle.top||l.SliderBox().right+otb::quick_look::kGap!=circle.left)return 20;
        if(brightness){
            if(l.Area(Id::Theme).left!=circle.left||l.Area(Id::Brightness).right+otb::quick_look::kGap!=circle.left)return 21;
            if(l.Area(Id::Brightness).bottom+otb::quick_look::kGap!=l.Area(Id::Level).top)return 18;
            const auto k=Id::Brightness;
            if(l.Area(Id::Bluetooth).bottom>l.Area(k).top || l.Area(k).bottom>l.actions ||
               l.LevelAt(l.RailStart(k)-5,k)!=0 || l.LevelAt(l.RailEnd(k)+5,k)!=100 ||
               l.LevelAt(Mid(l.RailStart(k),l.RailEnd(k)),k)!=50)return 11;
        }else if(l.Area(Id::Brightness).right!=0)return 12;
        if(l.LevelAt(l.RailStart()-50)!=0||l.LevelAt(l.RailEnd()+50)!=100||
           l.LevelAt(Mid(l.RailStart(),l.RailEnd()))!=50 ||l.Hit(-2,50)!=Id::None)return 2;
    }
    return CheckScaleAndRoutes(checked);
}
