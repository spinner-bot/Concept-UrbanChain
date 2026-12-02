"""Record how the 5.19.0 desktop selects stations sharing the same public name."""
import importlib.util
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode=True
root=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(root/'tests'))
from recovery_drafts import session, hashes
spec=importlib.util.spec_from_file_location('gui',Path(__file__).resolve().parent.parent/'022-线路区间运行与停站时间编辑/verify_desktop.py')
gui=importlib.util.module_from_spec(spec)
spec.loader.exec_module(gui)


def seed(call, city):
    call('newCity',name='同名车站验收')
    for i,name in enumerate(['中央']*8+['东门','西门','中央公园']):
        call('command',command=dict(op='addStation',name=name,x=(i%4)*15,y=(i//4)*15))
    for name,stops in [('河岸线',[8,0]),('环城线',[9,7,10]),('支线',[7,1])]:
        call('command',command=dict(op='createLine',name=name,stops=stops))
    return call('saveCity',path=city)


def type_into(js, selector, query):
    js("""const e=document.querySelector(arguments[0]);e.focus();e.value=arguments[1];
        e.dispatchEvent(new Event('input',{bubbles:true}))""",selector,query)


def verify(binary, temp, out):
    city=temp/'data/cities/city'
    with session(binary.with_name('uc_sidecar'),temp/'seed') as (_,call):
        seed(call,city)
        search=lambda i: len(call('route',**{'from':i,'to':9,'departSec':28800})['routes'])
        assert search(0)==0 and search(7)>0
    before=hashes(city)
    with gui.desktop_session(binary) as js:
        gui.open_city(js)
        type_into(js,'#nav-from','中央')
        options="return Array.from(document.querySelectorAll('#nav-from-results [role=option]'),e=>e.textContent.trim())"
        gui.wait_for(lambda:len(js(options))==6,'Six original suggestions expected')
        assert js(options)==['中央']*6
        gui.capture.screenshot(out/'旧版六个同名候选.png')
        type_into(js,'#nav-from','S8')
        gui.wait_for(lambda:'没有匹配' in gui.read(js,'.station-results'),'ID should have no match')
        assert not js(options)
        assert hashes(city)==before and not gui.core(js,type='document')['state']['dirty']
        gui.close(js)
    print('5.19.0 packaged desktop: eight stations named 中央; only six identically labelled suggestions displayed, with no route or ID cues. Searching S8 returned no match. Starting at S8 versus S1 changed whether 西门 could be reached. Source bytes and undo state preserved.')


if __name__=='__main__':
    binary,out=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp:
        temp=Path(tmp)
        for key in ('DATA','CONFIG','CACHE'):
            path=temp/key
            path.mkdir()
            os.environ['XDG_'+key+'_HOME']=str(path)
        os.environ['UC_DATA_DIR']=str(temp/'data')
        verify(binary.resolve(),temp,out)
