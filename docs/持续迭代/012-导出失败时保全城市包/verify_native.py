"""Check package export failure and retry from a real Linux Tauri window."""
from hashlib import sha256
from pathlib import Path
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "010-桌面窗口退出可靠性"))
from verify_webkit import desktop_session, wait_for


if __name__ == "__main__":
    binary, package = map(Path, sys.argv[1:])
    with desktop_session(binary.resolve()) as js:
        js("location.hash='/studio?city=city&mode=plan'")
        wait_for(lambda: js("return document.querySelector('.stage-badge')?.textContent.includes('城市已载入')"), "Fixture city missing")
        click = "document.querySelector('button[title=导出城市包]').click()"
        status = "return document.querySelector('.stage-badge')?.textContent.includes(arguments[0])"
        js(click)
        wait_for(lambda: js(status, "已导出城市包") and package.is_file(), "First export failed")
        original = sha256(package.read_bytes()).digest()
        previous_mode = package.stat().st_mode & 0o777
        try:
            package.chmod(0o440)
            js(click)
            wait_for(lambda: js(status, "read-only"), "Missing write failure feedback")
            assert sha256(package.read_bytes()).digest() == original
        finally:
            package.chmod(previous_mode)
        js(click)
        wait_for(lambda: js(status, "已导出城市包"), "No success feedback on retry")
        assert sha256(package.read_bytes()).digest() != original
        assert not list(package.parent.glob(".uc-export-*"))
        print("Linux Tauri, real C++ core: first export succeeded, read-only target showed an error with original bytes intact, and retry after restoring permissions replaced the package.")
