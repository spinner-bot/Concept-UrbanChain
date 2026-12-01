"""Drive a packaged Tauri workbench through review, planning, undo, routing and restart."""
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[3]
siblings = Path(__file__).resolve().parent.parent
sys.path.insert(0,str(root/'tests'))
sys.path.insert(0,str(siblings/'016-通勤行程基准与运营对照'))
from line_times import make_city
from recovery_drafts import hashes, session
from verify_native import open_city, select, read, close, desktop_session, wait_for
spec = importlib.util.spec_from_file_location('capture', siblings/'015-异常退出后的草稿恢复/verify_native.py')
capture = importlib.util.module_from_spec(spec)
spec.loader.exec_module(capture)


def click(js, selector):
    wait_for(lambda: js("const e=document.querySelector(arguments[0]);return !!e && !e.disabled",selector),
             'Unavailable '+selector)
    js("const e=document.querySelector(arguments[0]);e.scrollIntoView({block:'nearest'});e.click()",selector)


def mode(js, label):
    js("Array.from(document.querySelectorAll('.mode-tab')).find(e=>e.textContent.includes(arguments[0])).click()",label)


def line(js, name='山渡线'):
    match = "Array.from(document.querySelectorAll('.item-row')).find(e=>e.querySelector('.item-name')?.textContent===arguments[0])"
    wait_for(lambda: js('return !!('+match+')',name), 'No line '+name)
    js(match+'.click()',name)
    wait_for(lambda: js("return !!document.querySelector('.line-times')"),'No time inspector')


def form(js):
    click(js,'.time-heading button')
    wait_for(lambda: js("return document.activeElement === document.querySelector('.time-row input')"),'No input focus')
    return js("return Array.from(document.querySelectorAll('.time-row input'),e=>e.value)")


def fill(js,index,value):
    js("""const e=document.querySelectorAll('.time-row input')[arguments[0]];
          e.value=arguments[1]; e.dispatchEvent(new Event('input',{bubbles:true}))""",index,value)


def focused_button(js):
    wait_for(lambda: js("return document.activeElement?.matches('.time-heading button')"),'Return focus missing')


def core(js, **request):
    return js("return window.__TAURI_INTERNALS__.invoke('uc_request',{payload:arguments[0]}).then(JSON.parse)",json.dumps(request))


