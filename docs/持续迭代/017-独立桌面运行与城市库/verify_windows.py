"""Drive the actual Windows executable and sample unpacked from the published ZIP."""
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from recovery_drafts import session

folder = Path(sys.argv[1])
assert (folder/'WebView2Loader.dll').is_file()
with TemporaryDirectory() as tmp:
    root = Path(tmp)
    library = root / '工作目录' / 'cities'
    with session(folder/'uc_sidecar.exe',root/'草稿') as (_,call):
        imported = call('importToLibrary',format='package',path=folder/'data/鹤汀兰都.cuc5',library=library)
        doc = imported['document']
        assert len(doc['stations']) == 223 and len(doc['lines']) == 30
        city = library / imported['cityId'] if 'cityId' in imported else library / imported['state']['meta']['id']
        call('command', command=dict(op='renameStation',index=0,value='独立桌面回归站'))
        call('saveCity',path=city)
    with session(folder/'uc_sidecar.exe',root/'草稿') as (_,call):
        reloaded = call('loadCity',path=city)
        assert reloaded['document']['stations'][0]['name'] == '独立桌面回归站'
    print('The Win32 core extracted from the release ZIP imported its bundled 223-station/30-line sample, renamed a station, saved in a Unicode user directory and reopened it in a second native process.')
