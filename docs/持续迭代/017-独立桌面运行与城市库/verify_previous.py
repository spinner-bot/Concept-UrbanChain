"""Run the previous desktop with its build tree hidden and its core sitting next to it."""
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / '010-桌面窗口退出可靠性'))
from verify_webkit import desktop_session,wait_for


def invoke(js, cmd, args):
    return js("""return window.__TAURI_INTERNALS__.invoke(arguments[0],arguments[1])
                 .then(value=>({value}),error=>({error:String(error)}))""",cmd,args)


with TemporaryDirectory() as tmp:
    for key in ('DATA','CONFIG','CACHE'):
        path = Path(tmp) / key.lower()
        path.mkdir()
        os.environ['XDG_' + key + '_HOME'] = str(path)
    binary = Path(sys.argv[1]).resolve()
    assert (binary.parent / 'uc_sidecar').is_file()
    with desktop_session(binary) as js:
        wait_for(lambda: js("return !!document.querySelector('.library')"), 'Home did not open')
        root = invoke(js,'city_root',{})['value']
        listed = invoke(js,'list_cities',{})
        core = invoke(js,'uc_request',{'payload':'{"type":"newCity","name":"独立启动"}'})
        assert not Path(root).exists() and 'cannot read city directory' in listed['error'], (root,listed)
        assert 'uc_sidecar executable not found' in core['error'],core
        print('5.11.0 real desktop opened from',binary.parent)
        print('Compiled-in city library:',root)
        print('Library:',listed['error'])
        print('Core request with adjacent executable present:',core['error'])
