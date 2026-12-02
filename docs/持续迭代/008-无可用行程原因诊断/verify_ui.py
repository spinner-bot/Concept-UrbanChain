"""Check no-route guidance and exact-time retry against the compiled router."""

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
from library_import import client
from service_periods import period


def verify(page, url, call, city, output):
    call("newCity", name="导航诊断")
    for i, name in enumerate(("东站", "西站", "南站", "北站", "待建站")):
        call("command", command=dict(op="addStation", name=name, x=i * 10, y=0))
    for name, stops in (("早班线", [0, 1]), ("南北线", [2, 3])):
        call("command", command=dict(op="createLine", name=name, stops=stops))
    call("command", command=dict(op="setServicePeriods", line=0, headway=[period(28805, 32400, 120)]))
    call("saveCity", path=str(city))
    requests, errors = [], []
    legacy = False
    failed = False

    def invoke(cmd, args):
        if cmd == "list_cities":
            return [dict(json.loads((city / "manifest.json").read_bytes()), path=str(city))]
        if cmd == "uc_request":
            payload = json.loads(args["payload"])
            kind = payload.pop("type")
            if kind == "route":
                requests.append(payload["departSec"])
                if failed:
                    payload["from"] = -1
            reply = call(kind, ok=not (failed and kind == "route"), **payload)
            if legacy:
                reply.pop("diagnosis", None)
            return json.dumps(reply, ensure_ascii=False)
        if cmd == "plugin:event|listen":
            return 1

    page.expose_function("desktopInvoke", invoke)
    page.add_init_script("""
        window.__TAURI_INTERNALS__ = {metadata:{currentWindow:{label:'main'}},
          transformCallback:()=>1, invoke:(cmd,args={})=>window.desktopInvoke(cmd,args)};
        window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};
    """)
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.goto(url + "/#/studio?city=city")
    def station(selector, name):
        page.locator(selector).fill(name)
        page.get_by_role("option", name=name, exact=True).click()
    station("#nav-from", "东站")
    station("#nav-to", "西站")
    search = page.locator(".search-button")
    diag = page.locator(".route-diagnosis")
    search.click()
    expect(diag).to_contain_text("没有线路在起点运营")
    retry = diag.get_by_role("button", name="按 08:00:05 重新查询")
    expect(retry).to_be_visible()
    diag.screenshot(path=str(output / "停运诊断.png"))
    retry.click()
    expect(page.locator(".route-card")).to_have_count(1)
    expect(diag).to_have_count(0)
    assert requests == [28800, 28805], requests
    expect(page.locator("#nav-from")).to_have_value("东站")
    expect(page.locator("#nav-to")).to_have_value("西站")
    station("#nav-to", "北站")
    expect(page.locator(".route-card")).to_have_count(0)
    search.click()
    expect(diag).to_contain_text("无法沿现有线路和换乘站到达")
    station("#nav-to", "待建站")
    expect(diag).to_have_count(0)
    search.click()
    expect(diag).to_contain_text("终点没有线路停靠")
    page.locator(".locale-toggle").click()
    expect(diag).to_contain_text("No line serves the destination")
    station("#nav-to", "西站")
    clock = page.locator('input[type="time"]')
    clock.fill("11:30:00")
    clock.dispatch_event("change")
    search.click()
    expect(diag).to_contain_text("No line is operating")
    expect(diag.get_by_role("button")).to_have_count(0)
    legacy = True
    search.click()
    expect(diag).to_contain_text("No journey was found")
    failed = True
    search.click()
    expect(page.get_by_role("alert").filter(has_text="invalid origin or destination")).to_be_visible()
    expect(diag).to_have_count(0)
    failed = False
    legacy = False
    clock.fill("08:01:00")
    clock.dispatch_event("change")
    search.click()
    expect(page.locator(".route-card")).to_have_count(1)
    expect(page.get_by_role("alert")).to_have_count(0)
    assert not errors, errors
    print("Coverage, disconnected service, origin closed, exact five-second retry, exhausted schedule, English, legacy and error recovery passed.")


if __name__ == "__main__":
    dist, sidecar, chrome, output = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp, client(sidecar) as call, sync_playwright() as pw, \
            ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(dist))) as server:
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            browser = pw.chromium.launch(executable_path=str(chrome))
            verify(browser.new_page(viewport={"width": 1440, "height": 960}),
                   f"http://127.0.0.1:{server.server_port}", call, Path(tmp) / "city", output)
            browser.close()
        finally:
            server.shutdown()
