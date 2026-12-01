"""Hold real section previews on the desktop bridge to exercise stale replies and cancellation."""
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import sys
from threading import Thread
from tempfile import TemporaryDirectory

from playwright.sync_api import expect, sync_playwright

sys.dont_write_bytecode = True
root=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(root/'tests'))
from line_times import make_city
from recovery_drafts import session, hashes


def check(browser, url, exe, temp, out):
    city=temp/'city'
    with session(exe,temp/'drafts') as (_,call):
        make_city(call,city)
        call('command',command=dict(op='addStation',name='山门',x=-10,y=0))
        call('saveCity',path=city)
        original=hashes(city)
        seed_state=call('document')['state']
        page=browser.new_page(viewport={'width':1200,'height':820})
        errors=[]
        page.on('pageerror',lambda error:errors.append(str(error)))
        def invoke(cmd,args):
            if cmd=='city_root': return str(temp)
            if cmd=='list_cities': return [dict(json.loads((city/'manifest.json').read_bytes()),path=str(city))]
            if cmd=='plugin:event|listen': return 1
            if cmd=='uc_request':
                req=json.loads(args['payload'])
                return json.dumps(call(req.pop('type'),ok=None,**req),ensure_ascii=False)
        page.expose_function('nativeInvoke',invoke)
        page.add_init_script("""window.__TAURI_INTERNALS__={metadata:{currentWindow:{label:'main'}},transformCallback:()=>1,
            invoke:async(cmd,args={})=>{const reply=await window.nativeInvoke(cmd,args);
            if(cmd==='uc_request' && JSON.parse(args.payload).type==='previewLineStops' && window.holdNext){
              window.holdNext=false;await new Promise(resolve=>window.release=resolve)}
            return reply}};window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};""")
        page.goto(url+'/#/studio?city=city&mode=plan')
        page.locator('.item-row .item-name').get_by_text('山渡线',exact=True).click()
        state=call('document')['state']
        print('Seed undo available:', seed_state['canUndo'], 'after opening:', state['canUndo'],flush=True)
        trigger=page.locator('.edit-stops')
        dlg=page.locator('.order-dialog')
        trigger.click()
        expect(page.locator('#ordered-stations')).to_be_focused()
        expect(dlg.locator('.review li')).to_have_count(2)
        assert '山门 · S1' in dlg.locator('#ordered-stations').inner_text()
        assert '山门 · S5' in dlg.locator('#insert-station').inner_text()
        reverse=dlg.get_by_role('button',name='反转站序',exact=True)
        apply=dlg.locator('.apply')
        def hold(button):
            page.evaluate('window.holdNext=true')
            button.click()
            page.wait_for_function("typeof window.release==='function'")
            expect(apply).to_be_disabled()
        def release():
            page.evaluate('const done=window.release;delete window.release;done()')
        hold(reverse)
        dlg.get_by_role('button',name='下移',exact=True).click()
        gap=dlg.get_by_text('两站无连边',exact=True)
        expect(gap).to_be_visible()
        release()
        expect(gap).to_be_visible()
        expect(apply).to_be_disabled()
        dlg.get_by_role('button',name='上移',exact=True).click()
        expect(apply).to_be_enabled()
        hold(reverse)
        page.keyboard.press('Escape')
        expect(trigger).to_be_focused()
        trigger.click()
        expect(dlg.get_by_text('保留 90 秒',exact=True)).to_be_visible()
        release()
        expect(apply).to_be_disabled()
        expect(dlg.locator('#ordered-stations')).to_have_value('S3')
        page.set_viewport_size({'width':560,'height':780})
        reverse.click()
        expect(apply).to_be_enabled()
        assert dlg.evaluate("e=>e.scrollWidth<=e.clientWidth && e.getBoundingClientRect().width<=innerWidth")
        dlg.screenshot(path=str(out/'窄屏站序预览.png'))
        page.keyboard.press('Escape')
        expect(trigger).to_be_focused()
        assert hashes(city)==original, 'Preview changed city bytes'
        assert call('document')['state']==state, (call('document')['state'],state)
        assert not errors,errors
        page.close()
        print('Delayed valid preview could not replace a newer disconnected draft. An outstanding reply after Cancel could not affect the reopened form. Confirmed focus, pending Apply disabled, duplicate station names distinguished by ID, width 560, unchanged disk bytes and history.')


if __name__=='__main__':
    dist,exe,chrome,out=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp, sync_playwright() as pw, ThreadingHTTPServer(
            ('127.0.0.1',0),partial(SimpleHTTPRequestHandler,directory=str(dist))) as server:
        Thread(target=server.serve_forever,daemon=True).start()
        try:
            browser=pw.chromium.launch(executable_path=str(chrome))
            check(browser,f'http://127.0.0.1:{server.server_port}',exe,Path(tmp),out)
            browser.close()
        finally: server.shutdown()
