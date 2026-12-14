// Only the two detail surfaces receive notification text and audio session names.
const sensors={inbox:{state:'off',items:[]},count:0};
const request=(key,data={})=>post('control',{key,...data});
function themePalette(){
    if(!opts.wallpaper||!sensors.seed)return palettes[opts.palette];
    const [r,g,b]=sensors.seed.map(channel=>{
        const c=channel/255;
        return c<=.04045?c/12.92:((c+.055)/1.055)**2.4;
    });
    // Convert sRGB to OKLab to retain hue as the tone changes.
    const l=Math.cbrt(.41222147*r+.53633254*g+.05144599*b);
    const m=Math.cbrt(.21190350*r+.68069955*g+.10739696*b);
    const s=Math.cbrt(.08830246*r+.28171884*g+.6299787*b);
    const a=1.9779985*l-2.4285922*m+.4505937*s;
    const z=.025904*l+.7827718*m-.8086758*s;
    const hue=Math.atan2(z,a)*180/Math.PI;
    const chroma=Math.min(.17,Math.hypot(a,z)*1.1+.018);
    const tone=(value,c,offset=0)=>`oklch(${value}% ${chroma*c} ${hue+offset})`;
    return ['',tone(44,1),tone(82,.72),tone(91,.38),tone(84,.8,65),tone(98,.08),tone(20,.17)];
}

function observe(key,data){
    if(key==='air')return airResponse(data);
    if(key==='error'){
        root.querySelectorAll('.noticeCard[inert]').forEach(restoreCard);
        return toast(data);
    }
    const newCount=key==='count'&&sensors.seen&&data>sensors.count;
    if(key==='count')sensors.seen=true;
    sensors[key]=data;
    if(key==='inbox')sensors.count=data.items.length;
    if(!state)return;
    if(key==='seed'&&opts.wallpaper)apply();
    if(newCount&&upper)announceCount(data);
    if(['restart','count','inbox'].includes(key))indicators();
    if(key==='inbox'||key==='restart')drawInbox();
    if(key==='restart')drawUpdate();
    if(key==='available'){
        drawUpdate();
        const b=root.querySelector('[data-act=refresh]');
        if(b?.disabled){
            b.disabled=false;
            b.innerHTML=icon('refresh')+'상태 새로고침';
            toast('방금 확인했습니다.');
        }
    }
    if(['radios','brightness','sound','plans'].includes(key))drawTools(key);
}
let bannerTimer;
function announceCount(count){
    const region=root.querySelector('.center');
    if(!region)return;
    let banner=region.querySelector('.announcement');
    if(!banner){
        banner=document.createElement('button');
        banner.className='announcement';
        banner.dataset.act='notices';
        banner.setAttribute('aria-live','polite');
        region.append(banner);
    }
    banner.innerHTML=icon('notifications')+'새 알림 · '+count+'개';
    arrive(banner,-16);
    clearTimeout(bannerTimer);
    bannerTimer=setTimeout(()=>{
        if(reduced())return banner.remove();
        banner.animate({opacity:[1,0]},fastEffects).onfinish=()=>banner.remove();
    },3600);
}
function indicators(){
    const count=sensors.count+(sensors.restart?1:0);
    const badge=count?`<sup>${count}</sup>`:'';
    setLive('bell',icon('notifications')+badge);
    setLive('restart',sensors.restart?`<button class="restartFlag" data-act="updates" title="Windows 업데이트 · 다시 시작 필요" aria-label="Windows 업데이트 · 다시 시작 필요">${icon('update')}<span>다시 시작 필요</span></button>`:'');
}
function alerts(){
    return `<span data-live="restart"></span><button data-act="notices" aria-label="알림 센터" title="알림 센터" data-live="bell">${icon('notifications')}</button>`;
}

