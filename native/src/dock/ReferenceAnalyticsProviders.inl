// Fixed, read-only routes and bounded display projections for external work widgets.
bool AnalyticsAscii(std::wstring_view s,size_t minimum,size_t maximum,std::wstring_view punctuation=L"") {
    return s.size()>=minimum && s.size()<=maximum &&
        std::all_of(s.begin(),s.end(),[&](wchar_t c){
            return (c>=L'a'&&c<=L'z') || (c>=L'A'&&c<=L'Z') ||
                (c>=L'0'&&c<=L'9') || punctuation.find(c)!=std::wstring_view::npos;
        });
}
bool AnalyticsDomain(const std::wstring& s) {
    if(s.size()>253 || s.find(L'.')==std::wstring::npos)return false;
    std::wstring_view value(s);
    while(true){
        const auto i=value.find(L'.');
        const auto part=value.substr(0,i);
        if(!AnalyticsAscii(part,1,63,L"-")||part.front()==L'-'||part.back()==L'-')return false;
        if(i==std::wstring_view::npos)return true;
        value.remove_prefix(i+1);
    }
}
bool AnalyticsRequest(std::string_view id,const std::wstring& selector,Request& q) {
    if(id=="linear" && selector.empty()){
        q.host=L"api.linear.app";q.path=L"/graphql";q.method=L"POST";q.keyHeader=L"Authorization";
        // Source schema: linear/linear packages/sdk/src/schema.graphql. No issue text or user identity fields.
        q.body=R"({"query":"query Assigned { viewer { assignedIssues(first: 30, orderBy: updatedAt, filter: { state: { type: { in: [\"backlog\", \"unstarted\", \"started\", \"triage\"] } } }) { nodes { identifier state { type } } pageInfo { hasNextPage } } } }"})";
        return true;
    }
    if(id=="plausible" && AnalyticsDomain(selector)){
        q.host=L"plausible.io";q.path=L"/api/v2/query";q.method=L"POST";q.keyHeader=L"Authorization";q.keyPrefix=L"Bearer ";
        auto body=Json::Parse(R"({"metrics":["visitors","pageviews","bounce_rate"],"date_range":"24h","pagination":{"limit":1}})");
        body.Set("site_id",Json::Of(selector));q.body=body.Serialize();return true;
    }
    if(id=="youtube" && selector.starts_with(L"UC") && AnalyticsAscii(selector,24,24,L"-_")){
        q.host=L"www.googleapis.com";
        q.path=L"/youtube/v3/channels?part=statistics&id="+selector+
            L"&fields=items(id%2Cstatistics(viewCount%2CvideoCount%2CsubscriberCount%2ChiddenSubscriberCount))";
        q.keyHeader=L"x-goog-api-key";return true;
    }
    if(id=="supabase" && selector.size()==20 && std::all_of(selector.begin(),selector.end(),[](wchar_t c){
        return (c>=L'a'&&c<=L'z') || (c>=L'0'&&c<=L'9');
    })){
        q.host=L"api.supabase.com";q.path=L"/v1/projects/"+selector+L"/health?services=auth,db,realtime,rest,storage&timeout_ms=5000";
        q.keyHeader=L"Authorization";q.keyPrefix=L"Bearer ";return true;
    }
    if(id=="watchlist" && !selector.empty() && selector.size()<=12 && selector.front()>=L'A' && selector.front()<=L'Z' &&
        std::all_of(selector.begin(),selector.end(),[](wchar_t c){return (c>=L'A'&&c<=L'Z')||(c>=L'0'&&c<=L'9')||c==L'.'||c==L'-';})){
        q.host=L"finnhub.io";q.path=L"/api/v1/quote?symbol="+selector;q.keyHeader=L"X-Finnhub-Token";return true;
    }
    return false;
}
std::wstring AnalyticsCount(const Json& n) {
    const auto value=n.Number(-1);
    if(value<0 || value>=1.e14 || std::floor(value)!=value)return {};
    return std::to_wstring(static_cast<unsigned long long>(value));
}
std::wstring AnalyticsDigital(const Json& n) {
    const auto value=n.String();
    if(value.empty()||value.size()>19||!std::all_of(value.begin(),value.end(),[](wchar_t c){return c>=L'0'&&c<=L'9';}))return {};
    return value;
}
std::wstring AnalyticsDecimal(const Json& n,double lo,double hi) {
    const double x=n.Number(hi+1.);
    if(!std::isfinite(x)||x<lo||x>hi)return {};
    wchar_t buffer[64]{};
    swprintf(buffer,64,L"%.2f",x);
    return buffer;
}
void AnalyticsStats(Json& card,const std::vector<std::pair<std::wstring,std::wstring>>& rows) {
    auto stats=Json::Array();
    for(const auto& [label,value]:rows)if(!value.empty()){
        auto item=Json::Object();item.Set("label",Json::Of(label));item.Set("value",Json::Of(value));stats.Push(std::move(item));
        Row(card,label,value);
    }
    card.Set("stats",std::move(stats));
}
Json AnalyticsProject(std::string_view id,const Json& body) {
    if(id=="linear"){
        if(body.Has("errors"))return {};
        const auto& assigned=body["data"]["viewer"]["assignedIssues"];
        const auto& nodes=assigned["nodes"];
        const auto& next=assigned["pageInfo"]["hasNextPage"];
        if(nodes.Type()!=Json::Kind::Array||nodes.Items().size()>30||next.Type()!=Json::Kind::Bool)return {};
        auto card=Card(std::to_wstring(nodes.Items().size())+(next.Bool()?L"+":L""),L"My assigned open issues");
        for(const auto& item:nodes.Items()){
            const auto identifier=item["identifier"].String();
            if(!AnalyticsAscii(identifier,3,40,L"-")||identifier.find(L'-')==std::wstring::npos)return {};
            const auto state=item["state"]["type"].String();
            if(state==L"started")Row(card,identifier,L"In progress");
            else if(state==L"unstarted")Row(card,identifier,L"To do");
            else if(state==L"triage")Row(card,identifier,L"Triage");
            else if(state==L"backlog")Row(card,identifier,L"Backlog");
            else return {};
        }
        return card;
    }
    if(id=="plausible"){
        if(body.Has("error")||body.Has("errors"))return {};
        const auto& rows=body["results"];
        if(rows.Type()!=Json::Kind::Array||rows.Items().size()!=1)return {};
        const auto& row=rows.Items()[0];
        const auto& metrics=row["metrics"].Items();
        if(metrics.size()!=3||row["dimensions"].Type()!=Json::Kind::Array||!row["dimensions"].Items().empty())return {};
        const auto visitors=AnalyticsCount(metrics[0]),pageviews=AnalyticsCount(metrics[1]);
        const auto bounce=AnalyticsDecimal(metrics[2],0,100);
        if(visitors.empty()||pageviews.empty())return {};
        auto card=Card(visitors,L"Unique visitors · last 24 hours");
        AnalyticsStats(card,{{L"Pageviews",pageviews},{L"Bounce rate",bounce.empty()?L"":bounce+L"%"}});
        return card;
    }
    if(id=="youtube"){
        if(body.Has("error")||body["items"].Type()!=Json::Kind::Array||body["items"].Items().size()!=1)return {};
        const auto& item=body["items"].Items()[0];
        const auto channel=item["id"].String();
        if(!channel.starts_with(L"UC")||!AnalyticsAscii(channel,24,24,L"-_"))return {};
        const auto& statistics=item["statistics"];
        auto views=AnalyticsDigital(statistics["viewCount"]),videos=AnalyticsDigital(statistics["videoCount"]);
        if(views.empty()||videos.empty())return {};
        auto card=Card(views,L"Public channel · total views");
        std::wstring subs;
        const auto& hidden=statistics["hiddenSubscriberCount"];
        if(hidden.Type()==Json::Kind::Bool)subs=hidden.Bool()?L"Hidden":AnalyticsDigital(statistics["subscriberCount"]);
        AnalyticsStats(card,{{L"Public videos",videos},{L"Subscribers",subs}});
        return card;
    }
    if(id=="supabase"){
        if(body.Type()!=Json::Kind::Array||body.Items().empty()||body.Items().size()>5)return {};
        constexpr std::wstring_view services[]={L"auth",L"db",L"realtime",L"rest",L"storage"};
        const wchar_t* labels[]={L"Auth",L"Database",L"Realtime",L"Data API",L"Storage"};
        const Json* seen[5]{};
        for(const auto& j:body.Items()){
            const auto service=j["name"].String();
            const auto at=std::find(std::begin(services),std::end(services),service);
            if(at==std::end(services)||seen[at-std::begin(services)])return {};
            seen[at-std::begin(services)]=&j;
        }
        size_t healthy=0;auto card=Card(L"—",L"Project service health");
        for(size_t i=0;i<5;++i){
            const auto status=seen[i]?(*seen[i])["status"].String():L"";
            if(status==L"ACTIVE_HEALTHY"){++healthy;Row(card,labels[i],L"Healthy");}
            else if(status==L"COMING_UP")Row(card,labels[i],L"Starting");
            else if(status==L"UNHEALTHY")Row(card,labels[i],L"Unhealthy");
            else Row(card,labels[i],L"Unknown");
        }
        card.Set("value",Json::Of(std::to_wstring(healthy)+L" / 5 healthy"));
        return card;
    }
    if(id=="watchlist"){
        // A provider's trade time is distinct from the HTTP sync timestamp, particularly on closed markets.
        const auto stamp=body["t"].Number();
        const auto price=AnalyticsDecimal(body["c"],.00001,1.e9);
        if(body.Has("error")||price.empty()||stamp<946684800||stamp>4102444800||std::floor(stamp)!=stamp)return {};
        ULARGE_INTEGER value{};value.QuadPart=(static_cast<ULONGLONG>(stamp)+11644473600ULL)*10000000ULL;
        const FILETIME raw{value.LowPart,value.HighPart};SYSTEMTIME utc{};
        if(!FileTimeToSystemTime(&raw,&utc))return {};
        wchar_t when[40]{};
        swprintf(when,40,L"%04u-%02u-%02u %02u:%02u UTC",unsigned(utc.wYear),unsigned(utc.wMonth),unsigned(utc.wDay),
            unsigned(utc.wHour),unsigned(utc.wMinute));
        auto card=Card(L"$"+price,L"Finnhub · latest reported U.S. quote");
        const auto delta=AnalyticsDecimal(body["dp"],-100,10000);
        Row(card,L"Change",delta.empty()?L"Unknown":delta+L"%");
        Row(card,L"Previous close",AnalyticsDecimal(body["pc"],.00001,1.e9));
        Row(card,L"Trade time",std::wstring(when));
        return card;
    }
    return {};
}
bool AnalyticsCheck(std::string& report) {
    bool pass=true;
    auto check=[&](bool ok,const char* label){
        pass&=ok;report+=(ok?"PASS ":"FAIL ")+std::string(label)+"\n";
    };
    Request a{},b{},c{},d{},e{},reject{};
    check(AnalyticsRequest("linear",L"",a)&&a.host==L"api.linear.app"&&a.method==L"POST"&&
          a.keyPrefix.empty()&&!Json::Parse(a.body)["query"].String().empty()&&!AnalyticsRequest("linear",L"unknown",reject),
          "Linear fixed read-only assigned issues query with raw Authorization");
    check(AnalyticsRequest("plausible",L"example.org",b)&&b.host==L"plausible.io"&&b.keyPrefix==L"Bearer "&&
          Json::Parse(b.body)["site_id"].String()==L"example.org"&&!AnalyticsRequest("plausible",L"https://not-a-domain.org/a",reject)&&
          !AnalyticsRequest("plausible",L"example..org",reject),"Plausible first-party query and domain allowlist");
    check(AnalyticsRequest("youtube",L"UC_x5XG1OV2P6uZZ5FSM9Ttw",c)&&c.keyHeader==L"x-goog-api-key"&&
          c.path.find(L"&key=")==std::wstring::npos&&!AnalyticsRequest("youtube",L"UC_x5XG1OV2P6uZZ5FSM9T&",reject),
          "YouTube public Data API channel with header-only key");
    check(AnalyticsRequest("supabase",L"abcdefghijklmnopqrst",d)&&d.host==L"api.supabase.com"&&
          d.path.find(L"services=auth,db,realtime,rest,storage")!=std::wstring::npos&&
          !AnalyticsRequest("supabase",L"../../../abcdefghijkl",reject),"Supabase fixed project health route");
    check(AnalyticsRequest("watchlist",L"BRK.B",e)&&e.keyHeader==L"X-Finnhub-Token"&&
          !AnalyticsRequest("watchlist",L"ABC&token=oops",reject),"Finnhub stock symbol only and header-only key");
    const auto linear=AnalyticsProject("linear",Json::Parse(R"({"data":{"viewer":{"assignedIssues":{"nodes":[{"identifier":"ENG-10","state":{"type":"started"}}],"pageInfo":{"hasNextPage":true}}}}})"));
    check(linear["value"].String()==L"1+"&&linear["rows"].Items().size()==1&&
          AnalyticsProject("linear",Json::Parse(R"({"errors":[{"message":"error"}],"data":{}})")).IsNull(),
          "Linear pagination is not described as a total; GraphQL errors fail");
    const auto plausible=AnalyticsProject("plausible",Json::Parse(R"({"results":[{"metrics":[0,0,null],"dimensions":[]}]})"));
    check(plausible["value"].String()==L"0"&&plausible["stats"].Items().size()==1&&
          AnalyticsProject("plausible",Json::Parse(R"({"results":[{"metrics":[-1,6,1],"dimensions":[]}]})")).IsNull(),
          "Plausible observed zero distinct from missing or invalid metric");
    const auto youtube=AnalyticsProject("youtube",Json::Parse(R"({"items":[{"id":"UC_x5XG1OV2P6uZZ5FSM9Ttw","statistics":{"viewCount":"1234","videoCount":"7","hiddenSubscriberCount":true}}]})"));
    check(youtube["value"].String()==L"1234"&&youtube["stats"].Items().size()==2&&
          youtube["stats"].Items()[1]["value"].String()==L"Hidden","YouTube hidden subscribers not invented");
    const auto supabase=AnalyticsProject("supabase",Json::Parse(R"([{"name":"db","status":"ACTIVE_HEALTHY"},{"name":"rest","status":"COMING_UP"}])"));
    check(supabase["value"].String()==L"1 / 5 healthy"&&supabase["rows"].Items().size()==5&&
          AnalyticsProject("supabase",Json::Parse(R"([{"name":"db"},{"name":"db"}])")).IsNull(),
          "Supabase partial service status leaves missing services unknown and rejects duplicates");
    const auto watchlist=AnalyticsProject("watchlist",Json::Parse(R"({"c":17.15,"dp":-2.5,"pc":17.59,"t":1710000000})"));
    check(watchlist["value"].String()==L"$17.15"&&watchlist["rows"].Items().size()==3&&
          watchlist["rows"].Items()[2]["value"].String().ends_with(L"UTC")&&
          AnalyticsProject("watchlist",Json::Parse(R"({"c":0,"t":0})")).IsNull(),
          "Finnhub provider quote time shown, blank or unrecognized symbols fail");
    return pass;
}
