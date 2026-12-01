"""Complete same-name journeys in the extracted Tauri desktop with pointer and keyboard."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode=True
from verify_previous import gui, hashes, seed, session, type_into


def key(name):
    subprocess.run(['xdotool','key',name],check=True)


def options(js, field):
    return js("return Array.from(document.querySelectorAll(arguments[0]+'-results [role=option]'),e=>e.innerText)",field)


def select_id(js, field, identity):
    type_into(js,field,identity.lower())
    gui.wait_for(lambda: options(js,field) and identity+' ·' in options(js,field)[0], 'Exact ID missing: '+identity)
    key('Return')
    gui.wait_for(lambda: not options(js,field), 'Selection stayed open')


def verify(binary,temp,out):
    city=temp/'data/cities/city'
    with session(binary.with_name('uc_sidecar'),temp/'seed') as (_,call):
        seed(call,city)
    original=hashes(city)
    with gui.desktop_session(binary) as js:
        gui.open_city(js)
        state=gui.core(js,type='document')['state']
        type_into(js,'#nav-from','中央')
        gui.wait_for(lambda:len(options(js,'#nav-from'))==9,'Missing full list')
        assert 'S3 · 无线路停靠' in options(js,'#nav-from')[2]
        for _ in range(7): key('Down')
        gui.wait_for(lambda: 'S8 · 环城线 · 支线' in gui.read(js,'#nav-from-results [aria-selected=true]'),'Wrong active station')
        assert js("return getComputedStyle(document.querySelector('.station-results')).backgroundColor==='rgb(13, 21, 36)'")
        gui.capture.screenshot(out/'第八个同名车站.png')
        key('Return')
        assert gui.read(js,'#nav-from-detail')=='S8 · 环城线 · 支线'
        type_into(js,'#nav-to','中央')
        gui.click(js,'#nav-to-results [role=option]:nth-child(2)')
        assert gui.read(js,'#nav-to-detail')=='S2 · 支线'
        assert js("return document.querySelector('#nav-from').value===document.querySelector('#nav-to').value")
        gui.click(js,'.search-button')
        gui.wait_for(lambda: '支线' in gui.read(js,'.route-card'),'Same-name stations should have a route')
        gui.click(js,'.add-trip')
        gui.wait_for(lambda:'(1)' in gui.read(js,'.open-commutes'),'Missing saved trip')
        gui.click(js,'.swap')
        assert gui.read(js,'#nav-from-detail')=='S2 · 支线' and 'S8' in gui.read(js,'#nav-to-detail')
        gui.click(js,'.search-button')
        gui.wait_for(lambda: '支线' in gui.read(js,'.route-card'),'Reverse trip missing')
        gui.click(js,'.query-modes button:last-child')
        select_id(js,'#nav-from','S8')
        gui.wait_for(lambda:'西门' in gui.read(js,'.station-reach'),'Wrong range origin')
        select_id(js,'#nav-from','S1')
        gui.wait_for(lambda:'东门' in gui.read(js,'.station-reach') and '西门' not in gui.read(js,'.station-reach'),'Unexpected destination')
        select_id(js,'#nav-from','S3')
        gui.wait_for(lambda:'起点没有线路停靠' in gui.read(js,'.station-reach'),'Wrong unserved origin')
        gui.click(js,'.locale-toggle')
        gui.click(js,'.theme-toggle')
        window=subprocess.check_output(['xdotool','search','--onlyvisible','--name','^Concept UrbanChain$'],text=True).splitlines()[-1]
        subprocess.run(['xdotool','windowsize',window,'1000','780'],check=True)
        gui.wait_for(lambda:js("return innerWidth<=1000 && document.documentElement.dataset.theme==='light'"),'Window appearance')
        assert gui.read(js,'#nav-from-detail')=='S3 · No lines serve this station'
        type_into(js,'#nav-from','中央')
        gui.wait_for(lambda:len(options(js,'#nav-from'))==9,'List unavailable')
        assert js("""const e=document.querySelector('.station-results');const b=e.getBoundingClientRect();
            return b.left>=0 && b.right<=innerWidth && b.bottom<=innerHeight && e.scrollWidth<=e.clientWidth""")
        assert js("return getComputedStyle(document.querySelector('.station-results')).backgroundColor==='rgb(255, 255, 255)'")
        gui.capture.screenshot(out/'英文窄窗选站.png')
        key('Escape')
        key('Tab')
        gui.wait_for(lambda:'Choose an origin' in gui.read(js,'.station-reach'),'Escape or blur implicitly selected a duplicate')
        now=gui.core(js,type='document')['state']
        assert now==state,(state,now)
        assert hashes(city)==original,(original,hashes(city))
        gui.close(js)
    with gui.desktop_session(binary) as js:
        gui.open_city(js)
        gui.click(js,'.open-commutes')
        gui.wait_for(lambda:bool(gui.read(js,'.trip-delta')),'Persisted commute missing')
        gui.wait_for(lambda:gui.read(js,'.trip-delta') in ('Same duration','耗时相同'),'Commute changed after restart')
        gui.click(js,'.trip-details')
        assert '支线' in gui.read(js,'.expanded')
        gui.click(js,'.close-comparison')
        gui.close(js)
    print('Unpacked host navigated between two stations both named 中央, then swapped them. S8 and S1 yielded different reachable destinations; S3 showed no service. Keyboard selected the eighth duplicate, English light layout fit the 1000px window, and a same-name commute retained its line after relaunch. City files and undo state were unchanged.')


if __name__=='__main__':
    binary,out=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp:
        temp=Path(tmp)
        for keyname in ('DATA','CONFIG','CACHE'):
            p=temp/keyname
            p.mkdir()
            os.environ['XDG_'+keyname+'_HOME']=str(p)
        os.environ['UC_DATA_DIR']=str(temp/'data')
        verify(binary.resolve(),temp,out)
