"""Check passenger topology separately from track edges, operating periods and editing history."""
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from recovery_drafts import hashes, session
from service_periods import period


def check(exe, temp):
    city = temp/'city'
    with session(exe, temp/'draft') as (_, call):
        def edit(op, **fields):
            return call('command', command={'op': op, **fields})
        def report():
            data = call('passengerConnectivity')
            assert not {'state', 'scene', 'document'} & data.keys()
            result = data['connectivity']
            return sorted((row['stations'],row['lines']) for row in result['groups']), result['unserved']

        call('newCity', name='客运检查')
        assert report() == ([], [])
        for i in range(7):
            edit('addStation', name='中央' if i in (1,3) else f'站{i}', x=10*i, y=0)
        ids = [s['id'] for s in call('document')['document']['stations']]
        assert report() == ([], ids)
        for name, stops in [('干线',[0,1]),('换乘线',[1,2]),('独立线',[3,4])]:
            edit('createLine', name=name, stops=stops)
        edit('addEdge', **{'from':0,'to':4})
        edit('setServicePeriods', line=0, headway=[period(28800,32400,120)])
        base = call('saveCity', path=city)
        before = hashes(city)
        original = ([(ids[:3],[0,1]),(ids[3:5],[2])], ids[5:])
        assert report() == original
        for a in range(len(ids)):
            for b in range(len(ids)):
                if a==b: continue
                same = any(ids[a] in members and ids[b] in members for members, _ in original[0])
                route = call('route', **{'from':a,'to':b,'departSec':28800})
                assert bool(route['routes']) == same
        closed = call('route', **{'from':0,'to':2,'departSec':36000})
        assert not closed['routes'] and closed['diagnosis']['code']=='originClosed'
        assert report()==original and call('document')['state']==base['state']
        edited = edit('createLine', name='接驳', stops=[0,4,5])
        merged = ([(ids[:6],[0,1,2,3])], ids[6:])
        assert report()==merged and edited['state']==call('document')['state']
        edit('undo')
        assert report()==original
        edit('redo')
        assert report()==merged
        edit('removeLine', line=1)
        edit('removeLine', line=0)
        edit('removeStation', index=1)
        rows, unserved = report()
        members = [s for stations,_ in rows for s in stations]+unserved
        assert sorted(members)==sorted(ids[:1]+ids[2:])
        assert rows==[([ids[0],*ids[3:6]],[0,1])] and unserved==[ids[2],ids[6]]
        for _ in range(3): edit('undo')
        assert report()==merged
        for line in reversed(range(4)):
            edit('removeLine', line=line)
        assert report()==([],ids) and hashes(city)==before
        call('loadCity', path=city)
        assert report()==original
    print('Empty and entirely unserved cities, seven-station partition, 42 directed journeys, closed service, physical-only edge, interchange, joining two groups, adding coverage, undo/redo, renumbered/deleted station, all services removed, independent disk state and reopen passed.')


if __name__=='__main__':
    with TemporaryDirectory() as tmp:
        check(sys.argv[1],Path(tmp))
