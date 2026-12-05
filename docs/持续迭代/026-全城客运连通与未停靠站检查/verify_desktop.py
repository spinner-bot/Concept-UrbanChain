"""Operate the released Planning inspector across a real stop edit, undo, save and reopen."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode=True
from verify_previous import gui, seed, session, hashes


def verify(binary,temp,out):
    city=temp/'data/cities/city'
    with session(binary.with_name('uc_sidecar'),temp/'seed') as (_,call):
        seed(call,city)
        call('command',command=dict(op='addEdge',**{'from':0,'to':7}))
        call('saveCity',path=city)
    before=hashes(city)
    with gui.desktop_session(binary) as js:
        gui.open_city(js)
        gui.mode(js,'规划')
        state=gui.core(js,type='document')['state']
        gui.click(js,'.connectivity-toggle')
        wait_groups=lambda n: gui.wait_for(lambda:js("return document.querySelectorAll('.service-group').length") == n, 'Expected passenger groups '+str(n))
        wait_groups(2)
        assert gui.read(js,'.coverage')=='6 / 11 站有线路停靠'
        assert gui.read(js,'.unserved summary')=='未停靠站（5）'
        assert '环城线 · 支线' in gui.read(js,'.service-group summary')
        gui.click(js,'.unserved summary')
        gui.capture.screenshot(out/'中文未停靠站清单.png')
        gui.click(js,'.unserved li:nth-child(1) button')
        gui.wait_for(lambda:js("return document.activeElement?.matches('.station-heading') && document.activeElement.textContent.includes('S3')"),'Map jump did not focus S3 properties')
        assert gui.core(js,type='document')['state']==state and hashes(city)==before
        gui.click(js,'.connectivity-toggle')
        wait_groups(2)
        gui.line(js,'河岸线')
        gui.click(js,'.edit-stops')
        for selector,identity in (('#ordered-stations','S1'),('#insert-station','S8')):
            js("const e=document.querySelector(arguments[0]);e.value=arguments[1];e.dispatchEvent(new Event('change',{bubbles:true}))",selector,identity)
        gui.click(js,'.order-dialog .insert button')
        gui.click(js,'.order-dialog .apply')
        wait_groups(1)
        assert '另有 1 条线路' in gui.read(js,'.service-group summary')
        gui.click(js,'.service-group summary')
        gui.wait_for(lambda:gui.read(js,'.more-lines')=='支线','Missing third line')
        actual=js("return Array.from(document.querySelectorAll('.service-group li small'),e=>e.textContent)")
        assert actual==['S1','S2','S8','S9','S10','S11'],actual
        assert gui.core(js,type='document')['state']['dirty'] and hashes(city)==before
        gui.click(js,'button[title*="Ctrl+Z"]')
        wait_groups(2)
        assert not gui.core(js,type='document')['state']['dirty']
        gui.click(js,'button[title*="Ctrl+Shift+Z"]')
        wait_groups(1)
        gui.click(js,'.save-button')
        gui.wait_for(lambda:not gui.core(js,type='document')['state']['dirty'],'Joined service not saved')
        gui.close(js)
    with gui.desktop_session(binary) as js:
        gui.open_city(js)
        gui.mode(js,'规划')
        gui.click(js,'.connectivity-toggle')
        gui.wait_for(lambda:js("return document.querySelectorAll('.service-group').length===1"),'Reopened old groups')
        gui.click(js,'.locale-toggle')
        gui.click(js,'.theme-toggle')
        handle=subprocess.check_output(['xdotool','search','--onlyvisible','--name','^Concept UrbanChain$'],text=True).splitlines()[-1]
        subprocess.run(['xdotool','windowsize',handle,'1000','780'],check=True)
        gui.wait_for(lambda:js("return innerWidth<=1000 && document.documentElement.dataset.theme==='light'"),'Window appearance')
        gui.click(js,'.service-group summary')
        assert gui.read(js,'.coverage')=='Stations served · 6 / 11'
        assert gui.read(js,'.more-lines')=='支线'
        assert js("const e=document.querySelector('.connectivity');return e.scrollWidth<=e.clientWidth && e.getBoundingClientRect().right<=innerWidth")
        gui.capture.screenshot(out/'英文接驳后的片区.png')
        gui.click(js,'.service-group li:nth-child(3) button')
        gui.wait_for(lambda:js("return document.activeElement?.matches('.station-heading') && document.activeElement.textContent.includes('S8')"),'Failed to locate S8 after restart')
        gui.close(js)
    print('Two unpacked desktop launches: 6/11 served, five unserved, two groups. Opened S3 properties, appended S8 to 河岸线, saw groups merge immediately before saving, undid and redid the change, saved and reopened the joined group. All three line names and six member IDs matched. English light at 1000 px and second drilldown to S8 passed.')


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
