"""Verify the read-only station-order preview, guarded apply and retained bidirectional times."""
from copy import deepcopy
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from line_times import make_city
from recovery_drafts import hashes, session


def check(exe, root):
    city = root/'city'
    with session(exe, root/'drafts') as (_, call):
        opened = make_city(call, city)
        doc = opened['document']
        stops = doc['stations']
        source = doc['lines'][0]
        disk = hashes(city)

        def args(order, base=source):
            return dict(line=0, expectedLine=base, stops=[stops[i] for i in order])

        def apply(order, base=source, ok=True):
            return call('command', ok=ok, command=dict(op='applyLineStops', **args(order, base)))

        def preview(order, base=source):
            rows = call('previewLineStops', **args(order, base))['sections']
            return [(r['seconds'], r['retained'], r['connected']) for r in rows]

        def command(op, **fields):
            return call('command', command=dict(op=op, **fields))

        def ride(a, b):
            return call('route', **{'from':a, 'to':b, 'departSec':28800})['routes'][0]['rideSec']

        assert preview([2,1,0]) == [(240,True,True),(90,True,True)]
        assert preview([0,2]) == [(120,False,False)]
        assert preview([0,1,3]) == [(90,True,True),(120,False,True)]
        for order in ([0,2], [], [0], [0,1,0]):
            apply(order, ok=False)
        incorrect = args([0,1,3])
        incorrect['stops'][-1] = {**stops[3], 'creationId':'replaced'}
        for fields in (incorrect, {**args([0,1]), 'line':0.5},
                       {**args([0,1]), 'expectedLine':{**source, 'name':'old'}}):
            call('previewLineStops', ok=False, **fields)
            call('command', ok=False, command=dict(op='applyLineStops', **fields))
        assert call('document')['state'] == opened['state'] and hashes(city) == disk

        reverse = apply([2,1,0])
        expected = deepcopy(doc)
        expected['lines'][0].update(stops=source['stops'][::-1], segmentRunSec=[240,90])
        assert reverse['document'] == expected and reverse['state']['dirty']
        assert (ride(0,2), ride(2,0)) == (360,360)
        assert (ride(2,1), ride(1,0)) == (255,105)
        apply([0,1,3], ok=False)
        assert call('document')['document'] == expected
        undo = command('undo')
        assert undo['document'] == doc and undo['state']['canRedo'] and not undo['state']['dirty']
        for op, fields in (('applyLineStops', args([0,1,2])), ('setLineStops', {'line':0,'stops':[0,1,2]})):
            same = command(op, **fields)
            assert same['state'] == undo['state'] and same['document'] == doc
        assert command('redo')['document'] == expected
        assert command('undo')['document'] == doc
        legacy = command('setLineStops', line=0, stops=[2,1,0])
        assert legacy['document'] == expected
        command('undo')
        command('addEdge', **{'from':3,'to':2})
        assert preview([0,1,3,2]) == [(90,True,True),(120,False,True),(120,False,True)]
        inserted = apply([0,1,3,2])['document']
        assert inserted['lines'][0]['segmentRunSec'] == [90,120,120]
        assert inserted['lines'][0]['headway'] == source['headway'] and inserted['transfers'] == doc['transfers']
        assert hashes(city) == disk
        call('saveCity', path=city)
        assert call('loadCity', path=city)['document'] == inserted
        command('addEdge', **{'from':0,'to':2})
        bypass = apply([0,2], inserted['lines'][0])['document']
        assert bypass['transfers'] == doc['transfers'] and bypass['lines'][0]['segmentRunSec'] == [120]
        assert command('undo')['document'] == inserted
        # Original 120-second sections and newly defaulted sections need distinct preview labels.
        branch = inserted['lines'][1]
        reply = call('previewLineStops', line=1, expectedLine=branch, stops=[stops[3],stops[1],stops[2]])
        assert [(row['seconds'],row['retained']) for row in reply['sections']] == [(120,True),(120,False)]
        print('Confirmed both original times on reversal, four directional journey checks, old and guarded no-ops preserving redo, stale identity/source and disconnected rejections, previews without edits, local insertion, bypass, preserved transfers and disk reopen.')


if __name__ == '__main__':
    with TemporaryDirectory() as tmp:
        check(sys.argv[1], Path(tmp))
