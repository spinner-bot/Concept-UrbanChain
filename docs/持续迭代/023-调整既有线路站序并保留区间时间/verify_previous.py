"""Reproduce the published inspector and the running-time effect of reversing an existing line."""
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[3]
siblings = Path(__file__).resolve().parent.parent
sys.path.insert(0,str(root/'tests'))
sys.path.insert(0,str(siblings/'022-线路区间运行与停站时间编辑'))
from line_times import make_city
from recovery_drafts import hashes, session
from verify_desktop import capture, close, desktop_session, line, read


def check(binary, output, temp):
    for key in ('DATA','CONFIG','CACHE'):
        folder=temp/key
        folder.mkdir()
        os.environ['XDG_'+key+'_HOME']=str(folder)
    os.environ['UC_DATA_DIR']=str(temp/'data')
    city=temp/'data/cities/city'
    with session(binary.with_name('uc_sidecar'),temp/'drafts') as (_,call):
        original=make_city(call,city)
        def ride(start,end):
            return call('route',**{'from':start,'to':end,'departSec':28800})['routes'][0]['rideSec']
        def set_stops(indices):
            return call('command',command=dict(op='setLineStops',line=0,stops=indices))
        initial=original['document']['lines'][0]
        assert initial['segmentRunSec']==[90,240] and ride(0,2)==ride(2,0)==360
        stored=hashes(city)
        reversed_line=set_stops([2,1,0])['document']['lines'][0]
        assert [s['name'] for s in reversed_line['stops']]==['西渡','书院','山门']
        assert reversed_line['segmentRunSec']==[120,120] and ride(0,2)==ride(2,0)==270
        assert call('command',command=dict(op='undo'))['document']==original['document']
        same=set_stops([0,1,2])
        assert same['state']['dirty'] and same['document']['lines'][0]['segmentRunSec']==[120,120]
        assert hashes(city)==stored
        print('Published 5.17.0: [90, 240] s became [120, 120] s after reversal, changing both directions from 360 to 270 s aboard. Resubmitting the original station order also reset both times and dirtied the document. Source city hashes stayed unchanged.',flush=True)

    with desktop_session(binary) as js:
        js("location.hash='/studio?city=city&mode=plan'")
        line(js)
        names=js("return Array.from(document.querySelectorAll('.stop-list span'),e=>e.textContent.trim())")
        assert names==['1. 山门','2. 书院','3. 西渡'], names
        labels=js("return Array.from(document.querySelector('.stop-list').closest('.detail-card').querySelectorAll('button'),e=>e.textContent.trim())")
        assert '编辑运行时间' in labels and '编辑时段' in labels
        assert not any('站序' in label or '线路站点' in label for label in labels)
        js("document.querySelector('.stop-list').scrollIntoView({block:'center'})")
        capture.screenshot(output/'旧版线路站序.png')
        print('Existing line in the real desktop:',names,'Available controls:',labels,flush=True)
        close(js)


if __name__=='__main__':
    binary,output=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp:
        check(binary.resolve(),output,Path(tmp))
