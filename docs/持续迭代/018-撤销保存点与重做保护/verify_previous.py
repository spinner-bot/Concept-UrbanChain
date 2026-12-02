"""Exercise the three history failures on the unmodified 5.12.0 release core."""
from hashlib import sha256
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0,str(Path(__file__).resolve().parents[3] / 'tests'))
from library_import import client
from service_periods import make_line


with TemporaryDirectory() as tmp, client(sys.argv[1]) as call:
    city = Path(tmp)/'city'
    loaded = make_line(call,city)
    def hashes():
        return {f.name:sha256(f.read_bytes()).digest() for f in city.iterdir() if f.is_file()}
    stored = hashes()
    call('command',command={'op':'renameStation','index':0,'value':'已撤销的站名'})
    undone = call('command',command={'op':'undo'})
    assert undone['document'] == loaded['document'] and hashes() == stored
    assert undone['state']['dirty'] and undone['state']['canRedo']
    print('Undo after rename: document equals the saved one, disk hashes unchanged, dirty=true and canRedo=true.')
    noop = call('command',command={'op':'setNearestX','value':1})
    assert noop['document'] == loaded['document'] and not noop['state']['canRedo']
    print('Reapplying unchanged nearest-count=1: document unchanged, previous redo is lost.')
    call('loadCity',path=str(city))
    metadata = call('command',command={'op':'setNearestX','value':3})['state']
    assert metadata['dirty'] and metadata['nearestX'] == 3 and not metadata['canUndo']
    print('Two already connected stations: changing nearest-count from 1 to 3 modifies the city but exposes no undo step.')
