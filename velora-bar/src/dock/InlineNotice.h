#pragma once
#include "system/NotificationFeed.h"
#include "ui/Loc.h"
#include <algorithm>
#include <cwctype>
namespace otb::compact_notice {
// The queue contains identity and app logo only, not a second notification history.
// Only the currently painted island can own a bounded preview or an inline image.
struct Entry {
    std::wstring appId,sender;
    UINT32 id=0;
    Com<IWICBitmapSource> appLogo;
    ULONGLONG until=0;
};
struct Lease {
    static constexpr ULONGLONG life=7000;
    std::vector<Entry> live;
    static std::wstring SafeLabel(const std::wstring& name){
        std::wstring out;int digits=0;
        for(auto ch:name){
            if(iswcntrl(ch)||ch==0x202e||ch==0x202d)continue;
            if((digits=iswdigit(ch)?digits+1:0)>=4)return {};
            if(out.size()<48)out+=ch;
        }
        return out;
    }
    bool Add(const NotificationFeed::Item& n,ULONGLONG now){
        if(std::any_of(live.begin(),live.end(),[&](const auto& e){return e.id==n.id&&e.appId==n.appId;}))return false;
        std::erase_if(live,[&](const auto& e){return e.until<=now;});
        live.insert(live.begin(),{n.appId,SafeLabel(n.app),n.id,n.logo,now+life});
        if(live.size()>3)live.resize(3);
        return true;
    }
    void Retain(const std::vector<NotificationFeed::Item>& items){
        std::erase_if(live,[&](const auto& e){return std::none_of(items.begin(),items.end(),[&](const auto& n){return e.id==n.id&&e.appId==n.appId;});});
    }
    void Expire(ULONGLONG now){std::erase_if(live,[&](const auto& e){return e.until<=now;});}
    std::wstring Caption()const {
        if(live.empty())return {};
        const auto label=loc::T(L"\uC54C\uB9BC");
        const auto& front=live.front();
        const auto count=std::count_if(live.begin(),live.end(),[&](const auto& e){return e.appId==front.appId&&e.sender==front.sender;});
        return (front.sender.empty()?label:front.sender+L" · "+label)+(count>1?L" "+std::to_wstring(count):std::wstring{});
    }
};
}
