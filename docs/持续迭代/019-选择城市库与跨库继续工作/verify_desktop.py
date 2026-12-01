"""Drive two packaged Tauri processes and the system folder dialog on an isolated profile."""
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import signal
import sys
import subprocess
from tempfile import TemporaryDirectory
from time import sleep

sys.dont_write_bytecode = True
for sibling in ('010-桌面窗口退出可靠性', '013-从系统选择城市包与导出位置', '015-异常退出后的草稿恢复'):
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent / sibling))
from verify_native import core_pid, edit, host_pid, screenshot
from verify_native_picker import find_dialog, focus_dialog, press
from verify_webkit import desktop_session, wait_for, window_visible

TITLE = '选择城市库目录'


def content(js, selector):
    return js("return document.querySelector(arguments[0])?.textContent || ''", selector)


def click(js, selector):
    js("""const el=document.querySelector(arguments[0]);
          if (!el || el.disabled) throw Error('Unavailable: '+arguments[0]);
          setTimeout(()=>el.click(),0)""", selector)


def path_is(js, path):
    wait_for(lambda: content(js, '.library-path') == str(path) and
             js("return document.querySelector('.select-library')?.disabled === false"), 'Library not ready: ' + str(path))


def pick(js, path):
    click(js, '.select-library')
    window = focus_dialog(TITLE)
    # GTK's Select Folder dialog requires selecting a row. Use real bookmarks
    # in the isolated desktop session to reach each fixture's parent.
    parents = Path(os.environ['XDG_CONFIG_HOME'], 'gtk-3.0/bookmarks').read_text().splitlines()
    slot = [line.split()[0] for line in parents].index(path.parent.as_uri()) + 1
    press('alt+' + str(slot))
    sleep(.6)
    xdo = ['xdotool', 'mousemove', '--window', window]
    subprocess.run(xdo + ['255','83','click','1'], check=True)
    size = subprocess.check_output(['xdotool','getwindowgeometry','--shell',window], text=True)
    dimensions = dict(line.split('=',1) for line in size.splitlines() if '=' in line)
    screenshot(Path(os.environ['UC_PICKER_CAPTURE'])/'系统目录选择.png')
    subprocess.run(xdo + [str(int(dimensions['WIDTH'])-52),str(int(dimensions['HEIGHT'])-23),'click','1'], check=True)
    wait_for(lambda: not find_dialog(TITLE), 'Folder dialog stayed open')


def close(js):
    click(js, '.window-controls .close')
    wait_for(lambda: not window_visible(), 'Window stayed open')


def home(js):
    click(js, '.crumbs a')
    wait_for(lambda: js("return document.querySelector('.select-library')?.disabled === false"), 'Home not ready')


def saved_fixture(fixture, library, name):
    city = library/'city'
    shutil.copytree(fixture, city)
    manifest = city/'manifest.json'
    meta = json.loads(manifest.read_bytes())
    meta.update(id='city', name=name)
    manifest.write_text(json.dumps(meta, ensure_ascii=False), encoding='utf-8')
    return {p.name:sha256(p.read_bytes()).digest() for p in city.iterdir() if p.is_file()}


