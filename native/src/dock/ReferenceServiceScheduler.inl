// Shared across both bars; workers never own a window, write a cache to disk or self-schedule.
struct Slot {
    Json view;
    ULONGLONG due{},goodAt{},generation{},lastAttempt{};
    unsigned failures{};
    bool active{};
};
struct Engine {std::mutex lock;std::map<std::string,Slot> bySource;unsigned inflight{};};
Engine& Shared(){static Engine* engine=new Engine;return *engine;} // workers may finish during shell shutdown.
void Invalidate(const std::string& id){
    auto& e=Shared();std::lock_guard hold(e.lock);
    for(auto& [key,slot]:e.bySource)if(Canonical(key)==Canonical(id)){auto gen=slot.generation+1;slot={};slot.generation=gen;}
}
ULONGLONG Backoff(unsigned failures,unsigned retry){
    return std::max<ULONGLONG>(60000ULL<<std::min(failures?failures-1:0,5u),1000ULL*retry);
}
ULONGLONG Cadence(const std::string& id){
    if(id=="coins"||id=="stripe-chart")return 600000;
    if(id=="github"||id=="linear"||id=="supabase")return 120000;
    return 300000;
}
const wchar_t* Local(const wchar_t* ko,const wchar_t* en){return loc::Say(ko,en,en,en);}
std::wstring Updated(){
    SYSTEMTIME t{};GetLocalTime(&t);wchar_t b[40]{};
    swprintf(b,40,L"%02u:%02u",unsigned(t.wHour),unsigned(t.wMinute));return Local(L"갱신 ",L"Updated ")+std::wstring(b);
}
void Apply(Slot& slot,Outcome result,ULONGLONG now,const std::string& id){
    if(!result.value.IsNull()){
        slot.failures=0;slot.goodAt=now;slot.due=now+Cadence(id);
        slot.view=std::move(result.value);slot.view.Set("as_of",Json::Of(Updated()));return;
    }
    ++slot.failures;
    const bool auth=result.status==401||(result.status==403&&!result.retrySeconds);
    const wchar_t* note=auth?Local(L"권한을 확인하세요",L"Check account access"):(result.status==429||(result.status==403&&result.retrySeconds))?Local(L"요청 제한 · 재시도 예정",L"Rate limited · retry pending"):
       result.status==404?Local(L"대상을 찾을 수 없습니다",L"Resource not found"):
       result.status==200?Local(L"사용할 수 있는 데이터 없음",L"No usable provider data"):
       Local(L"연결 실패 · 재시도 예정",L"Unavailable · retry pending");
    slot.due=now+Backoff(slot.failures,result.retrySeconds);
    if(auth)slot.due=now+std::max<ULONGLONG>(1800000,Backoff(slot.failures,result.retrySeconds));
    // Do not retain private data after revoked access or missing resource.
    if(auth||result.status==404||!slot.goodAt||now-slot.goodAt>=1800000){slot.view={};slot.goodAt=0;}
    if(slot.goodAt){slot.view.Set("sync_error",Json::Of(std::wstring(note)));slot.view.Set("stale",Json::Of(true));}
    else slot.view.Set("sync_error",Json::Of(std::wstring(note)));
}
Json CachedPoll(const std::string& id){
    if(Isolated()||!Find(id))return {};
    auto& engine=Shared();const auto now=GetTickCount64();
    std::lock_guard held(engine.lock);auto& slot=engine.bySource[id];
    // Never retain an old value beyond 30 minutes even during a long server-requested cooldown.
    if(slot.goodAt && now-slot.goodAt>=1800000 && slot.view["stale"].Bool()){
        auto message=slot.view["sync_error"];slot.view={};slot.view.Set("sync_error",message);slot.goodAt=0;
    }
    if(slot.active||now<slot.due||engine.inflight>=2)return slot.view;
    const Config config=GetConfig(id);
    if(!config.enabled){slot.view={};slot.due=now+10000;return {};}
    Request q;if(!Build(id,config.selector,q)){slot.due=now+30000;slot.view={};slot.view.Set("sync_error",Json::Of(std::wstring(Local(L"연결 설정을 확인하세요",L"Check connection settings"))));return slot.view;}
    slot.active=true;++engine.inflight;slot.lastAttempt=now;
    const auto gen=slot.generation;
    try {
        std::thread([id,gen,q=std::move(q),sel=config.selector]{
            Outcome result;
            try{result=Fetch(id,q);}catch(...){}
            auto& e=Shared();std::lock_guard guard(e.lock);--e.inflight;
            auto& s=e.bySource[id];if(s.generation!=gen)return;
            s.active=false;
            if(!result.value.IsNull()&&!sel.empty()&&(id=="watchlist"||id=="github"||id=="plausible")){
                auto description=result.value["subtitle"].String();result.value.Set("subtitle",Json::Of(sel+L" · "+description));
            }
            Apply(s,std::move(result),GetTickCount64(),id);
        }).detach();
    }catch(...){slot.active=false;--engine.inflight;slot.due=now+60000;}
    if(slot.view.IsNull())slot.view.Set("sync_error",Json::Of(std::wstring(Local(L"서비스 연결 중…",L"Connecting to service…"))));
    return slot.view;
}
