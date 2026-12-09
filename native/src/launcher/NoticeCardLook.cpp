#include "launcher/NoticeCardLook.h"
#include "ui/Draw.h"
#include "ui/Loc.h"
#include "ui/Glyphs.h"
#include "ui/Material.h"
#include "ui/FluidLook.h"
#include "ui/Style.h"
#include "custom/Look.h"
#include "shell/Icons.h"
#include <algorithm>
#include <cwctype>

namespace otb::notice_card {
using draw::Label;
using draw::TextHeight;
using draw::TextWidth;

D2D1_COLOR_F Argb(int a, int r, int g, int b) { return D2D1::ColorF(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }
// NotificationStyle (light): the card, its ink and muted ink.
// NotificationStyle: pale cards with dark words, or #C92A3331 with light ones in the dark mode.
D2D1_COLOR_F CardFace() { return style::Fluid() ? fluid_look::Pill() : style::Dark() ? Argb(0xC9, 0x2A, 0x33, 0x31) : Argb(0xBD, 0xF7, 0xFF, 0xF9); }
D2D1_COLOR_F CardInk() { return style::Fluid() ? fluid_look::Ink() : style::Dark() ? Argb(0xFF, 0xF5, 0xF7, 0xFA) : Argb(0xFF, 0x14, 0x20, 0x1C); }
// in the dark look the cards are the panels' own card face (QuickPanel's film and rim, its outline when
// that is on) instead of C#'s green-grey #2A3331, so the notification centre matches the other panels.
void PaintCard(ID2D1DeviceContext* context, const D2D1_RECT_F& card, float radius, D2D1_COLOR_F face) {
    if (!style::Fluid() && style::Dark()) {
        material::Film(context, card, radius);
        material::Rim(context, card, radius);
        if (custom::look.panelOutline) {
            Com<ID2D1SolidColorBrush> line;
            context->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0x42 / 255.f), line.Put());
            if (line) context->DrawRoundedRectangle(D2D1::RoundedRect(card, radius - .5f, radius - .5f), line.Get(), 1);
        }
        return;
    }
    Com<ID2D1SolidColorBrush> brush;
    context->CreateSolidColorBrush(face, brush.Put());
    if (brush) context->FillRoundedRectangle(D2D1::RoundedRect(card, radius, radius), brush.Get());
}

D2D1_COLOR_F CardMuted() { return style::Fluid() ? fluid_look::Faded() : style::Dark() ? Argb(0xFF, 0xCD, 0xD4, 0xDE) : Argb(0xFF, 0x3D, 0x4B, 0x45); }

std::wstring Time(INT64 created, bool twelveHour) {
    FILETIME utc{DWORD(created & 0xFFFFFFFF), DWORD(created >> 32)}, local{};
    SYSTEMTIME at{};
    if(created<=0||!FileTimeToLocalFileTime(&utc,&local)||!FileTimeToSystemTime(&local,&at))return L"";
    wchar_t text[16];
    if (twelveHour) swprintf(text, 16, L"%d:%02d", at.wHour % 12 == 0 ? 12 : at.wHour % 12, at.wMinute);
    else swprintf(text, 16, L"%d:%02d", at.wHour, at.wMinute);
    return text;
}

std::wstring TrimLower(std::wstring text) {
    while (!text.empty() && iswspace(text.front())) text.erase(text.begin());
    while (!text.empty() && iswspace(text.back())) text.pop_back();
    for (auto& c : text) c = wchar_t(towlower(c));
    return text;
}

std::wstring AppKey(const NotificationFeed::Item& item) {
    // NotificationStack.AppKey: normalized app id (case-insensitive, trimmed), else app name, else item id.
    std::wstring id = TrimLower(item.appId);
    if (!id.empty()) return L"id:" + id;
    std::wstring app = TrimLower(item.app);
    if (!app.empty()) return L"name:" + app;
    return L"unknown:" + std::to_wstring(item.id);
}

std::vector<Group> Groups(const std::vector<NotificationFeed::Item>& items) {
    // NotificationStack.Group: by normalized app key, each group newest first, groups ordered by newest item.
    std::vector<Group> groups;
    std::map<std::wstring, size_t> index;
    for (size_t i = 0; i < items.size(); ++i) {
        std::wstring key = AppKey(items[i]);
        auto found = index.find(key);
        if (found == index.end()) {
            index[key] = groups.size();
            groups.push_back(Group{key, {}});
            found = index.find(key);
        }
        groups[found->second].items.push_back(int(i));
    }
    for (auto& group : groups) {
        std::sort(group.items.begin(), group.items.end(), [&](int a, int b) {
            const auto& ia = items[size_t(a)];
            const auto& ib = items[size_t(b)];
            return ia.created != ib.created ? ia.created > ib.created : ia.id > ib.id;
        });
    }
    std::sort(groups.begin(), groups.end(), [&](const Group& a, const Group& b) {
        const auto& ia = items[size_t(a.items.front())];
        const auto& ib = items[size_t(b.items.front())];
        return ia.created != ib.created ? ia.created > ib.created : a.key < b.key;
    });
    return groups;
}

