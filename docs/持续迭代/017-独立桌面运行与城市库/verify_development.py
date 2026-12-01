"""Check the ordinary developer host against its actual Vite server and checkout."""
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / '010-桌面窗口退出可靠性'))
from verify_webkit import desktop_session, wait_for

binary, project = map(Path,sys.argv[1:3])
with TemporaryDirectory() as tmp:
    for key in ('DATA','CONFIG','CACHE'):
        path = Path(tmp) / key.lower()
        path.mkdir()
        os.environ['XDG_' + key + '_HOME'] = str(path)
    with desktop_session(binary.resolve()) as js:
        wait_for(lambda: js("return !!document.querySelector('.library-path')"), 'Development library missing')
        assert js("return location.origin") == 'http://127.0.0.1:5175'
        assert js("return document.querySelector('.library-path').textContent") == str(project/'data/cities')
        js("document.querySelector('.city-card:not(.empty)').click()")
        wait_for(lambda: js("return document.querySelector('.stage-badge')?.textContent.includes('城市已载入')"), 'Development core failed')
        print('The normal development host (not co-located with uc_sidecar) loaded the Vite dev URL, opened data/cities from the checkout and ran the checkout build/uc_sidecar.')
