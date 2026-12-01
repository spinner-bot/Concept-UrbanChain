"""Drive the production planner with Chromium and the compiled uc_sidecar.

Pass dist, sidecar executable, Chromium executable and a screenshot directory.
"""

import json
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from subprocess import PIPE, Popen
from threading import Thread
import sys

from playwright.sync_api import expect, sync_playwright


def check(page, port, process, output):
    city = Path(__file__).resolve().parents[3] / "data/cities/demo"
    history = []
    errors = []

    def invoke(cmd, args):
        if cmd == "list_cities":
            return [{**json.loads((city / "manifest.json").read_text()), "path": str(city)}]
        if cmd == "uc_request":
            request = json.loads(args["payload"])
            process.stdin.write(args["payload"] + "\n")
            process.stdin.flush()
            raw = process.stdout.readline()
            history.append((request["type"], json.loads(raw)))
            return raw
        if cmd == "plugin:event|listen":
            return 1
        return None

    page.expose_function("desktopInvoke", invoke)
    page.add_init_script("""
        window.__TAURI_INTERNALS__ = {
            metadata: {currentWindow:{label:'main'}}, transformCallback: () => 1,
            invoke: (cmd, args = {}) => window.desktopInvoke(cmd, args)
        };
        window.__TAURI_EVENT_PLUGIN_INTERNALS__ = {unregisterListener() {}};
    """)
    page.on("pageerror", lambda err: errors.append(str(err)))
    page.goto(f"http://127.0.0.1:{port}/#/studio?city=demo&mode=plan")
    expect(page.locator(".primary-action")).to_be_enabled()
    undo = page.locator('button[title*="Ctrl+Z"]')
    expect(undo).to_be_disabled()
    initial = next(reply["document"] for kind, reply in history if kind == "loadCity")
    dialog = page.get_by_role("dialog")
    keep = dialog.get_by_role("button", name="保留现网")
    for action in ("keep", "apply"):
        page.locator(".primary-action").click()
        dialog.locator(".speed-chip").filter(has_text="Full").click()
        dialog.locator(".run").click()
        expect(keep).to_be_focused()
        expect(dialog.locator("tbody tr")).to_have_count(5)
        result = next(reply for kind, reply in reversed(history) if kind == "preparePlan")
        existing, proposed = (result["comparison"][key] for key in ("existing", "proposed"))
        for index, key in enumerate(("lineCount", "coveredStations", "buildCost", "unreachablePairs", "travelSec")):
            cells = dialog.locator("tbody tr").nth(index).locator("td")
            for cell, values in enumerate((existing, proposed)):
                value = values[key]
                if key == "travelSec":
                    display = "—" if value is None else f"{value / 60:.1f}"
                elif key == "buildCost":
                    display = f"{value:.1f}"
                else:
                    display = str(value)
                expect(cells.nth(cell)).to_have_text(display)
        if action == "keep":
            dialog.locator(".plan-card").screenshot(path=str(output / "方案对照.png"))
            page.keyboard.press("Escape")
            expect(dialog).to_have_count(0)
            expect(undo).to_be_disabled()
            assert not any(kind in ("plan", "applyPlan") for kind, _ in history)
        else:
            dialog.get_by_role("button", name="采用候选线网").click()
            expect(dialog).to_have_count(0)
            expect(undo).to_be_enabled()
            expect(page.locator(".dirty-dot")).to_be_visible()
            expect(page.locator(".dirty-dot")).to_have_attribute("title", "有未保存修改")
            undo.click()
            expect(undo).to_be_disabled()
            expect(page.locator(".inspector-panel").get_by_text("规划指标", exact=True)).to_have_count(0)
            restored = next(reply for kind, reply in reversed(history) if kind == "command")
            assert restored["document"] == initial
    assert not errors, errors
    print("comparison values, keyboard cancellation, apply, dirty indicator and single undo passed")


if __name__ == "__main__":
    dist, sidecar, chrome, output = map(Path, sys.argv[1:])
    with ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(dist))) as server, \
            Popen([str(sidecar)], stdin=PIPE, stdout=PIPE, text=True, encoding="utf-8") as process, \
            sync_playwright() as pw:
        assert json.loads(process.stdout.readline())["ready"]
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            browser = pw.chromium.launch(executable_path=str(chrome))
            check(browser.new_page(viewport={"width": 1440, "height": 960}), server.server_port, process, output)
            browser.close()
        finally:
            process.stdin.close()
            server.shutdown()
