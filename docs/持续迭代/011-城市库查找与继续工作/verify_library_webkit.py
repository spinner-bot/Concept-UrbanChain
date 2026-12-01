"""Check the city picker and resume button inside the Linux Tauri application."""
from pathlib import Path
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "010-桌面窗口退出可靠性"))
from verify_webkit import desktop_session, wait_for

if __name__ == "__main__":
    with desktop_session(Path(sys.argv[1]).resolve()) as js:
        count = "return document.querySelectorAll('.city-card:not(.empty)').length"
        wait_for(lambda: js(count) == 3, "Three fixture cities missing")
        js("const box=document.querySelector('input[type=search]'); box.value='ＷＥＳＴ 河港'; box.dispatchEvent(new Event('input',{bubbles:true}))")
        wait_for(lambda: js(count) == 1, "Filter did not select one city")
        card = "document.querySelector('.city-card:not(.empty)')"
        assert "harbor-west" in js("return " + card + ".href")
        js(card + ".click()")
        wait_for(lambda: js("return document.querySelector('.stage-badge')?.textContent.includes('城市已载入')"), "C++ city load failed")
        js("document.querySelector('.crumbs a').click()")
        wait_for(lambda: js("return document.querySelector('.resume-id')?.textContent==='harbor-west'"), "Recent ID missing")
        assert "harbor-west" in js("return document.querySelector('.secondary-action').href")
        js("document.querySelector('.secondary-action').click()")
        wait_for(lambda: js("return document.querySelector('.stage-badge')?.textContent.includes('城市已载入')"), "Native resume failed")
        print("Linux Tauri / WebKitGTK: filtered 3 disk-backed cities to harbor-west, opened it with the C++ sidecar, returned to the library, verified the displayed ID and reopened the same city.", flush=True)
