#pragma once
#include <algorithm>
#include <string>
#include <vector>

namespace otb::companion {
struct SourceOrder {
    using Keys=std::vector<std::wstring>;
    Keys recent,manual,shown;
    std::wstring playing;
    static bool Contains(const Keys& k,const std::wstring& s){return std::find(k.begin(),k.end(),s)!=k.end();}
    static void Front(Keys& order,const std::wstring& id){
        std::erase(order,id);
        order.insert(order.begin(),id);
    }
    void Observe(const Keys& input,const std::wstring& playingIdentity) {
        if(input.empty()){recent.clear();manual.clear();shown.clear();playing.clear();return;}
        if((!playingIdentity.empty()&&playingIdentity!=playing) || (!manual.empty()&&!Contains(input,manual.front())))manual.clear();
        playing=playingIdentity;
        auto gone=[&](const auto& id){return !Contains(input,id);};
        std::erase_if(recent,gone);std::erase_if(manual,gone);
        for(auto it=input.rbegin();it!=input.rend();++it)if(!Contains(recent,*it))recent.insert(recent.begin(),*it);
        shown=manual.empty()?recent:manual;
        for(const auto& id:recent)if(!Contains(shown,id))shown.push_back(id);
        if(manual.empty()){
            if(!playing.empty()&&Contains(input,L"@media"))Front(shown,L"@media");
            else if(shown.front()==L"@media"&&shown.size()>1){
                const auto active=shown[1];
                Front(shown,active);
            }
        }
    }
    bool Swap(const std::wstring& a,const std::wstring& b){
        auto i=std::find(shown.begin(),shown.end(),a),j=std::find(shown.begin(),shown.end(),b);
        if(i==shown.end()||j==shown.end()||i==j)return false;
        std::iter_swap(i,j);manual=shown;return true;
    }
};
}
