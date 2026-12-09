// Included by the live-service implementation after its transport helpers.
// Each credential goes only to its fixed API origin.
using BillingDays=std::chrono::sys_days;

bool BillingDigit(wchar_t c){return c>=L'0' && c<=L'9';}
bool BillingLower(wchar_t c){return c>=L'a' && c<=L'z';}
bool BillingUuid(const std::wstring& text) {
    if(text.size()!=36)return false;
    for(size_t i=0;i<text.size();++i) {
        if(i==8||i==13||i==18||i==23){if(text[i]!=L'-')return false;}
        else if(!(BillingDigit(text[i])||(text[i]>=L'a'&&text[i]<=L'f')||(text[i]>=L'A'&&text[i]<=L'F')))return false;
    }
    return true;
}
std::wstring BillingCurrency(std::wstring s) {
    if(s.size()!=3)return {};
    for(auto& c:s){
        if(BillingLower(c))c-=32;
        if(c<L'A'||c>L'Z')return {};
    }
    return s;
}
std::wstring BillingDate(BillingDays day) {
    const std::chrono::year_month_day date{day};
    wchar_t out[16]{};
    swprintf(out,16,L"%04d-%02u-%02u",int(date.year()),unsigned(date.month()),unsigned(date.day()));
    return out;
}
std::optional<BillingDays> BillingDate(const Json& item) {
    auto s=item.String();
    if(s.size()<10||s[4]!=L'-'||s[7]!=L'-')return {};
    for(size_t i=0;i<10;++i)if(i!=4&&i!=7&&!BillingDigit(s[i]))return {};
    auto val=[&](int i,int n){int v=0;while(n--)v=v*10+s[i++]-L'0';return v;};
    const auto y=std::chrono::year{val(0,4)}/std::chrono::month{unsigned(val(5,2))}/std::chrono::day{unsigned(val(8,2))};
    return y.ok()?std::optional<BillingDays>{BillingDays(y)}:std::nullopt;
}
std::optional<long long> BillingMinor(const Json& j) {
    constexpr long long cap=10000000000000LL;
    if(j.Type()==Json::Kind::Number){
        const auto n=j.Number();
        if(std::isfinite(n)&&std::abs(n)<=cap&&std::trunc(n)==n)return static_cast<long long>(n);
        return {};
    }
    auto s=j.String();
    if(s.empty()||s.size()>15)return {};
    const bool negative=s[0]==L'-';
    long long n=0;size_t i=negative?1:0;
    if(i==s.size())return {};
    for(;i<s.size();++i){if(!BillingDigit(s[i]))return {};n=n*10+(s[i]-L'0');if(n>cap)return {};}
    return negative?-n:n;
}
int BillingScale(const std::wstring& cur,bool stripe=false) {
    // Stripe API amounts deliberately model ISK and UGX in two places for compatibility.
    static constexpr std::wstring_view zero=L"|BIF|CLP|DJF|GNF|ISK|JPY|KMF|KRW|MGA|PYG|RWF|UGX|VND|VUV|XAF|XOF|XPF|";
    static constexpr std::wstring_view three=L"|BHD|JOD|KWD|OMR|TND|";
    if(stripe&&(cur==L"ISK"||cur==L"UGX"))return 100;
    if(zero.find(L"|"+cur+L"|")!=std::wstring_view::npos)return 1;
    if(three.find(L"|"+cur+L"|")!=std::wstring_view::npos)return 1000;
    return 100;
}
std::wstring BillingMoney(long long n,const std::wstring& cur,int scale) {
    const auto mag=n<0?-n:n;
    auto out=cur+L" "+(n<0?L"-":L"")+std::to_wstring(mag/scale);
    if(scale>1){
        const auto fraction=std::to_wstring(mag%scale);
        out+=L"."+std::wstring((scale==1000?3:2)-fraction.size(),L'0')+fraction;
    }
    return out;
}

