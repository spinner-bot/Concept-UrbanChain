"""Drive the packaged desktop's plan inspector, history shortcuts and native close guard."""
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
for sibling in ('010-桌面窗口退出可靠性', '015-异常退出后的草稿恢复'):
    sys.path.insert(0,str(Path(__file__).resolve().parent.parent / sibling))
from verify_webkit import desktop_session, wait_for, window_visible
from verify_native import screenshot


def click(js, selector):
    js("document.querySelector(arguments[0]).click()",selector)


def seen(js, selector, text):
    return js("return document.querySelector(arguments[0])?.textContent.includes(arguments[1]) || false",selector,text)


def dirty(js):
    return js("return !!document.querySelector('.dirty-dot')")


def set_input(js, value):
    js("""const el=document.querySelector('#nearest-form input'); el.value=arguments[0];
          el.dispatchEvent(new Event('input',{bubbles:true}))""",value)


def open_city(js):
    js("location.hash='/studio?city=city&mode=plan'")
    wait_for(lambda: seen(js,'.stage-badge','城市已载入'), 'Workspace failed to open')
    assert js("return !!document.querySelector('button.nearest-trigger')")


def keyboard(key):
    subprocess.run(['xdotool','key','--clearmodifiers',key],check=True)


def close_window(js, clean):
    js("setTimeout(()=>document.querySelector('.window-controls .close').click(),0)")
    if clean:
        wait_for(lambda: not window_visible(), 'Clean document triggered a prompt or window remained open')
    else:
        wait_for(lambda: js("return !!document.querySelector('dialog[open] .exit-ghost')"), 'Missing save guard')
        click(js,'dialog[open] .exit-ghost')
        wait_for(lambda: js("return !document.querySelector('dialog[open]')"), 'Cancel failed')


def current(js):
    response = js("""return window.__TAURI_INTERNALS__.invoke('uc_request',{payload:'{"type":"document"}'}).then(JSON.parse)""")
    return response['state']


def wait_edge_state(js, count, edges, unsaved):
    wait_for(lambda: seen(js,'.statusbar',f'X = {count} · {edges}') and dirty(js) == unsaved,
             f'UI did not reach nearest={count}, edges={edges}, dirty={unsaved}')
    state = current(js)
    assert (state['nearestX'],state['edgeCount'],state['dirty']) == (count,edges,unsaved)


def hashes(city):
    return {f.name:sha256(f.read_bytes()).digest() for f in city.iterdir() if f.is_file()}


def verify(binary,fixture,output):
    data = Path(os.environ['UC_DATA_DIR'])
    city = data/'cities/city'
    shutil.copytree(fixture,city)
    before = hashes(city)
    with desktop_session(binary) as js:
        open_city(js)
        wait_edge_state(js,1,2,False)
        keyboard('ctrl+z')
        assert seen(js,'.stage-badge','城市已载入')
        click(js,'.nearest-trigger')
        wait_for(lambda: js("return document.activeElement?.matches('#nearest-form input')"), 'Editor did not focus input')
        for bad in ('0','1.5','2147483648',''):
            set_input(js,bad)
            assert js("return document.querySelector('#nearest-form button[type=submit]').disabled")
        set_input(js,'2')
        keyboard('Escape')
        wait_for(lambda: js("return document.activeElement?.matches('.nearest-trigger')"),'Cancel lost focus')
        wait_edge_state(js,1,2,False)
        click(js,'.nearest-trigger')
        set_input(js,'2')
        screenshot(output/'规划近邻编辑.png')
        click(js,'#nearest-form button[type=submit]')
        wait_edge_state(js,2,3,True)
        wait_for(lambda: js("return document.activeElement?.matches('.nearest-trigger')"),'Apply lost focus')
        assert seen(js,'.stage-badge','新增 1 个区间')
        click(js,'.save-button')
        wait_edge_state(js,2,3,False)
        saved = hashes(city)
        assert saved != before
        keyboard('ctrl+z')
        wait_edge_state(js,1,2,True)
        close_window(js,False)
        assert hashes(city) == saved
        click(js,'button[title*="Ctrl+Shift+Z"]')
        wait_edge_state(js,2,3,False)
        close_window(js,True)
    with desktop_session(binary) as js:
        open_city(js)
        wait_edge_state(js,2,3,False)
        click(js,'.nearest-trigger')
        set_input(js,'1')
        click(js,'#nearest-form button[type=submit]')
        wait_edge_state(js,1,3,True)
        assert seen(js,'.stage-badge','新增 0 个区间')
        click(js,'button[title*="Ctrl+Z"]')
        wait_edge_state(js,2,3,False)
        click(js,'.nearest-trigger')
        click(js,'#nearest-form button[type=submit]')
        wait_for(lambda: js("return !document.querySelector('#nearest-form')"), 'Repeated apply failed')
        assert current(js)['canRedo'] and not dirty(js) and hashes(city) == saved
        click(js,'.locale-toggle')
        click(js,'.nearest-trigger')
        assert seen(js,'#nearest-form label','Neighbors per station')
        assert seen(js,'#nearest-form','Lowering the count keeps existing links.')
        keyboard('Escape')
        wait_for(lambda: js("return !document.querySelector('#nearest-form')"), 'English editor did not close')
        click(js,'.mode-tab:last-child')
        wait_for(lambda: js("return !document.querySelector('.nearest-trigger')"), 'Editing available in preview')
        close_window(js,True)
    print('Real Tauri release: empty-history shortcut, invalid counts, cancel/confirm and focus, +1 link, save, undo requiring a close guard, redo to savepoint closing without a prompt, second launch, decrease with +0 links, redo preserved on unchanged Apply, English and read-only preview passed.')


if __name__ == '__main__':
    binary,fixture,output = map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp:
        for key in ('DATA','CONFIG','CACHE'):
            path = Path(tmp)/key.lower()
            path.mkdir()
            os.environ['XDG_'+key+'_HOME'] = str(path)
        os.environ['UC_DATA_DIR'] = str(Path(tmp)/'工作库')
        verify(binary.resolve(),fixture,output)