def verify(binary, temp, output):
    city = temp/'data/cities/city'
    with session(binary.with_name('uc_sidecar'),temp/'seed-drafts') as (_,call):
        base = make_city(call,city)['document']
    before = hashes(city)
    with desktop_session(binary) as js:
        open_city(js)
        select(js,'#nav-from','山门')
        select(js,'#nav-to','西渡')
        click(js,'.search-button')
        wait_for(lambda: read(js,'.route-top strong')=='7 分钟','Original route not seven minutes')
        click(js,'.add-trip')
        wait_for(lambda: '(1)' in read(js,'.open-commutes'),'No pinned journey')
        mode(js,'规划')
        line(js)
        assert form(js)==['15','90','240']
        labels = js("return Array.from(document.querySelectorAll('.time-row span'),e=>e.textContent)")
        assert labels == ['每站停站（秒）','山门 ↔ 书院','书院 ↔ 西渡'], labels
        assert js("return document.querySelector('.time-actions .apply').disabled")
        for index,value in ((0,'-1'),(0,''),(2,'-3')):
            fill(js,index,value)
            assert js("return document.querySelector('.time-actions .apply').disabled")
            assert read(js,'.line-times [role=alert]')
            fill(js,index,('15','90','240')[index])
        fill(js,1,'45.25')
        subprocess.run(['xdotool','key','Escape'],check=True)
        focused_button(js)
        assert hashes(city)==before and not core(js,type='document')['state']['dirty']
        assert form(js)==['15','90','240']
        for i,value in enumerate(('7.25','0','174.5')):
            fill(js,i,value)
        js("document.querySelector('.time-actions').scrollIntoView({block:'nearest'})")
        capture.screenshot(output/'规划区间调时.png')
        click(js,'.time-actions .apply')
        focused_button(js)
        changed = core(js,type='document')
        expected = json.loads(json.dumps(base))
        expected['lines'][0].update(dwellSec=7.25,segmentRunSec=[0,174.5])
        assert changed['document']==expected and changed['state']['dirty'] and hashes(city)==before
        click(js,'button[title*="Ctrl+Z"]')
        wait_for(lambda: read(js,'.time-heading').startswith('停站 15 秒'),'Undo lost selection or times')
        assert core(js,type='document')['document']==base
        click(js,'button[title*="Ctrl+Shift+Z"]')
        wait_for(lambda: read(js,'.time-heading').startswith('停站 7.25 秒'),'Redo lost selection or times')
        assert core(js,type='document')['document']==expected
        mode(js,'预览')
        click(js,'.search-button')
        wait_for(lambda: read(js,'.route-top strong')=='4 分钟','Revised forward route missing')
        click(js,'.swap')
        click(js,'.search-button')
        wait_for(lambda: read(js,'.route-top strong')=='4 分钟','Revised reverse route missing')
        click(js,'.open-commutes')
        wait_for(lambda: '缩短' in read(js,'.trip-delta'),'Commute did not improve')
        delta=read(js,'.trip-delta')
        assert '2 分 51 秒' in delta, delta
        click(js,'.close-comparison')
        click(js,'.save-button')
        wait_for(lambda: not js("return !!document.querySelector('.dirty-dot')"),'Not saved')
        assert hashes(city)!=before and json.loads((city/'network.cuc5n').read_bytes())['lines'][0]['ops']['segmentRunSec']==[0,174.5]
        close(js)
    with desktop_session(binary) as js:
        open_city(js)
        mode(js,'规划')
        line(js)
        assert form(js)==['7.25','0','174.5']
        click(js,'.time-actions button[type=button]')
        click(js,'.locale-toggle')
        window = subprocess.check_output(['xdotool','search','--onlyvisible','--name','^Concept UrbanChain$'],text=True).splitlines()[-1]
        subprocess.run(['xdotool','windowsize',window,'1000','780'],check=True)
        wait_for(lambda: js("return innerWidth<=1000"),'Desktop did not resize')
        assert form(js)==['7.25','0','174.5']
        assert read(js,'.time-row span')=='Dwell per stop (s)'
        js("document.querySelector('.time-actions').scrollIntoView({block:'nearest'})")
        assert js("""return Array.from(document.querySelectorAll('.line-times input,.time-actions button')).every(e=>{
           const r=e.getBoundingClientRect();return r.left>=0 && r.right<=innerWidth && e.scrollWidth<=e.clientWidth+2})""")
        capture.screenshot(output/'英文窄窗区间调时.png')
        fill(js,2,'131')
        # A queued edit has reached the core; the form still shows the previous document.
        source = core(js,type='document')['document']['lines'][0]
        peer = core(js,type='command',command=dict(op='setLineTimes',line=0,expectedLine=source,
                        dwellSec=source['dwellSec'],segmentRunSec=[0,200.5]))
        assert peer['ok']
        click(js,'.time-actions .apply')
        wait_for(lambda: 'line has changed' in read(js,'.line-times [role=status]'),'Stale form did not refresh')
        assert form(js)==['7.25','0','200.5']
        click(js,'.time-actions button[type=button]')
        click(js,'button[title*="Ctrl+Z"]')
        wait_for(lambda: not js("return !!document.querySelector('.dirty-dot')"),'Stale edit added an undo step')
        assert core(js,type='document')['document']==expected
        close(js)
    print('Two real desktop launches: saw both named original sections, cancelled, applied zero and fractional seconds, preserved selection on undo/redo, confirmed seven to four minutes in navigation and a 171-second gain against the pinned baseline. Saved and reopened exact durations, checked keyboard return and English at the 1000px desktop minimum.',flush=True)


if __name__ == '__main__':
    binary, output = map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp:
        temp=Path(tmp)
        for key in ('DATA','CONFIG','CACHE'):
            path=temp/key
            path.mkdir()
            os.environ['XDG_'+key+'_HOME']=str(path)
        os.environ['UC_DATA_DIR']=str(temp/'data')
        verify(binary.resolve(),temp,output)
