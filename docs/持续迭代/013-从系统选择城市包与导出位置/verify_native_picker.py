"""Drive real Linux system file dialogs with X11 and Tauri content with WebKit."""
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import sys
from time import sleep

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "010-桌面窗口退出可靠性"))
from verify_webkit import desktop_session, wait_for


def find_dialog(title):
    result = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", title],
                            capture_output=True, text=True)
    return result.stdout.splitlines()[-1] if result.returncode == 0 else None


def focus_dialog(title):
    wait_for(lambda: find_dialog(title), "Missing native file dialog: " + title, 35)
    window = find_dialog(title)
    subprocess.run(["xdotool", "windowfocus", "--sync", window], check=True)
    return window


def press(*keys):
    subprocess.run(["xdotool", "key", "--clearmodifiers", *keys], check=True)


def choose(title, path):
    focus_dialog(title)
    press("ctrl+l")
    sleep(.2)
    subprocess.run(["xclip", "-selection", "clipboard", "-target", "UTF8_STRING"],
                   input=str(path).encode(), check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    press("ctrl+a", "ctrl+v")
    sleep(.2)
    press("Return")


def verify(binary, library, package, destination):
    original_hash = sha256(package.read_bytes()).hexdigest()
    with desktop_session(binary) as js:
        def click(css):
            wait_for(lambda: js("const e=document.querySelector(arguments[0]);return !!e && !e.disabled",css),
                     "Action did not become available: " + css)
            js("const b=document.querySelector(arguments[0]); if (!b || b.disabled) throw Error(arguments[0]); setTimeout(()=>b.click(),0)",css)
        def text(css):
            return js("return document.querySelector(arguments[0])?.textContent", css) or ""
        def lib_ids():
            return {item.parent.name for item in library.glob("*/manifest.json")}
        wait_for(lambda: js("return Boolean(document.querySelector('.library-head .ghost-action'))"), "Home missing")
        click(".library-head .ghost-action")
        wait_for(lambda: js("return document.querySelector('dialog[open] .import-external')===document.activeElement"), "Import action did not receive focus")
        original_ids = lib_ids()
        click(".import-external")
        focus_dialog("选择城市包")
        press("Escape")
        wait_for(lambda: js("return document.querySelector('.import-external')?.disabled===false"), "Open cancel did not return")
        assert lib_ids() == original_ids and not destination.exists()
        invalid = destination.with_name("坏包.cuc5")
        invalid.write_bytes(b"invalid city data")
        click(".import-external")
        choose("选择城市包", invalid)
        wait_for(lambda: bool(text("dialog[open] [role=alert]")), "Invalid package did not show a retryable error")
        assert lib_ids() == original_ids
        click(".import-external")
        choose("选择城市包",package)
        wait_for(lambda: "城市已载入" in text(".stage-badge"), "External import did not open a city", 35)
        added = lib_ids()-original_ids
        assert len(added)==1 and sha256(package.read_bytes()).hexdigest()==original_hash
        imported = library / added.pop()
        before = (imported/"network.cuc5n").read_bytes()
        click(".mode-tabs .mode-tab:nth-child(2)")
        wait_for(lambda: js("return Boolean(document.querySelector('.item-row .item-name'))"), "Line editor missing")
        js("Array.from(document.querySelectorAll('.item-row .item-name')).find(e=>e.textContent.trim()==='东西线').click()")
        js("""const input=Array.from(document.querySelectorAll('label.field')).find(x=>x.querySelector('span')?.textContent.trim()==='名称').querySelector('input');
              input.value='另存的线路'; input.dispatchEvent(new Event('change',{bubbles:true}));""")
        wait_for(lambda: js("return !!document.querySelector('.dirty-dot')"), "Edited line not dirty")
        click(".save-as-button")
        focus_dialog("城市包另存为")
        press("Escape")
        wait_for(lambda: js("return document.querySelector('.save-as-button')?.disabled===false"), "Save cancel did not return")
        assert not destination.exists() and (imported/"network.cuc5n").read_bytes()==before
        click(".save-as-button")
        chooser = focus_dialog("城市包另存为")
        choose("城市包另存为", destination.with_suffix(""))
        # GTK may present the completed filename; some system backends append it directly.
        wait_for(lambda: destination.is_file() or (find_dialog("城市包另存为") and find_dialog("城市包另存为") != chooser),
                 "Neither a completed output nor a suffix confirmation was presented", 30)
        if not destination.exists():
            focus_dialog("城市包另存为")
            press("Return")
        wait_for(lambda: destination.is_file() and "已导出城市包" in text(".stage-badge"), "No external output",35)
        assert js("return !!document.querySelector('.dirty-dot')") and (imported/"network.cuc5n").read_bytes()==before
        assert sha256(package.read_bytes()).hexdigest()==original_hash
        delivered = sha256(destination.read_bytes()).hexdigest()
        click(".save-as-button")
        choose("城市包另存为", destination)
        # An existing file must remain intact while GTK asks about replacement.
        wait_for(lambda: "replace" in subprocess.run(["xdotool","getwindowfocus","getwindowname"],capture_output=True,text=True).stdout.lower()
                 or subprocess.run(["xdotool","search","--onlyvisible","--class","xdg-desktop-portal-gtk"],capture_output=True,text=True).stdout.count("\n") >= 2,
                 "System overwrite confirmation missing")
        assert sha256(destination.read_bytes()).hexdigest() == delivered
        press("Escape")
        sleep(.4)
        if find_dialog("城市包另存为"):
            focus_dialog("城市包另存为")
            press("Escape")
        wait_for(lambda: js("return document.querySelector('.save-as-button')?.disabled===false"), "Cancelling overwrite did not return")
        assert sha256(destination.read_bytes()).hexdigest() == delivered
        print("Invalid package left the library intact. Omitting the extension produced the confirmed .cuc5 filename. Cancelling the system overwrite prompt preserved the existing delivery.")
        print("Real system picker cancelled open and save without changes, imported an external Unicode filename into an independent city, and exported the edited line outside the library without saving the source.")
        click(".crumbs a")
        wait_for(lambda: js("return !!document.querySelector('.exit-danger')"), "Unsaved guard missing")
        click(".exit-danger")
        wait_for(lambda: js("return !!document.querySelector('.library-head .ghost-action')"), "Library missing")
        click(".library-head .ghost-action")
        wait_for(lambda: js("return !!document.querySelector('dialog[open] .import-external')"), "Import dialog missing")
        ids = lib_ids()
        click(".import-external")
        choose("选择城市包",destination)
        wait_for(lambda: "城市已载入" in text(".stage-badge"), "Round-trip import failed",35)
        reimported = lib_ids()-ids
        assert len(reimported)==1
        doc=json.loads((library/reimported.pop()/"network.cuc5n").read_bytes())
        assert doc["lines"][0]["name"]=="另存的线路"
        print("Reimported the chosen output in the native desktop; verified the edited line in its new on-disk city.")


if __name__=="__main__":
    verify(*map(Path,sys.argv[1:]))
