"""Verify report publication, failed overwrites and unchanged city state with the actual core."""
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from package_export import limit_file_size
from recovery_drafts import WINE_RUNNER, hashes, session

REPORT = '\ufeff"城市","时刻","变化（秒）"\r\n"河港, ""东岸""","08:00:05",-89.5\r\n'


def check(exe, root):
    city = root/'工作库'/'city'
    dest = root/'通勤 对照.CsV'
    with session(exe,root/'drafts') as (_,call):
        call('newCity',id='city',name='河港')
        call('saveCity',path=city)
        old = hashes(city)
        edit = call('command',command=dict(op='addStation',name='西站',x=10,y=0))
        assert edit['state']['dirty']
        def export(path, csv=REPORT, ok=True):
            return call('exportCommuteCsv',ok=ok,path=path,csv=csv)
        assert export(dest)['state'] == edit['state']
        assert dest.read_bytes() == REPORT.encode()
        export(dest,REPORT+'1,2,3\r\n')
        saved = dest.read_bytes()
        assert saved == (REPORT+'1,2,3\r\n').encode()
        export(dest,'',False)
        export(city/'manifest.json',ok=False)
        occupied = root/'目录.csv'
        occupied.mkdir()
        (occupied/'notes').write_text('keep')
        export(occupied,ok=False)
        export(root/'missing'/'out.csv',ok=False)
        assert not (root/'missing').exists() and (occupied/'notes').read_text() == 'keep'
        assert hashes(city) == old and dest.read_bytes() == saved
        assert call('document')['state'] == edit['state'] and not list(root.glob('.uc-export-*'))
    if os.name == 'posix' and not WINE_RUNNER:
        commands = [{'type':'newCity','id':'a'}, {'type':'exportCommuteCsv','path':str(dest),'csv':REPORT*20}]
        run = subprocess.run([exe],input=''.join(json.dumps(cmd)+'\n' for cmd in commands),text=True,
                             capture_output=True,check=True,preexec_fn=limit_file_size)
        assert not json.loads(run.stdout.splitlines()[-1])['ok'] and dest.read_bytes() == saved
        assert not list(root.glob('.uc-export-*'))
        print('A kernel write limit interrupted report output. The original report retained every byte.')
    print('Unicode report content and destination, mixed-case extension, replacement, empty payload, invalid destination, dirty state, undo availability and original city file hashes passed.')


if __name__ == '__main__':
    with TemporaryDirectory() as temp:
        check(sys.argv[1],Path(temp))
