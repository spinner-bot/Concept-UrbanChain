"""Exercise forced desktop/core exit and recovery in an isolated Linux Tauri window."""

import hashlib
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "010-桌面窗口退出可靠性"))
from verify_webkit import desktop_session, wait_for, window_visible


def window_id():
    return subprocess.check_output(["xdotool", "search", "--onlyvisible", "--name", "^Concept UrbanChain$"],
                                   text=True).splitlines()[-1]


def host_pid(binary):
    pid = int(subprocess.check_output(["xdotool", "getwindowpid", window_id()]))
    assert Path(f"/proc/{pid}/exe").resolve() == binary
    return pid


def core_pid(host, core):
    children = {int(child) for path in Path(f"/proc/{host}/task").glob("*/children")
                for child in path.read_text().split()}
    matches = []
    for pid in children:
        try:
            if Path(f"/proc/{pid}/exe").resolve() == core and any(
                item.startswith(b"UC_DRAFT_DIRECTORY=") for item in Path(f"/proc/{pid}/environ").read_bytes().split(b"\x00")
            ):
                matches.append(pid)
        except (FileNotFoundError, PermissionError):
            continue
    assert len(matches) == 1, matches
    return matches[0]


def screenshot(path):
    from ctypes import CDLL, c_void_p, c_char_p, c_int
    gdk = CDLL("libgdk-3.so.0")
    pixbuf = CDLL("libgdk_pixbuf-2.0.so.0")
    assert gdk.gdk_init_check(None, None)
    gdk.gdk_get_default_root_window.restype = c_void_p
    root = c_void_p(gdk.gdk_get_default_root_window())
    gdk.gdk_pixbuf_get_from_window.restype = c_void_p
    frame = c_void_p(gdk.gdk_pixbuf_get_from_window(root, 0, 0, gdk.gdk_window_get_width(root),
                                                    gdk.gdk_window_get_height(root)))
    pixbuf.gdk_pixbuf_savev.argtypes = [c_void_p, c_char_p, c_char_p, c_void_p, c_void_p, c_void_p]
    pixbuf.gdk_pixbuf_savev.restype = c_int
    assert frame and pixbuf.gdk_pixbuf_savev(frame, os.fsencode(path), b"png", None, None, None)


def click(js, selector):
    js("document.querySelector(arguments[0]).click()", selector)


def opened(js):
    wait_for(lambda: js("return document.querySelector('.stage-badge')?.textContent.includes('城市已载入')"),
             "City did not load")


def edit(js, original, value):
    js("document.querySelector('.mode-tabs .mode-tab:nth-child(2)').click()")
    line = "Array.from(document.querySelectorAll('.item-row .item-name')).find(e=>e.textContent.trim()===arguments[0])"
    wait_for(lambda: js("return !!(" + line + ")", original), "Missing line " + original)
    js(line + ".click()", original)
    js("""const f=Array.from(document.querySelectorAll('label.field')).find(e=>e.querySelector('span')?.textContent.trim()==='名称').querySelector('input');
          f.value=arguments[0]; f.dispatchEvent(new Event('change',{bubbles:true}));""", value)
    wait_for(lambda: js("return !!document.querySelector('.dirty-dot')"), "Edit was not acknowledged")


