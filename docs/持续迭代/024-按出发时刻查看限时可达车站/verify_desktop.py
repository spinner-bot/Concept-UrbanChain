"""Exercise time-limited station reach in the extracted, offline Tauri desktop."""
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode=True
root=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(root/'tests'))
from line_times import make_city
from recovery_drafts import session, hashes
spec=importlib.util.spec_from_file_location('gui',Path(__file__).resolve().parent.parent/'022-线路区间运行与停站时间编辑/verify_desktop.py')
gui=importlib.util.module_from_spec(spec)
spec.loader.exec_module(gui)


def value(js,selector,text):
    js("""const e=document.querySelector(arguments[0]);e.value=arguments[1];
        e.dispatchEvent(new Event('input',{bubbles:true}));e.dispatchEvent(new Event('change',{bubbles:true}))""",selector,text)


def rows(js, expected):
    gui.wait_for(lambda: js("return Array.from(document.querySelectorAll('.station-reach li b'),e=>e.textContent)") == expected, 'Expecting stations '+str(expected))


def verify(binary, temp, output):
    city=temp/'data/cities/city'
    with session(binary.with_name('uc_sidecar'),temp/'seed') as (_,call):
        make_city(call,city)
        call('command',command=dict(op='addStation',name='待接入站',x=30,y=10))
        call('saveCity',path=city)
    initial=hashes(city)
    limit='.reach-limit input'
    time='input[type=time]'
    range_button='.query-modes button:last-child'
    with gui.desktop_session(binary) as js:
        gui.open_city(js)
        state=gui.core(js,type='document')['state']
        gui.click(js,range_button)
        gui.wait_for(lambda:'选择起点' in gui.read(js,'.station-reach'),'Missing instructions')
        gui.select(js,'#nav-from','山门')
        value(js,limit,'5')
        rows(js,['书院'])
        value(js,limit,'7')
        rows(js,['书院'])
        value(js,limit,'10')
        rows(js,['书院','西渡','支线站'])
        assert '7 分 0.5 秒' in gui.read(js,'.station-reach') and '换乘 1 次' in gui.read(js,'.station-reach')
        gui.capture.screenshot(output/'中文版十分钟可达范围.png')
        gui.click(js,'.station-reach li:nth-child(2) button')
        gui.wait_for(lambda:gui.read(js,'.route-top strong')=='7 分钟','Destination search failed')
        assert js("return document.activeElement?.matches('.route-card') && document.querySelector('#nav-to').value==='西渡'")
        assert '08:07' in gui.read(js,'.route-time')
        value(js,time,'10:00')
        gui.click(js,'.search-button')
        gui.wait_for(lambda:'16:00' in gui.read(js,'.route-diagnosis'),'Next departure missing')
        gui.click(js,'.route-diagnosis button')
        gui.wait_for(lambda:'16:00' in gui.read(js,'.route-time'),'Retry did not use next opening')
        gui.click(js,range_button)
        assert js("return document.querySelector('.reach-limit input').value==='10'")
        value(js,time,'10:00')
        gui.wait_for(lambda:'没有线路在起点运营' in gui.read(js,'.station-reach'),'Missing closed period')
        gui.select(js,'#nav-from','待接入站')
        gui.wait_for(lambda:'没有线路停靠' in gui.read(js,'.station-reach'),'Missing isolated origin')
        gui.select(js,'#nav-from','山门')
        value(js,time,'08:00:05')
        rows(js,['书院','西渡','支线站'])
        assert gui.core(js,type='document')['state']==state and hashes(city)==initial
        value(js,limit,'5')
        gui.mode(js,'规划')
        gui.line(js)
        gui.form(js)
        for i,seconds in enumerate(('0','239.5','0.5')):
            gui.fill(js,i,seconds)
        gui.click(js,'.time-actions .apply')
        gui.focused_button(js)
        edited=gui.core(js,type='document')['state']
        assert edited['dirty']
        gui.mode(js,'预览')
        rows(js,['书院'])
        assert '5 分钟' in gui.read(js,'.journey-time')
        assert js("return document.querySelector('input[type=time]').value==='08:00:05'")
        value(js,limit,'5.01')
        rows(js,['书院','西渡'])
        assert '5 分 0.5 秒' in gui.read(js,'.station-reach li:nth-child(2)')
        gui.click(js,'.locale-toggle')
        gui.click(js,'.theme-toggle')
        window=subprocess.check_output(['xdotool','search','--onlyvisible','--name','^Concept UrbanChain$'],text=True).splitlines()[-1]
        subprocess.run(['xdotool','windowsize',window,'1000','780'],check=True)
        gui.wait_for(lambda:js("return innerWidth<=1000 && document.documentElement.dataset.theme==='light'"),'English light layout')
        assert gui.read(js,'.station-reach h3')=='2 stations within 5.01 min'
        assert js("""return Array.from(document.querySelectorAll('.station-reach button,.reach-limit input,.query-modes button')).every(e=>{
          const r=e.getBoundingClientRect();return r.left>=0 && r.right<=innerWidth && r.bottom<=innerHeight})""")
        gui.capture.screenshot(output/'英文窄窗精确边界.png')
        value(js,limit,'5')
        rows(js,['书院'])
        assert gui.read(js,'.station-reach h3')=='1 station within 5 min'
        assert gui.core(js,type='document')['state']==edited and hashes(city)==initial
        gui.click(js,'button[title*="Ctrl+Z"]')
        rows(js,['书院'])
        gui.wait_for(lambda:'2 min' in gui.read(js,'.journey-time'),'Undo did not recalculate existing reach result')
        assert not gui.core(js,type='document')['state']['dirty'] and hashes(city)==initial
        gui.close(js)
    print('Extracted desktop: verified partial-minute cutoff, route drilldown and keyboard focus, source and time changes, closed/isolated origins, exact inclusion at 300 seconds and exclusion at 300.5 seconds after a planning edit. The preview retained the second-specific departure; undo refreshed it. Chinese dark and English light at 1000px captured. City bytes and read-only history checked.')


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