bool BillingRequest(std::string_view id,const std::wstring& selector,Request& q) {
    const auto today=std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now());
    const auto start=BillingDate(today-std::chrono::days{30});
    if(id=="stripe"||id=="stripe-chart"){
        auto currency=selector.empty()?L"USD":BillingCurrency(selector);
        if(currency.empty())return false;
        for(auto& c:currency)c+=32;
        q.host=L"api.stripe.com";
        q.path=id=="stripe"?L"/v1/balance":L"/v1/balance_transactions?type=charge&limit=28&currency="+currency;
    }else if(id=="polar"){
        if(!selector.empty()&&!BillingUuid(selector))return false;
        q.host=L"api.polar.sh";
        q.path=L"/v1/metrics/?start_date="+start+L"&end_date="+BillingDate(today)
            +L"&interval=day&timezone=UTC&metrics=net_revenue&metrics=orders";
        if(!selector.empty())q.path+=L"&organization_id="+selector;
    }else if(id=="paddle"){
        if(!selector.empty()&&selector!=L"sandbox")return false;
        q.host=selector.empty()?L"api.paddle.com":L"sandbox-api.paddle.com";
        q.path=L"/metrics/revenue?from="+start+L"&to="+BillingDate(today);
    }else return false;
    q.keyHeader=L"Authorization";
    q.keyPrefix=L"Bearer ";
    return true;
}

Json BillingStripeBalance(const Json& body) {
    if(body["object"].String()!=L"balance"||body["livemode"].Type()!=Json::Kind::Bool||
      body["available"].Type()!=Json::Kind::Array||body["pending"].Type()!=Json::Kind::Array)return {};
    const bool test=!body["livemode"].Bool();
    std::wstring head;
    size_t found=0;
    auto out=Card(L"",test?L"Stripe test mode · available balance":L"Available Stripe balance");
    for(auto k:{"available","pending"}){
        for(const auto& item:body[k].Items()){
            if(found++>=50)break;
            const auto cur=BillingCurrency(item["currency"].String());
            const auto n=BillingMinor(item["amount"]);
            if(cur.empty()||!n)return {};
            const auto value=BillingMoney(*n,cur,BillingScale(cur,true));
            if(head.empty()&&std::string_view(k)=="available")head=value;
            Row(out,std::string_view(k)=="available"?L"Available":L"Pending",value,cur);
        }
    }
    if(head.empty())head=L"No available balances";
    out.Set("value",Json::Of(head));
    if(test)out.Set("compact",Json::Of(std::wstring(L"Test · ")+head));
    return out;
}
Json BillingStripeChart(const Json& body) {
    const auto& raw=body["data"];
    if(body["object"].String()!=L"list"||raw.Type()!=Json::Kind::Array||raw.Items().size()>28)return {};
    if(raw.Items().empty())return Card(L"No charge entries",L"Latest Stripe charge ledger entries");
    auto out=Card(L"",L"Latest Stripe charge ledger entries · not total revenue");
    std::wstring cur;
    Json chart=Json::Array();
    for(auto it=raw.Items().rbegin();it!=raw.Items().rend();++it){
        const auto currency=BillingCurrency((*it)["currency"].String());
        const auto value=BillingMinor((*it)["net"]);
        const auto created=BillingMinor((*it)["created"]);
        const auto state=(*it)["status"].String();
        if((*it)["object"].String()!=L"balance_transaction"||(*it)["type"].String()!=L"charge"||
          currency.empty()||(!cur.empty()&&cur!=currency)||!value||!created||*created<0||*created>4102444800LL||
          (state!=L"available"&&state!=L"pending"))return {};
        cur=currency;
        const auto formatted=BillingMoney(*value,cur,BillingScale(cur,true));
        const auto date=BillingDate(BillingDays{std::chrono::days{*created/86400}});
        chart.Push(Json::Of(double(*value)/BillingScale(cur,true)));
        if(it+1==raw.Items().rend())out.Set("value",Json::Of(formatted));
        // Never retain Stripe's arbitrary description or merchant/customer references.
        Row(out,date,formatted,state==L"available"?L"Available":L"Pending");
    }
    std::reverse(out.MutableMember("rows").MutableItems().begin(),out.MutableMember("rows").MutableItems().end());
    out.Set("series",std::move(chart));
    out.Set("chart_label",Json::Of(std::wstring(L"Each charge net of fee · ")+cur));
    return out;
}

