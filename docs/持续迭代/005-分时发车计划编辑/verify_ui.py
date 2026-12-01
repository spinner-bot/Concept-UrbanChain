"""Exercise the schedule editor and read-only timetable using a synthetic city."""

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


def verify(page, address, call, city, output):
    errors = []
    writes = []

    def invoke(cmd, args):
        if cmd == "list_cities":
            return [dict(json.loads((city / "manifest.json").read_bytes()), path=str(city))]
        if cmd == "uc_request":
            payload = json.loads(args["payload"])
            kind = payload.pop("type")
            reply = call(kind, **payload)
            if payload.get("command", {}).get("op") == "setServicePeriods":
                writes.append(payload["command"]["headway"])
            return json.dumps(reply, ensure_ascii=False)
        if cmd == "plugin:event|listen":
            return 1

    page.expose_function("desktopInvoke", invoke)
    page.add_init_script("""
        window.__TAURI_INTERNALS__ = {metadata:{currentWindow:{label:'main'}},
            transformCallback: () => 1, invoke: (cmd,args={}) => window.desktopInvoke(cmd,args)};
        window.__TAURI_EVENT_PLUGIN_INTERNALS__ = {unregisterListener() {}};
    """)
    page.on("pageerror", lambda err: errors.append(str(err)))
    page.goto(address + "/#/studio?city=city&mode=plan")
    page.locator(".item-row").filter(has_text="东西线").click()
    schedule = page.locator(".schedule")
    rows = schedule.locator("tbody tr")
    expect(rows).to_have_count(1)
    expect(rows.first).to_contain_text("24:00")
    edit = schedule.get_by_role("button", name="编辑时段")
    edit.click()
    schedule.get_by_role("button", name="拆分时段").click()
    periods = schedule.locator(".period")
    expect(periods).to_have_count(2)
    periods.nth(1).get_by_label("开始时刻").fill("07:00")
    apply = schedule.get_by_role("button", name="应用时段")
    expect(apply).to_be_disabled()
    expect(schedule.get_by_role("alert")).to_contain_text("重叠")
    schedule.get_by_role("button", name="取消").click()
    expect(rows).to_have_count(1)
    assert not writes
    edit.click()
    schedule.get_by_role("button", name="拆分时段").click()
    periods.first.get_by_label("结束时刻").fill("07:00")
    periods.nth(1).get_by_label("开始时刻").fill("07:00")
    periods.nth(1).get_by_label("间隔（秒）").fill("120")
    schedule.get_by_role("button", name="添加时段").click()
    expect(periods).to_have_count(3)
    periods.last.get_by_role("button", name="删除时段").click()
    expect(apply).to_be_enabled()
    apply.click()
    expect(rows).to_have_count(2)
    assert len(writes) == 1
    page.locator('button[title*="Ctrl+Z"]').click()
    expect(rows).to_have_count(1)
    page.locator('button[title*="Ctrl+Shift+Z"]').click()
    expect(rows).to_have_count(2)
    schedule.screenshot(path=str(output / "线路运营表.png"))
    page.locator(".mode-tab").filter(has_text="预览").click()
    page.get_by_label("查看线路班次").select_option("0")
    expect(rows).to_have_count(2)
    expect(edit).to_have_count(0)
    for selector, name in (("#nav-from", "东站"), ("#nav-to", "西站")):
        page.locator(selector).fill(name)
        page.get_by_role("option", name=name, exact=True).click()
    page.locator(".search-button").click()
    expect(page.locator(".first-wait")).to_contain_text("1 分")
    page.locator(".locale-toggle").click()
    expect(schedule).to_contain_text("Service frequency")
    expect(page.locator(".first-wait")).to_contain_text("1 min")
    assert not errors, errors
    print("Split, add/delete, overlap rejection, cancel, single apply, undo/redo, read-only preview, 60-second wait and English passed.")


if __name__ == "__main__":
    dist, sidecar, chrome, output = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp, client(sidecar) as call, sync_playwright() as pw, \
            ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(dist))) as server:
        city = Path(tmp) / "city"
        make_line(call, city)
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            browser = pw.chromium.launch(executable_path=str(chrome))
            verify(browser.new_page(viewport={"width": 1440, "height": 960}),
                   f"http://127.0.0.1:{server.server_port}", call, city, output)
            browser.close()
        finally:
            server.shutdown()
