"""Check keyboard access, translated labels and the workspace save-as command."""
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from threading import Thread
from playwright.sync_api import expect, sync_playwright

sys.dont_write_bytecode=True
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/"tests"))
from service_periods import client, make_line


def check(browser, url, call, root, output):
    city=root/"city"
    make_line(call,city)
    selected=None
    requests=[]
    def invoke(cmd,args):
        if cmd=="choose_package_path":
            requests.append((args["mode"],args["title"],args.get("suggestedName")))
            return str(selected) if selected else None
        if cmd=="list_cities":
            return [dict(json.loads((city/"manifest.json").read_bytes()),path=str(city))]
        if cmd in ("list_package_files","list_legacy_files"):
            return []
        if cmd=="plugin:event|listen":
            return 1
        if cmd=="uc_request":
            data=json.loads(args["payload"])
            kind=data.pop("type")
            requests.append(kind)
            return json.dumps(call(kind,**data),ensure_ascii=False)
    ctx=browser.new_context(viewport={"width":1000,"height":720})
    ctx.expose_function("nativeInvoke",invoke)
    ctx.add_init_script("""window.__TAURI_INTERNALS__={metadata:{currentWindow:{label:'main'}},
      transformCallback:()=>1, invoke:(cmd,args={})=>window.nativeInvoke(cmd,args)};
      window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};""")
    pg=ctx.new_page()
    errors=[]
    pg.on("pageerror",lambda err: errors.append(str(err)))
    pg.goto(url)
    trigger=pg.get_by_role("button",name="导入城市包",exact=True)
    trigger.click()
    dlg=pg.get_by_role("dialog",name="导入城市包")
    chooser=dlg.get_by_role("button",name="从计算机选择文件…")
    expect(chooser).to_be_focused()
    dlg.locator(".import-card").screenshot(path=str(output/"选择外部城市包.png"))
    chooser.press("Enter")
    expect(chooser).to_be_enabled()
    expect(chooser).to_be_focused()
    assert requests[-1]==("open","选择城市包",None)
    pg.keyboard.press("Escape")
    expect(dlg).to_have_count(0)
    expect(trigger).to_be_focused()
    pg.locator(".locale-toggle").click()
    pg.locator(".city-card:not(.empty)").first.click()
    expect(pg.locator(".stage-badge")).to_contain_text("C++")
    button=pg.get_by_title("Save city package as…")
    expect(button).to_be_enabled()
    for ctrl in (button,pg.locator(".window-controls .close")):
        box=ctrl.bounding_box()
        assert box and box["x"]>=0 and box["x"]+box["width"]<=1000,box
    pg.keyboard.press("Control+k")
    palette=pg.get_by_role("dialog")
    palette.get_by_role("combobox").fill("save city package as")
    palette.get_by_role("option").first.click()
    expect(palette).to_have_count(0)
    expect(button).to_be_enabled()
    assert requests[-1]==("save","Save city package as…","city.cuc5")
    assert "saveCity" not in requests and "exportCuc5" not in requests
    selected=root/"external output.cuc5"
    button.click()
    expect(pg.locator(".stage-badge")).to_contain_text(str(selected))
    assert selected.is_file() and requests[-1]=="exportCuc5" and "saveCity" not in requests
    ctx.close()
    readonly=browser.new_page()
    readonly.goto(url)
    readonly.get_by_role("button",name="导入城市包",exact=True).click()
    expect(readonly.get_by_role("dialog").get_by_role("alert")).to_be_visible()
    expect(readonly.locator(".import-external")).to_have_count(0)
    readonly.keyboard.press("Escape")
    readonly.locator(".city-card:not(.empty)").first.click()
    expect(readonly.locator(".stage-badge")).to_be_visible()
    expect(readonly.locator(".save-as-button")).to_have_count(0)
    assert not errors,errors
    print("Keyboard open, cancel and focus return, independent English command-palette save-as, 1000px window controls, verified external output, and read-only browser handling passed.")


if __name__=="__main__":
    dist,core,chrome,output=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp, client(core) as call, sync_playwright() as pw, ThreadingHTTPServer(("127.0.0.1",0),partial(SimpleHTTPRequestHandler,directory=str(dist))) as server:
        Thread(target=server.serve_forever,daemon=True).start()
        try:
            browser=pw.chromium.launch(executable_path=str(chrome))
            check(browser,f"http://127.0.0.1:{server.server_port}",call,Path(tmp),output)
            browser.close()
        finally:
            server.shutdown()
