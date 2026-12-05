"""Compare structural components of a real saved network with an independent adjacency traversal."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from time import perf_counter

sys.dont_write_bytecode=True
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'tests'))
from recovery_drafts import session,hashes


def verify(exe,city,reference):
    old=json.loads(reference.read_bytes())
    before=hashes(city)
    with TemporaryDirectory() as tmp, session(exe,Path(tmp)/'drafts') as (_,call):
        opened=call('loadCity',path=city.resolve())
        doc=opened['document']
        adjacency={s['id']:set() for s in doc['stations']}
        for line in doc['lines']:
            stops=[s['id'] for s in line['stops']]
            for a,b in zip(stops,stops[1:]):
                adjacency[a].add(b)
                adjacency[b].add(a)
        unseen=set(adjacency)
        expected={}
        unserved=set()
        while unseen:
            start=unseen.pop()
            if not adjacency[start]:
                unserved.add(start)
                continue
            members={start}
            stack=[start]
            while stack:
                neighbours=adjacency[stack.pop()] & unseen
                members.update(neighbours)
                unseen.difference_update(neighbours)
                stack.extend(neighbours)
            expected[frozenset(members)]={line['index'] for line in doc['lines']
                if len(line['stops'])>=2 and line['stops'][0]['id'] in members}
        started=perf_counter()
        result=call('passengerConnectivity')['connectivity']
        elapsed=perf_counter()-started
        actual={frozenset(g['stations']):set(g['lines']) for g in result['groups']}
        assert actual==expected and len(actual)==len(result['groups']) and set(result['unserved'])==unserved
        assert sum(len(g['stations']) for g in result['groups'])+len(result['unserved'])==len(doc['stations'])
        old_reach={r['id'] for r in old['destinations'] if r['seconds'] is not None}|{old['originId']}
        assert len(old_reach)==223 and frozenset(old_reach) in actual
        assert hashes(city)==before and call('document')['state']==opened['state']
        print(f"{len(doc['stations'])} stations, {len(doc['lines'])} lines: {len(actual)} passenger group, {len(unserved)} unserved. Membership and line assignments match the independent traversal. 222 prior individual timed journeys from 花坞路 corroborate all other members. One report including IPC and JSON parsing: {elapsed:.5f}s.")


if __name__=='__main__':
    verify(*map(Path,sys.argv[1:]))
