"""Operate the packaged planning inspector and compare saved stops and passenger journeys."""
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[3]
siblings = Path(__file__).resolve().parent.parent
sys.path.insert(0,str(root/'tests'))
from line_times import make_city
from recovery_drafts import session, hashes
spec = importlib.util.spec_from_file_location('times_desktop',siblings/'022-线路区间运行与停站时间编辑/verify_desktop.py')
gui = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gui)
click, read, wait_for, core = gui.click, gui.read, gui.wait_for, gui.core


def button(js, label):
    expr = "Array.from(document.querySelectorAll('.order-dialog[open] button')).find(e=>e.textContent.trim()===arguments[0])"
    wait_for(lambda: js('const e='+expr+';return !!e && !e.disabled',label), 'Button unavailable: '+label)
    js(expr+'.click()',label)


def choose(js, selector, station):
    js("""const el=document.querySelector(arguments[0]);el.value=arguments[1];
          el.dispatchEvent(new Event('change',{bubbles:true}))""",selector,station)


def form(js):
    click(js,'.edit-stops')
    wait_for(lambda: js("return document.activeElement?.id==='ordered-stations'"),'Stop order did not focus')


def rows(js):
    return js("return Array.from(document.querySelectorAll('.order-dialog .review li strong'),e=>e.textContent)")


def wait_rows(js, expected):
    wait_for(lambda: rows(js)==expected,'Unexpected section preview: '+str(expected))


def inspect(js):
    return core(js,type='document')['document']['lines'][0]


def closed(js):
    wait_for(lambda: js("return !document.querySelector('.order-dialog[open]') && document.activeElement?.matches('.edit-stops')"), 'Editor did not return focus')


def travel(js,a,b):
    return core(js,type='route',**{'from':a,'to':b,'departSec':28800})['routes'][0]['rideSec']


