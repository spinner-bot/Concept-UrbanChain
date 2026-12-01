"""Pin a trip in the compiled desktop, close the host, then inspect it on relaunch."""
from pathlib import Path
from tempfile import TemporaryDirectory
import os
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / '010-桌面窗口退出可靠性'))
from verify_webkit import desktop_session, wait_for, window_visible


def open_city(js):
    js("location.hash='/studio?city=city'")
    wait_for(lambda: js("return !!document.querySelector('#nav-from') && !document.querySelector('.open-commutes')?.disabled"), "City failed to load")


def select(js, field, name):
    js("""const f=document.querySelector(arguments[0]); f.focus(); f.value=arguments[1];
          f.dispatchEvent(new Event('input',{bubbles:true}));""", field, name)
    option = "Array.from(document.querySelectorAll('[role=option]')).find(e=>e.textContent.trim()===arguments[0])"
    wait_for(lambda: js("return !!(" + option + ")", name), "No station match")
    js(option + ".click()", name)


def read(js, selector):
    return js("return document.querySelector(arguments[0])?.textContent.trim() || ''", selector)


def close(js):
    js("setTimeout(()=>document.querySelector('.window-controls .close').click(),0)")
    wait_for(lambda: not window_visible(), 'Native window stayed open')


def verify(binary):
    with desktop_session(binary) as js:
        open_city(js)
        select(js, '#nav-from', '东站')
        select(js, '#nav-to', '西站')
        js("""const f=document.querySelector('input[type=time]'); f.value='08:00:05';
              f.dispatchEvent(new Event('input',{bubbles:true}));""")
        wait_for(lambda: js("return !document.querySelector('.add-trip').disabled"), "Unable to pin route")
        js("document.querySelector('.add-trip').click()")
        wait_for(lambda: '(1)' in read(js, '.open-commutes') or read(js,'.compare-error'), 'Baseline write timed out')
        assert '(1)' in read(js, '.open-commutes'), read(js,'.compare-error')
        assert not js("return !!document.querySelector('.dirty-dot')")
        close(js)
    with desktop_session(binary) as js:
        open_city(js)
        wait_for(lambda: '(1)' in read(js,'.open-commutes'), 'Saved trip unavailable after restarting the desktop')
        js("document.querySelector('.open-commutes').click()")
        wait_for(lambda: read(js,'.trip-delta') == '耗时相同', 'Could not calculate reopened trip')
        assert '08:00:05' in read(js,'.trip-details')
        js("document.querySelector('.trip-details').click()")
        wait_for(lambda: '东西线' in read(js,'.expanded'), 'Line/wait details missing')
        assert '2 分 30 秒' in read(js,'.expanded')
        print('Two independent Linux Tauri launches under an isolated user profile: a pinned 08:00:05 trip survived a native clean close; the normal route core returned the same elapsed time and 150 seconds of waiting.')
        js("document.querySelector('.close-comparison').click()")
        close(js)


if __name__ == '__main__':
    with TemporaryDirectory() as tmp:
        for key in ('DATA','CONFIG','CACHE'):
            path = Path(tmp) / key.lower()
            path.mkdir()
            os.environ['XDG_' + key + '_HOME'] = str(path)
        verify(Path(sys.argv[1]).resolve())
