"""Verify the built Vue app against a real sidecar. Requires Playwright and Chromium.

python3 verify_ui.py PATH_TO_DIST PATH_TO_SIDECAR PATH_TO_CHROMIUM SCREENSHOT_DIR
"""

from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Thread
import json
import subprocess
import sys

from playwright.sync_api import expect, sync_playwright


def check_page(browser, port, process, city, locale, output, legacy=False):
    def invoke(cmd, args):
        if cmd == "list_cities":
            return [{**json.loads((city / "manifest.json").read_text(encoding="utf-8")),
                     "path": str(city)}]
        if cmd == "uc_request":
            process.stdin.write(args["payload"] + "\n")
            process.stdin.flush()
            reply = json.loads(process.stdout.readline())
            if legacy:
                for route in reply.get("routes", []):
                    route.pop("departTime")
                    route.pop("arriveTime")
            return json.dumps(reply)
        if cmd == "plugin:event|listen":
            return 1
        return None

    context = browser.new_context(viewport={"width": 1440, "height": 960})
    context.expose_function("desktopInvoke", invoke)
    context.add_init_script(f"localStorage.setItem('uc.locale', '{locale}')")
    context.add_init_script("""
        window.__TAURI_INTERNALS__ = {
            metadata: { currentWindow: { label: 'main' } },
            transformCallback: () => 1,
            invoke: (cmd, args = {}) => window.desktopInvoke(cmd, args)
        };
        window.__TAURI_EVENT_PLUGIN_INTERNALS__ = { unregisterListener() {} };
    """)
    page = context.new_page()
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.goto(f"http://127.0.0.1:{port}/#/studio?city={city.name}")
    overnight = city.name == "demo"
    endpoints = ("West", "South") if overnight else ("锦岚中心", "鹤汀机场二号航站楼")
    for element, station in zip(("#nav-from", "#nav-to"), endpoints):
        page.locator(element).fill(station)
        page.get_by_role("option", name=station, exact=True).click()
    if overnight:
        clock = page.locator('input[type=time]')
        clock.fill("23:59")
        clock.dispatch_event("change")
    page.locator(".search-button").click()
    cards = page.locator(".route-card")
    expect(cards).to_have_count(1 if overnight else 3)
    active = page.locator('.route-card[aria-pressed="true"]')
    if legacy:
        expect(active.locator(".route-time")).to_have_count(0)
        expect(active.locator(".leg-times")).to_have_count(0)
        expect(active.locator(".leg-stations")).to_contain_text("West")
    elif not overnight:
        cards.nth(2).click()
        expect(active.locator(".route-time")).to_contain_text("09:04")
        expect(active.locator(".leg-times")).to_have_count(3)
        expect(active.locator(".leg-times").last).to_contain_text("09:04")
        expect(active.locator(".first-wait")).to_contain_text("首段预计候车")
        expect(page.locator(".route-card:not(.active) .leg-times")).to_have_count(0)
        page.locator(".preference").nth(1).click()
        expect(active.locator(".route-time")).to_contain_text("09:04")
    else:
        expect(active.locator(".route-time")).to_contain_text("Departs 23:59")
        expect(active.locator(".route-time")).to_contain_text("Arrives 00:06 (+1d)")
        expect(active.locator(".first-wait")).to_contain_text("Initial wait · 2 min 30 sec")
        expect(active.locator(".leg-times")).to_contain_text("Board")
        expect(active.locator(".leg-times")).to_contain_text("Alight")
    if not legacy:
        active.screenshot(path=str(output / f"{city.name}-{locale}.png"))
    print(f"{city.name} {locale}: {active.inner_text()}")
    assert not errors, errors
    context.close()


if __name__ == "__main__":
    dist, executable, chromium, output = map(Path, sys.argv[1:])
    cities = Path(__file__).resolve().parents[3] / "data/cities"
    handler = partial(SimpleHTTPRequestHandler, directory=str(dist))
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server, subprocess.Popen(
        [str(executable)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        text=True, encoding="utf-8",
    ) as process, sync_playwright() as pw:
        assert json.loads(process.stdout.readline())["ready"]
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            browser = pw.chromium.launch(executable_path=str(chromium))
            for city, locale in (("hetin-landu", "zh"), ("demo", "en")):
                check_page(browser, server.server_port, process, cities / city, locale, output)
            check_page(browser, server.server_port, process, cities / "demo", "en", output, legacy=True)
            browser.close()
        finally:
            process.stdin.close()
            server.shutdown()
