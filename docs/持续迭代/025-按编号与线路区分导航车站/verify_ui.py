"""Select stations through the built Vue navigation and inspect the actual route endpoint identity."""
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from threading import Thread

from playwright.sync_api import expect, sync_playwright

sys.dont_write_bytecode=True
from verify_previous import seed
from recovery_drafts import session, hashes


def check(browser, url, exe, temp, out):
    city=temp/'city'
    with session(exe,temp/'drafts') as (_,call):
        seed(call,city)
        call('command',command=dict(op='addStation',name='S8',x=70,y=30))
        call('saveCity',path=city)
        before=hashes(city)
        page=browser.new_page(viewport={'width':1200,'height':820})
        errors,requests=[],[]
        page.on('pageerror',lambda error:errors.append(str(error)))
        def invoke(cmd,args):
            if cmd=='city_root': return str(temp)
            if cmd=='list_cities': return [dict(json.loads((city/'manifest.json').read_bytes()),path=str(city))]
            if cmd=='plugin:event|listen': return 1
            if cmd=='uc_request':
                req=json.loads(args['payload'])
                requests.append(req.copy())
                return json.dumps(call(req.pop('type'),ok=None,**req),ensure_ascii=False)
        page.expose_function('nativeInvoke',invoke)
        page.add_init_script("""window.__TAURI_INTERNALS__={metadata:{currentWindow:{label:'main'}},transformCallback:()=>1,
          invoke:(cmd,args={})=>window.nativeInvoke(cmd,args)};window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};
          const ctx=CanvasRenderingContext2D.prototype, arc=ctx.arc,stroke=ctx.stroke;
          ctx.arc=function(x,y,...rest){this.lastCentre={x,y};return arc.call(this,x,y,...rest)};
          ctx.stroke=function(...args){if(this.canvas.matches('.map-canvas') && this.strokeStyle==='#008b7e'){
            window.originPoint={...this.lastCentre}}return stroke.apply(this,args)};""")
        page.goto(url+'/#/studio?city=city')
        origin=page.locator('#nav-from')
        dest=page.locator('#nav-to')
        origin.fill('中央')
        opts=page.locator('#nav-from-results [role=option]')
        expect(opts).to_have_count(9)
        state=call('document')['state']
        assert not state['canUndo'] and not state['dirty']
        expect(opts.nth(0)).to_contain_text('S1 · 河岸线')
        expect(opts.nth(2)).to_contain_text('S3 · 无线路停靠')
        expect(opts.nth(7)).to_contain_text('S8 · 环城线 · 支线')
        assert origin.get_attribute('aria-activedescendant')==opts.first.get_attribute('id')
        origin.dispatch_event('keydown',dict(key='Enter',isComposing=True))
        expect(opts).to_have_count(9)
        origin.press('Tab')
        expect(opts).to_have_count(0)
        expect(page.locator('#nav-from-detail')).to_have_count(0)
        origin.focus()
        for _ in range(7): origin.press('ArrowDown')
        expect(opts.nth(7)).to_have_attribute('aria-selected','true')
        assert opts.nth(7).evaluate("""e=>{const box=e.closest('.station-results').getBoundingClientRect();
            const r=e.getBoundingClientRect();return r.top>=box.top && r.bottom<=box.bottom+1}""")
        expect(page.locator('.station-results')).to_have_css('background-color','rgb(13, 21, 36)')
        page.locator('.station-results').screenshot(path=str(out/'键盘选中第八站.png'))
        origin.press('Enter')
        expect(page.locator('#nav-from-detail')).to_have_text('S8 · 环城线 · 支线')
        expect(origin).to_have_value('中央')
        dest.fill('西门')
        dest.press('Tab')
        page.locator('.search-button').click()
        expect(page.locator('.route-card').first).to_contain_text('环城线')
        assert [(q['from'],q['to']) for q in requests if q['type']=='route'][-1]==(7,9)
        page.locator('.add-trip').click()
        expect(page.locator('.open-commutes')).to_contain_text('(1)')
        page.locator('.open-commutes').click()
        expect(page.locator('.trip-delta')).to_contain_text('耗时相同')
        page.locator('.close-comparison').click()
        page.get_by_role('button',name='限时可达',exact=True).click()
        expect(page.locator('.station-reach')).to_contain_text('西门')
        assert [q['originId'] for q in requests if q['type']=='stationReach'][-1]=='S8'
        page.wait_for_function('!!window.originPoint')
        point=page.evaluate('window.originPoint')
        origin.fill('S1')
        expect(opts.first).to_contain_text('S1 · 河岸线')
        origin.press('Enter')
        expect(page.locator('#nav-from-detail')).to_contain_text('S1 · 河岸线')
        expect(page.locator('.station-reach li b')).to_have_text(['东门'])
        page.locator('.map-canvas').click(position=point)
        expect(page.locator('#nav-from-detail')).to_have_text('S8 · 环城线 · 支线')
        expect(page.locator('.station-reach')).to_contain_text('西门')
        origin.fill(' ｓ８ ')
        expect(opts).to_have_count(2)
        expect(opts.first).to_contain_text('S8 · 环城线')
        expect(opts.last).to_have_text('S8')
        origin.press('Tab')
        expect(page.locator('.station-reach')).to_contain_text('选择起点')
        origin.focus()
        origin.press('Enter')
        expect(page.locator('#nav-from-detail')).to_contain_text('S8 · 环城线')
        origin.fill('s3')
        origin.press('Escape')
        origin.press('Tab')
        expect(page.locator('.station-reach')).to_contain_text('选择起点')
        origin.focus()
        origin.press('Tab')
        expect(page.locator('#nav-from-detail')).to_have_text('S3 · 无线路停靠')
        expect(page.locator('.station-reach')).to_contain_text('起点没有线路停靠')
        origin.fill('missing')
        expect(page.locator('.station-results')).to_contain_text('没有匹配')
        origin.press('Escape')
        page.locator('.locale-toggle').click()
        expect(origin).to_have_attribute('placeholder','Origin name or ID')
        page.set_viewport_size({'width':1000,'height':780})
        origin.fill('中央')
        expect(opts.nth(2)).to_contain_text('No lines serve this station')
        assert opts.nth(2).evaluate("e=>e.scrollWidth<=e.clientWidth && e.getBoundingClientRect().right<=innerWidth")
        page.screenshot(path=str(out/'英文候选列表.png'))
        after=hashes(city)
        now=call('document')['state']
        assert after==before,(before,after)
        assert now==state,(state,now)
        assert not errors,errors
        print('All eight homonyms plus the prefix match appeared. Keyboard scroll, IME Enter, ambiguous blur, normalized exact ID, ID/name collision, Escape, unique blur, no service and empty matches passed. The real route was from index 7 to 9; pinned commute and reach used S8. Map reselection restored its two line names. Chinese and English layouts, unchanged city files and undo state verified.')
        page.close()


if __name__=='__main__':
    dist,exe,chrome,out=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp, sync_playwright() as pw, ThreadingHTTPServer(
        ('127.0.0.1',0),partial(SimpleHTTPRequestHandler,directory=str(dist))) as server:
        Thread(target=server.serve_forever,daemon=True).start()
        try:
            browser=pw.chromium.launch(executable_path=str(chrome))
            check(browser,f'http://127.0.0.1:{server.server_port}',exe,Path(tmp),out)
            browser.close()
        finally:
            server.shutdown()
