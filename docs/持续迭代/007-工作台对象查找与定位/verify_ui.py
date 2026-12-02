"""Check workspace search, projected geometry and older static scenes on a synthetic network."""

from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import re
import sys
from tempfile import TemporaryDirectory
from threading import Thread
from playwright.sync_api import expect, sync_playwright

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tests"))
from library_import import client


def make_city(call, root):
    call("newCity", name="查找验收")
    for name, x, y in [("同名站", -120, 30), ("同名站", 80, -40), ("远郊站", 1200, 250)]:
        call("command", command=dict(op="addStation", name=name, x=x, y=y))
    call("command", command=dict(op="createLine", name="东西线", stops=[0, 1]))
    call("saveCity", path=str(root))
    return call("loadCity", path=str(root))


def run_test(browser, url, root, call, initial, output):
    context = browser.new_context(viewport={"width": 1440, "height": 960})
    errors = []
    edits = []

    def invoke(cmd, args):
        if cmd == "list_cities":
            return [dict(json.loads((root / "manifest.json").read_bytes()), path=str(root))]
        if cmd == "uc_request":
            fields = json.loads(args["payload"])
            kind = fields.pop("type")
            if kind == "command":
                edits.append(fields["command"]["op"])
            return json.dumps(call(kind, **fields), ensure_ascii=False)
        if cmd == "plugin:event|listen":
            return 1

    context.expose_function("desktopInvoke", invoke)
    context.add_init_script("""
        window.__TAURI_INTERNALS__ = {metadata:{currentWindow:{label:'main'}},
            transformCallback: () => 1, invoke:(cmd,args={})=>window.desktopInvoke(cmd,args)};
        window.__TAURI_EVENT_PLUGIN_INTERNALS__ = {unregisterListener() {}};
    """)
    page = context.new_page()
    page.on("pageerror", lambda err: errors.append(str(err)))
    page.goto(url + "/#/studio?city=city")
    start = page.locator("#nav-from")
    start.fill("远郊站")
    page.get_by_role("option", name="远郊站", exact=True).click()
    page.locator(".command-button").click()
    dialog = page.get_by_role("dialog")
    search = dialog.get_by_role("combobox")
    options = dialog.get_by_role("option")
    expect(search).to_be_focused()
    search.fill("同名站")
    expect(options).to_have_count(2)
    stations = initial["document"]["stations"]
    for i in range(2):
        expect(options.nth(i)).to_contain_text(stations[i]["id"])
    dialog.locator(".palette").screenshot(path=str(output / "同名站查找.png"))
    search.dispatch_event("keydown", {"key": "Enter", "isComposing": True})
    expect(dialog).to_be_visible()
    search.press("ArrowDown")
    expect(options.nth(1)).to_have_attribute("aria-selected", "true")
    search.press("Enter")
    expect(dialog).to_have_count(0)
    expect(start).to_have_value("远郊站")
    expect(page.locator("#nav-to")).to_have_value("")

    rect = page.locator(".map-canvas").bounding_box()

    def coordinates(fx, fy):
        page.mouse.move(rect["x"] + fx * rect["width"], rect["y"] + fy * rect["height"])
        text = page.locator(".statusbar span").first.inner_text()
        return tuple(map(float, re.findall(r"-?\d+(?:\.\d+)?", text)))

    x, y = coordinates(.5, .5)
    assert abs(x - 80) < 2 and abs(y - 40) < 2, (x, y)
    page.keyboard.press("Control+k")
    target_id = stations[0]["id"]
    search.fill("".join(chr(ord(c) + 0xfee0) if '!' <= c <= '~' else c for c in target_id))
    expect(options.first).to_contain_text(target_id)
    search.press("Enter")
    expect(dialog).to_have_count(0)
    x, y = coordinates(.5, .5)
    assert abs(x + 120) < 2 and abs(y + 30) < 2, (x, y)

    page.keyboard.press("Control+k")
    search.fill("东西线")
    search.press("Enter")
    expect(dialog).to_have_count(0)
    expect(page.get_by_label("查看线路班次")).to_have_value("0")
    left, top = coordinates(.01, .01)
    right, bottom = coordinates(.99, .99)
    assert left < -120 < 80 < right < 200 and top < -30 < 40 < bottom, (left, top, right, bottom)
    expect(start).to_have_value("远郊站")
    expect(page.locator(".dirty-dot")).to_have_count(0)
    expect(page.locator('button[title*="Ctrl+Z"]')).to_be_disabled()
    page.locator(".locale-toggle").click()
    page.keyboard.press("Control+k")
    search.fill("no matches whatsoever")
    expect(dialog.get_by_role("status")).to_have_text("No matching results")
    search.press("Escape")
    expect(dialog).to_have_count(0)
    page.keyboard.press("Control+k")
    search.fill("SAVE")
    expect(options.first).to_contain_text("Save city")
    search.fill("Fit view")
    search.press("Enter")
    expect(dialog).to_have_count(0)
    assert not errors and not edits, (errors, edits)
    context.close()

    # Serve a geometry-only publication of the same synthetic city.
    static = browser.new_page(viewport={"width": 1000, "height": 760})
    static.route("**/cities.json", lambda r: r.fulfill(json=[dict(id="fixture", name="测试", scene="/cities/fixture.json")]))
    static.route("**/cities/fixture.json", lambda r: r.fulfill(json=initial["scene"]))
    static.goto(url + "/#/studio?city=fixture")
    expect(static.locator(".map-canvas")).to_be_visible()
    static.locator(".command-button").click()
    q = static.get_by_role("combobox")
    q.fill("同名站")
    expect(static.get_by_role("option")).to_have_count(2)
    q.fill("保存")
    expect(static.get_by_role("option")).to_have_count(0)
    q.fill("线路 1")
    expect(static.get_by_role("option")).to_have_count(1)
    q.press("Enter")
    expect(static.get_by_role("dialog")).to_have_count(0)
    static.close()
    print("Same-name stations, exact normalized ID, IME, keyboard, centered station, line bounds, preserved endpoints, English commands and read-only fallback passed.")


if __name__ == "__main__":
    dist, sidecar, chrome, output = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp, client(sidecar) as call, sync_playwright() as pw, \
            ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(dist))) as server:
        root = Path(tmp) / "city"
        initial = make_city(call, root)
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            browser = pw.chromium.launch(executable_path=str(chrome))
            run_test(browser, f"http://127.0.0.1:{server.server_port}", root, call, initial, output)
            browser.close()
        finally:
            server.shutdown()
