"""Reproduce a lost edit through two production desktop windows on a temporary city."""
import json
import os
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
for sibling in ('010-桌面窗口退出可靠性', '015-异常退出后的草稿恢复'):
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent / sibling))
from verify_native import edit
from verify_webkit import desktop_session, wait_for


def opened(js):
    js("location.hash='/studio?city=city'")
    wait_for(lambda: js("return document.querySelector('.stage-badge')?.textContent.includes('城市已载入')"),
             'City failed to open')


def save(js):
    js("document.querySelector('.save-button').click()")
    wait_for(lambda: js("return document.querySelector('.stage-badge')?.textContent.includes('已保存到') && !document.querySelector('.dirty-dot')"),
             'Window failed to report a clean saved city')


def check(binary, fixture, temp):
    for key in ('DATA','CONFIG','CACHE'):
        path = temp/key
        path.mkdir()
        os.environ['XDG_' + key + '_HOME'] = str(path)
    city = temp/'workspace/cities/city'
    os.environ['UC_DATA_DIR'] = str(city.parent.parent)
    shutil.copytree(fixture,city)
    network = city/'network.cuc5n'
    original = json.loads(network.read_bytes())['lines'][0]['name']
    with desktop_session(binary) as first, desktop_session(binary) as second:
        opened(first)
        opened(second)
        edit(first, original, '甲窗口已保存线路')
        save(first)
        assert json.loads(network.read_bytes())['lines'][0]['name'] == '甲窗口已保存线路'
        second("document.querySelector('.mode-tab:nth-child(2)').click()")
        wait_for(lambda: second("return !!document.querySelector('.nearest-trigger')"), 'Nearest editor missing')
        second("document.querySelector('.nearest-trigger').click()")
        second("""const input=document.querySelector('#nearest-form input'); input.value='4';
               input.dispatchEvent(new Event('input',{bubbles:true}));
               document.querySelector('#nearest-form button[type=submit]').click()""")
        wait_for(lambda: second("return !!document.querySelector('.dirty-dot')"), 'Second edit missing')
        save(second)
        name = json.loads(network.read_bytes())['lines'][0]['name']
        assert name == original and json.loads((city/'manifest.json').read_bytes())['nearestX'] == 4
        print('5.14.0, two actual packaged workspaces. Both reported saved and clean. After window A renamed the line, the file contained 甲窗口已保存线路. Window B changed only its nearest count to 4 and saved. The disk line reverted to', repr(name), 'and nearestX became 4.', flush=True)


if __name__ == '__main__':
    binary, fixture = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp:
        check(binary.resolve(),fixture,Path(tmp))
