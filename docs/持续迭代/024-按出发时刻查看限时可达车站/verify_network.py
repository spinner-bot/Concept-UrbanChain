"""Compare one batched response with every documented pre-change destination."""
import json
from math import isclose
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from time import perf_counter

sys.dont_write_bytecode = True
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'tests'))
from recovery_drafts import hashes, session


def check(exe, city, reference):
    base=json.loads(reference.read_bytes())
    before=hashes(city)
    with TemporaryDirectory() as tmp, session(exe,Path(tmp)/'drafts') as (_,call):
        loaded=call('loadCity',path=city.resolve())
        source=next(s for s in loaded['document']['stations'] if s['id']==base['originId'])
        started=perf_counter()
        answer=call('stationReach',originId=source['id'],originCreationId=source.get('creationId',''),
                    departSec=base['departureSeconds'])['reach']
        elapsed=perf_counter()-started
        rows={r['id']:r for r in answer['stations']}
        assert answer['status']=='available' and len(rows)==len(answer['stations'])
        assert set(rows)=={r['id'] for r in base['destinations'] if r['seconds'] is not None}
        differences=[(r,rows[r['id']]) for r in base['destinations'] if r['id'] in rows and (
            not isclose(rows[r['id']]['seconds'],r['seconds'],abs_tol=1e-8,rel_tol=0) or rows[r['id']]['transfers']!=r['transfers'])]
        assert not differences,(len(differences),differences[:3])
        assert before==hashes(city) and call('document')['state']==loaded['state']
        print(f'One batch matched all {len(rows)} independent journey times and transfer counts in {elapsed:.4f} s including IPC and parsing.')
        for minutes in (5,15,30,60):
            print(minutes,'minutes:',sum(r['seconds']<=minutes*60 for r in rows.values()),'other stations')


if __name__=='__main__':
    check(*map(Path,sys.argv[1:]))
