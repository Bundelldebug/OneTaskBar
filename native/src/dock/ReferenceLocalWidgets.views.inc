// Implementation included after the private device/data helpers in ReferenceLocalWidgets.cpp.
bool Handles(const std::string& k){return k=="calendar"||k=="todo"||k=="apps"||k=="screentime"||k=="timeline";}
const char* Glyph(const std::string& k){return k=="calendar"?"calendar":k=="todo"?"clipboard":k=="apps"?"task-manager":k=="screentime"?"timer":"calendar";}
float Height(const std::string& k){return k=="calendar"?310:k=="todo"?264:k=="apps"?265:k=="screentime"?322:300;}
void Refresh(const vector<std::string>& enabled){
    auto has=[&](const char* s){return std::find(enabled.begin(),enabled.end(),s)!=enabled.end();};auto now=GetTickCount64();
    if(now-lastDocs>=6000 || !lastDocs){if(has("calendar")||has("timeline"))LoadAgenda();if(has("todo")||has("timeline"))LoadTasks();lastDocs=now;}
    if(has("screentime")||has("timeline"))meter().Load();
    if(has("apps")){auto& m=meter();std::lock_guard lock(m.mx);m.rankUntil=now+6500;m.Launch();}
}
wstring Compact(const std::string& k){
    if(k=="calendar"){auto t=today();auto list=ForDay(key(t));for(auto* e:list)if(!e->all&&e->minute>=t.wHour*60+t.wMinute)return hh(e->minute);return fmt(t,L"MMM d");}
    if(k=="todo")return std::to_wstring(tasks.size())+L"개";
    if(k=="timeline"){auto n=Lines(key(today())).size();return n?std::to_wstring(n)+L"개":L"오늘";}
    auto& m=meter();std::lock_guard lock(m.mx);if(k=="apps")return m.cpu<0?L"CPU":std::to_wstring(int(std::round(m.cpu)))+L"%";
    if(!m.accept&&m.time.empty())return L"꺼짐";auto it=m.time.find(key(today()));return span(it==m.time.end()?0:total(it->second));
}
static void DrawWidgetRows(float& width, auto& canvas, auto& rows) {
    for(int i=0;i<5&&i+appPage<int(rows.size());++i){auto& row=rows[i+appPage];float y=121+26*i;
        canvas.txt(row.app,18,y,width*.56f,y+23,13,canvas.white,i==0);float l=width*.59f,r=width-73;
        canvas.box(l,y+10,r,y+13,1.5f,canvas.line);double max=std::max(1.,rows.front().percent);
        canvas.box(l,y+10,l+(r-l)*float(row.percent/max),y+13,1.5f,i==0?canvas.cyan:D2D1::ColorF(0x647D9D));
        wchar_t pc[24];swprintf(pc,24,L"%.1f%%",row.percent);canvas.txt(pc,width-67,y,width-18,y+23,11,canvas.soft,false,Align::Trailing);}
}

static void DrawRowText(float& width, auto& canvas, auto& rows) {
    if(rows.empty()){canvas.txt(L"이 날짜에 기록된 항목이 없습니다",18,105,width-18,144,14,canvas.soft);
        canvas.txt(L"직접 등록한 일정과 완료한 할 일이 여기에 표시됩니다",18,149,width-18,180,11,canvas.soft);}
    else for(int i=0;i<5&&i+linePage<int(rows.size());++i){auto& r=rows[i+linePage];float y=87+i*38;canvas.txt(hh(r.minute),18,y,width*.25f,y+22,11,canvas.soft);
        const float x=width*.26f;if(i+1<std::min(5,int(rows.size())-linePage))canvas.box(x,y+10,x+1,y+46,0,canvas.line);
        canvas.dot(x+.5f,y+10,3,r.type==0?canvas.violet:r.type==1?canvas.mint:canvas.cyan);canvas.txt(r.title,x+12,y-2,width-15,y+19,13,canvas.white,true);canvas.txt(r.sub,x+12,y+18,width-15,y+34,10.5f,canvas.soft);}
}