def verify(binary, library, image):
    source = library / "city"
    files = ["manifest.json", "map.cuc5m", "stations.cuc5s", "network.cuc5n"]
    def hashes():
        return [hashlib.sha256((source / name).read_bytes()).digest() for name in files]
    original = hashes()
    existing = set(library.iterdir())
    with desktop_session(binary) as js:
        js("location.hash='/studio?city=city&mode=plan'")
        opened(js)
        edit(js, "东西线", "未保存的临港线")
        os.kill(host_pid(binary), signal.SIGKILL)
        wait_for(lambda: not window_visible(), "Killed window still visible")
    assert hashes() == original
    with desktop_session(binary) as js:
        wait_for(lambda: js("return document.querySelector('.recovery-panel')?.textContent.includes('两站测试线')"),
                 "Fresh desktop did not offer the draft")
        assert js("return document.querySelector('.recovery-panel time').dateTime")
        screenshot(image)
        click(js, ".draft-discard")
        wait_for(lambda: js("return document.activeElement.matches('.draft-keep')"), "Keep not focused")
        subprocess.run(["xdotool", "key", "Escape"], check=True)
        wait_for(lambda: js("return document.activeElement.matches('.draft-discard')"), "Escape lost focus")
        click(js, ".draft-restore")
        opened(js)
        recovered = list(set(library.iterdir()) - existing)
        assert len(recovered) == 1
        city = recovered[0]
        assert json.loads((city / "network.cuc5n").read_bytes())["lines"][0]["name"] == "未保存的临港线"
        edit(js, "未保存的临港线", "只在副本")
        click(js, ".brand-link")
        wait_for(lambda: js("return !!document.querySelector('dialog[open] .exit-ghost')"), "Missing leave guard")
        click(js, "dialog[open] .exit-ghost")
        assert js("return !!document.querySelector('.dirty-dot')")
        click(js, ".brand-link")
        wait_for(lambda: js("return !!document.querySelector('dialog[open] .exit-danger')"), "Missing discard")
        click(js, "dialog[open] .exit-danger")
        wait_for(lambda: js("return !!document.querySelector('.library')"), "Did not leave")
        assert not js("return !!document.querySelector('.recovery-panel')")
        assert json.loads((city / "network.cuc5n").read_bytes())["lines"][0]["name"] == "未保存的临港线"
        js("location.hash='/studio?city=city&mode=plan'")
        opened(js)
        edit(js, "东西线", "核心退出前")
        os.kill(core_pid(host_pid(binary), binary.parent / "build/uc_sidecar"), signal.SIGKILL)
        click(js, ".save-button")
        wait_for(lambda: js("return document.querySelector('.stage-badge')?.textContent.includes('编辑进程已退出')"),
                 "Lost editing core not reported")
        assert hashes() == original and js("return document.querySelector('.save-button').disabled")
        assert js("""const a=document.querySelector('.recover-home'), b=a.getBoundingClientRect();
                  return a.contains(document.elementFromPoint(b.x+b.width/2,b.y+b.height/2))""")
        click(js, ".recover-home")
        wait_for(lambda: js("return !!document.querySelector('.draft-restore')"), "Lost-core draft unavailable")
        click(js, ".locale-toggle")
        wait_for(lambda: js("return document.querySelector('.draft-restore')?.textContent.includes('Restore as copy')"),
                 "English recovery labels missing")
        click(js, ".draft-discard")
        click(js, ".draft-confirm")
        wait_for(lambda: js("return !document.querySelector('.recovery-panel')"), "Discard did not retire draft")
        click(js, ".locale-toggle")
        store = Path(os.environ["XDG_DATA_HOME"]) / "com.concept.urbanchain" / "recovery"
        preserved = store.with_name("earlier-drafts")
        store.rename(preserved)
        store.write_bytes(b"occupied test path")
        try:
            js("location.hash='/studio?city='+encodeURIComponent(arguments[0])+'&mode=plan'", city.name)
            opened(js)
            edit(js, "未保存的临港线", "手动保存副本")
            wait_for(lambda: js("return !!document.querySelector('.recovery-warning')"), "Missing recovery write warning")
            click(js, ".save-button")
            wait_for(lambda: js("return !document.querySelector('.dirty-dot') && !document.querySelector('.recovery-warning')"),
                     "Manual save did not clear the pending edit")
            assert json.loads((city / "network.cuc5n").read_bytes())["lines"][0]["name"] == "手动保存副本"
        finally:
            store.unlink()
            preserved.rename(store)
    assert hashes() == original
    print("With an unavailable recovery root, the workbench reported the failed checkpoint and manual save persisted the independent copy.")
    print("Real Tauri host SIGKILL, fresh desktop recovery into independent city, cancel and discard, keyboard focus and English controls passed.")
    print("Killed only the real editing core; the first save reported the loss and all four source hashes survived. The recovery link surfaced its draft and explicit discard cleared it.")


if __name__ == "__main__":
    binary, library, output = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp:
        for name in ("DATA", "CONFIG", "CACHE"):
            path = Path(tmp) / name.lower()
            path.mkdir()
            os.environ["XDG_" + name + "_HOME"] = str(path)
        verify(binary.resolve(), library.resolve(), output)
