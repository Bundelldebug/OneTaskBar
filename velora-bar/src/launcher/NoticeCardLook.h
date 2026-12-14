#pragma once
#include "system/NotificationFeed.h"
#include "core/Com.h"
#include <d2d1_1.h>
#include <map>
#include <vector>

namespace otb::notice_card {
struct Group { std::wstring key; std::vector<int> items; };
std::wstring AppKey(const NotificationFeed::Item&);
std::vector<Group> Groups(const std::vector<NotificationFeed::Item>&);
D2D1_COLOR_F CardFace();
D2D1_COLOR_F CardInk();
D2D1_COLOR_F CardMuted();
void PaintCard(ID2D1DeviceContext*,const D2D1_RECT_F&,float,D2D1_COLOR_F);
std::wstring Time(INT64,bool twelveHour=false);
struct Capsule {
    Capsule() = default;
    Capsule(const NotificationFeed::Item&,std::size_t count,float left,float right,float top,bool icon,bool full=false);
    D2D1_RECT_F box{},more{};
    std::wstring time;
    float textLeft=0,textRight=0,rightColumn=0,timeWidth=0,titleHeight=0,bodyHeight=0,content=0,height=0,rowHeight=0,radius=0;
    int layers=0;
    bool grouped=false,disclosure=false;
};
void Draw(ID2D1DeviceContext*,const NotificationFeed::Item&,std::size_t count,const Capsule&,ID2D1Bitmap* logo);
void Disclosure(ID2D1DeviceContext*,const D2D1_RECT_F&,bool expanded);
struct Entry {
    Entry() = default;
    Entry(const NotificationFeed::Item&,D2D1_RECT_F row,bool icon,bool grouped,bool full,float artworkHeight);
    D2D1_RECT_F box{},more{},image{};
    float height=0,left=0,right=0,top=0,timeHeight=0,titleHeight=0,bodyHeight=0;
    bool disclosure=false;
};
float ArtworkHeight(const NotificationFeed::Item&,float width);
void DrawEntry(ID2D1DeviceContext*,const NotificationFeed::Item&,const Entry&,bool grouped,ID2D1Bitmap*,ID2D1Bitmap*);
void DrawGroupHeading(ID2D1DeviceContext*,const NotificationFeed::Item&,std::size_t,const D2D1_RECT_F&);
bool SwipeCommits(float distance,float velocity,float width);
class Assets {
public:
    ID2D1Bitmap* Logo(ID2D1DeviceContext*,const NotificationFeed::Item&,bool own,float scale);
    ID2D1Bitmap* Bitmap(ID2D1DeviceContext*,const Com<IWICBitmapSource>&);
    void Clear(){bitmaps.clear();context=nullptr;}
private:
    ID2D1DeviceContext* context=nullptr;
    std::map<IWICBitmapSource*,Com<ID2D1Bitmap1>> bitmaps;
};
}
