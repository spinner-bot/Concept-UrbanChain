"""Check two independent libraries with each released core, including Win32 path conversion."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from recovery_drafts import hashes, session


def check(core, package, temp):
    east, west = temp/'东岸 独立库', temp/'西岸 独立库'
    for root, name in ((east, '东岸'), (west, '西岸')):
        with session(core, temp/'drafts') as (_, call):
            call('newCity', id='city', name=name)
            call('saveCity', path=root/'city')
    before = [hashes(root/'city') for root in (east, west)]
    with session(core, temp/'drafts') as (_, first), session(core, temp/'drafts') as (_, second):
        for call, root, name in ((first,east,'东岸'), (second,west,'西岸')):
            assert call('loadCity',path=root/'city')['state']['meta']['name'] == name
        first('newCity',id='new-city',name='原窗口')
        reply = second('importToLibrary', format='package', path=package, library=west)
        imported = reply['state']['meta']['id']
        assert (west/imported/'manifest.json').is_file() and not (east/imported).exists()
        first('saveCity',path=east/'new-city')
        assert not (west/'new-city').exists()
        assert json.loads((east/'new-city/manifest.json').read_bytes())['name'] == '原窗口'
    assert [hashes(root/'city') for root in (east, west)] == before
    print('Two released core processes loaded identical IDs from different Unicode paths, imported the bundled example into the second library and saved new work into the first. Both original cities retained all file hashes.')


if __name__ == '__main__':
    with TemporaryDirectory() as tmp:
        check(sys.argv[1], Path(sys.argv[2]), Path(tmp))
