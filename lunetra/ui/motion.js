// M3 Expressive web equivalents. Spatial motion may overshoot. Opacity never does.
const spatial={duration:500,easing:'cubic-bezier(.38,1.21,.22,1)'};
const fastSpatial={duration:350,easing:'cubic-bezier(.42,1.67,.21,.90)'};
const slowSpatial={duration:650,easing:'cubic-bezier(.39,1.29,.35,.98)'};
const effects={duration:200,easing:'cubic-bezier(.34,.8,.34,1)'};
const fastEffects={duration:150,easing:'cubic-bezier(.31,.94,.34,1)'};
const reduced=()=>opts?.reduce||state?.reduced||matchMedia('(prefers-reduced-motion:reduce)').matches;
let anchoredTop=false;
function arrive(el,y=32,delay=0){
    if(!el||reduced())return;
    el.animate([{transform:`translateY(${y}px) scale(.94)`},{transform:'none'}],{...spatial,delay,fill:'backwards'});
    el.animate({opacity:[0,1]},{...effects,delay,fill:'backwards'});
}
function enterSheet(){
    const el=root.querySelector('article');
    if(!el||reduced())return;
    el.style.transformOrigin=anchoredTop?'80% 0':'50% 100%';
    el.animate([{transform:`translateY(${anchoredTop?-28:28}px) scale(.84)`,clipPath:'inset(5% 9% round 52px)'},
        {transform:'none',clipPath:'inset(0% 0% round 0px)'}],slowSpatial);
    el.animate({opacity:[0,1]},effects);
    root.querySelectorAll('.tiles>button,.splitTile,.sliders,.actions,.widgetgrid,.focusCard').forEach((item,i)=>arrive(item,24,24*i));
}
function retire(){
    const el=root.querySelector('article');
    if(!el||reduced())return post('closed');
    el.inert=true;
    if(flyPage==='player')return expandRecord(el,true);
    el.animate({transform:['none',`translateY(${anchoredTop?-20:20}px) scale(.90)`]},{...effects,fill:'forwards'});
    const fade=el.animate({opacity:[1,0]},{...fastEffects,delay:40,fill:'forwards'});
    fade.onfinish=()=>{if(el.isConnected)post('closed');};
}
function shift(el,delta){
    if(reduced()||Math.abs(delta)<1)return;
    el.animate({translate:[`0 ${delta}px`,'0 0']},spatial);
}
function moveIndicator(from,to){
    if(!from||!to||from===to||reduced())return;
    const dy=from.getBoundingClientRect().top-to.getBoundingClientRect().top;
    to.animate([{transform:`translateY(${dy}px) scale(.87,1.14)`,borderRadius:'16px'},
                {transform:'none',borderRadius:'32px'}],{...spatial,pseudoElement:'::before'});
    to.querySelector('i').animate({transform:['rotate(-15deg) scale(.7)','none']},fastSpatial);
}
function slideAway(el,direction,done){
    if(reduced())return done();
    const from=el.style.translate||'0px 0px';
    el.style.translate='';
    el.animate({translate:[from,`${direction*110}% 0`]}, {...effects,fill:'forwards'});
    el.animate({opacity:[1,0]},{...effects,fill:'forwards'}).onfinish=done;
}
function gestures(){
    let swipe;
    document.addEventListener('pointerdown',e=>{
        if(e.button!==0)return;
        const b=e.target.closest('button:not(:disabled)');
        if(b&&!reduced()){
            const box=b.getBoundingClientRect();
            const wave=document.createElement('span');
            wave.className='wave';
            wave.setAttribute('aria-hidden','true');
            wave.style.setProperty('--origin',`${e.clientX-box.x}px ${e.clientY-box.y}px`);
            b.append(wave);
            const burst=wave.animate({clipPath:['circle(0 at var(--origin))','circle(115% at var(--origin))']},spatial);
            wave.animate({opacity:[.18,0]},{duration:480,easing:'ease-in',fill:'forwards'});
            burst.onfinish=burst.oncancel=()=>wave.remove();
        }
        const card=e.target.closest('.noticeCard');
        if(!b&&card){
            swipe={card,x:e.clientX,id:e.pointerId};
            card.setPointerCapture(e.pointerId);
        }
    });
    document.addEventListener('pointermove',e=>{
        if(swipe?.id!==e.pointerId)return;
        swipe.card.style.translate=`${e.clientX-swipe.x}px 0`;
    });
    const release=e=>{
        if(swipe?.id!==e.pointerId)return;
        const {card,x}=swipe;
        swipe=null;
        const dx=e.clientX-x;
        if(e.type==='pointerup'&&Math.abs(dx)>card.offsetWidth*.32){
            dismissCard(card,Math.sign(dx));
        }else{
            card.style.translate='';
            if(!reduced())card.animate({translate:[`${dx}px 0`,'0 0']},fastSpatial);
        }
    };
    document.addEventListener('pointerup',release);
    document.addEventListener('pointercancel',release);
    document.addEventListener('pointerup',e=>{
        const b=e.target.closest('button:not(:disabled)');
        if(b&&!reduced())b.animate({transform:['scale(.91)','none']},fastSpatial);
    });
}
