#pragma once
#include <windows.h>
#include <string>
namespace otb::ai_select {
inline constexpr wchar_t Family[]=L"SAMSUNGELECTRONICSCO.LTD.SmartSelect_3c1yjt4zspk6g";
inline constexpr wchar_t App[]=L"SAMSUNGELECTRONICSCO.LTD.SmartSelect_3c1yjt4zspk6g!App";
inline bool IsApp(const std::wstring& id){return CompareStringOrdinal(id.c_str(),-1,App,-1,TRUE)==CSTR_EQUAL;}
template<class Retire,class Activate> bool FromQuick(const std::wstring& id,Retire retire,Activate activate){
    if(!IsApp(id))return false;
    retire();
    activate();
    return true;
}
void Start(); // explicit user action only; activates Samsung's own picker, never receives or stores pixels
bool IsSelectorWindow(HWND window);
void RefreshOrder();
void BeforePosition(HWND owned,WINDOWPOS& request);
void Retire(HWND owned);
bool Check(std::string& report);
}
