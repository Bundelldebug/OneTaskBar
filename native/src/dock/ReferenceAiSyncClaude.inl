// Claude Code status line bridge. The program runs only as the explicit hook command.
bool BoundedJson(const std::string& bytes) {
    int depth=0;
    bool quote=false, escape=false;
    for(char c:bytes){
        if(quote){
            if(escape)escape=false;
            else if(c=='\\')escape=true;
            else if(c=='"')quote=false;
            continue;
        }
        if(c=='"')quote=true;
        else if(c=='{' || c=='['){ if(++depth>24)return false; }
        else if(c=='}' || c==']'){ if(--depth<0)return false; }
    }
    return !quote && !depth;
}
Json ClaudeProjection(const std::string& bytes,std::int64_t now,std::string& label) {
    if(bytes.empty() || bytes.size()>65536 || !BoundedJson(bytes))return {};
    const auto input=Json::Parse(bytes);
    const auto& actual=input["rate_limits"];
    Json copy=Json::Object();
    for(const auto* id:{"five_hour","seven_day"}){
        const bool day=std::string_view(id)=="seven_day";
        const auto& w=actual[id];
        const auto value=ReadWindow(w,"used_percentage","resets_at",now);
        if(value.used<0 || value.reset<=now || value.reset>now+(day?604920:18120))continue;
        Json next=Json::Object();
        next.Set("used_percentage",Json::Of(value.used));
        next.Set("resets_at",Json::Of(double(value.reset)));
        copy.Set(id,std::move(next));
        if(!label.empty())label+="  ";
        label+=(day?"7d: ":"5h: ")+std::to_string(int(std::lround(value.used)))+"% used";
    }
    if(label.empty())return {};
    Json result=Json::Object();
    result.Set("schema",Json::Of(std::wstring(L"OneTaskBar.ClaudeStatusLine/1")));
    result.Set("observedAt",Json::Of(double(now)));
    result.Set("rate_limits",std::move(copy));
    return result;
}
bool ReadStatusLine(std::string& bytes) {
    const HANDLE input=GetStdHandle(STD_INPUT_HANDLE);
    if(GetFileType(input)!=FILE_TYPE_PIPE)return false;
    char buf[4096]{};
    DWORD got=0;
    while(ReadFile(input,buf,sizeof(buf),&got,nullptr) && got){
        if(bytes.size()+got>65536)return false;
        bytes.append(buf,got);
    }
    return true;
}
bool WriteStatusLine(const std::wstring& dir,const std::string& bytes) {
    if(!SafeDir(dir))return false;
    const auto dest=dir+L"\\claude-statusline-v1.json";
    const DWORD flags=GetFileAttributesW(dest.c_str());
    if(flags!=INVALID_FILE_ATTRIBUTES && (flags&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return false;
    const auto tmp=dir+L"\\claude-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".tmp";
    const HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    DWORD n=0;
    const bool wrote=WriteFile(h,bytes.data(),DWORD(bytes.size()),&n,nullptr) && n==bytes.size();
    CloseHandle(h);
    const bool moved=wrote && MoveFileExW(tmp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING);
    if(!moved)DeleteFileW(tmp.c_str());
    return moved;
}