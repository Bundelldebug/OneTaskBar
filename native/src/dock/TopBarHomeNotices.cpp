#include "dock/TopBar.h"
#include "dock/CompanionHomeContent.h"
#include "ui/Glyphs.h"
#include "ui/Style.h"
#include <algorithm>

namespace otb {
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
    if(homeNoticeGroups.size()>companion_home::kNoticeLimit)homeNoticeGroups.resize(companion_home::kNoticeLimit);
    homeNoticeLayoutWidth=-1;
    if(!concealed&&HomeInMotion())DrawReferenceHome();
}

void TopBar::MeasureHomeNotices(float width) {
    if(homeNoticeLayoutWidth==width)return;
    homeNoticeLayoutWidth=width;
    homeNoticeRows.clear();
    const float pad=width<220?9.f:18.f;
    float y=0;
    const auto add=[&](std::size_t index,std::size_t count,const std::wstring& action,bool whole){
        const auto& item=homeNotices[index];
        const bool icon=bool(count>1?item.logo:item.Face())||!item.appId.empty();
        notice_card::Capsule card(item,count,pad,width-pad,y,icon,whole);
        homeNoticeRows.push_back({index,count,count>1||card.disclosure||whole?action:L"",whole,std::move(card)});
        y+=homeNoticeRows.back().card.rowHeight;
    };
    for(const auto& group:homeNoticeGroups){
        const auto count=group.items.size();
        const bool open=homeNoticeOpen==group.key;
        if(count>1&&open){
            // Keep the group header as the same actionable stack, and show the current
            // items underneath it without launching an app or a second window.
            add(std::size_t(group.items[0]),count,group.key,false);
            for(int i:group.items)add(std::size_t(i),1,L"",false);
        } else add(std::size_t(group.items[0]),count,group.key,open&&count==1);
    }
    homeNoticeContentHeight=std::max(24.f,y);
}

void TopBar::DrawHomeNotices(ID2D1DeviceContext* context,D2D1_RECT_F area,float opacity) {
    const float viewTop=referenceScroll,viewBottom=viewTop+referenceHeight;
    if(area.bottom<=area.top||opacity<=0)return;
    context->PushAxisAlignedClip(area,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    auto layer=D2D1::LayerParameters1(area);layer.opacity=opacity;
    if(opacity<.999f)context->PushLayer(layer,nullptr);
    D2D1_MATRIX_3X2_F saved;
    context->GetTransform(&saved);
    context->SetTransform(D2D1::Matrix3x2F::Translation(0,area.top)*saved);
    for(const auto& row:homeNoticeRows) {
        const auto& card=row.card;
        const float top=area.top+card.box.top;
        if(top>viewBottom||top+card.rowHeight<viewTop||top>=area.bottom)continue;
        const auto& item=homeNotices[row.item];
        notice_card::Draw(context,item,row.count,card,homeNoticeArt.Logo(context,item,row.count==1,glance->Scale()));
        if(card.disclosure&&!row.action.empty())notice_card::Disclosure(context,card.more,row.full);
        if(!row.action.empty()&&opacity>.97f){
            auto spot=card.box;
            if(row.count==1)spot=card.more;
            spot.top=std::max(spot.top+area.top,viewTop);
            spot.bottom=std::min({spot.bottom+area.top,area.bottom,viewBottom});
            if(spot.bottom>spot.top)homeNoticeSpots.emplace_back(spot,row.action);
        }
    }
    context->SetTransform(saved);
    if(opacity<.999f)context->PopLayer();
    context->PopAxisAlignedClip();
}
} // namespace otb