def verify(binary, temp, output):
    city = temp/'data/cities/city'
    with session(binary.with_name('uc_sidecar'),temp/'seed-drafts') as (_,call):
        original = make_city(call,city)['document']
        call('command',command=dict(op='addEdge',**{'from':2,'to':3}))
        call('saveCity',path=city)
    untouched = hashes(city)
    with gui.desktop_session(binary) as js:
        gui.open_city(js)
        gui.select(js,'#nav-from','山门')
        gui.select(js,'#nav-to','西渡')
        click(js,'.add-trip')
        wait_for(lambda: '(1)' in read(js,'.open-commutes'),'Missing initial commute')
        gui.mode(js,'规划')
        gui.line(js)
        form(js)
        wait_rows(js,['保留 90 秒','保留 240 秒'])
        assert js("return document.querySelector('.order-dialog .apply').disabled")
        button(js,'上移')
        wait_rows(js,['两站无连边','保留 240 秒'])
        assert js("return document.querySelector('.order-dialog .apply').disabled")
        gui.capture.screenshot(output/'改线缺失区间.png')
        button(js,'下移')
        button(js,'移出线路')
        button(js,'移出线路')
        wait_for(lambda: '两个不同车站' in read(js,'.order-dialog .review'),'Missing minimum stop warning')
        subprocess.run(['xdotool','key','Escape'],check=True)
        closed(js)
        assert hashes(city)==untouched and not core(js,type='document')['state']['dirty']
        form(js)
        button(js,'反转站序')
        wait_rows(js,['保留 240 秒','保留 90 秒'])
        button(js,'应用站序')
        closed(js)
        assert inspect(js)['segmentRunSec']==[240,90] and travel(js,0,2)==travel(js,2,0)==360
        assert hashes(city)==untouched
        click(js,'button[title*="Ctrl+Z"]')
        wait_for(lambda: read(js,'.stop-list').startswith('1. 山门'),'Undo lost line selection')
        assert inspect(js)==original['lines'][0] and not core(js,type='document')['state']['dirty']
        click(js,'button[title*="Ctrl+Shift+Z"]')
        wait_for(lambda: read(js,'.stop-list').startswith('1. 西渡'),'Redo lost line selection')
        gui.mode(js,'预览')
        click(js,'.search-button')
        wait_for(lambda: read(js,'.route-top strong')=='7 分钟','Wrong forward route')
        click(js,'.swap')
        click(js,'.search-button')
        wait_for(lambda: read(js,'.route-top strong')=='7 分钟','Wrong reverse route')
        click(js,'.open-commutes')
        wait_for(lambda: read(js,'.trip-delta')=='耗时相同','Reversal changed the pinned journey')
        click(js,'.close-comparison')
        click(js,'.save-button')
        wait_for(lambda: not core(js,type='document')['state']['dirty'],'Reverse order not saved')
        gui.close(js)
    with gui.desktop_session(binary) as js:
        gui.open_city(js)
        gui.mode(js,'规划')
        gui.line(js)
        assert inspect(js)['segmentRunSec']==[240,90]
        click(js,'.locale-toggle')
        click(js,'.theme-toggle')
        wait_for(lambda: js("return document.documentElement.dataset.theme==='light'"),'Light theme not applied')
        window=subprocess.check_output(['xdotool','search','--onlyvisible','--name','^Concept UrbanChain$'],text=True).splitlines()[-1]
        subprocess.run(['xdotool','windowsize',window,'1000','780'],check=True)
        wait_for(lambda: js('return innerWidth<=1000'),'Window did not resize')
        form(js)
        choose(js,'#ordered-stations','S3')
        choose(js,'#insert-station','S4')
        button(js,'Insert')
        wait_rows(js,['New · 120 s','New · 120 s','Keep 90 s'])
        assert js("""return Array.from(document.querySelectorAll('.order-dialog button,.order-dialog select')).every(e=>{
             const r=e.getBoundingClientRect();return r.left>=0 && r.right<=innerWidth && r.bottom<=innerHeight})""")
        gui.capture.screenshot(output/'英文局部插站预览.png')
        button(js,'Apply stop order')
        closed(js)
        changed=inspect(js)
        assert [s['id'] for s in changed['stops']]==['S3','S4','S2','S1']
        assert changed['segmentRunSec']==[120,120,90] and travel(js,2,0)==travel(js,0,2)==375
        click(js,'.save-button')
        wait_for(lambda: not core(js,type='document')['state']['dirty'],'Insertion not saved')
        form(js)
        button(js,'Reverse order')
        wait_rows(js,['Keep 90 s','Keep 120 s','Keep 120 s'])
        # A queued timing edit reached the same live core after the preview was calculated.
        reply=core(js,type='command',command=dict(op='setLineTimes',line=0,expectedLine=changed,
                     dwellSec=15,segmentRunSec=[125,120,90]))
        assert reply['ok']
        button(js,'Apply stop order')
        wait_for(lambda: 'Reload' in read(js,'.order-dialog [role=alert]'),'Stale preview committed')
        button(js,'Reload line')
        closed(js)
        assert inspect(js)['segmentRunSec']==[125,120,90] and inspect(js)['stops']==changed['stops']
        form(js)
        wait_rows(js,['Keep 125 s','Keep 120 s','Keep 90 s'])
        button(js,'Cancel')
        closed(js)
        click(js,'button[title*="Ctrl+Z"]')
        wait_for(lambda: not core(js,type='document')['state']['dirty'],'Rejected edit created history')
        gui.close(js)
    with session(binary.with_name('uc_sidecar'),temp/'independent') as (_,call):
        reopened = call('loadCity',path=city)['document']
        assert reopened['lines'][0]==changed and reopened['transfers']==original['transfers']
    print('Two unpacked desktop launches and an independent disk reopen: disconnected move, minimum stops, cancel/focus, reverse/undo/redo, unchanged pinned commute and both navigation directions, English local insertion, retained and default times, and rejection/reload of an obsolete preview all passed.',flush=True)


if __name__=='__main__':
    binary,output=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp:
        temp=Path(tmp)
        for key in ('DATA','CONFIG','CACHE'):
            path=temp/key
            path.mkdir()
            os.environ['XDG_'+key+'_HOME']=str(path)
        os.environ['UC_DATA_DIR']=str(temp/'data')
        verify(binary.resolve(),temp,output)
