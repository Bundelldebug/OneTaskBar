const fs = require('node:fs');
const assert = require('node:assert/strict');
const {chromium} = require('playwright');
const read = file => fs.readFileSync(file,'utf8');
const font = name => fs.readFileSync('assets/'+name+'.woff2').toString('base64');
const template = read('ui/index.html')
    .replace('/*STYLE*/',()=>read('ui/style.css'))
    .replace('__ROBOTO__',font('roboto'))
    .replace('__SYMBOLS__',font('symbols'))
    .replace('/*SCRIPT*/',()=>read('ui/app.js'));
const fixture = {
    dark:false,reduced:false,
    options:{theme:'system',palette:0,size:1,align:1,top:false,clock:true,date:true,seconds:false,running:true,fullscreen:true,minimize:true,reduce:false},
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
        for(const mode of ['panel','dock']){
            const dock=mode==='dock';
            const page=await browser.newPage({viewport:dock?{width:432,height:64}:{width:1024,height:748}});
            page.on('pageerror',e=>errors.push(e.message));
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
            await page.screenshot({path:'target/light.png'});
            await page.click('[data-opt=palette][data-val="2"]');
            await page.getByRole('button',{name:'다크'}).click();
            assert.equal(await page.evaluate(()=>events.at(-1).options.theme),'dark');
            await page.click('[data-page=bar]');
            await page.click('[data-opt=clock]');
            assert.equal(await page.isDisabled('[data-opt=date]'),true);
            await page.click('[data-opt=top][data-val=true]');
            await page.evaluate(()=>document.querySelector('main').scrollTop=0);
            await page.waitForTimeout(550);
            await page.screenshot({path:'target/dark.png'});
            await page.click('[data-page=find]');
            await page.evaluate(f=>window.update(f),{...fixture,options:{...fixture.options,theme:'dark'}});
            await page.evaluate(()=>catalog(['Test App','계산기']));
            assert.equal(await page.locator('#results img').count(),0);
            await page.fill('input','Test');
            await page.press('input','Enter');
            assert.equal(await page.evaluate(()=>events.at(-1).action),'link');
            await page.setViewportSize({width:444,height:500});
            for(const id of ['style','pins','bar','tools','about']){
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
