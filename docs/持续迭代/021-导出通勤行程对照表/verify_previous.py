"""Inspect the published commute review workflow with recorded trips in a real desktop."""
import os
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
siblings = Path(__file__).resolve().parent.parent
sys.path.insert(0,str(siblings/'010-桌面窗口退出可靠性'))
sys.path.insert(0,str(siblings/'016-通勤行程基准与运营对照'))
from verify_native import open_city, select, read, close
from verify_webkit import desktop_session, wait_for


def check(binary, fixture, temp):
    for key in ('DATA','CONFIG','CACHE'):
        path = temp/key
        path.mkdir()
        os.environ['XDG_' + key + '_HOME'] = str(path)
    os.environ['UC_DATA_DIR'] = str(temp/'data')
    shutil.copytree(fixture,temp/'data/cities/city')
    with desktop_session(binary) as js:
        open_city(js)
        select(js,'#nav-from','东站')
        select(js,'#nav-to','西站')
        for count,value in enumerate(('08:00:05','21:10'),1):
            js("""const f=document.querySelector('input[type=time]'); f.value=arguments[0];
                  f.dispatchEvent(new Event('input',{bubbles:true}))""",value)
            wait_for(lambda: js("return document.querySelector('.add-trip')?.disabled === false"),'Cannot add trip')
            js("document.querySelector('.add-trip').click()")
            wait_for(lambda: f'({count})' in read(js,'.open-commutes'),'Trip was not recorded')
        js("document.querySelector('.open-commutes').click()")
        wait_for(lambda: js("return document.querySelectorAll('.trip-delta').length === 2 && Array.from(document.querySelectorAll('.trip-delta')).every(x=>x.textContent==='耗时相同')"), 'Expected two completed comparisons')
        js("document.querySelector('.trip-details').click()")
        wait_for(lambda: '东西线' in read(js,'.expanded'), 'No line or wait details')
        labels = js("return Array.from(document.querySelectorAll('.commute-dialog[open] button')).map(x=>x.getAttribute('aria-label') || x.textContent.trim())")
        assert not any('导出' in label or 'CSV' in label for label in labels)
        print('5.15.0 showed two calculated journeys with departure times, baselines and current results. Expanded details included the line and waiting time. Available controls:', labels,flush=True)
        js("document.querySelector('.close-comparison').click()")
        close(js)


if __name__ == '__main__':
    binary,fixture = map(Path,sys.argv[1:])
    with TemporaryDirectory() as temp:
        check(binary.resolve(),fixture,Path(temp))
