const fs = require('node:fs');
const assert = require('node:assert/strict');
const {chromium} = require('playwright');
const read = file => fs.readFileSync(file,'utf8');
const font = name => fs.readFileSync('assets/'+name+'.woff2').toString('base64');
const template = read('ui/index.html')
    .replace('/*STYLE*/',()=>read('ui/style.css')+'\n'+read('ui/desktop.css')+'\n'+read('ui/widgets.css')+'\n'+read('ui/controls.css'))
    .replace('__ROBOTO__',font('roboto'))
    .replace('__SYMBOLS__',font('symbols'))
    .replace('/*SCRIPT*/',()=>read('ui/widgets.js')+'\n'+read('ui/desktop.js')+'\n'+read('ui/controls.js')+'\n'+read('ui/motion.js')+'\n'+read('ui/app.js'));
const fixture = {
    dark:false,reduced:false,
    options:{wallpaper:true,status:true,replace:true,media:true,metrics:false,autohide:false,theme:'system',palette:0,size:1,align:1,top:false,clock:true,date:true,seconds:false,running:true,fullscreen:true,minimize:true,reduce:false},
    pins:['파일 탐색기','메모장','계산기'].map((name,pin)=>({name,pin,icon:''})),
    running:[{name:'<img src=x> 사진',task:54,active:true,canPin:true,icon:''}]
};
const nativeFixture='target/verification/fixture.json';
if(fs.existsSync(nativeFixture)){
    const pins=JSON.parse(read(nativeFixture)).pins;
    if(pins.length===3)fixture.pins=pins;
}

