"""Exercise real Vue controls, IndexedDB and the compiled sidecar on isolated cities."""
from contextlib import ExitStack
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
from library_import import client
from service_periods import make_line, period


def prepare(call, root):
    for name in ("city", "other"):
        city = root / name
        make_line(call, city)
        call("command", command=dict(op="setServicePeriods", line=0, headway=[period(28800, 86400, 300)]))
        call("saveCity", path=str(city))
        manifest = city / "manifest.json"
        meta = json.loads(manifest.read_bytes())
        meta["id"] = name
        manifest.write_text(json.dumps(meta, ensure_ascii=False), encoding="utf-8")


def bridge(page, call, root, errors):
    def invoke(cmd, args):
        if cmd == "list_cities":
            return [dict(json.loads(p.read_bytes()), path=str(p.parent)) for p in root.glob("*/manifest.json")]
        if cmd == "uc_request":
            data = json.loads(args["payload"])
            return json.dumps(call(data.pop("type"), **data), ensure_ascii=False)
        if cmd == "city_root":
            return str(root)
        if cmd == "plugin:event|listen":
            return 1
    page.expose_function("desktopInvoke", invoke)
    page.add_init_script("""window.__TAURI_INTERNALS__={metadata:{currentWindow:{label:'main'}},transformCallback:()=>1,
      invoke:async (cmd,args={})=>{const result=await window.desktopInvoke(cmd,args);
        if(cmd==='uc_request' && JSON.parse(args.payload).type==='measureCommutes' && window.holdCommute){
          window.holdCommute=false; await new Promise(resolve=>window.releaseCommute=resolve);
        } return result; }};
      window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};""")
    page.on("pageerror", lambda error: errors.append(str(error)))


def choose(page, selector, name):
    page.locator(selector).fill(name)
    page.get_by_role("option", name=name, exact=True).click()


