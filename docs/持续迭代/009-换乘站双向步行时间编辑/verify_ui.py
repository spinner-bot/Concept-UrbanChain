"""Drive transfer-pair editing on a three-line interchange via the production workspace."""

import json
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from threading import Thread
from playwright.sync_api import expect, sync_playwright

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tests"))
from transfer_pair import client, make_interchange


def verify(page, url, root, call, output):
    make_interchange(call, root)
    changes, errors = [], []
    legacy = False

    def invoke(cmd, args):
        if cmd == "list_cities":
            return [dict(json.loads((root / "manifest.json").read_bytes()), path=str(root))]
        if cmd == "uc_request":
            fields = json.loads(args["payload"])
            kind = fields.pop("type")
            result = call(kind, **fields)
            if fields.get("command", {}).get("op") == "setTransferPair":
                changes.append(fields["command"])
            if legacy and "document" in result:
                result["document"].pop("defaultTransferSec", None)
                result["document"].pop("transfers", None)
            return json.dumps(result, ensure_ascii=False)
        if cmd == "plugin:event|listen":
            return 1
    page.expose_function("desktopInvoke", invoke)
    page.add_init_script("""
        window.completedTransferEdits = 0;
        window.__TAURI_INTERNALS__ = {metadata:{currentWindow:{label:'main'}},
          transformCallback:()=>1, async invoke(cmd,args={}) {
            const reply = await window.desktopInvoke(cmd,args);
            if (cmd === 'uc_request' && JSON.parse(args.payload).command?.op === 'setTransferPair'
                && JSON.parse(reply).ok) window.completedTransferEdits++;
            return reply;
          }};
        window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};
    """)
    page.on("pageerror", lambda e: errors.append(str(e)))
    address = url + "/#/studio?city=city&mode=plan"
    page.goto(address)
    def select_station(name):
        page.locator(".item-row .item-name").get_by_text(name, exact=True).click()
    form = page.locator(".transfer-times")
    select_station("西")
    expect(form).to_have_count(0)
    select_station("中心")
    expect(form).to_be_visible()
    fields = form.get_by_role("textbox")
    save = form.get_by_role("button", name="应用换乘时间")
    expect(fields.nth(0)).to_have_value("120")
    expect(fields.nth(1)).to_have_value("120")
    expect(save).to_be_disabled()
    fields.nth(0).fill("-1")
    expect(form.get_by_role("alert")).to_be_visible()
    expect(save).to_be_disabled()
    form.get_by_role("button", name="取消修改").click()
    expect(fields.first).to_have_value("120")
    assert not changes
    fields.nth(0).fill("45.5")
    fields.nth(1).fill("240")
    save.click()
    expect(form.locator("fieldset")).to_be_enabled()
    expect(save).to_be_disabled()
    page.wait_for_function("window.completedTransferEdits === 1")
    form.screenshot(path=str(output / "双向换乘面板.png"))
    assert len(changes) == 1 and changes[0]["forwardSeconds"] == 45.5 and changes[0]["reverseSeconds"] == 240
    page.locator('button[title*="Ctrl+Z"]').click()
    expect(fields.first).to_have_value("120")
    expect(fields.nth(1)).to_have_value("120")
    page.locator('button[title*="Ctrl+Shift+Z"]').click()
    expect(fields.first).to_have_value("45.5")
    form.get_by_label("第二条线路").select_option("2")
    expect(fields.first).to_have_value("120")
    fields.first.fill("0")
    save.click()
    expect(form.locator("fieldset")).to_be_enabled()
    expect(save).to_be_disabled()
    expect(fields.first).to_have_value("0")
    page.wait_for_function("window.completedTransferEdits === 2")
    assert changes[-1]["forwardSeconds"] == 0 and "reverseSeconds" not in changes[-1], (changes, form.inner_text())
    form.get_by_label("第一条线路").select_option("2")
    expect(fields.first).to_have_value("120")
    expect(fields.nth(1)).to_have_value("0")
    page.locator(".mode-tab").filter(has_text="预览").click()
    for selector, name in (("#nav-from", "西"), ("#nav-to", "东")):
        page.locator(selector).fill(name)
        page.get_by_role("option", name=name, exact=True).click()
    page.locator(".search-button").click()
    expect(page.locator(".route-card")).to_have_count(1)
    page.get_by_role("button", name="交换起终点").click()
    page.locator(".search-button").click()
    expect(page.locator(".route-card")).to_have_count(1)
    page.locator(".save-button").click()
    expect(page.locator(".dirty-dot")).to_have_count(0)
    legacy = True
    page.reload()
    select_station("中心")
    expect(form).to_contain_text("当前核心未提供换乘时间详情。")
    expect(form.get_by_role("textbox")).to_have_count(0)
    page.locator(".locale-toggle").click()
    expect(form).to_contain_text("This core does not provide transfer details.")
    assert not errors, errors
    print("Single-line station hidden, pair apply/cancel, invalid input, undo/redo, swapped direction, zero override and legacy view passed.")


if __name__ == "__main__":
    dist, sidecar, chrome, output = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp, client(sidecar) as call, sync_playwright() as pw, \
            ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(dist))) as server:
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            browser = pw.chromium.launch(executable_path=str(chrome))
            verify(browser.new_page(viewport={"width": 1440, "height": 960}),
                   f"http://127.0.0.1:{server.server_port}", Path(tmp) / "city", call, output)
            browser.close()
        finally:
            server.shutdown()