(async()=>{
    const browser = await chromium.launch({channel:'msedge',headless:true});
    try {
        const errors=[];
        const live={volume:42,network:'wifi',muted:false,battery:78,plugged:false,track:'달빛 산책 · Lunetra',playing:true,ram:53,cpu:7};
        for(const dpi of [1,1.25,1.5,2]){
            for(const mode of ['dock','status','popup']){
                const viewport=mode==='popup'?{width:436,height:636}:{width:1280,height:mode==='dock'?64:36};
                const page=await browser.newPage({viewport,deviceScaleFactor:dpi});
                page.on('pageerror',e=>{console.error(e.message);errors.push(e.message);});
                await page.evaluate(()=>{window.events=[];window.ipc={postMessage(raw){events.push(JSON.parse(raw));}};});
                await page.setContent(template.replace('__MODE__',mode));
                await page.evaluate(({f,live,mode})=>{
                    if(mode==='popup')flyout('tools',{});
                    f.running=[{name:'Studio',task:42,leader:42,active:true,canPin:true},{name:'자료',task:43,leader:42}];
                    update(f);
                    liveUpdate(live);
                    observe('seed',[12,142,123]);
                    observe('restart',true);
                    observe('count',2);
                    observe('radios',{wifi:true,bluetooth:false});
                    observe('brightness',65);
                    observe('sound',{outputs:[{name:'스피커',selected:true},{name:'헤드폰',selected:false}],apps:[{name:'Music',level:42}]});
                    observe('plans',[{name:'균형 조정',selected:true},{name:'절전',selected:false}]);
                },{f:fixture,live,mode});
                await page.evaluate(()=>document.fonts.ready);
                await page.waitForTimeout(560);
                if(dpi===1.5)await page.screenshot({path:'target/'+mode+'.png'});
                const bad=await page.evaluate(()=>[...document.querySelectorAll('i')].filter(i=>i.offsetWidth>28).map(i=>i.textContent));
                assert.deepEqual(bad,[]);
                assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),true);
                if(mode==='dock'){
                    assert.equal(await page.locator('.app').count(),4);
                    await page.locator('.active').click();
                    assert.equal(await page.evaluate(()=>events.at(-1).page),'group');
                    await page.locator('.active').click({button:'right'});
                    assert.equal(await page.evaluate(()=>events.at(-1).page),'menu');
                    const pins=page.locator('.app');
                    const a=await pins.nth(0).boundingBox(),b=await pins.nth(1).boundingBox();
                    await page.mouse.move(a.x+15,a.y+15);
                    await page.mouse.down();
                    await page.mouse.move(b.x+15,b.y+15,{steps:8});
                    await page.mouse.up();
                    assert.equal(await page.evaluate(()=>events.some(e=>e.action==='move'&&e.to===1)),true);
                }
                if(mode==='status'){
                    assert.equal(await page.textContent('[data-live=bell] sup'),'3');
                    await page.click('.restartFlag');
                    assert.equal(await page.evaluate(()=>events.at(-1).page),'updates');
                    await page.evaluate(()=>observe('restart',false));
                    assert.equal(await page.locator('.restartFlag').count(),0);
                    await page.evaluate(()=>observe('restart',null));
                    assert.equal(await page.locator('.restartFlag').count(),0);
                    await page.evaluate(()=>observe('count',3));
                    assert.equal(await page.locator('.announcement').count(),1);
                    await page.locator('.cluster').click();
                    assert.equal(await page.evaluate(()=>events.at(-1).page),'tools');
                    await page.locator('[data-live=bell]').click();
                    assert.equal(await page.evaluate(()=>events.at(-1).page),'notices');
                }
                if(mode==='popup'){
                    await page.click('[data-act=capture]');
                    assert.equal(await page.evaluate(()=>events.at(-1).action),'capture');
                    await page.click('[data-act=clipboard]');
                    assert.equal(await page.evaluate(()=>events.at(-1).page),'clipboard');
                    await page.evaluate(()=>flyout('clipboard',{}));
                    assert.equal(await page.evaluate(()=>events.at(-1).action),'history');
                    await page.evaluate(()=>showHistory({entries:[{id:'safe',label:'<img src=x>'}]}));
                    assert.equal(await page.locator('.history img').count(),0);
                    await page.click('[data-act=copy]');
                    assert.equal(await page.evaluate(()=>events.at(-1).item),'safe');
                    await page.evaluate(()=>flyout('tools',{}));
                    await page.click('[data-act=mute]');
                    assert.equal(await page.evaluate(()=>events.at(-1).action),'mute');
                    await page.click('[data-id=wifi]');
                    assert.deepEqual(await page.evaluate(()=>events.at(-1)),{action:'control',key:'wifi',value:false});
                    await page.press('[data-control=brightness]','ArrowRight');
                    assert.equal(await page.evaluate(()=>events.at(-1).key),'brightness');
                    await page.click('[data-act=sound]');
                    await page.click('[data-act=output][data-id="1"]');
                    assert.equal(await page.evaluate(()=>events.at(-1).key),'output');
                    await page.press('[data-control=level]','ArrowLeft');
                    assert.equal(await page.evaluate(()=>events.at(-1).key),'level');
                    await page.click('[data-act=power]');
                    await page.click('[data-act=plan][data-id="1"]');
                    assert.equal(await page.evaluate(()=>events.at(-1).key),'plan');
                    await page.evaluate(()=>flyout('updates',{},true));
                    assert.match(await page.innerText('.systemCard'),/다시 시작이 필요합니다/);
                    await page.click('[data-act=refresh]');
                    assert.equal(await page.evaluate(()=>events.at(-1).key),'refresh');
                    await page.evaluate(()=>observe('available',4));
                    assert.match(await page.innerText('.available'),/4개/);
                    assert.equal(await page.isDisabled('[data-act=refresh]'),false);
                    await page.evaluate(()=>observe('restart',null));
                    assert.match(await page.innerText('.systemCard'),/확인할 수 없습니다/);
                    const frames=await page.evaluate(()=>{
                        flyout('notices',{},true);
                        const article=document.querySelector('article');
                        const anim=article.getAnimations().find(a=>a.effect.getTiming().duration===650);
                        anim.pause();
                        const samples=[0,160,400,650].map(time=>{
                            anim.currentTime=time;
                            return article.getBoundingClientRect().width;
                        });
                        anim.finish();
                        return samples;
                    });
                    assert.ok(frames[0]<frames[1]&&frames[2]>frames[3]&&Math.abs(frames[3]-436)<1,JSON.stringify(frames));
                    await page.click('[data-act=connect]');
                    assert.equal(await page.evaluate(()=>events.at(-1).key),'connect');
                    await page.evaluate(()=>{
                        observe('restart',true);
                        observe('inbox',{state:'on',items:[
                            {app:'캘린더',id:12,time:1784000000000,title:'오후 일정',body:'디자인 리뷰 · 15:00'},
                            {app:'캘린더',id:15,time:1783999800000,title:'이번 주',body:'프로젝트 계획 정리'},
                            {app:'메시지',id:16,time:1783999600000,title:'지우',body:'오늘 찍은 사진을 보냈어요.'}
                        ]});
                    });
                    await page.waitForTimeout(680);
                    if(dpi===1.5)await page.screenshot({path:'target/inbox.png'});
                    assert.equal(await page.locator('.inbox section').count(),2);
                    const card=await page.locator('.noticeCard').first().boundingBox();
                    await page.mouse.move(card.x+50,card.y+40);
                    await page.mouse.down();
                    await page.mouse.move(card.x+225,card.y+40,{steps:4});
                    await page.mouse.up();
                    await page.waitForFunction(()=>events.at(-1).key==='dismiss',null,{timeout:1500});
                    assert.deepEqual(await page.evaluate(()=>events.at(-1).items),[[12,1784000000000]]);
                    await page.click('[data-act=clear]');
                    await page.click('dialog .filled');
                    await page.waitForFunction(()=>events.at(-1).items?.length===3,null,{timeout:1500});
                    await page.evaluate(()=>observe('inbox',{state:'on',items:[{id:1,time:11,app:'<img>',title:'<script>',body:'<img src=x>'}]}));
                    assert.equal(await page.locator('.inbox img,.inbox script').count(),0);
                    await page.evaluate(()=>flyout('calendar',{}));
                    assert.equal(await page.locator('.today').count(),1);
                    await page.click('[data-act=after]');
                    assert.equal(await page.locator('.today').count(),0);
                    await page.setViewportSize({width:440,height:648});
                    await page.evaluate(()=>flyout('widgets',{}));
                    await page.click('[data-act=focus]');
                    assert.equal(await page.evaluate(()=>events.at(-1).op),'toggle');
                    await page.evaluate(()=>focusUpdate({seconds:1440,minutes:25,running:true}));
                    assert.equal(await page.textContent('.focusTime'),'24:00');
                    await page.waitForTimeout(680);
                    if(dpi===1.5)await page.screenshot({path:'target/widgets.png'});
                    assert.equal(await page.evaluate(()=>{retire();return events.at(-1).action!=='closed'}),true);
                    await page.waitForFunction(()=>events.at(-1).action==='closed',null,{timeout:1600});
                    await page.evaluate(()=>{opts.reduce=true;apply();flyout('tools',{});});
                    assert.equal(await page.evaluate(()=>document.getAnimations().length),0);
                    await page.evaluate(()=>retire());
                    assert.equal(await page.evaluate(()=>events.at(-1).action),'closed');
                }
                await page.close();
            }
        }
        for(const mode of ['panel','dock']){
            const dock=mode==='dock';
            const page=await browser.newPage({viewport:dock?{width:432,height:64}:{width:1024,height:748}});
            page.on('pageerror',e=>{console.error(e.message);errors.push(e.message);});
            await page.evaluate(()=>{
                window.events=[];
                window.ipc={postMessage(raw){events.push(JSON.parse(raw));}};
            });
            await page.setContent(template.replace('__MODE__',mode));
            await page.evaluate(f=>window.update(f),dock?fixture:{...fixture,running:[]});
            await page.evaluate(()=>document.fonts.ready);
            await page.waitForTimeout(560);
            const bad=await page.evaluate(()=>Array.from(document.querySelectorAll('i')).filter(i=>i.offsetWidth>28).map(i=>i.textContent));
            assert.deepEqual(bad,[]);
            if(dock){
                await page.locator('.active').click();
                assert.equal(await page.evaluate(()=>events.at(-1).id),54);
                await page.locator('.home').click();
                assert.equal(await page.evaluate(()=>events.at(-1).page),'find');
                continue;
            }
            await page.evaluate(()=>observe('seed',[40,76,215]));
            const blue=await page.evaluate(()=>html.style.getPropertyValue('--primary'));
            await page.evaluate(()=>observe('seed',[210,78,41]));
            assert.notEqual(await page.evaluate(()=>html.style.getPropertyValue('--primary')),blue);
            await page.waitForTimeout(380);
            await page.screenshot({path:'target/light.png'});
            await page.click('[data-opt=palette][data-val="2"]');
            assert.equal(await page.evaluate(()=>events.at(-1).options.wallpaper),false);
            await page.evaluate(()=>observe('seed',[90,110,200]));
            assert.equal(await page.evaluate(()=>html.style.getPropertyValue('--primary')),'#046957');
            await page.getByRole('button',{name:'다크'}).click();
            assert.equal(await page.evaluate(()=>events.at(-1).options.theme),'dark');
            await page.click('[data-page=bar]');
            await page.click('[data-opt=clock]');
            assert.equal(await page.isDisabled('[data-opt=date]'),true);
            await page.click('[data-opt=status]');
            await page.click('[data-opt=top][data-val=true]');
            await page.evaluate(()=>document.querySelector('main').scrollTop=0);
            await page.waitForTimeout(550);
            await page.screenshot({path:'target/dark.png'});
            await page.click('[data-page=find]');
            await page.evaluate(f=>window.update(f),{...fixture,options:{...fixture.options,theme:'dark'}});
            await page.evaluate(()=>catalog(['Test App','계산기']));
            assert.equal(await page.locator('#results .entry img').count(),0);
            await page.fill('input','ㄱㅅㄱ');
            assert.equal(await page.locator('#results .entry').count(),1);
            await page.fill('input','rPtksrl');
            assert.equal(await page.locator('#results .entry').count(),1);
            await page.fill('input','Test');
            await page.press('input','Enter');
            assert.equal(await page.evaluate(()=>events.at(-1).action),'link');
            await page.setViewportSize({width:444,height:500});
            for(const id of ['style','pins','bar','tools','notices','about']){
                await page.click('[data-page='+id+']');
                await page.waitForTimeout(550);
                assert.ok(await page.evaluate(()=>document.querySelector('main').scrollWidth<=document.querySelector('main').clientWidth+1),id);
            }
            await page.click('[data-act=reset]');
            await page.click('dialog .filled');
            await page.waitForFunction(()=>events.at(-1).action==='settings',null,{timeout:1500});
            assert.deepEqual(await page.evaluate(()=>events.at(-1)),{action:'settings',options:{}});
        }
        assert.deepEqual(errors,[]);
        console.log('UI checks passed');
    } finally {
        await browser.close();
    }
})().catch(e=>{console.error(e);process.exitCode=1;});
