"""Exercise restricted storage, the static browser and a small desktop viewport."""
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from threading import Thread

from playwright.sync_api import expect, sync_playwright

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from library_import import client


def check(browser, url, core, root, output):
    errors = []
    external = root/'working library'
    external.mkdir()
    with client(core) as call:
        for library, name in ((root,'原库'), (external,'外部库')):
            call('newCity', id='city', name=name)
            call('saveCity', path=str(library/'city'))

        def invoke(command, args):
            if command == 'city_root':
                return args.get('directory') or str(root)
            if command == 'choose_library_directory':
                return str(external)
            if command == 'list_cities':
                library = Path(args.get('directory') or root)
                return [dict(json.loads(m.read_bytes()), path=str(m.parent)) for m in library.glob('*/manifest.json')]
            if command == 'uc_request':
                payload = json.loads(args['payload'])
                return json.dumps(call(payload.pop('type'), **payload), ensure_ascii=False)
            if command == 'plugin:event|listen':
                return 1

        ctx = browser.new_context(viewport={'width': 390, 'height': 844})
        ctx.expose_function('nativeInvoke', invoke)
        ctx.add_init_script("""Object.defineProperty(window,'localStorage',{get(){throw new DOMException('Blocked','SecurityError')}});
          window.__TAURI_INTERNALS__={metadata:{currentWindow:{label:'main'}},transformCallback:()=>1,
          invoke:(cmd,args={})=>window.nativeInvoke(cmd,args)};
          window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};""")
        page = ctx.new_page()
        page.on('pageerror', lambda error: errors.append(str(error)))
        page.goto(url)
        page.locator('.select-library').click()
        expect(page.locator('.library-path')).to_have_text(str(external))
        expect(page.locator('.resume-label')).to_have_text('打开「外部库」')
        page.locator('.city-card:not(.empty)').click()
        expect(page.locator('.stage-badge')).to_contain_text('城市已载入')
        page.locator('.brand-link').click()
        expect(page.locator('.library-path')).to_have_text(str(external))
        page.locator('.locale-toggle').click()
        expect(page.locator('.select-library')).to_have_accessible_name('Choose library…')
        for selector in ('.select-library', '.default-library', 'input[type=search]'):
            box = page.locator(selector).bounding_box()
            assert box and box['x'] >= 0 and box['x'] + box['width'] <= 390, box
        page.locator('.library-head').screenshot(path=str(output/'窄屏英文城市库.png'))
        page.get_by_role('button',name='Use default library').click()
        expect(page.locator('.library-path')).to_have_text(str(root))
        expect(page.locator('.select-library')).to_be_focused()
        ctx.close()

    static = browser.new_page()
    static.goto(url)
    expect(static.locator('.select-library')).to_have_count(0)
    card = static.locator('.city-card:not(.empty)').nth(1)
    href = card.get_attribute('href')
    card.click()
    expect(static.locator('.stage-badge')).to_contain_text('浏览器只读预览')
    static.locator('.crumbs a').click()
    static.reload()
    expect(static.locator('.secondary-action')).to_have_attribute('href', href)
    static.close()
    assert not errors, errors
    print('390px desktop controls remained reachable in English. Switching, opening and returning worked with local storage blocked. The static catalog kept its read-only preview and recent city across reload.')


if __name__ == '__main__':
    dist, core, chrome, out = map(Path, sys.argv[1:])
    with TemporaryDirectory() as temp, sync_playwright() as pw, ThreadingHTTPServer(
            ('127.0.0.1',0),partial(SimpleHTTPRequestHandler,directory=str(dist))) as server:
        Thread(target=server.serve_forever,daemon=True).start()
        try:
            browser = pw.chromium.launch(executable_path=str(chrome))
            check(browser, f'http://127.0.0.1:{server.server_port}', core, Path(temp), out)
            browser.close()
        finally:
            server.shutdown()
