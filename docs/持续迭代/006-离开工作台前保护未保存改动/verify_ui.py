"""Reproduce old navigation loss or check the guarded workflow using two temporary cities."""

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


def verify(page, url, call, root, baseline, output):
    for city_id in ("left", "right"):
        directory = root / city_id
        make_line(call, directory)
        path = directory / "manifest.json"
        manifest = json.loads(path.read_bytes())
        manifest.update(id=city_id, name=city_id)
        path.write_text(json.dumps(manifest, ensure_ascii=False), encoding="utf-8")
    unavailable = root / "occupied"
    unavailable.write_bytes(b"not a directory")
    fail_save = False
    destroyed = []
    errors = []
    saves = []

    def invoke(cmd, args):
        if cmd == "list_cities":
            return [dict(json.loads(p.read_bytes()), path=str(p.parent)) for p in root.glob("*/manifest.json")]
        if cmd == "uc_request":
            payload = json.loads(args["payload"])
            kind = payload.pop("type")
            if kind == "saveCity":
                saves.append(payload["path"])
                if fail_save:
                    payload["path"] = str(unavailable)
            return json.dumps(call(kind, ok=not (kind == "saveCity" and fail_save), **payload), ensure_ascii=False)
        if cmd == "plugin:window|destroy":
            destroyed.append(True)

    page.expose_function("desktopInvoke", invoke)
    page.add_init_script("""
        let id = 0;
        window.destroyCount = 0;
        const callbacks = new Map(), events = new Map();
        window.emitClose = () => {
          for (const [handler, event] of events) if (event === 'tauri://close-requested') {
            void callbacks.get(handler)({event, id:handler, payload:null});
          }
        };
        window.__TAURI_INTERNALS__ = {
          metadata:{currentWindow:{label:'main'}},
          transformCallback(fn) { callbacks.set(++id, fn); return id },
          async invoke(cmd, args={}) {
            if(cmd === 'plugin:event|listen') { events.set(args.handler,args.event); return args.handler }
            if(cmd === 'plugin:event|unlisten') { events.delete(args.eventId); return }
            const reply = await window.desktopInvoke(cmd,args);
            if (cmd === "plugin:window|destroy") window.destroyCount++;
            if(cmd === 'uc_request' && window.delayEdit && JSON.parse(args.payload).command?.op === 'renameLine') {
              await new Promise(resolve => { window.releaseEdit = resolve });
            }
            return reply;
          }
        };
        window.__TAURI_EVENT_PLUGIN_INTERNALS__ = {unregisterListener() {}};
    """)
    page.on("pageerror", lambda err: errors.append(str(err)))
    dialog = page.get_by_role("dialog", name="有未保存的改动")
    home = page.locator(".crumbs a")
    dirty = page.locator(".dirty-dot")

    def open_city(city):
        page.locator(".city-card").filter(has=page.locator(".city-title span").get_by_text(city, exact=True)).click()
        expect(page.locator(".crumbs b")).to_have_text(city)
        page.locator(".mode-tab").filter(has_text="规划").click()

    def line_name(city):
        data = json.loads((root / city / "network.cuc5n").read_bytes())
        return data["lines"][0]["name"]

    def rename(old, new, wait=True):
        page.locator(".item-row .item-name").get_by_text(old, exact=True).click()
        name_input = page.get_by_label("名称", exact=True)
        name_input.fill(new)
        name_input.press("Tab")
        if wait:
            expect(dirty).to_be_visible()

    page.goto(url + "/#/")
    open_city("left")
    rename("东西线", "保留这条线路")
    home.click()
    if baseline:
        expect(page.locator(".city-grid")).to_be_visible()
        expect(page.get_by_role("dialog")).to_have_count(0)
        open_city("left")
        expect(page.locator(".item-row .item-name").get_by_text("东西线", exact=True)).to_be_visible()
        assert line_name("left") == "东西线" and not saves
        print("5.4.0: left workspace with dirty indicator, no prompt or save; reopening restored the old line name.")
        return

    keep = dialog.get_by_role("button", name="继续编辑")
    expect(keep).to_be_focused()
    dialog.locator(".exit-card").screenshot(path=str(output / "离开确认.png"))
    page.keyboard.press("Escape")
    expect(dialog).to_have_count(0)
    expect(dirty).to_be_visible()
    page.locator(".mode-tab").filter(has_text="预览").click()
    expect(dirty).to_be_visible()
    expect(dialog).to_have_count(0)
    page.locator(".mode-tab").filter(has_text="规划").click()
    page.evaluate("history.back()")
    expect(keep).to_be_focused()
    keep.click()
    expect(dialog).to_have_count(0)
    page.wait_for_url("**/#/studio?city=left")
    page.evaluate("location.hash = '/studio?city=right&mode=plan'")
    expect(keep).to_be_focused()
    fail_save = True
    dialog.get_by_role("button", name="保存并离开").click()
    expect(dialog.get_by_role("alert")).to_contain_text("保存失败")
    assert line_name("left") == "东西线"
    fail_save = False
    dialog.get_by_role("button", name="保存并离开").click()
    expect(page.locator(".crumbs b")).to_have_text("right")
    assert line_name("left") == "保留这条线路" and saves == [str(root / "left")] * 2
    expect(dirty).to_have_count(0)

    # Simulate a slow IPC response after the user has already pressed Home.
    page.evaluate("window.delayEdit = true")
    rename("东西线", "放弃这条线路", wait=False)
    home.click()
    page.wait_for_function("typeof window.releaseEdit === 'function'")
    expect(page.locator(".city-grid")).to_have_count(0)
    page.evaluate("window.delayEdit=false; window.releaseEdit()")
    expect(keep).to_be_focused()
    dialog.get_by_role("button", name="放弃改动并离开").click()
    expect(page.locator(".city-grid")).to_be_visible()
    assert line_name("right") == "东西线"

    open_city("right")
    home.click()
    expect(page.locator(".city-grid")).to_be_visible()
    expect(dialog).to_have_count(0)
    open_city("left")
    rename("保留这条线路", "退出前保存")
    page.evaluate("window.emitClose()")
    expect(keep).to_be_focused()
    keep.click()
    assert not destroyed
    page.evaluate("window.emitClose(); window.emitClose()")
    dialog.get_by_role("button", name="保存并退出").click()
    expect(dialog).to_have_count(0)
    page.wait_for_function("document.querySelector('.dirty-dot') === null")
    page.wait_for_function("window.destroyCount === 1")
    assert destroyed == [True] and line_name("left") == "退出前保存"
    page.locator(".locale-toggle").click()
    page.locator(".item-row .item-name").get_by_text("退出前保存", exact=True).click()
    rename_input = page.get_by_label("Name", exact=True)
    rename_input.fill("discard on close")
    rename_input.press("Tab")
    expect(dirty).to_be_visible()
    page.evaluate("window.emitClose()")
    close_dialog = page.get_by_role("dialog", name="Unsaved changes")
    expect(close_dialog.get_by_role("button", name="Keep editing")).to_be_focused()
    expect(close_dialog).to_contain_text("Save the current city before exiting?")
    close_dialog.get_by_role("button", name="Exit without saving").click()
    expect(close_dialog).to_have_count(0)
    page.wait_for_function("window.destroyCount === 2")
    assert destroyed == [True, True] and line_name("left") == "退出前保存"
    assert not errors, errors
    print("Save, discard, Escape, history back, cross-city replacement, failed I/O retry, delayed edit and duplicate close passed.")


if __name__ == "__main__":
    dist, sidecar, chrome, output = map(Path, sys.argv[1:5])
    with TemporaryDirectory() as tmp, client(sidecar) as call, sync_playwright() as pw, \
            ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(dist))) as server:
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            browser = pw.chromium.launch(executable_path=str(chrome))
            verify(browser.new_page(viewport={"width": 1440, "height": 960}),
                   f"http://127.0.0.1:{server.server_port}", call, Path(tmp), "--baseline" in sys.argv, output)
            browser.close()
        finally:
            server.shutdown()
