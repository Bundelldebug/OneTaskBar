let focusState={minutes:25,seconds:1500};
function duration(total){
    const pad=n=>String(n).padStart(2,'0');
    return `${pad(Math.floor(total/60))}:${pad(total%60)}`;
}
function focusUpdate(s){
    const changed=focusState.finished!==s.finished;
    focusState=s;
    if(changed&&opts)drawInbox();
    if(!opts)return;
    const text=duration(s.seconds);
    const label=s.finished?'집중 완료':s.minutes?'집중 타이머':'스톱워치';
    const visible=s.finished||s.running||s.seconds!==s.minutes*60;
    setLive('focus',visible?`<button class="counting" data-act="widgets" title="${label}">${icon('timer')}${s.finished?label:text}</button>`:'');
    document.querySelectorAll('.focusTime').forEach(el=>el.textContent=s.finished?label:text);
    document.querySelectorAll('[data-act=focus]').forEach(el=>{
        const playing=s.running?'일시 정지':'시작';
        el.title=playing;
        el.setAttribute('aria-label',playing);
        el.querySelector('i').textContent=s.running?'pause':'play_arrow';
    });
    document.querySelectorAll('.lengths button').forEach(el=>el.setAttribute('aria-pressed',Number(el.dataset.id)===s.minutes));
}
function widgets(){
    const lengths=[0,5,15,25,50].map(n=>button('length',n?n+'분':'스톱워치','timer',n).replace(icon('timer'),n?n+'분':'스톱워치')).join('');
    const starters=state.pins.map(t=>`<button data-act="${t.task?'task':'launch'}" data-id="${t.task??t.pin}" title="${esc(t.name)}">${avatar(t)}<span>${esc(t.name)}</span></button>`).join('');
    return `<div class="focusCard">
        <div class="timerActions"><strong class="focusTime" role="timer"></strong>${controls('restart','초기화','restart_alt')}${controls('focus','시작','play_arrow')}</div>
        <div class="lengths group" role="group" aria-label="집중 시간">${lengths}</div>
        </div>
        <div class="widgetgrid">
          <div><span>CPU</span><strong data-live="cpu"></strong><meter min="0" max="100" aria-label="CPU 사용률"></meter></div>
          <div><span>메모리</span><strong data-live="ram"></strong><meter min="0" max="100" aria-label="메모리 사용률"></meter></div>
        </div>
        <div data-live="player"></div>
        <div class="quickgrid widgetActions">${controls('notices','알림 센터','notifications')}${shortcut('files','파일 탐색기','folder')}${controls('calendar','달력','calendar_today')}${controls('tools','빠른 설정','tune')}</div>
        <div class="pinrow">${starters}</div>`;
}