def verify(binary, fixture, output, temp):
    os.environ['UC_PICKER_CAPTURE'] = str(output)
    for key in ('DATA', 'CONFIG', 'CACHE'):
        path = temp/key
        path.mkdir()
        os.environ['XDG_'+key+'_HOME'] = str(path)
    east = temp/'默认 工作区'/'cities'
    west = temp/'外部目录'/'西岸 "二期" 城市库'
    empty = temp/'新库位置'/'空白工作库'
    empty.mkdir(parents=True)
    bookmarks = Path(os.environ['XDG_CONFIG_HOME'], 'gtk-3.0/bookmarks')
    bookmarks.parent.mkdir(parents=True)
    bookmarks.write_text(''.join(p.as_uri()+' Test'+str(i)+'\n' for i,p in enumerate((west.parent, west, empty.parent),1)))
    subprocess.run(['dbus-update-activation-environment', 'XDG_CONFIG_HOME'], check=True)
    os.environ['UC_DATA_DIR'] = str(east.parent)
    east_files = saved_fixture(fixture, east, '东岸草案')
    west_files = saved_fixture(fixture, west, '西岸运营')
    (west/'外部库样本.cuc5').write_bytes(b'scan only')
    (east.parent/'默认库样本.cuc5').write_bytes(b'scan only')
    with desktop_session(binary) as first:
        path_is(first, east)
        first("localStorage.setItem('uc-last-opened-city','city'); location.reload()")
        path_is(first, east)
        assert content(first,'.resume-label') == '打开「东岸草案」'
        click(first, '.city-card:not(.empty)')
        wait_for(lambda: '城市已载入' in content(first, '.stage-badge'), 'East not loaded')
        home(first)
        assert content(first, '.resume-label') == '继续打开「东岸草案」'
        click(first, '.primary-action')
        wait_for(lambda: '新城市已创建' in content(first, '.stage-badge'), 'New city failed')
        with desktop_session(binary) as second:
            path_is(second, east)
            click(second, '.select-library')
            focus_dialog(TITLE)
            press('Escape')
            path_is(second, east)
            assert sorted(p.name for p in east.iterdir()) == ['city']
            pick(second, west/'city')
            wait_for(lambda: '选中了单个城市' in content(second, '.library [role=alert]'), 'Expected invalid selection')
            path_is(second, east)
            pick(second, west)
            path_is(second, west)
            assert content(second, '.resume-label') == '打开「西岸运营」'
            click(second, '.library-head .ghost-action')
            wait_for(lambda: '外部库样本' in content(second, 'dialog[open] .import-list'), 'Wrong package search root')
            assert '默认库样本' not in content(second, 'dialog[open] .import-list')
            assert '鹤汀兰都' in content(second, 'dialog[open] .import-list')
            click(second, '.import-close')
            click(second, '.city-card:not(.empty)')
            wait_for(lambda: '城市已载入' in content(second, '.stage-badge'), 'West not loaded')
            home(second)
            assert content(second, '.resume-label') == '继续打开「西岸运营」'
            second("document.querySelector('.library').scrollIntoView()")
            screenshot(output/'切换后的城市库.png')
            click(first, '.save-button')
            wait_for(lambda: '已保存到' in content(first, '.stage-badge'), 'Other workspace save failed')
            added = [p for p in east.glob('*/manifest.json') if p.parent.name != 'city']
            assert len(added) == 1 and not (west/added[0].parent.name).exists()
            assert str(east) in content(first, '.stage-badge')
            print('Native folder dialog cancelled without changes, rejected a city, selected a Unicode/quoted path. Identical IDs stayed separate. Bundled and external packages were found. Another open window saved its new city into the original library.', flush=True)
            click(second,'.window-controls .close')
            wait_for(lambda: len(list(west.glob('*/manifest.json'))) == 1, 'Unexpected west city')
        close(first)
    with desktop_session(binary) as js:
        path_is(js, west)
        assert content(js,'.resume-label') == '继续打开「西岸运营」'
        pick(js, empty)
        path_is(js, empty)
        assert '城市库为空' in content(js,'.library-no-results')
        click(js,'.primary-action')
        wait_for(lambda: '新城市已创建' in content(js,'.stage-badge'), 'Empty library create failed')
        empty.rename(temp/'已断开')
        click(js,'.save-button')
        wait_for(lambda: 'cannot open city library' in content(js,'.stage-badge'), 'Offline save did not fail')
        assert not empty.exists()
        close(js)
    with desktop_session(binary) as js:
        path_is(js, empty)
        assert '城市库读取失败' in content(js, '.library [role=alert]') and not empty.exists()
        js("document.querySelector('.library').scrollIntoView()")
        screenshot(output/'离线城市库.png')
        (temp/'已断开').rename(empty)
        click(js,'.library-no-results button')
        wait_for(lambda: '城市库为空' in content(js,'.library-no-results'), 'Retry after reconnection failed')
        click(js,'.default-library')
        path_is(js,east)
        assert content(js,'.resume-label') == '继续打开「新建城市」'
        pick(js,west)
        path_is(js,west)
        assert content(js,'.resume-label') == '继续打开「西岸运营」'
        click(js,'.default-library')
        path_is(js,east)
        close(js)
    with desktop_session(binary) as js:
        path_is(js, east)
        assert content(js,'.resume-label') == '继续打开「新建城市」'
        js("location.hash='/studio?city=city'")
        wait_for(lambda: '城市已载入' in content(js,'.stage-badge'), 'Original city did not load')
        edit(js, '东西线', '草稿中的线路')
        os.kill(core_pid(host_pid(binary), binary.parent/'uc_sidecar'), signal.SIGKILL)
        click(js,'.save-button')
        wait_for(lambda: js("return !!document.querySelector('.recover-home')"), 'No lost-session action')
        click(js,'.recover-home')
        path_is(js,east)
        wait_for(lambda: js("return !!document.querySelector('.draft-restore')"), 'Draft missing')
        pick(js,west)
        path_is(js,west)
        assert content(js,'.draft-library') == str(west)
        click(js,'.draft-restore')
        wait_for(lambda: '城市已载入' in content(js,'.stage-badge'), 'Restored workspace did not open')
        added = [p.parent for p in west.glob('*/manifest.json') if p.parent.name != 'city']
        assert len(added) == 1 and not (east/added[0].name).exists()
        assert json.loads((added[0]/'network.cuc5n').read_bytes())['lines'][0]['name'] == '草稿中的线路'
        home(js)
        before_import = set(west.glob('*/manifest.json'))
        click(js,'.library-head .ghost-action')
        wait_for(lambda: '鹤汀兰都' in content(js,'dialog[open] .import-list'), 'Bundled source missing')
        js("Array.from(document.querySelectorAll('.import-row')).find(b=>b.textContent.includes('鹤汀兰都')).click()")
        wait_for(lambda: '城市已载入' in content(js,'.stage-badge'), 'New import did not open')
        imported = set(west.glob('*/manifest.json')) - before_import
        assert len(imported) == 1 and not (east/imported.pop().parent.name).exists()
        close(js)
    print('Recovered an unsaved edit from the default library into a separate city in the displayed external library, then imported the bundled city into that same library.', flush=True)
    new_default = temp/'其他启动目录'/'cities'
    saved_fixture(fixture,new_default,'未打开的同号城市')
    os.environ['UC_DATA_DIR'] = str(new_default.parent)
    with desktop_session(binary) as js:
        path_is(js,new_default)
        assert content(js,'.resume-label') == '打开「未打开的同号城市」'
        close(js)
    blocked = temp/'无法创建默认库'
    blocked.write_text('preserve me')
    os.environ['UC_DATA_DIR'] = str(blocked)
    with desktop_session(binary) as js:
        path_is(js,blocked/'cities')
        assert '城市库读取失败' in content(js,'.library [role=alert]')
        pick(js,west)
        path_is(js,west)
        close(js)
    with desktop_session(binary) as js:
        path_is(js,west)
        click(js,'.default-library')
        wait_for(lambda: 'cannot open city library' in content(js,'.library [role=alert]'), 'Default root failure missing')
        path_is(js,west)
        assert js("return !!document.querySelector('.city-card:not(.empty)')")
        close(js)
    assert blocked.read_text() == 'preserve me'
    print('An inaccessible default library still allowed selection and restart into another library. A failed return to default kept the current catalog and original file.', flush=True)
    for library, checksums in ((east,east_files),(west,west_files)):
        assert all(sha256((library/'city'/name).read_bytes()).digest()==digest for name,digest in checksums.items())
    print('Fresh native launches remembered both selected and default locations. Offline save and startup kept the directory absent. Reconnection, retry and per-library resume succeeded. Both original cities retained every file digest.', flush=True)


if __name__ == '__main__':
    binary, fixture, output = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp:
        verify(binary.resolve(), fixture, output, Path(tmp))
