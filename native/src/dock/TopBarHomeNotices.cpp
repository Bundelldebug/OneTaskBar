#include "dock/TopBar.h"
#include "dock/CompanionHomeContent.h"
#include "gfx/FrameClock.h"
#include "ui/Style.h"
#include <algorithm>

namespace otb {
namespace {
std::wstring DetailKey(UINT32 id) {return L"#detail:"+std::to_wstring(id);}
}
void TopBar::UpdateHomeNotices(const std::vector<NotificationFeed::Item>& items) {
    using Item=NotificationFeed::Item;
    static const std::vector<Item> none;
    const auto& visible=style::companionBar?items:none;
    const auto equal=[](const Item& a,const Item& b){
        return a.id==b.id&&a.created==b.created&&a.app==b.app&&a.appId==b.appId&&a.title==b.title&&a.body==b.body&&
               a.logo.Get()==b.logo.Get()&&a.picture.Get()==b.picture.Get()&&a.artwork.Get()==b.artwork.Get();
    };
    if(std::equal(homeNotices.begin(),homeNotices.end(),visible.begin(),visible.end(),equal))return;
    homeNoticeArt.Clear();
    homeNotices=visible;
    homeNoticeCount=homeNotices.size();
    homeNoticeGroups=notice_card::Groups(homeNotices);
    std::erase_if(homeNoticeOpen,[&](const auto& key){
        return std::none_of(homeNoticeGroups.begin(),homeNoticeGroups.end(),[&](const auto& group){return group.key==key&&group.items.size()>1;});
    });
    std::erase_if(homeNoticeFull,[&](UINT32 id){
        return std::none_of(visible.begin(),visible.end(),[&](const auto& item){return item.id==id;});
    });
    if(homeNoticeGroups.size()>companion_home::kNoticeLimit)homeNoticeGroups.resize(companion_home::kNoticeLimit);
    homeNoticeLayoutWidth=-1;
    if(!concealed&&HomeInMotion())DrawReferenceHome();
}

void TopBar::CountHomeRows(const float& left, const float& right, float& y, auto& entry, auto& group) {
    const auto count=group.items.size();
    const int first=group.items.front();
    const auto& item=homeNotices[first];
    if(count>1 && homeNoticeOpen.contains(group.key)){
        const float start=y+4;
        const auto header=homeNoticeRows.size();
        HomeNoticeRow row;
        row.kind=HomeNoticeRow::Group;
        row.item=std::size_t(first);
        row.count=count;
        row.action=group.key;
        homeNoticeRows.push_back(std::move(row));
        y=start+36;
        for(int i:group.items)entry(i,true);
        homeNoticeRows[header].box={left,start,right,y};
        y+=7;
    }else if(count==1 && homeNoticeFull.contains(item.id)){
        y+=4;
        entry(first,false);
        y+=7;
    }else{
        HomeNoticeRow row;
        row.item=std::size_t(first);
        row.count=count;
        row.card=notice_card::Capsule(item,count,left,right,y,bool(count>1?item.logo:item.Face())||!item.appId.empty());
        row.box=row.card.box;
        if(count>1)row.action=group.key;
        else if(row.card.disclosure)row.action=DetailKey(item.id);
        for(int i:group.items)row.targets.push_back(homeNotices[i].id);
        y+=row.card.rowHeight;
        homeNoticeRows.push_back(std::move(row));
    }
}

void TopBar::MeasureHomeNotices(float width) {
    if(homeNoticeLayoutWidth==width)return;
    homeNoticeLayoutWidth=width;
    homeNoticeRows.clear();
    const auto bounds=companion_home::Layout(width,false,false).Area(companion_home::Id::Notices);
    const float left=bounds.left,right=bounds.right;
    float y=0;
    const auto entry=[&](int i,bool inside){
        const auto& item=homeNotices[i];
        HomeNoticeRow row;
        row.kind=HomeNoticeRow::Entry;
        row.item=std::size_t(i);
        row.count=inside?0:1;
        row.full=homeNoticeFull.contains(item.id);
        row.targets={item.id};
        row.entry=notice_card::Entry(item,{left,y,right,0},bool(item.Face())||!item.appId.empty(),inside,row.full,
            row.full?notice_card::ArtworkHeight(item,right-left-26):0);
        row.box=row.entry.box;
        if(row.entry.disclosure)row.action=DetailKey(item.id);
        homeNoticeRows.push_back(std::move(row));
        y+=homeNoticeRows.back().entry.height;
    };
    for(const auto& group:homeNoticeGroups){
        CountHomeRows(left, right, y, entry, group);
    }
    homeNoticeContentHeight=std::max(24.f,y);
}

bool TopBar::DrawHomeNoticeRow(ID2D1DeviceContext*& context, D2D1_RECT_F& area, const float& viewBottom,
    const float& viewTop, const D2D1_MATRIX_3X2_F& base, auto& spot, auto& row) {
    if(row.box.top+area.top>viewBottom || row.box.bottom+area.top<viewTop || row.box.top+area.top>=area.bottom)return true;
    const auto& item=homeNotices[row.item];
    if(row.kind==HomeNoticeRow::Group) {
        notice_card::PaintCard(context,row.box,28,notice_card::CardFace());
        const D2D1_RECT_F header{row.box.left+13,row.box.top+8,row.box.right-38,row.box.top+36};
        notice_card::DrawGroupHeading(context,item,row.count,header);
        spot(header,row.action,nullptr);
        return true;
    }
    const auto& swipe=homeNoticeSwipe;
    const bool moving=(swipe.drag||swipe.settle)&&row.targets==swipe.targets;
    if(moving) {
        context->SetTransform(D2D1::Matrix3x2F::Translation(swipe.offset,0)*base);
        auto motion=D2D1::LayerParameters1();
        motion.opacity=std::max(.18f,1-std::abs(swipe.offset)*.7f/std::max(1.f,swipe.width));
        if(swipe.settle&&swipe.remove)motion.opacity*=float(std::max(0.0,1-swipe.age/.17));
        context->PushLayer(motion,nullptr);
    }
    if(row.kind==HomeNoticeRow::Entry) {
        if(row.count)notice_card::PaintCard(context,row.box,28,notice_card::CardFace());
        notice_card::DrawEntry(context,item,row.entry,row.count==0,homeNoticeArt.Logo(context,item,true,glance->Scale()),
            row.full?homeNoticeArt.Bitmap(context,item.artwork):nullptr);
        if(row.entry.disclosure)notice_card::Disclosure(context,row.entry.more,row.full);
    }else{
        notice_card::Draw(context,item,row.count,row.card,homeNoticeArt.Logo(context,item,row.count==1,glance->Scale()));
        if(row.card.disclosure)notice_card::Disclosure(context,row.card.more,false);
    }
    if(moving){context->PopLayer();context->SetTransform(base);}
    if(!moving) {
        if(!row.action.empty() && row.count<=1)
            spot(row.kind==HomeNoticeRow::Entry?row.entry.more:row.card.more,row.action,&row.targets);
        spot(row.box,row.count>1?row.action:L"",&row.targets);
    }
    return false;
}

void TopBar::DrawHomeNotices(ID2D1DeviceContext* c,D2D1_RECT_F area,float opacity) {
    const float viewTop=referenceScroll,viewBottom=viewTop+referenceHeight;
    if(area.bottom<=area.top||opacity<=0)return;
    c->PushAxisAlignedClip(area,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    auto layer=D2D1::LayerParameters1(area);
    layer.opacity=opacity;
    if(opacity<.999f)c->PushLayer(layer,nullptr);
    D2D1_MATRIX_3X2_F saved{};
    c->GetTransform(&saved);
    const auto base=D2D1::Matrix3x2F::Translation(0,area.top)*saved;
    c->SetTransform(base);
    const auto spot=[&](D2D1_RECT_F box,const std::wstring& action,const std::vector<UINT32>* targets){
        if(opacity<=.97f)return;
        box.top=std::max(box.top+area.top,viewTop);
        box.bottom=std::min({box.bottom+area.top,area.bottom,viewBottom});
        if(box.bottom>box.top)homeNoticeSpots.push_back({box,action,targets});
    };
    for(const auto& row:homeNoticeRows) {
        if (DrawHomeNoticeRow(c, area, viewBottom, viewTop, base, spot, row)) continue;
    }
    c->SetTransform(saved);
    if(opacity<.999f)c->PopLayer();
    c->PopAxisAlignedClip();
}
void TopBar::ToggleHomeNotice(const std::wstring& action) {
    if(action.starts_with(L"#detail:")) {
        const UINT32 id=wcstoul(action.c_str()+8,nullptr,10);
        if(!homeNoticeFull.erase(id))homeNoticeFull.insert(id);
    } else if(!homeNoticeOpen.erase(action))homeNoticeOpen.insert(action);
    homeNoticeLayoutWidth=-1;
    DrawReferenceHome();
}
void TopBar::ResetHomeNoticeSwipe() {
    FrameClock::Instance().Stop(&homeNoticeSwipe);
    homeNoticeSwipe={};
}
void TopBar::SettleHomeNotice(bool remove) {
    auto& swipe=homeNoticeSwipe;
    if(!style::Animations()) {
        auto ids=swipe.targets;
        ResetHomeNoticeSwipe();
        if(remove&&dismissHomeNotices)dismissHomeNotices(ids);
        DrawReferenceHome();
        return;
    }
    swipe.drag=false;
    swipe.settle=true;
    swipe.remove=remove;
    swipe.start=swipe.offset;
    swipe.age=0;
    FrameClock::Instance().Run(&swipe,[this](double dt){
        auto& s=homeNoticeSwipe;
        s.age += companion_motion::UpperDelta(dt, style::Pace());
        const auto t=std::min(1.0,s.age/(s.remove?.19:.23));
        const float end=s.remove?(s.start<0?-1.f:1.f)*std::max(100.f,s.width+28):0.f;
        s.offset=s.start+(end-s.start)*float(SpringPosition(t,1));
        if(t>=1) {
            const auto ids=s.targets;
            const bool remove=s.remove;
            s={};
            if(remove&&dismissHomeNotices)dismissHomeNotices(ids);
        }
        if(!concealed&&HomeInMotion())DrawReferenceHome();
        return t<1;
    });
}
} // namespace otb
