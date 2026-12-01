"""Drive imports through the production Vue home and real C++ sidecar."""

from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory
from threading import Thread
from urllib.parse import parse_qs, urlsplit

from playwright.sync_api import expect, sync_playwright

repo = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(repo / "tests"))
from library_import import client, hashes


def verify(page, url, call, root, output):
    library = root / "cities"
    data = repo / "data"
    original = library / "city60"
    shutil.copytree(data / "cities/city60", original)
    call("loadCity", path=str(original))
    call("command", command=dict(op="renameStation", index=0, value="我的首站"))
    call("saveCity", path=str(original))
    before = hashes(original)
    package = root / "云港 #1 & 东线+.cuc5"
    call("loadCity", path=str(data / "cities/demo"))
    call("exportCuc5", path=str(package))
    bad = root / "损坏.cuc5"
    bad.write_bytes(b"invalid package")
    errors = []
    opened = []

    def invoke(cmd, args):
        if cmd == "list_cities":
            return [dict(json.loads(path.read_bytes()), path=str(path.parent))
                    for path in sorted(library.glob("*/manifest.json"))]
        if cmd == "city_root":
            return str(library)
        if cmd == "list_package_files":
            return [dict(name=p.stem, path=str(p), size=p.stat().st_size) for p in (bad, package)]
        if cmd == "list_legacy_files":
            return [dict(name="city60", mapPath=str(data / "city60.cuc4m"),
                         linesPath=str(data / "city60.cuc3l"))]
        if cmd == "uc_request":
            payload = json.loads(args["payload"])
            kind = payload.pop("type")
            response = call(kind, ok=payload.get("path") != str(bad), **payload)
            if kind == "loadCity":
                opened.append(response["state"]["meta"]["id"])
            return json.dumps(response, ensure_ascii=False)
        if cmd == "plugin:event|listen":
            return 1

    page.expose_function("desktopInvoke", invoke)
    page.add_init_script("""
        window.__TAURI_INTERNALS__ = {
          metadata: {currentWindow:{label:'main'}}, transformCallback: () => 1,
          invoke: (cmd, args = {}) => window.desktopInvoke(cmd, args)
        };
        window.__TAURI_EVENT_PLUGIN_INTERNALS__ = {unregisterListener() {}};
    """)
    page.on("pageerror", lambda err: errors.append(str(err)))

    def check_workspace(expected):
        expect(page.get_by_text("城市已载入", exact=False).first).to_be_visible()
        query = urlsplit(urlsplit(page.url).fragment).query
        assert parse_qs(query) == {"city": [expected]}, page.url
        assert opened[-1] == expected, opened

    for file_name, assigned in ((package.stem, package.stem), (package.stem, package.stem + " (2)"),
                                ("city60", "city60 (2)")):
        page.goto(url)
        page.get_by_role("button", name="导入城市包").click()
        if not opened:
            page.locator(".import-row").filter(has_text=bad.stem).click()
            expect(page.locator(".import-error")).to_contain_text("not a cuc5 package")
            assert set(library.iterdir()) == {original}
        page.locator(".import-row").filter(has_text=file_name).click()
        check_workspace(assigned)
    page.goto(url)
    for name in (package.stem, package.stem + " (2)", "city60", "city60 (2)"):
        card = page.locator(".city-card").filter(has=page.locator(".city-title span").get_by_text(name, exact=True))
        expect(card).to_have_count(1)
        card.click()
        check_workspace(name)
        page.goto(url)
    expect(page.locator(".city-card:not(.empty)")).to_have_count(4)
    page.locator(".library").screenshot(path=str(output / "导入后的城市库.png"))
    assert before == hashes(original) and not errors, errors
    print("Home import, invalid-file retry, duplicate package, legacy copy, all four cards and exact URL IDs passed.")
    print("Opened:", json.dumps(opened, ensure_ascii=False))


if __name__ == "__main__":
    dist, sidecar, chrome, output = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp, client(sidecar) as call, sync_playwright() as pw, \
            ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(dist))) as server:
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            browser = pw.chromium.launch(executable_path=str(chrome))
            verify(browser.new_page(viewport={"width": 1440, "height": 960}),
                   f"http://127.0.0.1:{server.server_port}/#/", call, Path(tmp), output)
            browser.close()
        finally:
            server.shutdown()
