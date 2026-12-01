"""Exercise Tauri JS close events with a capability-aware host bridge and a real city core."""

from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from threading import Thread
from playwright.sync_api import expect, sync_playwright

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tests"))
from service_periods import client, make_line
from verify_acl import check


def verify(page, url, call, root, allow_destroy):
    city = root / "city"
    make_line(call, city)
    failed_path = root / "not-a-directory"
    failed_path.write_text("fixture")
    fail_save = False
    prevented = []
    destroyed = []
    errors = []
    def invoke(cmd, args):
        if cmd == "list_cities":
            return [dict(json.loads((city / "manifest.json").read_bytes()), path=str(city))]
        if cmd == "uc_request":
            fields = json.loads(args["payload"])
            kind = fields.pop("type")
            if kind == "saveCity" and fail_save:
                fields["path"] = str(failed_path)
            return json.dumps(call(kind, ok=not (kind == "saveCity" and fail_save), **fields), ensure_ascii=False)
        if cmd == "plugin:window|destroy":
            assert args.get("label") == "main", args
            if not allow_destroy:
                prevented.append(cmd)
                raise ValueError("main does not allow window.destroy")
            destroyed.append(cmd)

    page.expose_function("desktopInvoke", invoke)
    page.add_init_script("""
        let serial=0;
        const handlers=new Map(), subscriptions=new Map();
        window.closeCalls=[];
        window.emitClose = async () => {
          const listeners = [...subscriptions].filter(([id,event])=>event==='tauri://close-requested');
          for(const [id,event] of listeners) {
            try { await handlers.get(id)({id,event,payload:null}); window.closeCalls.push('ok') }
            catch(e) { window.closeCalls.push(String(e)) }
          }
        };
        window.__TAURI_INTERNALS__={metadata:{currentWindow:{label:'main'}},
          transformCallback(fn){handlers.set(++serial,fn);return serial},
          async invoke(cmd,args={}) {
            if(cmd==='plugin:event|listen'){subscriptions.set(args.handler,args.event);return args.handler}
            if(cmd==='plugin:event|unlisten'){subscriptions.delete(args.eventId);return}
            return window.desktopInvoke(cmd,args)
          }};
        window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};
    """)
    page.on("pageerror", lambda err: errors.append(str(err)))
    page.goto(url + "/#/studio?city=city&mode=plan")
    line = page.locator(".item-row .item-name").get_by_text("东西线", exact=True)
    expect(line).to_be_visible()
    page.evaluate("window.emitClose()")
    assert len(destroyed) == int(allow_destroy) and len(prevented) == int(not allow_destroy)
    line.click()
    name = page.get_by_label("名称", exact=True)
    name.fill("线路修改")
    name.press("Tab")
    expect(page.locator(".dirty-dot")).to_be_visible()
    modal = page.get_by_role("dialog", name="有未保存的改动")
    def request_close():
        page.evaluate("void window.emitClose()")
        expect(modal.get_by_role("button", name="继续编辑")).to_be_focused()
    request_close()
    modal.get_by_role("button", name="继续编辑").click()
    expect(modal).to_have_count(0)
    assert len(destroyed) == int(allow_destroy)
    request_close()
    fail_save = True
    modal.get_by_role("button", name="保存并退出").click()
    expect(modal.get_by_role("alert")).to_be_visible()
    assert not json.loads((city / "network.cuc5n").read_bytes())["lines"][0]["name"] == "线路修改"
    assert len(destroyed) == int(allow_destroy)
    fail_save = False
    modal.get_by_role("button", name="保存并退出").click()
    page.wait_for_function("window.closeCalls.length === 3")
    assert json.loads((city / "network.cuc5n").read_bytes())["lines"][0]["name"] == "线路修改"
    assert len(destroyed) == 2 * int(allow_destroy) and len(prevented) == 2 * int(not allow_destroy)
    name.fill("放弃这个名称")
    name.press("Tab")
    expect(page.locator(".dirty-dot")).to_be_visible()
    request_close()
    page.evaluate("void window.emitClose()")
    modal.get_by_role("button", name="不保存退出").click()
    page.wait_for_function("window.closeCalls.length === 5")
    assert len(destroyed) == 3 * int(allow_destroy) and len(prevented) == 3 * int(not allow_destroy)
    assert json.loads((city / "network.cuc5n").read_bytes())["lines"][0]["name"] == "线路修改"
    assert not errors, errors
    print("Main-window destroy calls accepted:", len(destroyed), "denied:", len(prevented))
    print("Clean close, cancel, failed save, retry, discard and duplicate events tested.")


if __name__ == "__main__":
    dist, sidecar, chrome, archive, capabilities = map(Path, sys.argv[1:6])
    allowed = check(archive, capabilities, "--old" in sys.argv)
    with TemporaryDirectory() as tmp, client(sidecar) as call, sync_playwright() as pw, \
            ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(dist))) as server:
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            browser = pw.chromium.launch(executable_path=str(chrome))
            verify(browser.new_page(viewport={"width":1440,"height":960}),
                   f"http://127.0.0.1:{server.server_port}", call, Path(tmp), allowed)
            browser.close()
        finally:
            server.shutdown()