struct BillingPoint { BillingDays date; long long amount; std::optional<long long> count; };
Json BillingPeriod(const std::vector<BillingPoint>& points,BillingDays first,BillingDays last,
                   const std::wstring& cur,int scale,const std::wstring& subtitle) {
    long long sum=0;int observed=0;
    Json series=Json::Array();
    for(const auto& point:points){
        if(point.date<first||point.date>last)continue;
        sum+=point.amount;
        series.Push(Json::Of(double(point.amount)/scale));
        ++observed;
    }
    if(!observed)return {};
    const bool complete=observed==(last-first).count()+1;
    auto out=Card(BillingMoney(sum,cur,scale),complete?subtitle:subtitle+L" · "+std::to_wstring(observed)+L" reported days");
    out.Set("series",std::move(series));
    out.Set("chart_label",Json::Of(std::wstring(L"Daily reported amounts · ")+cur+(complete?L"":L" · gaps omitted")));
    for(auto it=points.rbegin();it!=points.rend();++it)if(it->date>=first&&it->date<=last){
        const auto count=it->count?std::to_wstring(*it->count)+L" transactions":L"";
        Row(out,BillingDate(it->date),BillingMoney(it->amount,cur,scale),count);
    }
    return out;
}
Json BillingMetrics(std::string_view id,const Json& body) {
    const bool polar=id=="polar";
    const auto cur=polar?L"USD":BillingCurrency(body["data"]["currency_code"].String());
    const std::wstring title=polar?L"Polar net revenue":L"Paddle net revenue before adjustments";
    const auto& data=polar?body["periods"]:body["data"]["timeseries"];
    if(cur.empty()||data.Type()!=Json::Kind::Array||data.Items().size()>40||
      (!polar&&body["data"]["interval"].String()!=L"day"))return {};
    if(data.Items().empty())return Card(L"No reported days",title);
    const int scale=BillingScale(cur);
    std::vector<BillingPoint> points;
    for(const auto& item:data.Items()){
        const auto day=BillingDate(item["timestamp"]);
        const auto amount=BillingMinor(item[polar?"net_revenue":"amount"]);
        const auto count=BillingMinor(item[polar?"orders":"count"]);
        if(!day||!amount||(count&&*count<0))return {};
        points.push_back({*day,*amount,count});
    }
    std::sort(points.begin(),points.end(),[](const BillingPoint& a,const BillingPoint& b){return a.date<b.date;});
    if(std::adjacent_find(points.begin(),points.end(),[](const BillingPoint& a,const BillingPoint& b){return a.date==b.date;})!=points.end())return {};
    // Keep provider periods honest: the last reported day can be yesterday, and missing days are never filled.
    const auto last=points.back().date;
    const auto date=BillingDate(last);
    auto month=BillingPeriod(points,last-std::chrono::days{29},last,cur,scale,title+L" · through "+date);
    const auto today=std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now());
    if(last>today)return {};
    auto day=last==today?BillingPeriod(points,last,last,cur,scale,title+L" · "+date):Json{};
    auto week=BillingPeriod(points,last-std::chrono::days{6},last,cur,scale,title+L" · through "+date);
    auto periods=Json::Object();
    if(!day.IsNull())periods.Set("today",std::move(day));
    periods.Set("week",std::move(week));
    periods.Set("month",month);
    month.Set("periods",std::move(periods));
    if(!polar){
        if(auto updated=BillingDate(body["data"]["updated_at"]);updated && *updated<=today)
            month.Set("provider_date",Json::Of(BillingDate(*updated)+L" UTC"));
    }
    return month;
}
Json BillingProject(std::string_view id,const Json& body) {
    if(id=="stripe")return BillingStripeBalance(body);
    if(id=="stripe-chart")return BillingStripeChart(body);
    if(id=="polar"||id=="paddle")return BillingMetrics(id,body);
    return {};
}

