function radioTile(key,symbol,label){
    return `<div class="splitTile">
        <button data-act="radio" data-id="${key}" aria-label="${label} 켜기 또는 끄기" disabled>${icon(symbol)}</button>
        <button data-act="wireless" data-id="${key}" aria-label="${label} 상세 설정"><span>${label}<small data-live="${key}">확인 중</small></span>${icon('chevron_right')}</button>
    </div>`;
}
function wirelessShell(){
    return '<div class="wirelessView" hidden></div>';
}
function closeWireless(){
    const ui=root.querySelector('.console[data-wireless]');
    if(!ui)return;
    const key=ui.dataset.wireless;
    delete ui.dataset.wireless;
    const view=ui.querySelector('.wirelessView');
    view.replaceChildren();
    view.hidden=true;
    view._items=null;
    ui.querySelector('[data-act=wireless][data-id="'+key+'"]').focus({preventScroll:true});
    arrive(ui,-16);
}
function showWireless(kind){
    const ui=root.querySelector('.console');
    if(!ui)return;
    const wifi=kind==='wifi';
    const label=wifi?'Wi-Fi':'Bluetooth';
    const view=ui.querySelector('.wirelessView');
    ui.dataset.wireless=kind;
    view.hidden=false;
    view._items=[];
    view._radio=undefined;
    view.innerHTML=`<header>${controls('backAir','뒤로','arrow_back')}<h2>${label}</h2>${controls('scan','목록 새로고침','refresh')}</header>
        <div class="radioLine">${icon(wifi?'wifi':'bluetooth')}<strong>${label}</strong>
        <button class="switch" role="switch" data-act="radio" data-id="${kind}" aria-label="${label}" disabled><span>${icon('check')}</span></button></div>
        <p class="airHint" role="status"></p><div class="airList"></div>`;
    ui.closest('main,#root').scrollTop=0;
    view.querySelector('button').focus({preventScroll:true});
    drawTools('radios');
    if(sensors.radios?.[kind]==null)updateRadio();
    arrive(view,22);
}
function updateRadio(){
    const ui=root.querySelector('.console[data-wireless]');
    if(!ui)return;
    const kind=ui.dataset.wireless;
    const view=ui.querySelector('.wirelessView');
    const state=sensors.radios?.[kind];
    view.querySelector('.switch').setAttribute('aria-checked',String(!!state));
    if(!state){
        view._items=[];
        view._radio=false;
        view.querySelector('.airList').replaceChildren();
        view.querySelector('[data-act=scan]').disabled=true;
        view.querySelector('.airHint').textContent=state===false?'전원을 켜면 주변을 검색합니다.':
            sensors.radios===undefined?'장치 확인 중…':'사용 가능한 무선 장치가 없습니다.';
    }else if(!view._radio){
        view._radio=true;
        airCommand('scan');
    }
}
function airCommand(op,options={}){
    const ui=root.querySelector('.console[data-wireless]');
    if(!ui)return;
    const kind=ui.dataset.wireless;
    const view=ui.querySelector('.wirelessView');
    view.querySelector('[data-act=scan]').disabled=true;
    view.querySelector('.airList').inert=true;
    view.querySelector('.airHint').textContent={
        scan:kind==='wifi'?'네트워크 검색 중… Windows 위치 권한이 필요할 수 있습니다.':'페어링된 장치와 주변 기기 검색 중…',
        join:'연결 중…', leave:'연결 해제 중…',pair:'기기가 표시하는 페어링 요청을 확인하세요.',unpair:'페어링 해제 중…'
    }[op];
    post('wireless',{kind,op,...options});
}
function airResponse(data){
    const ui=root.querySelector('.console[data-wireless]');
    if(!ui||data.kind!==ui.dataset.wireless||!sensors.radios?.[data.kind])return;
    const view=ui.querySelector('.wirelessView');
    const list=view.querySelector('.airList');
    const hint=view.querySelector('.airHint');
    const wifi=data.kind==='wifi';
    view.querySelector('[data-act=scan]').disabled=false;
    list.inert=false;
    if(data.error){
        hint.textContent=data.error;
        return;
    }
    const items=data.items||[];
    view._items=items;
    const active=items.find(item=>item.connected);
    ui.dataset[data.kind]=active?.name||'';
    setLive(data.kind,active?esc(active.name):'켜짐');
    hint.textContent=items.length?(wifi?'네트워크를 선택해 연결합니다.':'새 기기는 페어링 모드로 설정하세요.'):
        wifi?'사용 가능한 네트워크가 없습니다.':'주변에 검색되는 기기가 없습니다.';
    const groups=new Map();
    for(const item of items){
        const heading=item.connected?'연결됨':wifi?'사용 가능한 네트워크':item.paired?'페어링된 기기':'주변 기기';
        if(!groups.has(heading))groups.set(heading,[]);
        const detail=wifi?[item.security,'신호 '+item.bars+'/5',item.mhz?item.mhz+' MHz':''].filter(Boolean).join(' · '):
            (item.le?'Bluetooth LE':'Bluetooth')+' · '+(item.paired?'페어링됨':item.canPair?'페어링 가능':'검색됨');
        const symbol=wifi?'wifi':'bluetooth';
        const blocked=!wifi&&!item.paired&&!item.canPair;
        groups.get(heading).push(`<button data-act="airSelect" data-id="${item.id}" class="${item.connected?'linked':''}" ${blocked?'disabled':''}>
            ${icon(symbol)}<span><strong>${esc(item.name)}</strong><small>${esc(detail)}</small></span>
            ${icon(item.connected?'check':'chevron_right')}</button>`);
    }
    list.innerHTML=[...groups].map(([name,rows])=>`<h2>${name}</h2><section>${rows.join('')}</section>`).join('');
    arrive(list,14);
}
function confirmDevice(id){
    const ui=root.querySelector('.console[data-wireless]');
    const view=ui?.querySelector('.wirelessView');
    const item=view?._items?.find(row=>row.id===id);
    if(!item)return;
    const wifi=ui.dataset.wireless==='wifi';
    const op=wifi?(item.connected?'leave':'join'):(item.paired?'unpair':'pair');
    const action={leave:'연결 해제',join:'연결',pair:'페어링',unpair:'페어링 해제'}[op];
    const dialog=document.createElement('dialog');
    dialog.className='deviceDialog';
    const password=op==='join'&&item.secure;
    const note={
        join:password?'저장된 네트워크는 암호를 비워 두고 연결할 수 있습니다.':'이 네트워크에 연결할까요?',
        leave:'현재 네트워크와의 연결을 끊을까요?',
        pair:'이 장치와 페어링할까요?',
        unpair:'기기를 다시 사용하려면 새로 페어링해야 합니다.'
    }[op];
    dialog.innerHTML=`<h2>${esc(item.name)}</h2><p>${note}</p>
        <form method="dialog" autocomplete="off">${password?'<input type="password" autocomplete="off" aria-label="Wi-Fi 암호" maxlength="128" placeholder="암호" autofocus>':''}
        <button value="cancel" type="button">취소</button><button value="ok" class="filled">${action}</button></form>`;
    root.append(dialog);
    dialog.querySelector('[value=cancel]').onclick=()=>dialog.close('cancel');
    dialog.onclose=()=>{
        const input=dialog.querySelector('input');
        if(dialog.returnValue==='ok'&&view.isConnected&&view._items?.includes(item)){
            airCommand(op,input?{id,password:input.value}:{id});
        }
        if(input)input.value='';
        dialog.remove();
    };
    dialog.showModal();
}
