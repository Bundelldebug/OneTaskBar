let coverUrl='',timerPosition,mediaStamp=0,mediaStart=0,mediaDuration=0,seeking=false;
function artwork(value){
    coverUrl=/^data:image\/(jpeg|png|webp);base64,[a-z0-9+/]+=*$/i.test(value)?value:'';
    html.style.setProperty('--cover',coverUrl?`url("${coverUrl}")`:'none');
    html.classList.toggle('hasArt',!!coverUrl);
}
function stamp(ms){
    const secs=Math.max(0,Math.floor(ms/1000));
    const pad=v=>String(v).padStart(2,'0');
    return (secs>=3600?Math.floor(secs/3600)+':':'')+Math.floor(secs/60%60).toString().padStart(secs>=3600?2:1,'0')+':'+pad(secs%60);
}
function miniPlayer(s){
    if(!opts.media||!s.track)return '';
    return `<button class="now" data-act="player" title="${esc([s.track,s.artist].filter(Boolean).join(' · '))}" aria-label="미디어 플레이어 열기">
        <span class="coverDot">${icon(s.playing?'pause':'play_arrow')}</span><span>${esc(s.track)}</span>
        <em class="meter ${s.playing?'playing':''}" aria-hidden="true"><u></u><u></u><u></u></em></button>`;
}
function playerCard(){
    const path='M0 8'+('q4 -6 8 0 t8 0 '.repeat(28));
    return `<div class="record">
        <div class="recordHead"><span class="origin">${icon('music_note')}<span></span></span>
            ${controls('tools','오디오 및 빠른 설정','headphones')}${controls('close','접기','expand_more')}</div>
        <div class="recordBody"><div><strong></strong><small></small></div>${controls('play','재생','play_arrow')}</div>
        <div class="timeline">
            <div class="trace"><div><svg viewBox="0 0 448 16" width="448" height="16" aria-hidden="true"><path d="${path}" stroke="currentColor" stroke-width="2.5" fill="none" stroke-linecap="round"/></svg></div></div>
            <input type="range" min="0" max="1" step="1" value="0" aria-label="재생 위치" disabled>
        </div>
        <div class="transport"><time class="at">0:00</time>${controls('prev','이전 곡','skip_previous')}${controls('next','다음 곡','skip_next')}<time class="endTime"></time></div>
    </div>`;
}
function progress(ms){
    const slider=root.querySelector('.timeline input');
    if(!slider)return;
    const at=Math.min(mediaDuration,Math.max(0,ms));
    slider.value=at;
    slider.parentElement.style.setProperty('--pos',mediaDuration?at/mediaDuration*100+'%':'0%');
    slider.setAttribute('aria-valuetext',stamp(at));
    root.querySelector('.at').textContent=stamp(at);
}
function updatePosition(){
    clearTimeout(timerPosition);
    if(flyPage!=='player'||seeking||!mediaDuration)return;
    const now=mediaStart+(statusData.playing?(performance.now()-mediaStamp)*(statusData.rate||1):0);
    progress(now);
    if(statusData.playing&&now<mediaDuration)timerPosition=setTimeout(updatePosition,reduced()?1000:200);
}
function bindPlayer(){
    const slider=root.querySelector('.timeline input');
    slider.oninput=()=>{seeking=true;progress(Number(slider.value));};
    slider.onpointercancel=()=>{seeking=false;updatePosition();};
    slider.onchange=()=>{
        seeking=false;
        mediaStart=Number(slider.value);
        mediaStamp=performance.now();
        post('seek',{id:mediaStart});
        updatePosition();
    };
}
function paintPlayer(s){
    const card=root.querySelector('.record');
    if(!card||card._sample===s)return;
    card._sample=s;
    const title=s.track||'재생 중인 미디어 없음';
    if(card._title!==title){
        card._title=title;
        card.querySelector('strong').textContent=title;
        card.querySelector('strong').title=title;
        arrive(card.querySelector('.recordBody>div'),10);
    }
    card.querySelector('.origin span').textContent=s.source||'미디어';
    card.querySelector('small').textContent=s.artist||'';
    card.classList.toggle('playing',!!s.playing);
    const play=card.querySelector('[data-act=play]');
    play.querySelector('i').textContent=s.playing?'pause':'play_arrow';
    play.title=s.playing?'일시 정지':'재생';
    play.setAttribute('aria-label',play.title);
    play.disabled=!s.track;
    card.querySelector('[data-act=prev]').disabled=!s.can_prev;
    card.querySelector('[data-act=next]').disabled=!s.can_next;
    const slider=card.querySelector('input');
    mediaDuration=s.duration||0;
    slider.max=mediaDuration||1;
    slider.disabled=!mediaDuration||!s.seekable;
    card.querySelector('.endTime').textContent=mediaDuration?stamp(mediaDuration):'LIVE';
    if(!seeking){
        mediaStart=s.position||0;
        mediaStamp=performance.now();
        progress(mediaStart);
        updatePosition();
    }
}
function expandRecord(el,close){
    if(reduced()){
        if(close)post('closed');
        return;
    }
    const side=Math.max(12,(el.offsetWidth-(selection.width||150))/2);
    const pill='inset(0 '+side+'px '+Math.max(0,el.offsetHeight-26)+'px '+side+'px round 24px)';
    const full='inset(0% 0% 0% 0% round 28px)';
    const animation=el.animate({clipPath:close?[full,pill]:[pill,full]},
        {...(close?effects:spatial),fill:close?'forwards':'none'});
    if(close){
        for(const child of el.querySelector('.record').children){
            child.animate({opacity:[1,0]},{duration:85,fill:'forwards'});
        }
        el.animate({opacity:[1,0]},{...fastEffects,delay:45,fill:'forwards'});
        animation.onfinish=()=>{if(el.isConnected)post('closed');};
    }else{
        el.animate({opacity:[.4,1]},fastEffects);
        arrive(el.querySelector('.recordHead'),-8,110);
        arrive(el.querySelector('.recordBody'),-18,120);
        arrive(el.querySelector('.timeline'),-14,145);
        arrive(el.querySelector('.transport'),-12,165);
    }
}