bool BillingCheck(std::string& report) {
    bool valid=true;
    auto check=[&](bool ok,const char* label){valid&=ok;report+=std::string(ok?"PASS ":"FAIL ")+label+"\n";};
    Request q{};
    check(BillingRequest("stripe-chart",L"jpy",q)&&q.host==L"api.stripe.com"&&q.path.ends_with(L"&currency=jpy")&&
          !BillingRequest("stripe-chart",L"usd&expand[]=source",q),"Stripe requests are bounded and currency is not an injection point");
    const auto stripe=BillingProject("stripe",Json::Parse(R"({"object":"balance","livemode":false,"available":[{"amount":-123,"currency":"usd"}],"pending":[{"amount":22,"currency":"jpy"}]})"));
    check(stripe["value"].String()==L"USD -1.23"&&stripe["compact"].String().starts_with(L"Test")&&stripe["rows"].Items().size()==2,
          "Stripe available/pending remain distinct; negative balances, currencies and test mode preserved");
    const auto stripeChart=BillingProject("stripe-chart",Json::Parse(R"({"object":"list","data":[{"object":"balance_transaction","type":"charge","created":1780000000,"net":500,"currency":"usd","description":"PRIVATE","status":"available"}]})"));
    check(stripeChart["series"].Items().size()==1&&stripeChart["value"].String()==L"USD 5.00"&&
          stripeChart.Serialize().find("PRIVATE")==std::string::npos,"Stripe ledger charts project amounts, never free text or customer identifiers");
    check(BillingRequest("polar",L"e1a43279-0000-4ccc-bfff-222222222222",q)&&q.path.starts_with(L"/v1/metrics/?")&&
          !BillingRequest("polar",L"example&metric=x",q),"Polar requests restrict the organization selector to a UUID");
    const auto polar=BillingProject("polar",Json::Parse(R"({"periods":[{"timestamp":"2025-01-01T00:00:00Z","net_revenue":0,"orders":0},{"timestamp":"2025-01-03T00:00:00Z","net_revenue":1175,"orders":7}]})"));
    check(polar["value"].String()==L"USD 11.75"&&polar["series"].Items().size()==2&&
          polar["subtitle"].String().find(L"2 reported days")!=std::wstring::npos,"Polar totals retain observed zero and exclude missing days");
    check(BillingRequest("paddle",L"sandbox",q)&&q.host==L"sandbox-api.paddle.com"&&q.path.starts_with(L"/metrics/revenue?from=")&&
          !BillingRequest("paddle",L"test.evil",q),"Paddle only allows its documented live/sandbox origins");
    const auto paddle=BillingProject("paddle",Json::Parse(R"({"data":{"currency_code":"JPY","interval":"day","timeseries":[{"timestamp":"2025-01-01","amount":"1053","count":7}]}})"));
    check(paddle["value"].String()==L"JPY 1053","Paddle timeseries format and zero-decimal currencies");
    check(BillingProject("polar",Json::Parse(R"({"periods":[{"timestamp":"2025-01-01","orders":4}]})")).IsNull()&&
          BillingProject("paddle",Json::Parse(R"({"data":{"currency_code":"USD","interval":"day","timeseries":[{"timestamp":"2025-02-30","amount":"12"}]}})")).IsNull()&&
          BillingProject("stripe",Json::Parse(R"({"error":{"message":"Access denied"}})")).IsNull()&&
          !BillingRequest("lemon",L"",q),"Malformed, unauthorized and unimplemented providers never project fabricated data");
    return valid;
}

