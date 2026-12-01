"""Exercise ordered section timing edits, both travel directions and history via the core."""
from copy import deepcopy
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from recovery_drafts import hashes, session
from service_periods import period


def make_city(call, city):
    call('newCity', name='线路调时验收')
    for name, x, y in (('山门', 0, 0), ('书院', 10, 0), ('西渡', 20, 0), ('支线站', 10, 10)):
        call('command', command=dict(op='addStation', name=name, x=x, y=y))
    for name, stops in (('山渡线', [0, 1, 2]), ('支线', [1, 3])):
        call('command', command=dict(op='createLine', name=name, stops=stops))
    periods = [period(21600, 32400, 121), period(57600, 72000, 301)]
    call('command', command=dict(op='setServicePeriods', line=0, headway=periods))
    hub = call('document')['document']['stations'][1]['id']
    call('command', command=dict(op='setTransferPair', station=hub, fromLine=0, toLine=1,
                                 forwardSeconds=16.5, reverseSeconds=70))
    call('saveCity', path=city)
    # Older Qt-authored cities can have unequal intervals; original v5 stations can lack creationId.
    p = city/'network.cuc5n'
    network = json.loads(p.read_bytes())
    network['lines'][0]['ops'].update(dwellSec=15, segmentRunSec=[90, 240])
    p.write_text(json.dumps(network, ensure_ascii=False), encoding='utf-8')
    p = city/'stations.cuc5s'
    stations = json.loads(p.read_bytes())
    stations['stations'][0].pop('creationId', None)
    p.write_text(json.dumps(stations, ensure_ascii=False), encoding='utf-8')
    return call('loadCity', path=city)


def check(exe, root):
    city = root/'city'
    with session(exe, root/'drafts') as (_, call):
        opened = make_city(call, city)
        before = opened['document']
        old = before['lines'][0]
        assert old['dwellSec'] == 15 and old['segmentRunSec'] == [90, 240]
        def history(op):
            return call('command', command={'op': op})
        def edit(ok=True, **values):
            source = call('document')['document']['lines'][0]
            return call('command', ok=ok, command={
                'op':'setLineTimes', 'line':0, 'expectedLine':source,
                'dwellSec':7.25, 'segmentRunSec':[0, 174.5], **values})
        def check_route(start, end, ride):
            row = call('route', **{'from':start, 'to':end, 'departSec':28800})['routes'][0]
            assert (row['rideSec'], row['totalSec']) == (ride, ride+60.5), row
        check_route(0, 2, 360)
        check_route(2, 0, 360)
        stored = hashes(city)
        after = edit()
        expected = deepcopy(before)
        expected['lines'][0].update(dwellSec=7.25, segmentRunSec=[0, 174.5])
        assert after['document'] == expected and after['state']['dirty'] and hashes(city) == stored
        for a, b, ride in ((0,1,7.25), (1,0,7.25), (1,2,181.75), (2,1,181.75), (0,2,189), (2,0,189)):
            check_route(a,b,ride)
        assert not call('route', **{'from':0, 'to':2, 'departSec':36000})['routes']
        restored = history('undo')
        assert restored['document'] == before and not restored['state']['dirty'] and restored['state']['canRedo']
        wrong_identity = deepcopy(old['stops'])
        wrong_identity[1]['creationId'] += '-old'
        for invalid in (dict(line=0.5), dict(line=-1), dict(line=10), dict(expectedLine=None),
                        dict(expectedLine={**old, 'stops':old['stops'][::-1]}),
                        dict(expectedLine={**old, 'stops':wrong_identity}),
                        dict(expectedLine={**old, 'name':'旧线'}),
                        dict(expectedLine={**old, 'segmentRunSec':[90,241]}),
                        dict(segmentRunSec=[99]), dict(segmentRunSec=[1,2,3]), dict(segmentRunSec=4),
                        dict(segmentRunSec=[11,-1]), dict(segmentRunSec=[True,0]), dict(dwellSec=None),
                        dict(dwellSec=-0.1), dict(segmentRunSec=['5',7])):
            edit(ok=False, **invalid)
        unchanged = edit(dwellSec=15, segmentRunSec=[90,240])
        assert unchanged['state'] == restored['state'] and unchanged['document'] == before
        assert history('redo')['document'] == expected
        call('saveCity', path=city)
        assert call('loadCity', path=city)['document'] == expected
        # A form left open across reordering still contains the original ordered stop identities.
        call('command', command=dict(op='setLineStops', line=0, stops=[2,1,0]))
        state = call('document')
        edit(ok=False, expectedLine=expected['lines'][0])
        assert call('document')['document'] == state['document'] and call('document')['state'] == state['state']
        assert history('undo')['document'] == expected
        legacy = call('command',command=dict(op='setLineOps',line=0,segmentRunSec=118))
        assert legacy['document']['lines'][0]['segmentRunSec'] == [118,118]
        history('undo')
        precise = 165.01234567891234
        row = edit(segmentRunSec=[precise, 174.5])['document']['lines'][0]
        assert row['segmentRunSec'][0] == precise, (precise, row['segmentRunSec'])
        call('saveCity', path=city)
        assert call('loadCity',path=city)['document']['lines'][0]['segmentRunSec'][0] == precise
        # A line under construction may have no sections yet.
        incomplete = call('command', command=dict(op='addLine', name='在建线'))['document']['lines'][-1]
        for count in (0, 1):
            assert len(incomplete['stops']) == count and incomplete['segmentRunSec'] == []
            values = dict(op='setLineTimes', line=incomplete['index'], expectedLine=incomplete,
                          dwellSec=count, segmentRunSec=[])
            reply = call('command', command=values)
            assert reply['document']['lines'][-1]['dwellSec'] == count
            if count == 0:
                reply = call('command', command=dict(op='appendStop',line=incomplete['index'],station=0))
                incomplete = reply['document']['lines'][-1]
        print('Two unequal sections, zero and fractional dwell/run values, six directional routes, inactive service, transfer and schedule preservation, atomic undo/redo, invalid inputs, stale station order/identity, legacy command and precise disk round-trip passed.')


if __name__ == '__main__':
    with TemporaryDirectory() as tmp:
        check(sys.argv[1], Path(tmp))