static void DrawWidgetCell(auto& canvas, int& d, int& start, float& cell) {
    for(int i=0;i<7;++i){int n=shift(start,i);auto t=date(n);float x=16+i*cell;
        canvas.txt(fmt(t,L"ddd"),x,75,x+cell,94,10,canvas.soft,false,Align::Center);
        float cx=x+cell/2;if(n==d)canvas.dot(cx,110,15,canvas.violet);canvas.txt(std::to_wstring(t.wDay),x,95,x+cell,125,13,n==d?D2D1::ColorF(canvas.darkInk?0xFFFFFF:0x0E233B):canvas.white,true,Align::Center);
        if(!ForDay(n).empty())canvas.dot(cx,132,2,n==d?canvas.violet:canvas.mint);
    }
}

static void DrawTimerRows(float& width, auto& canvas, const bool& error) {
    auto& m=meter();int dayKey=key(today());Meter::Day ds;bool on;{std::lock_guard lock(m.mx);on=m.accept;if(auto it=m.time.find(dayKey);it!=m.time.end())ds=it->second;}
    int seconds=total(ds);canvas.head(L"스크린 타임","timer");canvas.txt(L"오늘",18,48,width-20,70,12,canvas.soft);canvas.txt(span(seconds),18,69,width-16,107,28,canvas.white,true);
    const float left=19,right=width-18;float bw=(right-left)/24;
    std::map<wstring,int> byApp;for(int i=0;i<24;++i){int sum=0;for(auto& [n,s]:ds[i]){sum+=s;byApp[n]+=s;}
        canvas.box(left+bw*i,164-std::clamp(sum/3600.f,0.f,1.f)*47,left+bw*i+std::max(2.f,bw-3),164,2,canvas.violet);}
    canvas.box(left,164,right,165,0,canvas.line);canvas.txt(L"00",left,167,58,183,10,canvas.soft);canvas.txt(L"12",width*.47f,167,width*.55f,183,10,canvas.soft);canvas.txt(L"24",width-48,167,right,183,10,canvas.soft,false,Align::Trailing);
    vector<std::pair<wstring,int>> ranked(byApp.begin(),byApp.end());std::sort(ranked.begin(),ranked.end(),[](auto& a,auto& b){return a.second>b.second;});
    if(!ranked.empty()){for(int i=0;i<std::min(3,int(ranked.size()));++i){float y=193+24*i;canvas.dot(22,y+10,3,i==0?canvas.violet:canvas.soft);
        canvas.txt(ranked[i].first,32,y,width*.62f,y+21,12,canvas.white);canvas.txt(span(ranked[i].second),width*.62f,y,width-18,y+21,12,canvas.soft,false,Align::Trailing);}}
    else canvas.txt(on?L"활성 앱 사용량이 쌓이면 표시됩니다":L"동의하기 전에는 사용량을 수집하지 않습니다",18,195,width-18,238,12,canvas.soft);
    canvas.rule(276);canvas.txt(error?uiError:on?L"기록 중지":L"로컬 기록 시작",18,281,width*.68f,311,13,on?canvas.soft:canvas.violet,true);
    canvas.txt(L"삭제",width*.74f,281,width-18,311,12,canvas.soft,false,Align::Trailing);
}

