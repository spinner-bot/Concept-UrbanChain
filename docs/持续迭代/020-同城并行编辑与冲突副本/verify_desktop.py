"""Open the same city in two packaged desktop processes and preserve both edits."""
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
for sibling in ('010-桌面窗口退出可靠性', '015-异常退出后的草稿恢复'):
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent / sibling))
from verify_webkit import desktop_session, wait_for, window_visible
from verify_native import edit, screenshot


def text(js, selector):
    return js("return document.querySelector(arguments[0])?.textContent || ''", selector)


def click(js, selector):
    js("const e=document.querySelector(arguments[0]); if (!e || e.disabled) throw Error(arguments[0]); setTimeout(()=>e.click(),0)", selector)


def open_city(js, city):
    js("location.hash='/studio?city='+encodeURIComponent(arguments[0])",city)
    wait_for(lambda: '城市已载入' in text(js,'.stage-badge'), 'City not opened: ' + city)


def dirty(js):
    return js("return !!document.querySelector('.dirty-dot')")


def checksums(city):
    return {p.name:sha256(p.read_bytes()).digest() for p in city.iterdir() if p.is_file()}


def verify(binary, fixture, output, temp):
    for key in ('DATA','CONFIG','CACHE'):
        path = temp/key
        path.mkdir()
        os.environ['XDG_'+key+'_HOME'] = str(path)
    library = temp/'工作库'/'cities'
    os.environ['UC_DATA_DIR'] = str(library.parent)
    city = library/'city'
    shutil.copytree(fixture,city)
    reserved = library/'city-copy'
    reserved.mkdir()
    (reserved/'notes').write_text('preserve this folder')
    other = library/'city-copy (2)'
    with desktop_session(binary) as first, desktop_session(binary) as second:
        open_city(first,'city')
        open_city(second,'city')
        edit(first,'东西线','甲窗口的线路')
        click(first,'.save-button')
        wait_for(lambda: '已保存到' in text(first,'.stage-badge') and not dirty(first), 'First save failed')
        original = checksums(city)
        edit(second,'东西线','乙窗口的线路')
        click(second,'.save-button')
        wait_for(lambda: second("return document.activeElement?.matches('.save-conflict[open] button:first-child')"), 'Conflict or safe focus missing')
        assert text(second,'#conflict-path') == str(city) and dirty(second) and checksums(city) == original
        screenshot(output/'并行编辑保存冲突.png')
        second("document.querySelector('.save-conflict button').click()")
        wait_for(lambda: second("return document.activeElement?.matches('.save-button')"),'Continue editing did not restore focus')
        click(second,'button[title*="Ctrl+Z"]')
        wait_for(lambda: not dirty(second),'Undo after conflict failed')
        click(second,'button[title*="Ctrl+Shift+Z"]')
        wait_for(lambda: dirty(second),'Redo after conflict failed')
        click(second,'.brand-link')
        wait_for(lambda: second("return !!document.querySelector('.exit-backdrop[open]')"), 'Missing unsaved guard')
        click(second,'.exit-primary')
        wait_for(lambda: second("return !!document.querySelector('.save-conflict[open]') && !document.querySelector('.exit-backdrop[open]')"),
                 'Save from unsaved guard did not preserve the workspace')
        assert second("return location.hash.includes('city=city')") and checksums(city) == original
        away = temp/'disconnected'
        library.rename(away)
        click(second,'.save-copy')
        wait_for(lambda: bool(text(second,'.save-conflict [role=alert]')), 'No error on disconnected library')
        assert dirty(second) and not library.exists()
        away.rename(library)
        click(second,'.save-copy')
        wait_for(lambda: '城市已载入' in text(second,'.stage-badge') and
                 second("return new URLSearchParams(location.hash.split('?')[1]).get('city')") == other.name,
                 'New workspace did not open')
        assert not dirty(second) and checksums(city) == original and other.is_dir()
        assert json.loads((other/'network.cuc5n').read_bytes())['lines'][0]['name']=='乙窗口的线路'
        assert '编辑副本' in text(second,'.crumbs')
        edit(second,'乙窗口的线路','副本中继续编辑')
        click(second,'.save-button')
        wait_for(lambda: '已保存到' in text(second,'.stage-badge') and not dirty(second),'Saving the copy failed')
        assert json.loads((other/'network.cuc5n').read_bytes())['lines'][0]['name']=='副本中继续编辑'
        assert (reserved/'notes').read_text() == 'preserve this folder' and checksums(city) == original
        click(second,'.brand-link')
        wait_for(lambda: second("return document.querySelectorAll('.city-card:not(.empty)').length===2"), 'Two cards missing')
        assert '编辑副本' in text(second,'.resume-label')
        print('Two packaged windows preserved both line names. Conflict path, cancel focus, undo/redo, leave-and-save, copy failure and retry, occupied folder, copy route and subsequent save verified on disk.',flush=True)
    with desktop_session(binary) as js:
        open_city(js,other.name)
        assert js("return window.__TAURI_INTERNALS__.invoke('uc_request',{payload:'{\"type\":\"document\"}'}).then(x=>JSON.parse(x).document.lines[0].name)") == '副本中继续编辑'
        click(js,'.brand-link')
        wait_for(lambda: js("return !!document.querySelector('.library')"), 'Library missing')
        open_city(js,'city')
        assert json.loads((city/'network.cuc5n').read_bytes())['lines'][0]['name']=='甲窗口的线路'
        edit(js,'甲窗口的线路','尚未另存')
        click(js,'.locale-toggle')
        removed = temp/'moved-city'
        city.rename(removed)
        click(js,'.save-button')
        wait_for(lambda: 'Save and open a copy' in text(js,'.save-conflict[open]'), 'English conflict missing')
        assert not city.exists() and checksums(removed) == original
        click(js,'.save-conflict button')
        wait_for(lambda: not js("return !!document.querySelector('.save-conflict')"),'Conflict did not cancel')
        click(js,'.window-controls .close')
        wait_for(lambda: js("return !!document.querySelector('.exit-backdrop[open]')"), 'Close discarded edits')
        click(js,'.exit-danger')
        wait_for(lambda: not window_visible(),'Desktop did not close')
        print('Fresh launch opened the saved copy and original. Removing a loaded directory raised an English conflict, left the path absent and preserved the normal unsaved close guard.',flush=True)


if __name__ == '__main__':
    binary,fixture,output = map(Path,sys.argv[1:])
    with TemporaryDirectory() as temp:
        verify(binary.resolve(),fixture,output,Path(temp))
