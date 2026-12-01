"""Drive the real Linux desktop and its close button with WebKitWebDriver on X11."""

import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import socket
import subprocess
from time import monotonic, sleep
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen


def wait_for(check, description, timeout=20):
    end = monotonic() + timeout
    while monotonic() < end:
        if check():
            return
        sleep(0.15)
    raise AssertionError(description)


def window_visible():
    return subprocess.run(
        ["xdotool", "search", "--onlyvisible", "--name", "^Concept UrbanChain$"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    ).returncode == 0


@contextmanager
def desktop_session(binary):
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    def request(method, path, body=None):
        data = json.dumps(body).encode() if body is not None else None
        req = Request(f"http://127.0.0.1:{port}" + path, data=data, method=method,
                      headers={"Content-Type": "application/json"})
        try:
            with urlopen(req, timeout=25) as response:
                return json.load(response)["value"]
        except HTTPError as error:
            raise RuntimeError(error.read().decode()) from error

    env = dict(os.environ, TAURI_WEBVIEW_AUTOMATION="true")
    with subprocess.Popen(["WebKitWebDriver", f"--port={port}"], env=env) as driver:
        session = None
        try:
            def ready():
                try:
                    return request("GET", "/status")["ready"]
                except URLError:
                    return False
            wait_for(ready, "WebKitWebDriver did not start")
            options = {"webkitgtk:browserOptions": {"binary": str(binary)}}
            result = request("POST", "/session", {"capabilities": {"alwaysMatch": options}})
            session = "/session/" + result["sessionId"]
            def js(script, *args):
                return request("POST", session + "/execute/sync", {"script": script, "args": args})
            wait_for(window_visible, "No main X11 window")
            yield js
        finally:
            if session:
                try:
                    request("DELETE", session)
                except (RuntimeError, URLError, TimeoutError):
                    pass
            driver.terminate()


def verify(binary, network, action):
    with desktop_session(binary) as js:
        js("location.hash='/studio?city=city&mode=plan'")
        line = "Array.from(document.querySelectorAll('.item-row .item-name')).find(x=>x.textContent.trim()===arguments[0])"
        original = json.loads(network.read_bytes())["lines"][0]["name"]
        wait_for(lambda: js("return Boolean(" + line + ")", original), "Fixture line missing")
        close = "document.querySelector('.window-controls .close').click()"
        if action in ("save", "discard"):
            js(line + ".click()", original)
            editor = "Array.from(document.querySelectorAll('label.field')).find(x=>x.querySelector('span')?.textContent.trim()==='名称')?.querySelector('input')"
            wait_for(lambda: js("return Boolean(" + editor + ")"), "Line name input missing")
            modified = original + "-native"
            js("const field=" + editor + "; field.value=arguments[0]; field.dispatchEvent(new Event('change',{bubbles:true}))", modified)
            wait_for(lambda: js("return Boolean(document.querySelector('.dirty-dot'))"), "Edit not applied")
            js(close)
            wait_for(lambda: js("return document.activeElement?.matches('dialog[open] .exit-ghost')"), "Cancel did not receive focus")
            js("document.querySelector('dialog[open] .exit-ghost').click()")
            wait_for(lambda: js("return !document.querySelector('dialog[open]')"), "Cancel left dialog open")
            assert window_visible()
        js("window.addEventListener('unhandledrejection', e => { window.lastCloseError=String(e.reason) })")
        # Defer the button click so the WebDriver command can return before the GTK window closes.
        js("setTimeout(() => {" + close + "}, 0)")
        if action in ("save", "discard"):
            wait_for(lambda: js("return Boolean(document.querySelector('dialog[open]'))"), "Missing close dialog")
            selector = ".exit-primary" if action == "save" else ".exit-danger"
            js("const button=document.querySelector('dialog[open] ' + arguments[0]); setTimeout(()=>button.click(), 0)", selector)
        if action == "old":
            wait_for(lambda: js("return (window.lastCloseError || '').includes('destroy')"), "Old config did not reject destroy")
            assert window_visible()
            print("Original window remains visible. Native host error:", js("return window.lastCloseError"), flush=True)
        else:
            wait_for(lambda: not window_visible(), "Native main window still visible")
            saved = json.loads(network.read_bytes())["lines"][0]["name"]
            assert saved == (modified if action == "save" else original), (action, saved)
            print(f"{action}: native main window closed; persisted line name {saved!r}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", type=Path)
    parser.add_argument("fixture_network", type=Path)
    parser.add_argument("action", choices=["old", "clean", "save", "discard"])
    args = parser.parse_args()
    verify(args.binary.resolve(), args.fixture_network, args.action)
