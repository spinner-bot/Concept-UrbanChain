"""Reproduce the previous release remembering a city ID across unrelated roots."""
import json
import os
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0,str(Path(__file__).resolve().parent.parent / '010-桌面窗口退出可靠性'))
from verify_webkit import desktop_session,wait_for,window_visible


def close(js):
    js("setTimeout(()=>document.querySelector('.window-controls .close').click(),0)")
    wait_for(lambda: not window_visible(),'Window stayed open')


binary,fixture = map(Path,sys.argv[1:])
with TemporaryDirectory() as tmp:
    root = Path(tmp)
    for key in ('DATA','CONFIG','CACHE'):
        path = root/key.lower()
        path.mkdir()
        os.environ['XDG_'+key+'_HOME'] = str(path)
    for name in ('东岸草案','西岸运营'):
        data = root/name
        city = data/'cities/city'
        shutil.copytree(fixture,city)
        manifest = city/'manifest.json'
        value=json.loads(manifest.read_bytes())
        value.update(id='city',name=name)
        manifest.write_text(json.dumps(value,ensure_ascii=False),encoding='utf-8')
        os.environ['UC_DATA_DIR']=str(data)
        with desktop_session(binary.resolve()) as js:
            wait_for(lambda: js("return !!document.querySelector('.library-path')"),'Library missing')
            assert js("return document.querySelector('.library-path').textContent") == str(data/'cities')
            label = js("return document.querySelector('.resume-label').textContent")
            if name=='东岸草案':
                assert label=='打开「东岸草案」',label
                js("document.querySelector('.city-card:not(.empty)').click()")
                wait_for(lambda: js("return document.querySelector('.stage-badge')?.textContent.includes('城市已载入')"),'City not loaded')
            else:
                assert label=='继续打开「西岸运营」',label
                print('5.13.0: the first library opened city/东岸草案. Resuming with another data directory displayed',repr(label),
                      'for its never-opened city with the same ID.')
            close(js)
