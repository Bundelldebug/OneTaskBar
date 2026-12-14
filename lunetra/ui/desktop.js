let statusData={}, flyPage='', selection={}, month=new Date(), drag=null, suppressClick=false;
const controls=(act,label,symbol)=>button(act,label,symbol);
const shortcut=(key,label,symbol)=>button('shortcut',label,symbol,key);
function grouped(){
    const all=state.running;
    const tasks=all.filter(t=>!t.matched && t.task===(t.leader??t.task));
    return [...state.pins,...(opts.running?tasks:[])].map(item=>{
        const windows=item.task?all.filter(t=>(t.leader??t.task)===item.task):[];
        return {...item,windows,active:windows.some(t=>t.active)};
    });
}
function shelf(preview){
    const items=grouped();
    const apps=items.map((t,index)=>{
        const multi=t.windows.length>1;
        const name=multi?`${t.name} · 창 ${t.windows.length}개`:t.name;
        const line=index===state.pins.length && index?'<b></b>':'';
        return line+`<button data-act="${multi?'group':t.task?'task':'launch'}" data-id="${t.task??t.pin}"
            data-index="${index}" class="app ${t.active?'active':''} ${t.task?'running':''}"
            title="${esc(name)}" aria-label="${esc(name)}">${avatar(t)}${multi?`<sup>${t.windows.length}</sup>`:''}</button>`;
    }).join('');
    return `<div class="strip" ${preview?'inert':''}>
        <div class="start">
            <button class="home" data-act="find" title="앱 찾기 · Ctrl+Alt+Space" aria-label="앱 찾기">${mark}</button>
            ${controls('overview','작업 보기','space_dashboard')}${controls('widgets','위젯','grid_view')}
        </div>
        <div class="items">${apps}</div>
        <div class="end">
            ${!opts.status && opts.clock?timeButton():''}
            <div class="desks">${shortcut('leftDesk','이전 데스크톱','chevron_left')}${shortcut('desktop','바탕 화면 표시','desktop_windows')}${shortcut('rightDesk','다음 데스크톱','chevron_right')}</div>
            ${!opts.status?alerts():''}${!opts.status?controls('tools','빠른 설정','tune'):''}
            ${controls('style','Lunetra 설정','settings')}
        </div>
    </div>`;
}
function timeButton(){
    return `<button data-format="${opts.hour12?12:24}" class="clock ${opts.seconds?'long':''}" data-act="calendar" title="달력"><span class="timeValue"><span class="period"></span><strong></strong></span>${opts.date?'<small></small>':''}</button>`;
}
function statusBar(preview=false){
    return `<div class="statusbar" ${preview?'inert':''}>
        <div class="left">${opts.clock?timeButton():controls('calendar','달력','calendar_today')}
        </div>
        <div class="center"><span data-live="focus"></span><span data-live="media"></span></div>
        <div class="right">
            <span data-live="metrics"></span>
            ${controls('input','다음 입력 언어','keyboard')}${alerts()}
            <button class="cluster" data-act="tools" aria-label="빠른 설정" data-live="cluster">${icon('tune')}</button>
        </div>
    </div>`;
}
function renderTop(){
    const fragment=statusBar();
    if(root._top!==fragment){
        root.innerHTML=fragment;
        root._top=fragment;
        clock();
    }
    liveUpdate(statusData);
    focusUpdate(focusState);
    indicators();
}
function setLive(key,fragment){
    document.querySelectorAll('[data-live="'+key+'"]').forEach(el=>{
        if(el._live!==fragment){el.innerHTML=fragment;el._live=fragment;}
    });
}
function liveUpdate(s){
    statusData=s;
    if(!opts)return;
    for(const key of ['cpu','ram']){
        setLive(key,(s[key]??0)+'%');
        const meter=root.querySelector('[data-live="'+key+'"]+meter');
        if(meter)meter.value=s[key]??0;
    }
    const net=s.network==='wired'?'computer':s.network==='wifi'?'wifi':'wifi_off';
    const vol=s.muted||s.volume===0?'volume_off':'volume_up';
    const power=s.battery!=null?icon(s.plugged?'battery_charging_full':'battery_full')+`<span>${s.battery}%</span>`:'';
    setLive('cluster',icon(net)+(s.volume!=null?icon(vol):'')+power);
    setLive('metrics',opts.metrics && s.ram?`CPU ${s.cpu}%　RAM ${s.ram}%`:'');
    const play=s.playing?'pause':'play_arrow';
    setLive('media',miniPlayer(s));
    if(flyPage==='player')paintPlayer(s);
    setLive('player',opts.media&&s.track?`<div class="player"><button class="trackButton" data-act="player">${esc(s.track)}</button>${controls('prev','이전 곡','skip_previous')}${controls('play',s.playing?'일시 정지':'재생',play)}${controls('next','다음 곡','skip_next')}</div>`:'');
    setLive('resources',s.ram?`<div class="resources"><span>CPU　${s.cpu}%</span><span>RAM　${s.ram}%</span><span>${power}</span></div>`:'');
    document.querySelectorAll('.volume').forEach(row=>{
        row.hidden=s.volume==null;
        const slider=row.querySelector('input');
        if(!slider.matches(':active'))slider.value=s.volume??0;
        slider.style.setProperty('--level',slider.value+'%');
        row.querySelector('output').value=slider.value+'%';
        row.querySelector('button i').textContent=vol;
        row.querySelector('button').setAttribute('aria-pressed',!!s.muted);
    });
}
function calendar(){
    const now=new Date(),y=month.getFullYear(),m=month.getMonth();
    const start=new Date(y,m,1).getDay(),end=new Date(y,m+1,0).getDate();
    const cells=Array.from({length:start+end},(_,i)=>{
        const d=i-start+1;
        const today=d===now.getDate()&&m===now.getMonth()&&y===now.getFullYear();
        return `<span class="${today?'today':''}">${d>0?d:''}</span>`;
    });
    return `<div class="month">${controls('before','이전 달','chevron_left')}<button data-act="today">${y}년 ${m+1}월</button>${controls('after','다음 달','chevron_right')}</div>
        <div class="days">${Array.from('일월화수목금토',d=>`<strong>${d}</strong>`).join('')}${cells.join('')}</div>
        <button class="tonal" data-act="notices">${icon('notifications')}알림 센터</button>`;
}
function flyout(key,target,top=false){
    anchoredTop=top;
    flyPage=key;
    selection=target||{};
    if(state)paintFlyout();
}
let fitObserver;
function fitSheet(){
    if(!['tools','calendar','notices','updates','clipboard'].includes(flyPage))return;
    const article=root.querySelector('article');
    let previous=0;
    fitObserver=new ResizeObserver(()=>{
        const size=article.offsetHeight;
        if(size!==previous&&article.isConnected){
            previous=size;
            if(html.dataset.verify==='no')post('fit',{page:flyPage,id:size+1});
        }
    });
    fitObserver.observe(article);
}
function paintFlyout(){
    if(!flyPage)return;
    fitObserver?.disconnect();
    clearTimeout(timerPosition);
    seeking=false;
    html.dataset.sheet=flyPage;
    if(flyPage==='player'){
        root.innerHTML='<article class="expanded" aria-label="미디어 플레이어">'+playerCard()+'</article>';
        root.scrollTop=0;
        bindPlayer();
        paintPlayer(statusData);
        expandRecord(root.querySelector('article'),false);
        return;
    }
    const headings={clipboard:'클립보드 기록',notices:'알림 센터',updates:'Windows 업데이트',overview:'작업 보기',widgets:'위젯',find:'앱 찾기',group:'열린 창',tools:'빠른 설정',calendar:'달력',menu:'작업 표시줄'};
    let body='';
    if(flyPage==='find')body=finder();
    if(flyPage==='widgets')body=widgets();
    if(flyPage==='tools')body=quick();
    if(flyPage==='clipboard')body='<p>항목을 누르면 클립보드에 복사됩니다.</p><div class="history">기록 확인 중…</div>';
    if(flyPage==='notices')body=notices();
    if(flyPage==='updates')body=updatesPanel();
    if(flyPage==='overview')body=`<section>${state.running.map(t=>listItem(t,'task',t.task,'')).join('')||'<p>열린 창이 없습니다.</p>'}</section>`;
    if(flyPage==='calendar')body=calendar();
    if(flyPage==='group'){
        body=`<section>${state.running.filter(t=>(t.leader??t.task)===selection.task).map(t=>listItem(t,'task',t.task,'')).join('')||'<p>열린 창이 없습니다.</p>'}</section>`;
    }
    if(flyPage==='menu'){
        const {pin,task,canPin}=selection;
        const action=(act,label,sym,id='')=>`<button data-act="${act}" data-id="${id}">${icon(sym)}${label}</button>`;
        body='<div class="choices">'+(pin!=null?action('remove','고정 해제','keep_off',pin):task&&canPin?action('pinTask','작업 표시줄에 고정','keep',task):action('pins','고정 앱 관리','keep'))+
            (pin!=null?action('launch','새로 실행','open_in_new',pin):action('auto',opts.autohide?'항상 표시':'자동 숨기기','visibility'))+
            action('bar','작업 표시줄 설정','tune')+'</div>';
    }
    root.innerHTML=`<article><header><h1>${headings[flyPage]}</h1>${flyPage==='tools'?controls('style','설정','settings'):''}${controls('close','닫기','close')}</header>${body}</article>`;
    liveUpdate(statusData);
    focusUpdate(focusState);
    activatePage(flyPage);
    root.scrollTop=0;
    fitSheet();
    enterSheet();
    if(flyPage==='find'){
        previous='';
        results();
        wireSearch(root);
    }
}
function wireSearch(container){
    const input=container.querySelector('input[type=search]');
    input.focus();
    input.oninput=()=>{query=input.value;results();};
    input.onkeydown=e=>{
        if(e.isComposing)return;
        const first=container.querySelector('#results button');
        if(e.key==='Enter')first?.click();
        if(e.key==='ArrowDown')first?.focus();
    };
    if(!links)post('catalog');
}
function rowTarget(button){
    const t=grouped()[Number(button?.dataset.index)];
    return t?{task:t.task,pin:t.pin,canPin:t.canPin}:{};
}
function setupDesktop(){
    document.addEventListener('contextmenu',e=>{
        e.preventDefault();
        if(dock)post('open',{page:'menu',target:rowTarget(e.target.closest('.app'))});
    });
    document.addEventListener('input',e=>{
        if(e.target.matches('input[data-control]')){
            e.target.nextElementSibling.value=e.target.value+'%';
            e.target.style.setProperty('--level',e.target.value+'%');
        }
    });
    document.addEventListener('change',e=>{
        const {control,index}=e.target.dataset;
        if(!control)return;
        const value=Number(e.target.value);
        if(control==='master')post('volume',{id:value});
        else request(control,{id:Number(index),value});
    });
    if(!dock)return;
    let hover;
    const stop=()=>{
        clearTimeout(hover);
        if(root.hasAttribute('data-hover')){
            root.removeAttribute('data-hover');
            post('leave');
        }
    };
    root.addEventListener('pointerover',e=>{
        const b=e.target.closest('.app');
        if(!b||e.pointerType==='touch'||drag||!opts.previews||b.contains(e.relatedTarget))return;
        const t=rowTarget(b);
        if(!t.task)return;
        stop();
        hover=setTimeout(()=>{
            if(!b.isConnected||drag)return;
            root.dataset.hover='true';
            post('hover',{id:t.task});
        },420);
    });
    root.addEventListener('pointerout',e=>{
        const b=e.target.closest('.app');
        if(b&&!b.contains(e.relatedTarget))stop();
    });
    root.addEventListener('pointerdown',e=>{
        stop();
        const b=e.target.closest('.app');
        if(!b||e.button!==0)return;
        const t=rowTarget(b);
        if(t.pin==null)return;
        b.setPointerCapture(e.pointerId);
        drag={b,x:e.clientX,from:t.pin,to:t.pin};
        suppressClick=false;
    });
    root.addEventListener('pointermove',e=>{
        if(!drag||Math.abs(e.clientX-drag.x)<5)return;
        suppressClick=true;
        drag.b.classList.add('dragging');
        drag.b.style.translate=(e.clientX-drag.x)+'px 0';
        const candidate=document.elementFromPoint(e.clientX,e.clientY)?.closest('.app');
        const pin=rowTarget(candidate).pin;
        if(pin!=null)drag.to=pin;
        root.querySelectorAll('.app').forEach(item=>item.classList.toggle('drop',item===candidate&&pin!=null));
    });
    const end=e=>{
        if(!drag)return;
        const {b,from,to}=drag;
        b.style.translate='';
        b.classList.remove('dragging');
        root.querySelector('.drop')?.classList.remove('drop');
        if(from!==to&&e.type==='pointerup')post('move',{id:from,to});
        drag=null;
        setTimeout(()=>suppressClick=false,0);
    };
    root.addEventListener('pointerup',end);
    root.addEventListener('pointercancel',end);
}
