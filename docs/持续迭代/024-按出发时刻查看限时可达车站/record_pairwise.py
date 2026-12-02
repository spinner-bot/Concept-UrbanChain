"""Capture independent pairwise navigation answers on an unchanged larger network."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from time import perf_counter
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3]/'tests'))
from recovery_drafts import session, hashes


def record(exe, city, output):
    original = hashes(city)
    with TemporaryDirectory() as tmp, session(exe,Path(tmp)/'drafts') as (_,call):
        loaded = call('loadCity',path=city)
        doc = loaded['document']
        station = max(doc['stations'],key=lambda s: sum(any(stop['id']==s['id'] for stop in line['stops']) for line in doc['lines']))
        departure = 8*3600
        rows = []
        started = perf_counter()
        for target in doc['stations']:
            if target['id']==station['id']: continue
            reply = call('route',**{'from':station['index'],'to':target['index'],'departSec':departure})
            routes = reply['routes']
            row = {'id':target['id'], 'name':target['name']}
            if routes:
                fastest=min(routes,key=lambda r:(r['totalSec'],r['transfers']))
                row.update(seconds=fastest['totalSec'],transfers=fastest['transfers'])
            else:
                row.update(seconds=None,reason=reply.get('diagnosis',{}).get('code'))
            rows.append(row)
        assert original==hashes(city) and call('document')['state']==loaded['state']
        payload={'city':loaded['state']['meta']['id'],'originId':station['id'],'originName':station['name'],
                 'departureSeconds':departure,'stations':len(doc['stations']),'lines':len(doc['lines']),'destinations':rows}
        output.write_text(json.dumps(payload,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
        print(f'{len(rows)} independent destinations from {station["name"]} at 08:00 on {len(doc["lines"])} lines; elapsed wall time {perf_counter()-started:.3f} s, including protocol and JSON reads.')
        for minutes in (5,15,30,60):
            print(minutes,'minutes:',sum(r['seconds'] is not None and r['seconds']<=minutes*60 for r in rows),'other stations')


if __name__=='__main__':
    record(*map(Path,sys.argv[1:]))
