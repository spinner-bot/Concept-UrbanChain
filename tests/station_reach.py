"""Check batched station reach against independently issued navigation requests."""
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from recovery_drafts import session, hashes
from line_times import make_city
from service_periods import period


def query(call, station, depart, **options):
    return call('stationReach',originId=station['id'],originCreationId=station.get('creationId',''),
                departSec=depart,**options)['reach']


def compare(call, doc, origin, depart):
    station=doc['stations'][origin]
    answer=query(call,station,depart)
    expected={}
    for target in doc['stations']:
        if target['id']==station['id']: continue
        routes=call('route',**{'from':origin,'to':target['index'],'departSec':depart})['routes']
        if routes:
            row=routes[0]
            expected[target['id']]=(row['totalSec'],row['transfers'])
    actual={r['id']:(r['seconds'],r['transfers']) for r in answer['stations']}
    assert actual==expected,(station['name'],depart,actual,expected)
    return actual


def change_of_service(call):
    call('newCity',name='换班次验收')
    for i,name in enumerate(('起站','汇合站','换班站','终站')):
        call('command',command=dict(op='addStation',name=name,x=i*10,y=0))
    for i,(stops,run) in enumerate((([0,1],10),([0,1],30),([1,2],10),([2,3],10))):
        call('command',command=dict(op='createLine',name=f'线{i}',stops=stops))
        call('command',command=dict(op='setLineOps',line=i,dwellSec=0,headwaySec=2,segmentRunSec=run))
    doc=call('document')['document']
    for station,a,b in ((1,0,2),(1,1,2),(2,2,3)):
        call('command',command=dict(op='setTransferPair',station=doc['stations'][station]['id'],
                                    fromLine=a,toLine=b,forwardSeconds=0,reverseSeconds=0))
    call('command',command=dict(op='setServicePeriods',line=3,headway=[period(0,28835,1000),period(28835,86400,2)]))
    return call('document')['document']


def check(exe, root):
    with session(exe,root/'drafts') as (_,call):
        city=root/'city'
        make_city(call,city)
        call('command',command=dict(op='addStation',name='未接入',x=30,y=10))
        call('saveCity',path=city)
        opened=call('document')
        doc=opened['document']
        start=doc['stations'][0]
        saved=hashes(city)
        rows=compare(call,doc,0,28800)
        assert rows=={'S2':(165.5,0),'S3':(420.5,0),'S4':(482,1)}
        for i in range(len(doc['stations'])): compare(call,doc,i,28800)
        assert query(call,start,36000)=={'status':'originClosed','stations':[]}
        assert query(call,doc['stations'][-1],28800)=={'status':'originUnserved','stations':[]}
        assert query(call,{**start,'creationId':'different'},28800)=={'status':'stationMissing','stations':[]}
        for t in (-1,0.5,86400,True,'08:00'):
            call('stationReach',ok=False,originId=start['id'],departSec=t)
        assert hashes(city)==saved and call('document')['state']==opened['state']
        edit=call('command',command=dict(op='setLineTimes',line=0,expectedLine=doc['lines'][0],
                                         dwellSec=0,segmentRunSec=[239.5,0.5]))
        boundary=compare(call,edit['document'],0,28800)
        assert boundary['S2']==(300,0) and boundary['S3']==(300.5,0)
        assert call('document')['state']==edit['state'] and hashes(city)==saved
        changed=change_of_service(call)
        assert compare(call,changed,0,28800)['S4']==(53,2)
        for depart in (0,86399):
            cross=compare(call,changed,0,depart)
            assert cross['S2'][0]>1
        assert 86399 + cross['S2'][0] > 86400
        print('All-pairs check, fractional waiting, origin excluded, transfer, out-of-service and isolated stations, stale identity, read-only state exact 300/300.5s, unsaved edits, midnight, and a 53s two-transfer route across a headway change passed.')


if __name__=='__main__':
    with TemporaryDirectory() as tmp:
        check(sys.argv[1],Path(tmp))
