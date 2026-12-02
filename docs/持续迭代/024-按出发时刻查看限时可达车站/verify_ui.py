"""Check passenger navigation with real core replies, including deliberately delayed deliveries."""
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from threading import Thread

from playwright.sync_api import expect, sync_playwright

sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root/'tests'))
from line_times import make_city
from recovery_drafts import session, hashes


def check(browser, url, exe, temp, out):
    city = temp/'city'
    with session(exe, temp/'drafts') as (_, call):
        make_city(call, city)
        call('command', command=dict(op='addStation', name='书院', x=45, y=20))
        call('saveCity', path=city)
        disk = hashes(city)
        page = browser.new_page(viewport={'width':1200, 'height':820})
        errors, queries = [], []
        page.on('pageerror', lambda error: errors.append(str(error)))
        def invoke(cmd, args):
            if cmd=='city_root': return str(temp)
            if cmd=='list_cities': return [dict(json.loads((city/'manifest.json').read_bytes()),path=str(city))]
            if cmd=='plugin:event|listen': return 1
            if cmd=='uc_request':
                req=json.loads(args['payload'])
                kind=req.pop('type')
                if kind=='stationReach': queries.append(req)
                return json.dumps(call(kind,ok=None,**req),ensure_ascii=False)
        page.expose_function('nativeInvoke', invoke)
        page.add_init_script("""window.__TAURI_INTERNALS__={metadata:{currentWindow:{label:'main'}},transformCallback:()=>1,
          invoke:async(cmd,args={})=>{const reply=await window.nativeInvoke(cmd,args);
          if(cmd==='uc_request' && JSON.parse(args.payload).type==='stationReach'){
            if(window.failNext){window.failNext=false;throw Error('Temporary test transport failure')}
            if(window.holdNext){window.holdNext=false;await new Promise(resolve=>window.release=resolve)}
          }
          return reply}};window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};
          const p=CanvasRenderingContext2D.prototype;
          const clear=p.clearRect,arc=p.arc,stroke=p.stroke;
          p.clearRect=function(...args){if(this.canvas.matches('.map-canvas'))window.rings=[];return clear.apply(this,args)};
          p.arc=function(x,y,r,...args){this.lastArc=[x,y,r];return arc.call(this,x,y,r,...args)};
          p.stroke=function(...args){if(this.canvas.matches('.map-canvas') && this.lastArc?.[2]===12 &&
            this.lineWidth===2.5)window.rings.push(this.lastArc.slice(0,2));return stroke.apply(this,args)};""")
        page.goto(url+'/#/studio?city=city&mode=preview')
        reach=page.get_by_role('button',name='限时可达',exact=True)
        reach.click()
        state=call('document')['state']
        section=page.locator('.station-reach')
        limit=page.locator('.reach-limit input')
        time=page.locator('input[type=time]')
        names=section.locator('li b')
        def rings(count):
            page.wait_for_function('n=>Array.isArray(window.rings) && new Set(rings.map(x=>x.join())).size===n',arg=count)
        expect(section).to_contain_text('选择起点')
        page.locator('#nav-from').fill('山门')
        page.get_by_role('option',name='山门').click()
        expect(names).to_have_text(['书院','西渡','支线站'])
        expect(section.locator('li').first).to_contain_text('S2')
        expect(section.locator('li').last).to_contain_text('换乘 1 次')
        rings(3)
        original_calls=len(queries)
        for value,count in [('5',1),('7',1),('7.01',2),('10',3),('0',0),('',0),('0.1',0)]:
            limit.fill(value)
            expect(names).to_have_count(count)
            if value in ('0',''): expect(section).to_contain_text('大于零')
            if value=='0.1': expect(section).to_contain_text('没有其他车站')
            rings(count)
        assert len(queries)==original_calls,queries
        limit.fill('10')
        page.evaluate('window.holdNext=true')
        time.fill('08:01')
        page.wait_for_function("typeof window.release==='function'")
        rings(0)
        time.fill('10:00')
        expect(section).to_contain_text('没有线路在起点运营')
        page.evaluate('window.release();delete window.release')
        expect(section).to_contain_text('没有线路在起点运营')
        rings(0)
        page.evaluate('window.failNext=true')
        time.fill('08:00')
        expect(section.get_by_role('alert')).to_contain_text('无法计算')
        section.get_by_role('button',name='重试').click()
        expect(names).to_have_count(3)
        rings(3)
        section.get_by_role('button',name='西渡',exact=False).focus()
        page.keyboard.press('Enter')
        card=page.locator('.route-card').first
        expect(card).to_be_focused()
        expect(card).to_contain_text('7 分钟')
        expect(card).to_contain_text('08:07')
        expect(page.locator('#nav-to')).to_have_value('西渡')
        expect(page.locator('.preference.active')).to_have_text('时间短')
        reach.click()
        expect(limit).to_have_value('10')
        page.evaluate('window.holdNext=true')
        time.fill('08:01')
        page.wait_for_function("typeof window.release==='function'")
        page.get_by_role('button',name='站间路线',exact=True).click()
        reach.click()
        expect(names).to_have_count(3)
        time.fill('10:00')
        expect(section).to_contain_text('没有线路在起点运营')
        page.evaluate('window.release();delete window.release')
        rings(0)
        time.fill('08:00')
        page.set_viewport_size({'width':1000,'height':780})
        expect(names).to_have_count(3)
        assert section.evaluate('e=>e.scrollWidth<=e.clientWidth && e.getBoundingClientRect().right<=innerWidth')
        section.screenshot(path=str(out/'浏览器结果列表.png'))
        assert not errors,errors
        assert call('document')['state']==state and hashes(city)==disk
        print('Real C++ replies with Vue navigation: seven limit changes made zero extra requests; raw fractional cutoffs, invalid limit and empty state, duplicate-name result ID, transfer labels, exact visible canvas ring counts, reversed-order and unmounted replies, transport retry, keyboard drilldown/focus and fastest route at the original departure all passed. City bytes and undo state preserved.')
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