Capsule::Capsule(const NotificationFeed::Item& item,std::size_t count,float left,float right,float top,bool icon,bool full)
    :grouped(count>1) {
    rightColumn=grouped?28.f:12.f;
    textLeft=left+16+(icon?53.f:0.f);
    textRight=right-(grouped?17:39)-rightColumn;
    const float room=std::max(1.f,textRight-textLeft);
    time=Time(item.created);
    timeWidth=TextWidth(time,10,DWRITE_FONT_WEIGHT_NORMAL)+1;
    titleHeight=TextHeight(L"\uAC00",14,DWRITE_FONT_WEIGHT_SEMI_BOLD,300,60);
    const float naturalBody=item.body.empty()?0.f:TextHeight(item.body,12,DWRITE_FONT_WEIGHT_NORMAL,room,2000);
    bodyHeight=std::min(full?176.f:38.f,naturalBody);
    content=titleHeight+(item.body.empty()?0.f:3+bodyHeight);
    height=std::max(80.f,content+34);
    layers=count>1?int(std::min<std::size_t>(2,count-1)):0;
    rowHeight=4+height+layers*5+7;
    box={left,top+4,right,top+4+height};
    radius=std::min(style::Fluid()?40.f:64.f,height/2);
    const float mid=(box.top+box.bottom)/2;
    more={right-33,mid-13.5f,right-6,mid+13.5f};
    disclosure=!grouped&&(full||TextWidth(item.title,14,DWRITE_FONT_WEIGHT_SEMI_BOLD)>room-timeWidth-8||naturalBody>38||item.artwork);
}

