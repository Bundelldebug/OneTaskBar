#pragma once
#include <algorithm>
#include <cwctype>
#include <string>
#include <string_view>
namespace otb::compact_notice {
// Process the listener's visible title/body only. Do not look up an app, contact, URL or raw toast payload for more content.
inline bool Sensitive(std::wstring_view a,std::wstring_view b) {
    if(a.size()>2048 || b.size()>8192)return true;
    const auto scan=[](std::wstring_view line){
        std::wstring s(line);
        std::transform(s.begin(),s.end(),s.begin(),[](auto c){return wchar_t(std::towlower(c));});
        for(auto hint:{L"one-time",L"one time",L"verification code",L"security code",L"login code",L"sign-in code",L"passcode",L"password",
                L"otp",L"authentication code",L"authenticator",L"two-factor",L"2fa",L"private notification",L"content hidden",L"contents hidden",L"unlock to",
                L"\uC778\uC99D\uCF54\uB4DC",L"\uC778\uC99D \uCF54\uB4DC",L"\uC778\uC99D\uBC88\uD638",L"\uC778\uC99D \uBC88\uD638",L"\uBE44\uBC00\uBC88\uD638",
                L"\uB0B4\uC6A9 \uC228\uAE40",L"\uB0B4\uC6A9\uC774 \uC228\uACA8",L"\uC7A0\uAE08 \uD574\uC81C",L"\u9A8C\u8BC1\u7801",L"\u9A57\u8B49\u78BC",L"\u8A8D\u8A3C\u30B3\u30FC\u30C9"}){
            if(s.find(hint)!=std::wstring::npos)return true;
        }
        // Bare codes (including 123-456) may be the entire payload in any language.
        const auto digit=[](wchar_t c){return (c>=L'0'&&c<=L'9')||(c>=0xff10&&c<=0xff19)||
            (c>=0x660&&c<=0x669)||(c>=0x6f0&&c<=0x6f9);};
        unsigned digits=0;bool split=false,other=false;
        for(size_t i=0;i<=s.size();++i){
            auto c=i<s.size()?s[i]:wchar_t{};
            if(digit(c)){++digits;continue;}
            if(!split && digits==3 && (c==L' '||c==L'-') && i+1<s.size()&&digit(s[i+1])){split=true;continue;}
            if(digits>=5||(digits==4&&!other&&i==s.size()))return true;
            if(c&&!std::iswspace(c))other=true;
            digits=0;split=false;
        }
        return false;
    };
    return scan(a)||scan(b);
}
inline std::wstring Line(std::wstring_view text,size_t limit) {
    std::wstring out;out.reserve(std::min(text.size(),limit));
    bool space=false;
    for(wchar_t c:text){
        if(std::iswspace(c)||c==0x2028||c==0x2029){space=!out.empty();continue;}
        if(std::iswcntrl(c)||(c>=0x202a&&c<=0x202e)||(c>=0x2066&&c<=0x2069)||c==0x200e||c==0x200f)continue;
        if(out.size()+int(space)>=limit)break;
        if(space){out+=L' ';space=false;}
        out+=c;
    }
    if(!out.empty()&&out.back()>=0xd800&&out.back()<=0xdbff)out.pop_back();
    return out;
}
}
