"""Use the extracted, read-only Linux release with the original checkout hidden."""
from hashlib import sha256
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / '010-桌面窗口退出可靠性'))
from verify_webkit import desktop_session, wait_for, window_visible


def call(js, cmd, args=None):
    return js("return window.__TAURI_INTERNALS__.invoke(arguments[0],arguments[1])", cmd, args or {})


def core(js, kind, **fields):
    reply = json.loads(call(js, 'uc_request', {'payload': json.dumps(dict(type=kind, **fields))}))
    assert reply['ok'], reply.get('error')
    return reply


def click(js, selector):
    js("document.querySelector(arguments[0]).click()", selector)


def has(js, selector, text):
    return js("return document.querySelector(arguments[0])?.textContent.includes(arguments[1]) || false", selector, text)


def home(js):
    wait_for(lambda: js("return !!document.querySelector('.library-path')"), 'Library path missing')


def close(js):
    js("setTimeout(()=>document.querySelector('.window-controls .close').click(),0)")
    wait_for(lambda: not window_visible(), 'Native window remained open')


def snapshot(directory):
    return {str(p.relative_to(directory)): sha256(p.read_bytes()).hexdigest() for p in directory.rglob('*') if p.is_file()}


def verify(cases, screenshot):
    initial, moved = [next((cases / step).glob('*/Concept-UrbanChain')) for step in ('只读首装','升级以后')]
    assert not os.access(initial.parent, os.W_OK) and not os.access(moved.parent, os.W_OK)
    installed_files = snapshot(initial.parent)
    profile = Path(os.environ['XDG_DATA_HOME']) / 'com.concept.urbanchain'
    library = profile / 'data/cities'
    assert not library.exists()
    with desktop_session(initial) as js:
        home(js)
        assert call(js, 'city_root') == str(library)
        assert call(js, 'list_cities') == [] and has(js, '.library-no-results','城市库为空')
        assert js("return document.querySelector('.version-pill').textContent.trim()") == 'v5.12.0'
        assert not js("return !!document.querySelector('.secondary-action')")
        click(js, '.primary-action')
        wait_for(lambda: has(js,'.stage-badge','新城市已创建'), 'Creation failed')
        # Confirm a real edit in the editing process before clicking the normal save button.
        for name,x in [('南码头',-10),('北码头',10)]:
            core(js,'command',command={'op':'addStation','name':name,'x':x,'y':0})
        core(js,'command',command={'op':'createLine','name':'滨江线','stops':[0,1]})
        click(js, '.save-button')
        wait_for(lambda: has(js,'.stage-badge','已保存到'), 'Save failed')
        city, = call(js,'list_cities')
        assert city['stationCount'] == 2 and city['lineCount'] == 1 and Path(city['path']).parent == library
        before = snapshot(Path(city['path']))
        preview = json.loads(call(js,'preview_plan',{'payload':json.dumps({'type':'planPreview','method':'fast'})}))
        assert preview['ok'] and preview['preview'] and preview['state']['stationCount'] == 2
        assert snapshot(Path(city['path'])) == before
        close(js)
    with desktop_session(moved) as js:
        home(js)
        assert call(js,'city_root') == str(library)
        click(js,'.secondary-action')
        wait_for(lambda: has(js,'.stage-badge','城市已载入'), 'Previously saved city was not resumed')
        doc = core(js,'document')['document']
        assert [s['name'] for s in doc['stations']] == ['南码头','北码头'] and doc['lines'][0]['name'] == '滨江线'
        click(js,'.brand-link')
        home(js)
        click(js,'.library-actions .ghost-action')
        wait_for(lambda: has(js,'.import-row','鹤汀兰都'), 'Packaged sample was not found')
        click(js,'.import-row')
        wait_for(lambda: has(js,'.stage-badge','城市已载入'), 'Packaged sample import failed')
        assert core(js,'document')['state']['stationCount'] == 223
        click(js,'.brand-link')
        home(js)
        assert len(call(js,'list_cities')) == 2
        if screenshot:
            sys.path.insert(0, str(Path(__file__).resolve().parent.parent / '015-异常退出后的草稿恢复'))
            from verify_native import screenshot as take_screenshot
            take_screenshot(screenshot)
        close(js)
    assert snapshot(initial.parent) == installed_files == snapshot(moved.parent)
    print('Read-only archives: empty personal library, actual edit/save, separate planning process, relocated desktop resumes the same two-station city. Bundled example imports as an editable 223-station city; both install trees are byte-identical.',flush=True)
    with desktop_session(cases/'缺失核心/Concept-UrbanChain') as js:
        home(js)
        wait_for(lambda: has(js,'.draft-error','找不到桌面核心'), 'Missing core hint not visible')
        assert has(js,'.draft-error',str(cases/'缺失核心/uc_sidecar'))
        assert len(call(js,'list_cities')) == 2
        close(js)
    with desktop_session(cases/'空目录/Concept-UrbanChain') as js:
        home(js)
        assert call(js,'list_package_files') == [] and len(call(js,'list_cities')) == 2
        close(js)
    previous = cases / '旧工程/data'
    os.environ['UC_DATA_DIR'] = str(previous)
    with desktop_session(moved) as js:
        home(js)
        assert call(js,'city_root') == str(previous/'cities')
        assert call(js,'list_cities')[0]['name'] == '两站测试线'
        assert has(js,'.secondary-action','打开「两站测试线」')
        assert len(call(js,'list_legacy_files')) == 1 and len(call(js,'list_package_files')) == 1
        click(js,'.city-card:not(.empty)')
        wait_for(lambda: has(js,'.stage-badge','城市已载入'), 'Existing library failed to load')
        close(js)
    print('An absent core is reported with its real expected path. No-example distribution works. Explicit existing data library opens the old city and discovers its legacy inputs alongside the sample.',flush=True)
    bad = Path(os.environ['XDG_DATA_HOME'])/'blocked-data'
    bad.write_text('occupied')
    os.environ['UC_DATA_DIR'] = str(bad)
    with desktop_session(moved) as js:
        wait_for(lambda: has(js,'.library [role=alert]','城市库读取失败'), 'Inaccessible directory looked empty')
        assert js("return !document.querySelector('.city-card:not(.empty)')")
        bad.unlink()
        click(js,'.library [role=alert] button')
        home(js)
        assert call(js,'list_cities') == []
        close(js)
    print('Unavailable storage produced a visible library error. Retrying after clearing the obstruction created the empty library without restarting.',flush=True)


if __name__ == '__main__':
    with TemporaryDirectory() as tmp:
        for key in ('DATA','CONFIG','CACHE'):
            path = Path(tmp) / key.lower()
            path.mkdir()
            os.environ['XDG_' + key + '_HOME'] = str(path)
        verify(Path(sys.argv[1]).resolve(), Path(sys.argv[2]) if len(sys.argv) > 2 else None)
