#pragma once
#include "ui/CompanionFeed.h"
#include "ui/Motion.h"
#include "ui/NowPlayerLayout.h"
#include <optional>

namespace otb::home_stack {
// Source snapshots are matched by stable identity. Reordering the provider list cannot move
// an existing card; genuinely new cards enter at the front, ties in the source's order.
struct Card {
    companion::Row row;
    std::optional<activity::Item> source;
    float body=0;
    bool media=false;
    Tween show,size;
    float fullPoster=0;
};
struct Spot { std::wstring key; int code; D2D1_RECT_F box; };
struct Stack {
    std::vector<Card> cards;
    static float Natural(const Card& c) {
        if(c.media)return now_player::compact;
        if(!c.source)return 70;
        return activity::Live(c.source->kind)?144.f:124.f;
    }
    void Sync(const std::vector<companion::Row>& rows,const std::vector<activity::Item>& sources,bool animate,float poster=0,float scale=1) {
        auto visible=[&](Card& card,bool on) {
            const float to=on?1.f:0.f;
            if(!animate){card.show.value=card.show.from=card.show.to=to;card.show.duration=0;}
            else if(card.show.to!=to)card.show.Start(to,.26,1.);
        };
        for(auto it=rows.rbegin();it!=rows.rend();++it){
            if(it->key==L"@day")continue;
            auto found=std::find_if(cards.begin(),cards.end(),[&](const auto& c){return c.row.key==it->key;});
            if(found==cards.end()){
                found=cards.emplace(cards.begin());
                found->show.from=found->show.value=found->show.to=0;
            }
            found->row=*it;
            found->media=it->key==L"@media";
            found->source.reset();
            if(it->source>=0 && size_t(it->source)<sources.size()){
                const auto& item=sources[it->source];
                // Never copy private notification text or OTP payload into a dashboard card.
                if(activity::Key(item)==it->key && !item.notice && item.kind!=activity::Kind::LoginCode)
                    found->source=item;
            }
            const float target=found->media?now_player::Body(poster)*scale:Natural(*found);
            if(found->media && poster>0)found->fullPoster=poster;
            if(!animate || found->body<=0 || !found->media){
                found->size.value=found->size.from=found->size.to=target;found->size.duration=0;
            }else if(std::abs(found->size.to-target)>.05f)found->size.Start(target,.26,1.);
            found->body=found->size.value;
            visible(*found,true);
        }
        for(auto& card:cards)if(std::none_of(rows.begin(),rows.end(),[&](const auto& row){return row.key==card.row.key;}))visible(card,false);
        Prune();
    }
    void Prune(){std::erase_if(cards,[](const auto& c){return !c.show.Moving()&&c.show.to==0;});}
    void Step(double dt){for(auto& c:cards){if(c.show.Moving())c.show.Step(dt);if(c.size.Moving()){c.size.Step(dt);c.body=c.size.value;}}Prune();}
    bool Moving()const{return std::any_of(cards.begin(),cards.end(),[](const auto& c){return c.show.Moving()||c.size.Moving();});}
    float Space(bool reserve=false)const{
        float total=0;
        for(const auto& c:cards){
            float t=reserve&&c.show.Moving()?std::max(c.show.from,c.show.to):c.show.value;
            const float body=reserve&&c.size.Moving()?std::max(c.size.from,c.size.to):c.body;
            total+=(body+8)*std::clamp(t,0.f,1.f);
        }
        return total;
    }
};
} // namespace otb::home_stack
