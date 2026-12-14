'use strict';
const html=document.documentElement, root=document.querySelector('#root');
const panelMode=html.dataset.mode==='panel',popup=html.dataset.mode==='popup',upper=html.dataset.mode==='status';
const dock=html.dataset.mode==='dock', verify=html.dataset.verify==='yes';
const post=(action,data={})=>window.ipc.postMessage(JSON.stringify({action,...data}));
const esc=s=>String(s).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const icon=name=>`<i aria-hidden="true">${name}</i>`;
const mark=`<svg class="mark" viewBox="0 0 48 48" aria-hidden="true">
<path fill="currentColor" d="M24 4a20 20 0 1 0 20 20A16 16 0 1 1 24 4Z"/>
<path fill="currentColor" d="M32 3c1.6 8.4 4.6 11.4 13 13-8.4 1.6-11.4 4.6-13 13-1.6-8.4-4.6-11.4-13-13C27.4 14.4 30.4 11.4 32 3Z"/></svg>`;
const palettes=[
    ['아이리스','#6543ba','#cfbdff','#e9dfff','#ffbdaf','#f9f6ff','#1d1828'],
    ['바다','#115ea7','#a5caff','#d2e5ff','#a4e5d2','#f6f9ff','#141d29'],
    ['민트','#046957','#84d8c3','#a3f3da','#ffe397','#effbf5','#101e1b'],
    ['살구','#993f20','#ffb59c','#ffdbcc','#ffdf82','#fff7f2','#271914'],
    ['로즈','#a03768','#ffafd2','#ffd8e7','#e0c0ff','#fff6f9','#291721'],
    ['흑연','#495865','#b6c9db','#dce6ef','#b7dad2','#f7f9fb','#191d21']
];
const pages={
    find:['search','앱 찾기'],style:['palette','디자인'],bar:['dock_to_bottom','작업 표시줄'],
    pins:['keep','고정 앱'],tools:['tune','빠른 설정'],notices:['notifications','알림 센터'],about:['info','앱 정보']
};
let state, opts, page='style', links=null, query='', tick, noticeTimer, previous='';
function toast(s){
    const el=document.querySelector('#notice');
    el.textContent=s;
    el.classList.add('show');
    clearTimeout(noticeTimer);
    noticeTimer=setTimeout(()=>el.classList.remove('show'),2800);
}
function apply(){
    const dark=opts.theme==='system'?state.dark:opts.theme==='dark';
    const [,base,light,tint,accent,paper,night]=themePalette();
    html.classList.toggle('dark',dark);
    html.classList.toggle('reduce',opts.reduce||state.reduced);
    if(reduced())document.getAnimations().forEach(a=>{if(a.effect.getTiming().iterations!==Infinity)a.finish();});
    const tokens={primary:dark?light:base, on:dark?night:'#fff', paper:dark?night:paper,
        ink:dark?paper:night, tint, accent, base, light, height:[56,64,76][opts.size]+'px'};
    for(const [name,value] of Object.entries(tokens))html.style.setProperty('--'+name,value);
}
function avatar(item){
    return item.icon?`<img alt="" draggable="false" src="${esc(item.icon)}">`:icon('window');
}
function button(action,label,symbol,id='',extra=''){
    return `<button data-act="${action}" data-id="${id}" title="${esc(label)}" aria-label="${esc(label)}" ${extra}>${icon(symbol)}</button>`;
}
function timeParts(now,format12,seconds){
    const hours=now.getHours();
    const hour=format12?(hours%12||12):String(hours).padStart(2,'0');
    const suffix=now.toTimeString().slice(2,seconds?8:5);
    return {time:hour+suffix,period:format12?(hours<12?'오전':'오후'):'',
        date:`${now.getMonth()+1}월 ${now.getDate()}일 (${'일월화수목금토'[now.getDay()]})`};
}
function clock(){
    clearTimeout(tick);
    const el=document.querySelector('.clock');
    if(!el)return;
    const now=new Date();
    const parts=timeParts(now,opts.hour12,opts.seconds);
    el.querySelector('strong').textContent=parts.time;
    el.querySelector('.period').textContent=parts.period;
    if(opts.date)el.querySelector('small').textContent=parts.date;
    const ms=opts.seconds?1000:60000;
    tick=setTimeout(clock,ms-Date.now()%ms+5);
}
function update(data){
    const initial=!state;
    const optionsChanged=!initial && JSON.stringify(opts)!==JSON.stringify(data.options);
    state=data;
    opts=data.options;
    apply();
    if(initial){
        if(panelMode) {
            const nav=Object.entries(pages).map(([id,[sym,label]])=>`<button data-page="${id}" title="${label}">${icon(sym)}<span>${label}</span></button>`).join('');
            root.innerHTML=`<aside><div class="brand">${mark}<span>Lunetra</span></div><nav>${nav}</nav>
            <button data-act="quit" title="Lunetra 종료">${icon('power_settings_new')}<span>종료</span></button></aside><main></main>
            <dialog><h2></h2><p></p><form method="dialog"><button value="cancel">취소</button><button class="filled" value="ok"></button></form></dialog>`;
            go(page);
        }
    }
    if(upper)renderTop();
    else if(popup){
        if(initial)paintFlyout();
        else if(flyPage==='find')results();
        else if(flyPage==='group')paintFlyout();
        liveUpdate(statusData);
    }
    else if(dock)refreshBar();
    else if(optionsChanged)render(false);
    else sync();
    if(initial && (upper||dock))post('rendered');
    if(initial && verify){
        document.fonts.ready.then(()=>setTimeout(()=>{
            const el=document.querySelector(dock?'.strip':upper?'.statusbar':popup?'header h1':'main h1');
            const ok=!!el && el.offsetWidth>0 && document.fonts.check('24px Symbols') && document.fonts.check('16px Roboto')
                && (!(dock||upper)||Math.abs(el.offsetHeight-innerHeight)<=1);
            post('checked',{ok,width:innerWidth,height:innerHeight,content:el?.offsetHeight});
        },150));
    }
}
function refreshBar(){
    const region=dock?root:document.querySelector('.preview');
    if(!region)return;
    if(drag)return;
    const fragment=shelf(!dock);
    if(!dock){
        const previewTop=document.querySelector('.previewTop');
        const fragmentTop=opts.status?statusBar(true):'';
        if(previewTop&&previewTop._top!==fragmentTop){previewTop.innerHTML=fragmentTop;previewTop._top=fragmentTop;}
        liveUpdate(statusData);
    }
    if(region._bar!==fragment){
        const x=region.querySelector('.items')?.scrollLeft||0;
        region.innerHTML=fragment;
        region._bar=fragment;
        const items=region.querySelector('.items');
        if(items){
            items.scrollLeft=x;
            items.onwheel=e=>{if(items.scrollWidth>items.clientWidth){items.scrollLeft+=e.deltaY;e.preventDefault();}};
        }
    }
    indicators();
    region.dataset.align=opts.align;
    region.classList.toggle('top',opts.top&&!opts.status);
    clock();
}
function go(key){
    if(!pages[key])return;
    page=key;
    if(!state)return;
    moveIndicator(root.querySelector('[aria-current="page"]'),root.querySelector('[data-page="'+key+'"]'));
    document.querySelectorAll('[data-page]').forEach(b=>{
        b.setAttribute('aria-label',pages[b.dataset.page][1]);
        b.setAttribute('aria-current',b.dataset.page===page?'page':'false');
    });
    render(true);
}
function render(enter){
    const main=document.querySelector('main');
    const section={style:appearance,bar:layout,pins:pinned,find:finder,tools:tools,notices,about:about}[page]();
    main.innerHTML=`<article class="${enter?'enter':''}"><h1>${pages[page][1]}</h1>${section}</article>`;
    if(enter)main.scrollTop=0;
    previous='';
    sync();
    liveUpdate(statusData);
    activatePage(page);
    if(page==='find')wireSearch(main);
}
function sync(){
    refreshBar();
    document.querySelectorAll('[data-opt]').forEach(b=>{
        const key=b.dataset.opt;
        if(b.getAttribute('role')==='switch')b.setAttribute('aria-checked',opts[key]);
        else b.setAttribute('aria-pressed',!(key==='palette'&&opts.wallpaper)&&opts[key]===JSON.parse(b.dataset.val));
    });
    for(const key of ['seconds','date']){
        const b=document.querySelector(`[data-opt="${key}"]`);
        if(b)b.disabled=!opts.clock;
    }
    document.querySelectorAll('[data-opt="top"]').forEach(b=>b.disabled=opts.status);
    const recovery=root.querySelector('.recovery');
    if(recovery)recovery.hidden=!opts.replace;
    if(page==='pins')drawPins();
    if(page==='find')results();
}
function group(key,label,variants){
    return `<div role="group" class="group" aria-label="${label}">${variants.map(([value,text,sym])=>
        `<button data-opt="${key}" data-val='${JSON.stringify(value)}'>${sym?icon(sym):''}${text}</button>`).join('')}</div>`;
}
function row(sym,label,sub,control){
    return `<div class="row">${icon(sym)}<div><strong>${label}</strong>${sub?`<small>${sub}</small>`:''}</div>${control}</div>`;
}
function toggle(key,sym,label,sub=''){
    return row(sym,label,sub,`<button class="switch" role="switch" data-opt="${key}" aria-label="${label}"><span>${icon('check')}</span></button>`);
}
function preview(){
    const points=Array.from({length:48},(_,i)=>{
        const k=i*Math.PI/24,r=i%2?48:62;
        return [592+r*Math.cos(k),67+r*Math.sin(k)].join(',');
    }).join(' ');
    return `<div class="scene" aria-label="작업 표시줄 미리보기">
        <svg aria-hidden="true" viewBox="0 0 740 186" preserveAspectRatio="xMidYMid slice">
        <rect width="740" height="186" fill="var(--sky)"/>
        <polygon fill="var(--accent)" points="${points}"/>
        <circle cx="592" cy="67" r="40" fill="var(--sun)"/>
        <path d="M0 96Q79 -7 205 57T430 88Q572 35 740 124V186H0Z" fill="var(--far)"/>
        <path d="M0 38Q60 18 156 104Q252 184 451 81Q538 36 645 105T740 91V186H0Z" fill="var(--hill)"/>
        <path d="M0 134Q113 70 271 132T569 119Q639 75 740 51V186H0Z" fill="var(--near)"/>
        <path d="M0 150Q70 92 179 154T428 166T740 145V186H0Z" fill="var(--base)"/>
        <g fill="var(--sun)"><path id="spark" d="M135 20q2 12 13 13-11 2-13 13-2-11-13-13 11-2 13-13"/>
        <path d="M310 42q2 9 9 9-7 2-9 9-2-7-9-9 7-2 9-9M458 12q1 8 8 8-7 2-8 8-1-7-8-8 7-1 8-8"/></g>
        </svg><div class="previewTop"></div><div class="preview"></div></div>`;
}
function appearance(){
    const colors=palettes.map(([name,base,light,tint,accent],n)=>`<button class="swatch" data-opt="palette" data-val="${n}" aria-label="${name}" title="${name}"
        style="--swatch:conic-gradient(${base} 0 25%,${accent} 25% 50%,${light} 50% 75%,${base} 75%)">${icon('check')}</button>`).join('');
    return preview()+`<h2>색상 모드</h2>${group('theme','색상 모드',[['system','시스템','computer'],['light','라이트','light_mode'],['dark','다크','dark_mode']])}
    <h2>색상 팔레트</h2>${toggle('wallpaper','palette','배경화면 색상 사용','직접 색상을 고르면 자동 적용이 꺼집니다.')}<div class="colors" role="group" aria-label="색상 팔레트">${colors}</div>
    <h2>모션</h2>${toggle('reduce','animation','동작 줄이기',state.reduced?'Windows에서 동작 줄이기가 켜져 있습니다.':'버튼과 화면 전환 애니메이션을 생략합니다.') }`;
}
function layout(){
    return preview()+`<h2>데스크톱</h2>
    ${state.failed?'<p role="alert">작업 표시줄을 대체할 수 없어 Windows 표시줄을 유지합니다.</p>':''}
    <section>${toggle('replace','desktop_windows','Windows 작업 표시줄 대체','기본 모니터에 적용합니다. Ctrl+Alt+Shift+L로 종료하고 복구할 수 있습니다.')}
    ${toggle('status','dock_to_bottom','상단 상태 표시줄','시계와 시스템 상태를 위에, 앱을 아래에 표시합니다.')}
    ${toggle('autohide','visibility','작업 표시줄 자동 숨기기','화면 가장자리로 포인터를 이동하면 다시 나타납니다.')}
    ${toggle('media','music_note','미디어 제목 및 재생 제어')}
    ${toggle('metrics','memory','상단에 CPU와 RAM 사용량 표시')}</section>
    <p class="recovery"><button class="tonal" data-act="peek">${icon('visibility')}기본 표시줄 10초 복구</button></p>
    <h2>위치</h2><div class="position">
    ${group('top','가장자리',[[true,'위','arrow_upward'],[false,'아래','arrow_downward']])}
    ${group('align','정렬',[[0,'왼쪽'],[1,'가운데'],[2,'오른쪽']])}</div>
    <h2>크기</h2>${group('size','크기',[[0,'작게'],[1,'기본'],[2,'크게']])}
    <h2>창 동작</h2><section>${toggle('running','window','실행 중인 창 표시','고정 앱 옆에 열린 창을 표시합니다.')}
    ${toggle('previews','visibility','마우스를 올리면 창 미리보기')}
    ${toggle('minimize','expand_more','활성 창을 다시 클릭하면 최소화')}
    ${toggle('fullscreen','fullscreen','전체 화면에서 숨기기')}</section>
    <h2>시계</h2>${group('hour12','시간 형식',[[true,'12시간제'],[false,'24시간제']])}<section class="clockOptions">${toggle('clock','update','시간 표시')}${toggle('date','calendar_today','날짜와 요일 표시')}${toggle('seconds','update','초 표시')}</section>`;
}
function listItem(t,action,id,controls){
    return `<div class="entry"><button class="target" data-act="${action}" data-id="${id}" title="${esc(t.name)}">${avatar(t)}<span>${esc(t.name)}</span></button>${controls}</div>`;
}
function pinned(){
    return `<p>앱을 클릭하면 새로 실행됩니다. 화살표로 표시 순서를 바꿀 수 있습니다.</p>
    <button class="filled" data-act="choose">${icon('add')}앱 고정</button>
    <h2>고정한 앱</h2><section id="pins"></section>`;
}
function fillList(id,markup){
    if(previous===markup)return;
    const el=document.getElementById(id);
    const active=el.contains(document.activeElement)?document.activeElement.dataset:null;
    el.innerHTML=markup;
    previous=markup;
    if(active)el.querySelector(`[data-act="${active.act}"][data-id="${active.id}"]:enabled`)?.focus({preventScroll:true});
}
function drawPins(){
    fillList('pins',state.pins.map((t,n)=>listItem(t,'launch',n,
        button('up','위로','arrow_upward',n,n?'':'disabled')+button('down','아래로','arrow_downward',n,n+1===state.pins.length?'disabled':'')+
        button('remove','고정 해제','keep_off',n))).join('')||'<p>아직 고정한 앱이 없습니다.</p>');
}
function finder(){
    return `<label class="search">${icon('search')}<input type="search" placeholder="열린 창과 시작 메뉴 바로 가기 검색" aria-label="앱 검색" value="${esc(query)}"></label><div id="results"></div>`;
}
let recent=[];
function catalog(names,documents=[]){recent=documents;links=names;if(page==='find'||flyPage==='find')results();}
function initials(s){
    return Array.from(s,c=>{
        const n=c.charCodeAt(0)-44032;
        return n>=0 && n<11172?'ㄱㄲㄴㄷㄸㄹㅁㅂㅃㅅㅆㅇㅈㅉㅊㅋㅌㅍㅎ'[Math.floor(n/588)]:c;
    }).join('');
}
function keys(s){
    const head='rRseEfaqQtTdwWczxvg';
    const vowels='k o i O j p u P h hk ho hl y n nj np nl b m ml l'.split(' ');
    const tail=' r R rt s sw sg e f fr fa fq ft fx fv fg a q qt t T d w c z x v g'.split(' ');
    return Array.from(s,c=>{
        const n=c.charCodeAt(0)-44032;
        if(n>=0 && n<11172)return head[Math.floor(n/588)]+vowels[Math.floor(n/28)%21]+tail[n%28];
        const j=c.charCodeAt(0)-12623;
        if(j>=0&&j<vowels.length)return vowels[j];
        return head['ㄱㄲㄴㄷㄸㄹㅁㅂㅃㅅㅆㅇㅈㅉㅊㅋㅌㅍㅎ'.indexOf(c)]||c;
    }).join('').toLowerCase();
}
function results(){
    const q=query.trim().toLowerCase();
    const typed=keys(q);
    const match=s=>s.toLowerCase().includes(q)||initials(s).toLowerCase().includes(q)||keys(s).includes(typed);
    const docs=recent.map((name,id)=>({name,id})).filter(t=>match(t.name)).slice(0,q?12:4).map(t=>listItem(t,'recent',t.id,'')).join('');
    const pinnedApps=q?'':state.pins.map(t=>`<button data-act="${t.task?'task':'launch'}" data-id="${t.task??t.pin}" title="${esc(t.name)}">${avatar(t)}<span>${esc(t.name)}</span></button>`).join('');
    const actions=[['tools','소리 · 볼륨 믹서'],['tools','전원 관리'],['tools','Wi-Fi · 네트워크'],['tools','Bluetooth'],['tools','디스플레이 밝기'],['calendar','날짜 및 시간'],['bar','작업 표시줄'],['notices','알림 센터'],['updates','Windows 업데이트']].filter(([,label])=>q&&match(label)).map(([key,name])=>listItem({name},key,'','')).join('');
    const tasks=state.running.filter(t=>match(t.name)).map(t=>listItem(t,'task',t.task,
        t.canPin&&!t.matched?button('pinTask','앱 고정','keep',t.task):'')).join('');
    const apps=(links||[]).map((name,id)=>({name,id})).filter(t=>match(t.name)).map(t=>
        listItem(t,'link',t.id,button('pinLink','앱 고정','keep',t.id))).join('');
    fillList('results',(pinnedApps?`<div class="pinrow">${pinnedApps}</div>`:'')+
        (actions?`<h2>Lunetra 설정</h2><section>${actions}</section>`:'')+
        (tasks?`<h2>열린 창</h2><section>${tasks}</section>`:'')+
        (docs?`<h2>최근 항목</h2><section>${docs}</section>`:'')+
        (apps?`<h2>시작 메뉴</h2><section>${apps}</section>`:'')||
        (links?'<p>검색 결과가 없습니다.</p>':'<p>앱을 찾고 있습니다…</p>'));
}
function tools(){return quick();}
function about(){
    return `<div class="identity">${mark}<strong>Lunetra</strong>버전 ${html.dataset.version}</div>
    <h2>사용 방법</h2><p>달 버튼으로 앱을 찾고, 시계로 달력을 엽니다. 상단 상태 아이콘을 누르면 빠른 설정이 열립니다. 앱이 많을 때는 작업 표시줄 위에서 휠을 굴려 이동하세요. 설정은 자동으로 저장됩니다.</p>
    <p>기본 모니터에서 실행됩니다. Ctrl+Alt+Space로 앱을 찾고 Ctrl+Alt+Shift+L로 종료합니다. 작업 표시줄 설정에서 기본 표시줄을 10초간 복구할 수 있습니다.</p>
    <h2>개인정보</h2><p>창 제목, 최근 항목과 시작 메뉴 바로 가기는 이 기기에서만 사용합니다. 설정과 고정한 앱의 경로는 로컬 프로필에 저장합니다. 배경화면에서 색상을 추출하며 알림은 연결한 경우에만 읽습니다. 알림 본문은 프로필에 저장하지 않습니다.</p>
    <h2>오픈 소스</h2><p>Roboto · SIL OFL 1.1<br>Material Symbols Rounded · Apache 2.0<br>배포 폴더의 Notices에서 라이선스를 확인할 수 있습니다.</p>
    <button class="tonal" data-act="reset">${icon('restart_alt')}디자인 및 동작 초기화</button>`;
}
function confirmAction(reset){
    const dialog=document.querySelector('dialog');
    dialog.querySelector('h2').textContent=reset?'설정을 초기화할까요?':'Lunetra를 종료할까요?';
    dialog.querySelector('p').textContent=reset?'고정 앱과 순서는 유지됩니다.':'작업 표시줄이 닫힙니다. 실행 중인 앱은 계속 사용할 수 있습니다.';
    dialog.querySelector('[value="ok"]').textContent=reset?'초기화':'종료';
    dialog.onclose=()=>{if(dialog.returnValue==='ok')post(reset?'settings':'exit',reset?{options:{}}:{});};
    dialog.returnValue='';
    dialog.showModal();
}
document.addEventListener('click',e=>{
    const b=e.target.closest('button');
    if(!b||b.disabled||suppressClick)return;
    const {act,id,opt,val,page:key}=b.dataset;
    if(key)return go(key);
    if(opt){
        opts={...opts,[opt]:val===undefined?!opts[opt]:JSON.parse(val)};
        if(opt==='palette')opts.wallpaper=false;
        apply();
        sync();
        post('settings',{options:opts});
        return;
    }
    if(!act)return;
    if(controlClick(act,id,b))return;
    if(act==='player')return post('open',{page:'player',target:{width:upper?b.offsetWidth:150}});
    if(['widgets','overview','updates'].includes(act))return post('open',{page:act});
    if(panelMode&&act in pages)return go(act);
    if(['length','restart','focus'].includes(act)){
        return post('timer',{op:{length:'set',restart:'reset',focus:'toggle'}[act],id:Number(id)});
    }
    if(act==='auto')return post('settings',{options:{...opts,autohide:!opts.autohide}});
    if(act==='shortcut')return post('shortcut',{key:id});
    if(act==='group')return post('open',{page:'group',target:rowTarget(b)});
    if(act==='calendar')return post('open',{page:'calendar'});
    if(['before','after','today'].includes(act)){
        month=act==='today'?new Date():new Date(month.getFullYear(),month.getMonth()+(act==='before'?-1:1),1);
        paintFlyout();
        return;
    }
    if(act in pages)return post('open',{page:act});
    if(act==='quit'||act==='reset')return confirmAction(act==='reset');
    post(act,{id:Number(id)});
});
setupDesktop();
gestures();
document.addEventListener('keydown',e=>{
    if(dock||upper||document.querySelector('dialog[open]'))return;
    if(e.key==='Escape'&&root.querySelector('.console[data-wireless]'))return closeWireless();
    if(popup){if(e.key==='Escape')post('close');return;}
    if(e.key==='Escape')post('close');
    if(e.ctrlKey&&e.key.toLowerCase()==='f'){e.preventDefault();go('find');}
});
post('ready');
