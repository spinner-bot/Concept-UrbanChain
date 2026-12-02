"""Record published pairwise journeys and observe the origin-only 5.18.0 navigation panel."""
import importlib.util
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
root=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(root/'tests'))
from line_times import make_city
from recovery_drafts import session, hashes
spec=importlib.util.spec_from_file_location('desktop_controls',Path(__file__).resolve().parent.parent/'022-线路区间运行与停站时间编辑/verify_desktop.py')
gui=importlib.util.module_from_spec(spec)
spec.loader.exec_module(gui)


def verify(binary,temp,out):
    city=temp/'data/cities/city'
    with session(binary.with_name('uc_sidecar'),temp/'seed') as (_,call):
        make_city(call,city)
        call('command',command=dict(op='addStation',name='待接入站',x=30,y=10))
        call('saveCity',path=city)
        stations=call('document')['document']['stations']
        def durations(depart):
            values={}
            for station in stations[1:]:
                routes=call('route',**{'from':0,'to':station['index'],'departSec':depart})['routes']
                values[station['name']]=min((r['totalSec'] for r in routes),default=None)
            return values
        morning=durations(28800)
        closed=durations(36000)
        print('Published per-destination totals from 山门 at 08:00, seconds:',morning,flush=True)
        print('At 10:00, after the morning service period:',closed,flush=True)
        assert morning['书院']==165.5 and morning['西渡']==420.5 and morning['支线站']>420.5
        assert morning['待接入站'] is None and all(v is None for v in closed.values())
        assert [key for key,value in morning.items() if value is not None and value<=300]==['书院']
        assert len([v for v in morning.values() if v is not None and v<=600])==3
    prior=hashes(city)
    with gui.desktop_session(binary) as js:
        gui.open_city(js)
        gui.select(js,'#nav-from','山门')
        gui.wait_for(lambda: js("return document.querySelector('.search-button')?.disabled===true"),'Expected missing destination')
        labels=js("return Array.from(document.querySelectorAll('.studio-inspector button'),e=>e.getAttribute('aria-label') || e.title || e.textContent.trim())")
        assert not any('可达范围' in label or '限时可达' in label for label in labels)
        gui.capture.screenshot(out/'旧版只有起点的导航.png')
        gui.select(js,'#nav-to','书院')
        gui.click(js,'.search-button')
        gui.wait_for(lambda: gui.read(js,'.route-top strong')=='3 分钟','Pairwise desktop journey missing')
        assert hashes(city)==prior and not gui.core(js,type='document')['state']['dirty']
        print('In the released desktop, with only an origin the pairwise search was disabled. Selecting 书院 enabled a journey shown as three minutes. Origin-only controls were:',labels,flush=True)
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
