struct SetupSpec {const wchar_t* field;const wchar_t* hint;const wchar_t* key;};
SetupSpec Spec(const std::string& id){
    if(id=="github")return {L"Public repository · owner/repo",L"octocat/Hello-World",nullptr};
    if(id=="coins")return {L"CoinGecko IDs · up to 10",L"bitcoin,ethereum",L"CoinGecko Demo API key"};
    if(id=="linear")return {nullptr,nullptr,L"Linear personal API key (read only)"};
    if(id=="watchlist")return {L"US stock ticker",L"AAPL",L"Finnhub API token"};
    if(id=="plausible")return {L"Plausible site domain",L"example.org",L"Plausible Stats API key"};
    if(id=="youtube")return {L"Public YouTube channel ID",L"UC… (24 characters)",L"Google API key restricted to YouTube Data API v3"};
    if(id=="supabase")return {L"Supabase project reference",L"20-character project reference",L"Scoped access token: Project settings Read"};
    if(id=="stripe"||id=="stripe-chart")return {L"Chart currency (blank = USD)",L"USD",L"Stripe restricted key: Balance / Balance Transactions Read"};
    if(id=="polar")return {L"Organization UUID (optional)",L"",L"Polar organization token: metrics:read"};
    if(id=="paddle")return {L"Environment (blank = production)",L"sandbox",L"Paddle API key: Metrics Read"};
    return {};
}
struct SetupState {std::string id;Config before;bool changed{};};
enum {Field=101,Secret=102,Disconnect=103};
bool Registered(const std::string& id,const std::wstring& value){
    HKEY key{};if(RegCreateKeyExW(HKEY_CURRENT_USER,SettingsKey,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)!=ERROR_SUCCESS)return false;
    auto error=RegSetValueExW(key,Canonical(id).c_str(),0,REG_SZ,reinterpret_cast<const BYTE*>(value.c_str()),DWORD((value.size()+1)*sizeof(wchar_t)));
    RegCloseKey(key);return error==ERROR_SUCCESS;
}
bool Removed(const std::string& id){
    auto r=RegDeleteKeyValueW(HKEY_CURRENT_USER,SettingsKey,Canonical(id).c_str());
    if(r!=ERROR_SUCCESS && r!=ERROR_FILE_NOT_FOUND && r!=ERROR_PATH_NOT_FOUND)return false;
    if(!CredDeleteW(CredTarget(id).c_str(),CRED_TYPE_GENERIC,0) && GetLastError()!=ERROR_NOT_FOUND)return false;
    return true;
}
bool StoreKey(const std::string& id,const std::wstring& text){
    auto target=CredTarget(id);CREDENTIALW credential{};credential.Type=CRED_TYPE_GENERIC;
    credential.TargetName=target.data();credential.Persist=CRED_PERSIST_LOCAL_MACHINE;
    credential.CredentialBlob=reinterpret_cast<BYTE*>(const_cast<wchar_t*>(text.data()));
    credential.CredentialBlobSize=DWORD(text.size()*sizeof(wchar_t));
    return CredWriteW(&credential,0)!=FALSE;
}
INT_PTR CALLBACK SetupProc(HWND dialog,UINT msg,WPARAM wp,LPARAM lp){
    auto* st=reinterpret_cast<SetupState*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if(msg==WM_INITDIALOG){
        st=reinterpret_cast<SetupState*>(lp);SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(st));
        const auto spec=Spec(st->id);const auto desc=Find(st->id);
        const std::wstring name=desc?desc->title:L"One TaskBar";
        SetWindowTextW(dialog,(name+L" · "+Local(L"서비스 연결",L"Connection")).c_str());
        auto add=[&](const wchar_t* cls,const wchar_t* text,DWORD style,int x,int y,int w,int h,int cid){
            RECT bounds{x,y,x+w,y+h};MapDialogRect(dialog,&bounds);
            auto child=CreateWindowExW(0,cls,text,WS_VISIBLE|WS_CHILD|style,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,dialog,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(cid)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);return child;
        };
        add(L"STATIC",Local(L"연결하면 이 위젯을 표시하는 동안 지정한 서비스에서 자동으로 읽어옵니다.",L"Connect to automatically read this service while its widget is shown."),0,10,8,276,20,0);
        if(spec.field){
            add(L"STATIC",spec.field,0,10,32,275,12,0);
            auto edit=add(L"EDIT",st->before.selector.c_str(),WS_BORDER|ES_AUTOHSCROLL|WS_TABSTOP,10,46,275,16,Field);
            SendMessageW(edit,EM_SETLIMITTEXT,280,0);
            if(spec.hint)SendMessageW(edit,0x1501,FALSE,reinterpret_cast<LPARAM>(spec.hint)); // EM_SETCUEBANNER
        }
        if(spec.key){
            add(L"STATIC",spec.key,0,10,68,275,13,0);
            auto pw=add(L"EDIT",L"",WS_BORDER|WS_TABSTOP|ES_PASSWORD|ES_AUTOHSCROLL,10,83,275,16,Secret);SendMessageW(pw,EM_SETLIMITTEXT,1000,0);
            add(L"STATIC",st->before.enabled?Local(L"기존 키 유지: 비워 두세요. 새 대상은 새 키가 필요합니다.",L"Leave blank to keep the key. Enter it again for a new target."):
                Local(L"키는 Windows 자격 증명 관리자에 저장됩니다.",L"The key is stored in Windows Credential Manager."),0,10,104,275,22,0);
        }else add(L"STATIC",Local(L"공개 데이터만 사용하며, 계정이나 키가 필요하지 않습니다.",L"Public data only. No key or account is needed."),0,10,78,275,24,0);
        if(st->before.enabled)add(L"BUTTON",Local(L"연결 해제",L"Disconnect"),WS_TABSTOP,10,136,74,18,Disconnect);
        add(L"BUTTON",Local(L"취소",L"Cancel"),WS_TABSTOP,135,136,65,18,IDCANCEL);
        add(L"BUTTON",st->before.enabled?Local(L"저장",L"Save"):Local(L"연결",L"Connect"),WS_TABSTOP|BS_DEFPUSHBUTTON,207,136,78,18,IDOK);
        return TRUE;
    }
    if(msg==WM_CLOSE){EndDialog(dialog,IDCANCEL);return TRUE;}
    if(msg!=WM_COMMAND||!st)return FALSE;
    const auto cmd=LOWORD(wp);
    if(cmd==IDCANCEL){EndDialog(dialog,IDCANCEL);return TRUE;}
    auto warn=[&](const wchar_t* ko,const wchar_t* en){MessageBoxW(dialog,Local(ko,en),L"One TaskBar",MB_OK|MB_ICONWARNING);};
    if(cmd==Disconnect){
        const bool ok=Removed(st->id);Invalidate(st->id);
        if(!ok){warn(L"연결 정보 삭제에 실패했습니다.",L"Could not completely remove connection settings.");return TRUE;}
        st->changed=true;EndDialog(dialog,IDOK);return TRUE;
    }
    if(cmd!=IDOK)return FALSE;
    wchar_t buf[281]{};GetDlgItemTextW(dialog,Field,buf,281);const std::wstring sel=buf;
    Request q;if(!Build(st->id,sel,q)){warn(L"대상 형식을 확인해 주세요.",L"Check the target format.");return TRUE;}
    if(!q.keyHeader.empty()){
        std::array<wchar_t,1002> secret{};GetDlgItemTextW(dialog,Secret,secret.data(),int(secret.size()));
        std::wstring k(secret.data());SecureZeroMemory(secret.data(),secret.size()*sizeof(wchar_t));
        bool ok=false;if(!k.empty())ok=ServiceKey(st->id,k)&&StoreKey(st->id,k);
        else if(st->before.enabled&&st->before.selector==sel)ok=ReadKey(st->id,k);
        Wipe(k);if(!ok){warn(L"유효한 API 키를 입력해 주세요.",L"Enter a valid API key.");return TRUE;}
    }
    if(!Registered(st->id,sel)){warn(L"연결 설정을 저장하지 못했습니다.",L"Could not save connection settings.");return TRUE;}
    Invalidate(st->id);SetDlgItemTextW(dialog,Secret,L"");st->changed=true;EndDialog(dialog,IDOK);return TRUE;
}
bool ShowConnect(const std::string& source,HWND parent){
    const auto* d=Find(source);if(!d)return false;
    const std::string id=d->source;SetupState state{id,GetConfig(id)};
    struct alignas(DWORD) Dialog {DLGTEMPLATE d;WORD menu,cls,title;};
    Dialog dlg{};dlg.d.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;dlg.d.cx=296;dlg.d.cy=164;
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&dlg.d,parent,SetupProc,reinterpret_cast<LPARAM>(&state));return state.changed;
}
