"""Check library search and resume through real Vue entry points on both runtimes."""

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


def check_restart(pw, chrome, url, profile):
    # 两个 Chromium 进程仅共享用户目录，不共享上下文或页面。
    with pw.chromium.launch_persistent_context(str(profile), executable_path=str(chrome)) as first:
        page = first.new_page()
        page.goto(url)
        card = page.locator(".city-card:not(.empty)").nth(1)
        expect(card).to_be_visible()
        href = card.get_attribute("href")
        card.click()
        expect(page.locator(".stage-badge")).to_contain_text("浏览器只读预览")
    with pw.chromium.launch_persistent_context(str(profile), executable_path=str(chrome)) as second:
        page = second.new_page()
        page.goto(url)
        expect(page.locator(".secondary-action")).to_have_attribute("href", href)
    print("A fresh Chromium process with the same profile resumed the last city.")


def check(browser, url, call, root, output):
    for code, title in (("harbor-east", "河港"), ("harbor-west", "河港"), ("river", "江城")):
        call("newCity", id=code, name=title)
        call("saveCity", path=str(root / code))
    def catalog():
        return [dict(json.loads(p.read_bytes()), path=str(p.parent))
                for p in sorted(root.glob("*/manifest.json"))]
    fail_load = False
    def invoke(cmd, args):
        if cmd == "list_cities":
            return catalog()
        if cmd == "city_root":
            return str(root)
        if cmd == "uc_request":
            data = json.loads(args["payload"])
            kind = data.pop("type")
            if kind == "loadCity" and fail_load:
                data["path"] = str(root / "removed")
                return json.dumps(call(kind, ok=False, **data))
            return json.dumps(call(kind, **data), ensure_ascii=False)
        if cmd == "plugin:event|listen":
            return 1
    errors = []
    ctx = browser.new_context(viewport={"width":1360,"height":900})
    ctx.expose_function("nativeInvoke", invoke)
    ctx.add_init_script("""window.__TAURI_INTERNALS__ = {metadata:{currentWindow:{label:'main'}},
      transformCallback:()=>1, invoke:(cmd,args={})=>window.nativeInvoke(cmd,args)};
      window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};""")
    pg = ctx.new_page()
    pg.on("pageerror", lambda err: errors.append(str(err)))
    pg.goto(url)
    cards = pg.locator(".city-card:not(.empty)")
    search = pg.get_by_role("searchbox")
    resume = pg.locator(".secondary-action")
    expect(cards).to_have_count(3)
    expect(resume).to_have_text("打开示例城市")
    search.fill("河港")
    expect(cards).to_have_count(2)
    expect(pg.get_by_role("status")).to_contain_text("2 / 3")
    pg.locator(".library").screenshot(path=str(output/"同名城市查找.png"))
    search.fill("　ＨＡＲＢＯＲ　 西端")
    expect(cards).to_have_count(0)
    pg.get_by_role("button",name="显示全部城市").click()
    expect(search).to_be_focused()
    expect(cards).to_have_count(3)
    search.fill("ＥＡＳＴ 河港")
    expect(cards).to_have_count(1)
    expect(cards.first).to_contain_text("harbor-east")
    search.press("Escape")
    expect(cards).to_have_count(3)
    search.fill("WEST")
    cards.first.click()
    expect(pg.locator(".stage-badge")).to_contain_text("城市已载入")
    pg.locator(".crumbs a").click()
    expect(resume).to_contain_text("继续打开「河港」")
    expect(resume.locator(".resume-id")).to_have_text("harbor-west")
    expect(resume).to_have_attribute("href",re.compile("harbor-west"))
    pg.reload()
    expect(resume).to_have_attribute("href",re.compile("harbor-west"))
    fail_load = True
    cards.filter(has_text="harbor-east").click()
    expect(pg.locator(".empty-link")).to_be_visible()
    pg.locator(".empty-link").click()
    expect(resume).to_have_attribute("href",re.compile("harbor-west"))
    fail_load = False
    pg.locator(".primary-action").click()
    expect(pg.locator(".stage-badge")).to_contain_text("新城市已创建")
    assert pg.evaluate("localStorage.getItem('uc-last-opened-city')") == "harbor-west"
    pg.locator(".save-button").click()
    expect(pg.locator(".stage-badge")).to_contain_text("已保存到")
    pg.locator(".crumbs a").click()
    expect(resume).to_have_text("继续打开「新建城市」")
    saved_id = pg.evaluate("localStorage.getItem('uc-last-opened-city')")
    assert (root/saved_id/"manifest.json").is_file()
    pg.evaluate("localStorage.setItem('uc-last-opened-city','removed-city')")
    pg.reload()
    expect(resume).to_have_text("打开示例城市")
    pg.locator(".locale-toggle").click()
    pg.set_viewport_size({"width":390,"height":844})
    expect(search).to_have_accessible_name("Find by city name or ID")
    search.fill("XYZ")
    expect(pg.get_by_role("status")).to_contain_text("0 of 4 cities match")
    pg.locator(".library").screenshot(path=str(output/"手机宽度无匹配.png"))
    controls = [search, pg.get_by_role("button",name="Import city package"), pg.get_by_role("button",name="Show all cities")]
    for control in controls:
        rect=control.bounding_box()
        assert rect and rect["x"] >= 0 and rect["x"] + rect["width"] <= 390, rect
    ctx.close()
    print("Desktop catalog: 3 synthetic cities, duplicate names, multi-term width/case normalization, keyboard clear, reload, failed load, unsaved/newly saved city, missing previous ID, English and narrow layout passed.")

    ctx = browser.new_context()
    pg=ctx.new_page()
    pg.on("pageerror", lambda err: errors.append(str(err)))
    pg.goto(url)
    cards=pg.locator(".city-card:not(.empty)")
    expect(cards.first).to_be_visible()
    second=cards.nth(1)
    href=second.get_attribute("href")
    second.click()
    expect(pg.locator(".stage-badge")).to_contain_text("浏览器只读预览")
    pg.locator(".crumbs a").click()
    expect(pg.locator(".secondary-action")).to_have_attribute("href",href)
    pg.reload()
    expect(pg.locator(".secondary-action")).to_have_attribute("href",href)
    ctx.close()
    ctx=browser.new_context()
    ctx.add_init_script("""Object.defineProperty(window, 'localStorage', {get(){throw new DOMException('Blocked','SecurityError')}})""")
    pg=ctx.new_page()
    pg.on("pageerror", lambda err: errors.append(str(err)))
    pg.goto(url)
    pg.locator(".city-card:not(.empty)").first.click()
    expect(pg.locator(".stage-badge")).to_contain_text("浏览器只读预览")
    pg.locator(".crumbs a").click()
    expect(pg.locator(".secondary-action")).to_have_text("打开示例城市")
    ctx.close()
    assert not errors, errors
    print("Static catalog: live preview remembered, page reload restored the same target, blocked storage kept sample and preview usable.")


if __name__ == "__main__":
    dist, sidecar, chrome, output = map(Path,sys.argv[1:5])
    with TemporaryDirectory() as temp, client(sidecar) as call, sync_playwright() as pw, \
            ThreadingHTTPServer(("127.0.0.1",0),partial(SimpleHTTPRequestHandler,directory=str(dist))) as server:
        Thread(target=server.serve_forever,daemon=True).start()
        try:
            browser=pw.chromium.launch(executable_path=str(chrome))
            check(browser, f"http://127.0.0.1:{server.server_port}", call, Path(temp), output)
            browser.close()
            check_restart(pw, chrome, f"http://127.0.0.1:{server.server_port}",Path(temp)/"browser-profile")
        finally:
            server.shutdown()
