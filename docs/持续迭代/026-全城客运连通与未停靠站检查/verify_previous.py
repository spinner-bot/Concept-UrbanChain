"""Observe the 5.20.0 planning inspector and derive the expected service groups from independent journeys."""
import importlib.util
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode=True
prior=Path(__file__).resolve().parent.parent/'025-按编号与线路区分导航车站/verify_previous.py'
spec=importlib.util.spec_from_file_location('station_fixture',prior)
fixture=importlib.util.module_from_spec(spec)
spec.loader.exec_module(fixture)
gui,seed,hashes,session=fixture.gui,fixture.seed,fixture.hashes,fixture.session


def verify(binary,temp,out):
    city=temp/'data/cities/city'
    with session(binary.with_name('uc_sidecar'),temp/'seed') as (_,call):
        seed(call,city)
        call('command',command=dict(op='addEdge',**{'from':0,'to':7}))
        doc=call('saveCity',path=city)['document']
        total=len(doc['stations'])
        groups=set()
        unserved=[]
        pairs=0
        for a in range(total):
            reachable=[doc['stations'][a]['id']]
            for b in range(total):
                if a==b: continue
                pairs+=1
                if call('route',**{'from':a,'to':b,'departSec':28800})['routes']:
                    reachable.append(doc['stations'][b]['id'])
            if len(reachable)==1: unserved.append(reachable[0])
            else: groups.add(tuple(sorted(reachable)))
        assert groups=={tuple(sorted(['S1','S9'])),tuple(sorted(['S2','S8','S10','S11']))}
        assert unserved==['S3','S4','S5','S6','S7']
        saved=json.loads((city/'stations.cuc5s').read_bytes())['supplementalEdges']
        print(f'{pairs} directed 08:00 journeys, {len(groups)} passenger groups, {len(unserved)} unserved stations.',sorted(groups),unserved,'Supplemental physical links:',saved,flush=True)
        assert call('route',**{'from':0,'to':7,'departSec':28800})['diagnosis']['code']=='disconnected'
    before=hashes(city)
    with gui.desktop_session(binary) as js:
        gui.open_city(js)
        gui.mode(js,'规划')
        gui.wait_for(lambda:'自动规划' in gui.read(js,'.inspector-panel'),'Planning inspector missing')
        buttons=js("return Array.from(document.querySelectorAll('.inspector-panel .panel-head button'),e=>e.textContent.trim())")
        assert buttons==['自动规划'],buttons
        gui.capture.screenshot(out/'旧版规划面板.png')
        assert hashes(city)==before and not gui.core(js,type='document')['state']['dirty']
        print('Packaged 5.20.0 planning inspector offered',buttons,'in its header and no citywide passenger connectivity report.',flush=True)
        gui.close(js)


if __name__=='__main__':
    binary,out=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp:
        temp=Path(tmp)
        for key in ('DATA','CONFIG','CACHE'):
            p=temp/key
            p.mkdir()
            os.environ['XDG_'+key+'_HOME']=str(p)
        os.environ['UC_DATA_DIR']=str(temp/'data')
        verify(binary.resolve(),temp,out)