function slider(key,label,value,index=0){
    return `<div class="level"><input type="range" min="0" max="100" value="${value}" style="--level:${value}%" data-control="${key}" data-index="${index}" aria-label="${esc(label)}"><output>${value}%</output></div>`;
}
function captureResult(ok){
    toast(ok?'주 화면을 클립보드에 복사했습니다.':'화면을 복사하지 못했습니다.');
}
function showHistory(data){
    const box=root.querySelector('.history');
    if(!box||flyPage!=='clipboard')return;
    if(data.copied)return post('close');
    box.innerHTML=data.entries?.map(item=>`<button data-act="copy" data-id="${esc(item.id)}">${icon('content_paste')}<span>${esc(item.label)}</span></button>`).join('')||
        `<p>${esc(data.message||'클립보드 기록이 비어 있습니다.')}</p>`;
    arrive(box,16);
}
function quick(){
    const tile=(key,sym,label,action)=>`<button data-act="${action||'radio'}" data-id="${key}" ${action?'':'disabled'}>
        ${icon(sym)}<span>${label}<small data-live="${key}">확인 중</small></span>${action?icon('chevron_right'):''}</button>`;
    return `<div class="console">${wirelessShell()}
        <div data-live="player"></div>
        <div class="tiles">
            ${radioTile('wifi','wifi','Wi-Fi')}${radioTile('bluetooth','bluetooth','Bluetooth')}
            ${tile('speaker','headphones','소리','sound')}${tile('power','bolt','전원','power')}
        </div>
        <div class="detail" hidden></div>
        <div class="sliders">
            <div class="luminance" data-live="brightness"></div>
            <div class="volume" hidden>${controls('mute','음소거','volume_up')}
            ${slider('master','볼륨',0)}</div>
        </div>
        <div class="actions">
            <button data-act="notices">${icon('notifications')}알림 센터</button>
            <button data-act="widgets">${icon('timer')}집중 타이머</button>
            <button data-act="updates">${icon('update')}업데이트</button>
        </div>
        ${popup?`<div class="utilities"><button data-act="clipboard">${icon('content_paste')}클립보드 기록</button>
        <button data-act="capture" title="주 화면 전체를 클립보드에 복사">${icon('screenshot_monitor')}주 화면 복사</button></div>`:'' }
        <div data-live="resources"></div>
    </div>`;
}
function drawTools(key){
    const ui=root.querySelector('.console');
    if(!ui)return;
    const {brightness,radios,sound,plans}=sensors;
    if(!key||key==='radios'){
        for(const b of ui.querySelectorAll('[data-act=radio]')){
            const k=b.dataset.id, on=radios?.[k];
            b.disabled=on==null;
            b.setAttribute('aria-pressed',String(!!on));
            if(!on)delete ui.dataset[k];
            setLive(k,radios===undefined?'확인 중':on==null?'사용 불가':on?esc(ui.dataset[k]||'켜짐'):'꺼짐');
        }
        updateRadio();
    }
    if(!key||key==='brightness'){
        setLive('brightness',icon('wb_sunny')+(brightness!=null?slider('brightness','밝기',brightness):
            `<small>${brightness===undefined?'밝기 확인 중':'이 화면은 밝기 조절을 지원하지 않습니다'}</small>`));
    }
    const selected=items=>items?.find(s=>s.selected)?.name;
    setLive('speaker',esc(selected(sound?.outputs)??(sound===undefined?'확인 중':'출력 장치 없음')));
    setLive('power',esc(selected(plans)??(plans===undefined?'확인 중':'옵션 없음')));
    const area=ui.querySelector('.detail');
    const mode=ui.dataset.mode;
    area.hidden=!mode;
    ui.querySelectorAll('.tiles>button').forEach(b=>b.setAttribute('aria-expanded',b.dataset.act===mode));
    if(!mode)return;
    const rows=(list,act)=>(list||[]).map(({name,selected},id)=>`<button data-act="${act}" data-id="${id}" aria-pressed="${selected}"><span>${esc(name)}</span>${selected?icon('check'):''}</button>`).join('')||'<p>선택할 수 있는 항목이 없습니다.</p>';
    const body=mode==='power'?`<h2>전원 관리 옵션</h2>${rows(plans,'plan')}`:
        `<h2>출력 장치</h2>${rows(sound?.outputs,'output')}<h2>앱별 볼륨</h2>${sound?.apps.map(({name,level},id)=>`<label>${esc(name)}${slider('level',name,level,id)}</label>`).join('')||'<p>오디오 세션이 없습니다.</p>'}`;
    if(area._last!==body){
        area.innerHTML=body;
        area._last=body;
    }
}
function activatePage(id){
    if(id==='tools'){
        drawTools();
        request('sound');
        request('controls');
    }
    if(id==='clipboard')post('history');
    if(id==='notices'){
        drawInbox();
        request('inbox');
    }
    if(id==='updates'){
        drawUpdate();
        request('refresh');
    }
}
function updateCard(){
    const needed=sensors.restart;
    return `<div class="systemCard ${needed?'required':''}">${icon(needed?'restart_alt':needed===false?'task_alt':'update')}
        <strong>${needed?'다시 시작이 필요합니다':needed===false?'다시 시작할 필요가 없습니다':needed===null?'상태를 확인할 수 없습니다':'업데이트 상태 확인 중'}</strong>
        <p>${needed?'작업을 저장하고 PC를 다시 시작하면 Windows 업데이트가 완료됩니다.':'설치된 Windows 업데이트의 다시 시작 상태를 1분마다 확인합니다.'}</p></div>`;
}
function drawUpdate(){
    if(!root.querySelector('[data-live=updateCard]'))return;
    setLive('updateCard',updateCard());
    const n=sensors.available;
    setLive('available',n===undefined?'로컬 업데이트 목록 확인 중…':n===null?'로컬 업데이트 목록을 읽을 수 없습니다.':'마지막 Windows 검색 기준 · 미설치 소프트웨어 업데이트 '+n+'개');
}
function updatesPanel(){
    return `<div data-live="updateCard"></div><small class="available" data-live="available" role="status"></small><button class="tonal" data-act="refresh">${icon('refresh')}상태 새로고침</button>`;
}
function notices(){
    return '<div class="inbox" aria-live="polite"></div>';
}
function drawInbox(){
    const box=root.querySelector('.inbox');
    if(!box)return;
    const {state:access,items}=sensors.inbox;
    const info={
        off:'다른 앱의 알림을 여기에 표시하려면 설치된 패키지에서 알림 접근을 허용하세요.',
        denied:'Windows에서 알림 접근이 거부되었습니다.',
        unavailable:'알림을 읽을 수 없습니다. 잠시 후 다시 시도하세요.',
        package:'다른 앱의 알림을 보려면 MSIX 패키지로 설치하세요.'
    };
    const on=access==='on';
    const connect=on?`<div class="inboxTools"><button data-act="disconnect">연결 해제</button>
        ${items.length?'<button data-act="clear">모두 지우기</button>':''}</div>`:
        `<div class="permission">${icon('notifications')}<strong>앱 알림 연결</strong><p>${info[access]}</p>
        <button class="filled" data-act="connect">알림 연결</button></div>`;
    const groups=new Map();
    for(const n of items){
        if(!groups.has(n.app))groups.set(n.app,[]);
        groups.get(n.app).push(n);
    }
    const markup=Array.from(groups,([app,list])=>`<section><h2>${esc(app)}</h2>${list.map(n=>
        `<div class="noticeCard" data-serial="${n.id}" data-time="${n.time}">
            <strong>${esc(n.title||app)}</strong>${button('dismiss','Windows에서도 알림 지우기','close',n.id)}
            <span>${esc(n.body)}</span><time>${new Date(n.time).toLocaleString('ko-KR',{month:'short',day:'numeric',hour:'2-digit',minute:'2-digit'})}</time>
        </div>`).join('')}</section>`).join('');
    const restart=sensors.restart?`<button class="alertRow" data-act="updates">${icon('update')}<span>Windows 업데이트<small>다시 시작 필요</small></span>${icon('chevron_right')}</button>`:'';
    const timer=focusState.finished?`<button class="alertRow" data-act="widgets">${icon('timer')}집중 완료</button>`:'';
    const body=restart+timer+connect+(on&&items.length?'<small>옆으로 밀거나 ×를 누르면 Windows에서도 지워집니다.</small>':'')+markup+
        (on&&!items.length&&!restart&&!timer?`<div class="empty">${icon('task_alt')}새 알림이 없습니다</div>`:'');
    if(body===box._last)return;
    const old=new Map([...box.querySelectorAll('.noticeCard')].map(el=>[el.dataset.serial,el.getBoundingClientRect().top]));
    box.innerHTML=body;
    box._last=body;
    for(const el of box.querySelectorAll('.noticeCard')){
        const y=old.get(el.dataset.serial);
        if(y==null)arrive(el,16);
        else shift(el,y-el.getBoundingClientRect().top);
    }
}
function restoreCard(card){
    card.getAnimations().forEach(a=>a.cancel());
    card.style.translate='';
    card.inert=false;
}
function dismissCard(card,direction=1){
    if(!card||card.inert)return;
    const {serial,time}=card.dataset;
    card.inert=true;
    slideAway(card,direction,()=>{
        request('dismiss',{items:[[Number(serial),Number(time)]]});
        setTimeout(()=>{if(card.isConnected)restoreCard(card);},1800);
    });
}
function controlClick(act,id,b){
    switch(act){
        case 'clipboard':post('open',{page:'clipboard'});break;
        case 'copy':post('history',{item:id});break;
        case 'capture':post('capture');break;
        case 'wireless':showWireless(id);break;
        case 'backAir':closeWireless();break;
        case 'scan':airCommand('scan');break;
        case 'airSelect':confirmDevice(Number(id));break;
        case 'radio':request(id,{value:!sensors.radios[id]});break;
        case 'output':case 'plan':request(act,{id:Number(id)});break;
        case 'power':case 'sound':{
            const ui=b.closest('.console');
            ui.dataset.mode=ui.dataset.mode===act?'':act;
            drawTools();
            if(ui.dataset.mode){
                arrive(ui.querySelector('.detail'),-18);
                request(act==='sound'?'sound':'controls');
            }
            break;
        }
        case 'refresh':
            b.disabled=true;
            sensors.available=undefined;
            drawUpdate();
            b.innerHTML=icon('refresh')+'확인 중';
            request(act);
            break;
        case 'connect':case 'disconnect':
            request(act);
            break;
        case 'dismiss':dismissCard(b.closest('.noticeCard'));break;
        case 'clear':{
            const ids=sensors.inbox.items.map(({id,time})=>[id,time]);
            const dialog=document.createElement('dialog');
            dialog.innerHTML=`<h2>알림 ${ids.length}개를 지울까요?</h2><p>Windows 알림 센터에서도 지워집니다.</p><form method="dialog"><button value="cancel" autofocus>취소</button><button class="filled" value="yes">지우기</button></form>`;
            root.append(dialog);
            dialog.onclose=()=>{
                if(dialog.returnValue==='yes')request('dismiss',{items:ids});
                dialog.remove();
            };
            dialog.showModal();
            break;
        }
        default:return false;
    }
    return true;
}
