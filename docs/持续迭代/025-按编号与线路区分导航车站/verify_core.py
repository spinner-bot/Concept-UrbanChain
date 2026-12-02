"""Confirm that equal station names still correspond to distinct passenger endpoints after reopening."""
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode=True
from verify_previous import hashes, seed, session


def verify(exe,temp):
    city=temp/'city'
    with session(exe,temp/'draft-a') as (_,call):
        seed(call,city)
    files=hashes(city)
    with session(exe,temp/'draft-b') as (_,call):
        loaded=call('loadCity',path=city)
        stations=loaded['document']['stations']
        same=[s for s in stations if s['name']=='中央']
        assert [s['id'] for s in same]==[f'S{i}' for i in range(1,9)]
        def route(start,end):
            return call('route',**{'from':start,'to':end,'departSec':28800})['routes']
        assert not route(0,9) and route(7,9)
        assert route(7,1)[0]['legs'][0]['line']==2
        assert route(1,7)[0]['legs'][0]['line']==2
        for start, expected in ((0,{'S9'}),(7,{'S2','S10','S11'}),(2,set())):
            source=stations[start]
            result=call('stationReach',originId=source['id'],originCreationId=source.get('creationId',''),
                        departSec=28800)['reach']
            assert {row['id'] for row in result['stations']}==expected,result
        assert hashes(city)==files and loaded['state']==call('document')['state']
        print('Distinct S1/S8 reach, S8↔S2 both named 中央 on 支线, isolated S3, stable station IDs and unchanged city bytes/history passed after independent reopen.')


if __name__=='__main__':
    with TemporaryDirectory() as tmp:
        verify(sys.argv[1],Path(tmp))
