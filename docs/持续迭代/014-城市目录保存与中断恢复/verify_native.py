"""Exercise save, failure feedback and retry from a real Tauri editing window."""

from hashlib import sha256
import json
from pathlib import Path
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "010-桌面窗口退出可靠性"))
from verify_webkit import desktop_session, wait_for


if __name__ == "__main__":
    binary, city = map(Path, sys.argv[1:])
    names = ("map.cuc5m", "stations.cuc5s", "network.cuc5n", "manifest.json")
    def hashes():
        return {name: sha256((city / name).read_bytes()).digest() for name in names}

    network = city / "network.cuc5n"
    original = hashes()
    with desktop_session(binary.resolve()) as js:
        js("location.hash='/studio?city=city&mode=line'")
        status = "return document.querySelector('.stage-badge')?.textContent.includes(arguments[0])"
        wait_for(lambda: js(status, "城市已载入"), "City was not opened")
        js("document.querySelector('.mode-tabs .mode-tab:nth-child(2)').click()")
        wait_for(lambda: js("return !!document.querySelector('.item-row .item-name')"), "Line editor missing")
        js("Array.from(document.querySelectorAll('.item-row .item-name')).find(e=>e.textContent.trim()==='东西线').click()")
        js("""const f=Array.from(document.querySelectorAll('label.field')).find(e=>e.querySelector('span')?.textContent.trim()==='名称').querySelector('input');
              f.value='港口支线'; f.dispatchEvent(new Event('change',{bubbles:true}));""")
        dirty = "return !!document.querySelector('.dirty-dot')"
        wait_for(lambda: js(dirty), "Rename not applied")
        previous_mode = network.stat().st_mode & 0o777
        try:
            network.chmod(0o440)
            js("document.querySelector('.save-button').click()")
            wait_for(lambda: js(status, "read-only"), "Missing save failure")
            assert js(dirty) and hashes() == original
        finally:
            network.chmod(previous_mode)
        js("document.querySelector('.save-button').click()")
        wait_for(lambda: js(status, "已保存到") and not js(dirty), "Retry did not mark the document saved")
        assert json.loads(network.read_bytes())["lines"][0]["name"] == "港口支线"
    with desktop_session(binary.resolve()) as js:
        js("location.hash='/studio?city=city&mode=line'")
        wait_for(lambda: js(status, "城市已载入"), "Fresh window failed to reopen")
        js("document.querySelector('.mode-tabs .mode-tab:nth-child(2)').click()")
        wait_for(lambda: js("return Array.from(document.querySelectorAll('.item-row .item-name')).some(e=>e.textContent.trim()==='港口支线')"), "Saved name missing")
    print("Tauri/WebKitGTK under an unprivileged user: real Save button reported the denied write, retained dirty state and all four original digests. Retry cleared dirty state; a fresh desktop process displayed the saved line.")
