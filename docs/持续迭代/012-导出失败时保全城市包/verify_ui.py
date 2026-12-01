"""Check the export button, edit sequencing, visible errors and package contents."""
from functools import partial
from hashlib import sha256
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from threading import Thread
from playwright.sync_api import expect, sync_playwright

sys.dont_write_bytecode = True
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/"tests"))
from service_periods import client, make_line


def verify(page, url, sidecar, root):
    city=root/"city"
    package=city/"city.cuc5"
    bad_dir=root/"as-file"
    bad_dir.write_text("fixture")
    with client(sidecar) as call:
        make_line(call, city)
        call("exportCuc5",path=str(package))
        original=sha256(package.read_bytes()).hexdigest()
        log=[]
        fail_save=True
        fail_export=True
        def invoke(cmd,args):
            if cmd=="list_cities":
                return [dict(json.loads((city/"manifest.json").read_bytes()),path=str(city))]
            if cmd=="uc_request":
                data=json.loads(args["payload"])
                kind=data.pop("type")
                fail=(kind=="saveCity" and fail_save) or (kind=="exportCuc5" and fail_export)
                if fail:
                    data["path"]=str(bad_dir if kind=="saveCity" else city)
                log.append(kind)
                return json.dumps(call(kind,ok=not fail,**data),ensure_ascii=False)
            if cmd=="plugin:event|listen":
                return 1
        page.expose_function("nativeInvoke",invoke)
        page.add_init_script("""window.__TAURI_INTERNALS__={metadata:{currentWindow:{label:'main'}},transformCallback:()=>1,
          async invoke(cmd,args={}) {
            if(cmd==='uc_request' && JSON.parse(args.payload).type==='command' && window.holdEdit) {
              await new Promise(resolve=>window.releaseEdit=resolve);
            }
            return window.nativeInvoke(cmd,args);
          }};
          window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};""")
        errors=[]
        page.on("pageerror",lambda exc:errors.append(str(exc)))
        page.goto(url+"/#/studio?city=city&mode=plan")
        page.locator(".item-row .item-name").get_by_text("东西线",exact=True).click()
        edit=page.get_by_label("名称",exact=True)
        page.evaluate("window.holdEdit=true")
        edit.fill("最后修改")
        edit.press("Tab")
        page.wait_for_function("typeof window.releaseEdit==='function'")
        export=page.locator('button[title="导出城市包"]')
        export.click()
        expect(export).to_be_disabled()
        assert "saveCity" not in log
        page.evaluate("window.holdEdit=false; window.releaseEdit()")
        expect(export).to_be_enabled()
        expect(page.locator(".dirty-dot")).to_be_visible()
        badge=page.locator(".stage-badge")
        assert "cannot" in badge.inner_text().lower(), badge.inner_text()
        assert log[-2:] == ["command","saveCity"] and "exportCuc5" not in log, log
        assert sha256(package.read_bytes()).hexdigest()==original
        fail_save=False
        export.click()
        expect(badge).to_contain_text("cannot export")
        assert log[-2:]==["saveCity","exportCuc5"]
        assert sha256(package.read_bytes()).hexdigest()==original
        fail_export=False
        export.click()
        expect(badge).to_contain_text("已导出城市包")
        assert log[-2:]==["saveCity","exportCuc5"]
        with client(sidecar) as reader:
            doc=reader("importCuc5",path=str(package))["document"]
            assert doc["lines"][0]["name"]=="最后修改"
        assert not errors, errors
        print("Held edit reached the core before save. A failed save prevented export and kept the city dirty. A failed export kept the previous package. Retry exported the latest line name.")


if __name__=="__main__":
    dist,core,chrome=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp, sync_playwright() as pw, ThreadingHTTPServer(("127.0.0.1",0),partial(SimpleHTTPRequestHandler,directory=str(dist))) as server:
        Thread(target=server.serve_forever,daemon=True).start()
        try:
            browser=pw.chromium.launch(executable_path=str(chrome))
            verify(browser.new_page(viewport={"width":1440,"height":960}),f"http://127.0.0.1:{server.server_port}",core,Path(tmp))
            browser.close()
        finally:
            server.shutdown()