void Draw(ID2D1DeviceContext* dc,const std::string& k,float w,float h,D2D1_COLOR_F foreground){
    Paint v(dc,w,foreground);if(!v.b)return;auto chev=[&](float x,float y,bool right){v.icon(right?"chevron":"back",x,y,v.soft,12);};
    const bool error=errorUntil>GetTickCount64();
    if(k=="calendar"){
        auto d=chosen();auto st=date(d);v.head(L"캘린더","calendar");
        v.txt(fmt(st,L"yyyy MMM"),18,42,w-100,68,20,v.white,true);chev(w-65,55,false);chev(w-29,55,true);
        int start=shift(d,-(st.wDayOfWeek+6)%7);float cell=(w-32)/7;
        DrawWidgetCell(v, d, start, cell);
        v.rule(143);auto list=ForDay(d);v.txt(d==key(today())?L"오늘의 일정":fmt(st,L"MMM d, ddd"),18,149,w-50,170,11,v.soft,true);
        if(list.empty())v.txt(L"이 날짜에 등록된 일정이 없습니다",18,182,w-18,218,13,v.soft);
        agendaPage=std::clamp(agendaPage,0,std::max(0,int(list.size())-3));
        for(int i=0;i<3 && i+agendaPage<int(list.size());++i){auto& a=*list[i+agendaPage];float y=170+i*28;
            v.box(18,y+4,21,y+23,1.5f,v.violet);v.txt(a.all?L"종일":hh(a.minute),29,y,w*.3f,y+26,12,v.soft,true);v.txt(a.title,w*.30f,y,w-19,y+26,13,v.white,true);}
        v.rule(260);v.txt(error?uiError:L"+  일정",18,265,error?w-18:w*.38f,298,13,error?v.soft:v.violet,true);
        if(!error){v.txt(L"오늘",w*.40f,265,w*.61f,298,12,v.soft,false,Align::Center);v.txt(L"ICS 가져오기",w*.64f,265,w-18,298,12,v.soft,false,Align::Trailing);}
    }else if(k=="todo"){
        v.head(L"할 일","clipboard");v.txt(std::to_wstring(tasks.size())+L"개 남음",18,40,w-92,74,24,v.white,true);
        v.txt(showDone?L"완료 ✓":L"진행 중",w-99,42,w-18,70,12,showDone?v.mint:v.cyan,true,Align::Trailing);
        const int count=int(showDone?done.size():tasks.size());taskPage=std::clamp(taskPage,0,std::max(0,count-5));v.rule(81);
        if(count==0)v.txt(showDone?L"완료한 항목이 없습니다":L"할 일이 없습니다",19,96,w-18,138,14,v.soft);
        for(int i=0;i<5&&i+taskPage<count;++i){float y=89+i*26;auto text=showDone?done[i+taskPage].text:tasks[i+taskPage];v.b->SetColor(showDone?v.mint:v.soft);
            dc->DrawEllipse(D2D1::Ellipse({26,y+12},7,7),v.b.Get(),1.3f);if(showDone)v.dot(26,y+12,3,v.mint);
            v.txt(text,44,y,w-17,y+25,13,showDone?v.soft:v.white);}
        v.rule(224);v.txt(error?uiError:L"+  할 일 추가",18,229,w-18,257,13,error?v.soft:v.cyan,true);
    }else if(k=="apps"){
        auto& m=meter();vector<CpuRow> rows;double use=-1;{std::lock_guard lock(m.mx);rows=m.rank;use=m.cpu;}
        v.head(L"프로세서","task-manager");v.txt(use<0?L"—":std::to_wstring(int(std::round(use)))+L"%",18,43,w-75,83,31,v.white,true);
        v.txt(L"전체 CPU",w-103,52,w-18,76,12,v.soft,false,Align::Trailing);v.rule(91);
        v.txt(L"앱별 CPU 사용량",18,98,w-18,120,11,v.soft,true);
        appPage=std::clamp(appPage,0,std::max(0,int(rows.size())-5));
        if(rows.empty())v.txt(use<0?L"두 번째 샘플을 기다리는 중":L"현재 측정 가능한 사용량 없음",18,130,w-18,171,13,v.soft);
        DrawWidgetRows(w, v, rows);
    }else if(k=="screentime"){
        DrawTimerRows(w, v, error);
    }else if(k=="timeline"){
        int d=chosen();v.head(L"하루 타임라인","calendar");v.txt(fmt(date(d),L"MMM d, ddd"),18,45,w-90,78,21,v.white,true);chev(w-65,60,false);chev(w-29,60,true);
        auto rows=Lines(d);linePage=std::clamp(linePage,0,std::max(0,int(rows.size())-5));
        DrawRowText(w, v, rows);
    }
}
bool Wheel(const std::string& k,int steps){
    if(!steps||!Handles(k))return false;
    int* p=k=="calendar"?&agendaPage:k=="todo"?&taskPage:k=="apps"?&appPage:k=="timeline"?&linePage:nullptr;if(!p)return false;
    *p=std::max(0,*p-(steps>0?1:-1));return true;
}
static bool PressTaskRow(float& x, float& y, float& width, HWND& owner) {
    if(y>=37&&y<80&&x>width-105){showDone=!showDone;taskPage=0;return true;}
    if(y>=225){DialogValue d{L"할 일 추가",L"새 할 일",L"",L"",false};if(!Prompt(owner,d))return true;
        if(!LoadTasks()||tasks.size()>=50){Note(L"50개까지 저장할 수 있습니다");return true;}auto next=tasks;next.push_back(d.value);
        if(SaveTasks(next)){tasks=std::move(next);showDone=false;taskPage=std::max(0,int(tasks.size())-5);}else Note(L"저장하지 못했습니다");
    }else if(y>=89&&y<219 && x>=12 && x<width-14){
        int idx=taskPage+int((y-89)/26);wstring expected;
        if(showDone&&idx<int(done.size()))expected=done[idx].text;else if(!showDone&&idx<int(tasks.size()))expected=tasks[idx];
        if(expected.empty()||!LoadTasks())return true;auto old=tasks;auto next=tasks;auto ds=done;
        if(showDone){if(idx>=int(ds.size())||ds[idx].text!=expected||next.size()>=50)return true;next.push_back(expected);ds.erase(ds.begin()+idx);}
        else{if(idx>=int(next.size())||next[idx]!=expected)return true;next.erase(next.begin()+idx);auto t=today();
            ds.insert(ds.begin(),{expected,key(t),t.wHour*60+t.wMinute});if(ds.size()>100)ds.resize(100);}
        if(SaveTasks(next)){if(SaveDone(ds)){tasks=std::move(next);done=std::move(ds);}else{SaveTasks(old);LoadTasks();Note(L"변경을 저장하지 못했습니다");}}else Note(L"변경을 저장하지 못했습니다");
    }
    return false;
}

