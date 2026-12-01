"""Check both production payloads and failed re-packaging of a previously good archive."""
from hashlib import sha256
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile

sys.dont_write_bytecode = True
sys.path.insert(0,str(Path(__file__).resolve().parents[3] / 'tools'))
from package_desktop import package


def digest(path):
    return sha256(path.read_bytes()).digest()


linux, linux_core, windows, win_core, output = map(Path,sys.argv[1:])
for host, core, platform in [(linux,linux_core,'linux'),(windows,win_core,'windows')]:
    suffix = '.exe' if platform == 'windows' else ''
    bundle = package(host,core,output,True)
    expected = {'Concept-UrbanChain'+suffix,'uc_sidecar'+suffix,'README.md','data/鹤汀兰都.cuc5'}
    if platform == 'windows':
        expected.add('WebView2Loader.dll')
    with ZipFile(bundle) as archive:
        assert set(n.removeprefix(bundle.stem+'/') for n in archive.namelist()) == expected
        for source, name in [(host,'Concept-UrbanChain'+suffix),(core,'uc_sidecar'+suffix)]:
            member = archive.getinfo(bundle.stem+'/'+name)
            assert member.external_attr >> 16 & 0o111 == 0o111 and sha256(archive.read(member)).digest() == digest(source)
        if platform == 'windows':
            assert sha256(archive.read(bundle.stem+'/WebView2Loader.dll')).digest() == digest(windows.with_name('WebView2Loader.dll'))
        assert archive.testzip() is None
    print(bundle.name, bundle.stat().st_size,'bytes, SHA-256',digest(bundle).hex())
    if platform == 'windows':
        before = digest(bundle)
        with TemporaryDirectory() as tmp:
            alone = Path(tmp)/windows.name
            shutil.copyfile(windows,alone)
            try:
                package(alone,win_core,output,True)
            except ValueError as error:
                assert 'WebView2Loader.dll' in str(error)
            else:
                raise AssertionError('Missing required loader was accepted')
            assert digest(bundle) == before
with TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    try:
        package(linux,win_core,tmp,True)
    except ValueError as error:
        assert 'same operating system' in str(error)
    else:
        raise AssertionError('A mix of Windows and Linux binaries was accepted')
    assert not list(tmp.iterdir())
    staged = tmp/'core-without-posix-mode'
    shutil.copyfile(linux_core,staged)
    staged.chmod(0o644)
    bare = package(linux,staged,tmp,False)
    with ZipFile(bare) as archive:
        assert len(archive.namelist()) == 3 and not any('/data/' in n for n in archive.namelist())
        assert archive.getinfo(bare.stem+'/uc_sidecar').external_attr >> 16 & 0o111 == 0o111
print('Exact member hashes and executable modes, omission of examples, lost source mode, cross-platform mismatch and missing loader all passed. On rejection the existing archive retained its original hash.')