void Draw(ID2D1DeviceContext* context,const NotificationFeed::Item& item,std::size_t count,const Capsule& g,ID2D1Bitmap* logo) {
    const auto card=g.box;
    for(int layer=1;layer<=g.layers;++layer) {
        const float inset=14.f*layer, offset=5.f*layer;
        const D2D1_RECT_F rear{card.left+inset,card.top+offset,card.right-inset,card.bottom+offset};
        const D2D1_RECT_F exposed{rear.left,rear.bottom-5,rear.right,rear.bottom};
        auto face=CardFace();
        face.a*=layer==1?.55f:.36f;
        context->PushAxisAlignedClip(exposed,D2D1_ANTIALIAS_MODE_ALIASED);
        PaintCard(context,rear,g.radius,face);
        context->PopAxisAlignedClip();
    }
    PaintCard(context,card,g.radius,CardFace());
    const float mid=(card.top+card.bottom)/2, y=mid-g.content/2;
    if(logo)context->DrawBitmap(logo,D2D1::RectF(card.left+16,mid-21,card.left+58,mid+21),1,D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    const float l=g.textLeft,r=g.textRight,t=g.titleHeight,tw=g.timeWidth;
    Label(context,g.time,10,DWRITE_FONT_WEIGHT_NORMAL,Align::Trailing,{r-tw,y+1,r,y+1+t},CardMuted(),false,true);
    Label(context,item.title.empty()?item.app:item.title,14,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Leading,{l,y,r-tw-8,y+t},CardInk(),false,true);
    if(!item.body.empty())
        Label(context,item.body,12,DWRITE_FONT_WEIGHT_NORMAL,Align::Leading,{l,y+t+3,r,y+t+3+g.bodyHeight},CardInk(),true,true);
    if(g.grouped)
        Label(context,std::to_wstring(count),18,DWRITE_FONT_WEIGHT_NORMAL,Align::Trailing,
              {card.right-17-g.rightColumn-5,card.top,card.right-17,card.bottom},CardMuted(),false);
}
void Disclosure(ID2D1DeviceContext* c,const D2D1_RECT_F& box,bool expanded) {
    const D2D1_POINT_2F at{(box.left+box.right)/2,(box.top+box.bottom)/2};
    D2D1_MATRIX_3X2_F before;
    c->GetTransform(&before);
    c->SetTransform(D2D1::Matrix3x2F::Rotation(expanded?-90.f:90.f,at)*before);
    glyphs::Draw(c,"chevron",CardMuted(),at,13);
    c->SetTransform(before);
}
ID2D1Bitmap* Assets::Bitmap(ID2D1DeviceContext* target,const Com<IWICBitmapSource>& image) {
    if(!image)return nullptr;
    if(context!=target){bitmaps.clear();context=target;}
    const auto found=bitmaps.find(image.Get());
    if(found!=bitmaps.end())return found->second.Get();
    Com<ID2D1Bitmap1> bitmap;
    if(FAILED(target->CreateBitmapFromWicBitmap(image.Get(),nullptr,bitmap.Put())))return nullptr;
    return bitmaps.emplace(image.Get(),std::move(bitmap)).first->second.Get();
}
ID2D1Bitmap* Assets::Logo(ID2D1DeviceContext* target,const NotificationFeed::Item& item,bool own,float scale) {
    const auto& image=own?item.Face():item.logo;
    if(!image)return item.appId.empty()?nullptr:Icons::Get(target,L"shell:AppsFolder\\"+item.appId,int(42*scale+.5f));
    return Bitmap(target,image);
}

float ArtworkHeight(const NotificationFeed::Item& item,float w) {
    UINT x=0,y=0;
    if(!item.artwork || FAILED(item.artwork->GetSize(&x,&y)) || !x || !y || w<=0)return 0.f;
    return std::clamp(w*float(y)/float(x),40.f,220.f);
}
Entry::Entry(const NotificationFeed::Item& item,D2D1_RECT_F row,bool icon,bool grouped,bool full,float artworkHeight) {
    left=row.left+13+(icon?40.f:0.f);
    right=row.right-38;
    const float w=std::max(1.f,right-left);
    timeHeight=TextHeight(L"\uAC00",10,DWRITE_FONT_WEIGHT_NORMAL,300,40);
    const float title=TextHeight(item.title,14,DWRITE_FONT_WEIGHT_SEMI_BOLD,w,2000);
    const float body=item.body.empty()?0:TextHeight(item.body,12,DWRITE_FONT_WEIGHT_NORMAL,w,2000);
    titleHeight=full?title:std::min(44.f,title);
    bodyHeight=full?body:std::min(90.f,body);
    top=row.top+(grouped?8.f:13.f);
    height=(top-row.top)+timeHeight+7+titleHeight+4+bodyHeight+31+(full&&artworkHeight>0?artworkHeight+8:0);
    box={row.left,row.top,row.right,row.top+height};
    more={row.right-34,box.bottom-32,row.right-7,box.bottom-5};
    disclosure=full||title>44||body>90||bool(item.artwork);
    const float pictureTop=top+timeHeight+7+titleHeight+4+bodyHeight+8;
    if(full&&artworkHeight>0)image={row.left+13,pictureTop,row.right-13,pictureTop+artworkHeight};
}
void DrawEntry(ID2D1DeviceContext* c,const NotificationFeed::Item& item,const Entry& entry,bool grouped,ID2D1Bitmap* logo,ID2D1Bitmap* art) {
    float y=entry.top;
    if(logo)c->DrawBitmap(logo,D2D1::RectF(entry.box.left+13,y+3,entry.box.left+45,y+35),1,D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    std::wstring when=Time(item.created);
    if(!grouped)when=item.app+L"  \u00B7  "+when;
    Label(c,when,10,DWRITE_FONT_WEIGHT_NORMAL,Align::Leading,{entry.left,y,entry.right,y+entry.timeHeight},CardMuted(),false,true);
    y+=entry.timeHeight+7;
    Label(c,item.title,14,DWRITE_FONT_WEIGHT_SEMI_BOLD,Align::Leading,{entry.left,y,entry.right,y+entry.titleHeight},CardInk(),true,true);
    y+=entry.titleHeight+4;
    if(!item.body.empty())Label(c,item.body,12,DWRITE_FONT_WEIGHT_NORMAL,Align::Leading,{entry.left,y,entry.right,y+entry.bodyHeight},CardInk(),true,true);
    if(art&&entry.image.bottom>entry.image.top){
        Com<ID2D1RoundedRectangleGeometry> clip;
        Com<ID2D1Factory> factory;
        c->GetFactory(factory.Put());
        if(factory)factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(entry.image,14,14),clip.Put());
        if(clip)c->PushLayer(D2D1::LayerParameters1(entry.image,clip.Get()),nullptr);
        c->DrawBitmap(art,entry.image,1,D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        if(clip)c->PopLayer();
    }
}
void DrawGroupHeading(ID2D1DeviceContext* c,const NotificationFeed::Item& item,std::size_t count,const D2D1_RECT_F& box) {
    const auto heading=item.app+L"  \u00B7  "+std::to_wstring(count)+(loc::Korean()?L"\uAC1C":L"");
    const float span=std::min(TextWidth(heading,11,DWRITE_FONT_WEIGHT_NORMAL),std::max(0.f,box.right-box.left-20));
    Label(c,heading,11,DWRITE_FONT_WEIGHT_NORMAL,Align::Leading,{box.left,box.top,box.left+span,box.bottom},CardMuted(),false);
    Disclosure(c,{box.left+span+7,box.top,box.left+span+20,box.bottom},true);
}

} // namespace otb::notice_card