bool Press(const std::string& k,float x,float y,float w,HWND owner){
    if(!Handles(k))return false;
    if(k=="calendar"){
        if(y>=38&&y<=74&&x>w-84){selected=shift(chosen(),x>w-47?7:-7);agendaPage=linePage=0;return true;}
        if(y>=75&&y<=142&&x>=16&&x<w-16){auto d=chosen();auto t=date(d);selected=shift(d,-int((t.wDayOfWeek+6)%7)+std::clamp(int((x-16)/((w-32)/7)),0,6));agendaPage=linePage=0;return true;}
        if(y>=170 && y<254){
            auto before=ForDay(chosen());int idx=agendaPage+int((y-170)/28);if(idx>=int(before.size()))return true;
            const Agenda old=*before[idx];DialogValue d{L"로컬 일정 편집",fmt(date(chosen()),nullptr)+L"  ·  일정 제목",old.title,old.all?L"":hh(old.minute),true,true,false,old.all};
            if(!Prompt(owner,d)||!LoadAgenda())return true;auto next=events;
            auto found=std::find_if(next.begin(),next.end(),[&](const auto& a){return a.day==old.day&&a.minute==old.minute&&a.all==old.all&&a.title==old.title;});if(found==next.end())return true;
            if(d.deleted)next.erase(found);else{found->title=d.value;found->all=d.clock.empty();int minute=found->all?0:std::stoi(d.clock.substr(0,2))*60+std::stoi(d.clock.substr(3));
                if(minute!=found->minute)found->end=-1;found->minute=minute;}
            if(SaveAgenda(next)){sortAgenda(next);events=std::move(next);}else Note(L"일정을 변경하지 못했습니다");return true;
        }
        if(y>=262){
            if(x>w*.61f){Import(owner);return true;}if(x>=w*.38f){selected=key(today());agendaPage=linePage=0;return true;}
            auto now=today();DialogValue d{L"로컬 일정 추가",fmt(date(chosen()),nullptr)+L"  ·  일정 제목",L"",hh(now.wHour*60+now.wMinute),true};
            if(!Prompt(owner,d))return true;if(!LoadAgenda()||events.size()>=1000){Note(L"일정 저장소를 확인해 주세요");return true;}
            auto next=events;next.push_back({chosen(),std::stoi(d.clock.substr(0,2))*60+std::stoi(d.clock.substr(3)),-1,d.value,false});
            if(SaveAgenda(next)){sortAgenda(next);events=std::move(next);}else Note(L"저장하지 못했습니다");
        }
    }else if(k=="todo"){
        if (PressTaskRow(x, y, w, owner)) return true;
    }else if(k=="timeline"){
        if(y>=38&&y<=80&&x>w-86){selected=shift(chosen(),x>w-47?1:-1);agendaPage=linePage=0;}
    }else if(k=="screentime" && y>=276){
        auto& m=meter();m.Load();bool on;{std::lock_guard lock(m.mx);on=m.accept;}
        if(x>w*.72f){if(MessageBoxW(owner,L"이 기기의 사용 시간 기록을 삭제하고 수집을 중지할까요?",L"스크린 타임",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES&&!m.Enable(false,true))Note(L"디스크의 기록을 지우지 못했습니다");}
        else if(on){if(!m.Enable(false,false))Note(L"지금은 중지했지만 설정 저장에 실패했습니다");}
        else if(MessageBoxW(owner,L"활성 앱의 프로세스 이름과 사용 시간을 이 기기에 7일간 저장합니다. 창 제목, 웹 주소, 입력 내용은 읽지 않습니다. 1분 이상 입력이 없거나 잠겨 있으면 기록하지 않습니다. 기록을 시작할까요?",L"로컬 스크린 타임",MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)==IDYES)
            if(!m.Enable(true,false))Note(L"사용 기록을 저장하지 못했습니다");
    }
    return true;
}
bool Check(std::string& report){
    bool ok=true;auto expect=[&](bool v,const char* name){report+=(v?"PASS ":"FAIL ")+std::string(name)+"\n";ok&=v;};
    expect(Handles("calendar")&&Handles("todo")&&Handles("timeline")&&Handles("apps")&&Handles("screentime")&&!Handles("weather"),"five independent local widget kinds");
    expect(shift(20240229,1)==20240301&&shift(20260301,-1)==20260228,"date strip crosses leap and month boundaries");
    int skip=0;auto rows=parseIcs(L"BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nDTSTART;VALUE=DATE:20261209\r\nSUMMARY:Design\\, review\r\nEND:VEVENT\r\nBEGIN:VEVENT\r\nDTSTART:20261210T103000\r\nSUMMARY:Local\r\n time\r\nEND:VEVENT\r\nBEGIN:VEVENT\r\nDTSTART:20261209T100000\r\nRRULE:FREQ=DAILY\r\nSUMMARY:No expansion\r\nEND:VEVENT\r\nEND:VCALENDAR",skip);
    expect(rows.size()==2&&rows[0].all&&rows[0].title==L"Design, review"&&rows[1].minute==630&&rows[1].title==L"Localtime"&&skip==1,"ICS all-day, local time, folded title, escapes and explicit recurring exclusions");
    int d=0,minute=0;bool all=false;
    expect(!stamp(L"DTSTART",L"20260230T120000",d,minute,all)&&!stamp(L"DTSTART",L"20261209T250000",d,minute,all),"invalid dates or clock values are not imported");
    expect(!stamp(L"DTSTART;TZID=Mars/Unknown",L"20261209T120000",d,minute,all),"an unknown timezone is not silently treated as local");
    Meter::Day hrs;hrs[10][L"App A"]=120;hrs[10][L"App B"]=60;hrs[11][L"App A"]=9;
    expect(total(hrs)==189,"screen-time bars sum only observed foreground seconds");
    expect(Height("calendar")!=Height("screentime")&&Wheel("calendar",1)&&!Wheel("screentime",1),"source-specific geometry and scrolling");
    return ok;
}
}