def verify(context, url, exe, root, output):
    errors = []
    with ExitStack() as stack:
        page = context.new_page()
        bridge(page, stack.enter_context(client(exe)), root, errors)
        page.goto(url + "/#/studio?city=city")
        choose(page, "#nav-from", "东站")
        choose(page, "#nav-to", "西站")
        add = page.locator(".add-trip")
        inspector = page.locator(".open-commutes")
        clock = page.locator('input[type="time"]')
        for n, time in enumerate(("08:00:05", "21:00", "07:00"), 1):
            clock.fill(time)
            add.click()
            expect(inspector).to_contain_text(f"({n})")
            expect(add).to_be_disabled()
        expect(page.locator(".dirty-dot")).to_have_count(0)
        inspector.click()
        dialog = page.get_by_role("dialog", name="通勤行程对照")
        expect(dialog).to_contain_text("可达行程 2 → 2 / 3")
        expect(dialog.locator(".change-counts")).to_have_count(0)
        page.keyboard.press("Escape")
        expect(inspector).to_be_focused()
        page.locator(".mode-tab").filter(has_text="规划").click()
        page.locator(".item-row .item-name").get_by_text("东西线", exact=True).click()
        page.get_by_role("button", name="编辑时段").click()
        schedule = page.locator(".period")
        schedule.get_by_label("开始时刻").fill("07:00")
        schedule.get_by_label("结束时刻").fill("09:00")
        schedule.get_by_label("间隔（秒）").fill("121")
        page.get_by_role("button", name="应用时段").click()
        expect(page.locator(".dirty-dot")).to_be_visible()
        page.locator(".mode-tab").filter(has_text="预览").click()
        inspector.click()
        expect(dialog.locator(".change-counts")).to_contain_text("缩短 1")
        expect(dialog.locator(".change-counts")).to_contain_text("不再可达 1")
        expect(dialog.locator(".change-counts")).to_contain_text("恢复可达 1")
        peak = dialog.locator("tbody").filter(has_text="08:00:05")
        peak.locator(".trip-details").click()
        expect(peak.locator(".expanded")).to_contain_text("1 分 0.5 秒")
        expect(peak.locator(".trip-delta")).to_contain_text("缩短 1 分 29.5 秒")
        dialog.screenshot(path=str(output / "通勤行程对照.png"))
        peak.get_by_role("button", name="查看当前路线").click()
        expect(page.locator(".route-card.active")).to_be_visible()
        expect(clock).to_have_value("08:00:05")
        expect(page.locator(".preference.active")).to_contain_text("时间短")
        page.locator(".save-button").click()
        expect(page.locator(".dirty-dot")).to_have_count(0)
        page.reload()
        inspector.click()
        expect(dialog.locator(".change-counts")).to_contain_text("不再可达 1")
        # Two independent workspaces opened the same stored baseline.
        peak.locator(".trip-details").click()
        peak.get_by_role("button", name="移除", exact=True).click()
        stale_confirm = peak.get_by_role("button", name="确认", exact=True)
        expect(stale_confirm).to_be_visible()
        other = context.new_page()
        bridge(other, stack.enter_context(client(exe)), root, errors)
        other.goto(url + "/#/studio?city=city")
        other.locator(".open-commutes").click()
        other_peak = other.locator(".commute-dialog tbody").filter(has_text="08:00:05")
        other_peak.locator(".trip-details").click()
        other_peak.get_by_role("button", name="更新此基准").click()
        other_peak.get_by_role("button", name="确认", exact=True).click()
        expect(other_peak.locator(".trip-delta")).to_have_text("耗时相同")
        # Dispatch the pending action without refocusing; this forces compare-and-set
        # against the old timestamp even on window managers that refresh on activation.
        stale_confirm.evaluate("button => button.click()")
        expect(dialog.get_by_role("alert")).to_have_text("基准已在其他窗口更改，请刷新。")
        dialog.get_by_role("button", name="重新计算").click()
        expect(peak.locator(".trip-delta")).to_have_text("耗时相同")
        peak.get_by_role("button", name="移除", exact=True).click()
        peak.get_by_role("button", name="取消", exact=True).click()
        expect(dialog.locator("tbody")).to_have_count(3)
        peak.get_by_role("button", name="移除", exact=True).click()
        peak.get_by_role("button", name="确认", exact=True).click()
        expect(dialog.locator("tbody")).to_have_count(2)
        page.keyboard.press("Escape")
        page.locator(".locale-toggle").click()
        page.set_viewport_size({"width":1000,"height":760})
        inspector.click()
        english = page.get_by_role("dialog", name="Commute comparison")
        expect(english).to_contain_text("No longer reachable")
        expect(english).to_contain_text("Became reachable")
        assert english.evaluate("d=>d.getBoundingClientRect().right<=innerWidth && d.scrollWidth<=d.clientWidth+1")
        page.evaluate("window.holdCommute=true")
        english.get_by_role("button", name="Recalculate").click()
        page.wait_for_function("typeof window.releaseCommute==='function'")
        page.keyboard.press("Escape")
        page.evaluate("location.hash='/studio?city=other'")
        expect(page.locator(".open-commutes")).to_contain_text("(0)")
        page.evaluate("window.releaseCommute()")
        page.locator(".open-commutes").click()
        expect(english).to_contain_text("Choose stations")
        expect(english.locator("tbody")).to_have_count(0)
        assert not errors, errors
        print("Actual schedule edit, faster/lost/newly reachable trips, exact time drill-down, unchanged baseline after reopen, two windows, stale delete rejected after peer update, reset/removal, late reply, city isolation and 1000px English dialog passed.")


if __name__ == "__main__":
    dist, exe, chrome, output = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp, client(exe) as setup, sync_playwright() as pw, \
            ThreadingHTTPServer(("127.0.0.1",0),partial(SimpleHTTPRequestHandler,directory=str(dist))) as server:
        root = Path(tmp)
        prepare(setup, root)
        Thread(target=server.serve_forever,daemon=True).start()
        try:
            browser = pw.chromium.launch(executable_path=str(chrome))
            verify(browser.new_context(viewport={"width":1440,"height":960}), f"http://127.0.0.1:{server.server_port}",
                   exe, root, output)
            browser.close()
        finally:
            server.shutdown()
