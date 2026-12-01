"""Use the unpacked desktop, real GTK Save dialog and an independent CSV reader."""
import csv
from hashlib import sha256
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from time import sleep

sys.dont_write_bytecode = True
siblings = Path(__file__).resolve().parent.parent
for folder in ('010-桌面窗口退出可靠性','013-从系统选择城市包与导出位置','016-通勤行程基准与运营对照'):
    sys.path.insert(0,str(siblings/folder))
from verify_webkit import desktop_session, wait_for
from verify_native_picker import choose, find_dialog, focus_dialog, press
from verify_native import open_city, select, read, close
spec = importlib.util.spec_from_file_location('capture', siblings/'015-异常退出后的草稿恢复/verify_native.py')
capture = importlib.util.module_from_spec(spec)
spec.loader.exec_module(capture)

TITLE='导出通勤对照表'


def click(js, selector):
    js("const e=document.querySelector(arguments[0]);if(!e || e.disabled)throw Error(arguments[0]);setTimeout(()=>e.click(),0)",selector)


def confirm_replacement():
    focused = subprocess.run(['xdotool','getwindowfocus','getwindowname'],capture_output=True,text=True)
    windows = subprocess.run(['xdotool','search','--onlyvisible','--class','xdg-desktop-portal-gtk'],capture_output=True,text=True)
    return 'replace' in focused.stdout.lower() or len(windows.stdout.splitlines()) >= 2


def verify(binary, fixture, output, temp):
    for key in ('DATA','CONFIG','CACHE'):
        path = temp/key
        path.mkdir()
        os.environ['XDG_'+key+'_HOME'] = str(path)
    library = temp/'本地库'
    city=library/'cities/city'
    os.environ['UC_DATA_DIR']=str(library)
    shutil.copytree(fixture,city)
    before={p.name:sha256(p.read_bytes()).digest() for p in city.iterdir() if p.is_file()}
    destination=temp/'评审, "夜间" 报告.csv'
    with desktop_session(binary) as js:
        open_city(js)
        select(js,'#nav-from','东站')
        select(js,'#nav-to','西站')
        for n,value in enumerate(('08:00:05','23:59:55'),1):
            js("const e=document.querySelector('input[type=time]');e.value=arguments[0];e.dispatchEvent(new Event('input',{bubbles:true}))",value)
            wait_for(lambda: js("return document.querySelector('.add-trip')?.disabled===false"),'Cannot record trip')
            click(js,'.add-trip')
            wait_for(lambda: f'({n})' in read(js,'.open-commutes'),'Recording trip failed')
        click(js,'.open-commutes')
        wait_for(lambda: js("return document.querySelector('.export-report')?.disabled===false"),'Report unavailable')
        click(js,'.export-report')
        focus_dialog(TITLE)
        press('Escape')
        wait_for(lambda: not find_dialog(TITLE),'GTK dialog stayed open on Escape')
        try:
            wait_for(lambda: js("return document.activeElement?.matches('.export-report')"),'Cancel did not restore focus')
        except AssertionError:
            print('Focus after cancel:',js("return [document.activeElement?.outerHTML.slice(0,150),document.querySelector('.export-report')?.disabled,document.hasFocus()]"),flush=True)
            capture.screenshot(output/'取消后的界面.png')
            raise
        assert not destination.exists() and not read(js,'.report-message')
        click(js,'.export-report')
        first=focus_dialog(TITLE)
        choose(TITLE,destination.with_suffix(''))
        wait_for(lambda: destination.exists() or (find_dialog(TITLE) and find_dialog(TITLE)!=first),'No completed filename',35)
        if not destination.exists():
            focus_dialog(TITLE)
            press('Return')
        wait_for(lambda: str(destination) in read(js,'.report-message'),'Export not acknowledged',35)
        with destination.open(encoding='utf-8-sig',newline='') as f: rows=list(csv.DictReader(f))
        assert len(rows)==2 and all(r['城市编号']=='city' and r['当前起点']=='东站' for r in rows)
        assert all(r['基准总用时（秒）']==r['当前总用时（秒）'] for r in rows)
        assert all(r['用时差（当前减基准，秒）'] in ('0','') for r in rows)
        capture.screenshot(output/'发行桌面导出完成.png')
        delivered=destination.read_bytes()
        destination.write_bytes(b'prior report')
        click(js,'.export-report')
        choose(TITLE,destination)
        wait_for(confirm_replacement,'System overwrite prompt missing')
        assert destination.read_bytes()==b'prior report'
        press('Escape')
        sleep(.4)
        if find_dialog(TITLE):
            focus_dialog(TITLE)
            press('Escape')
        wait_for(lambda: js("return document.activeElement?.matches('.export-report')"),'Overwrite cancel did not finish')
        assert destination.read_bytes()==b'prior report'
        click(js,'.export-report')
        choose(TITLE,destination)
        wait_for(confirm_replacement,'No overwrite confirmation')
        press('alt+r')
        wait_for(lambda: destination.read_bytes()==delivered,'Confirmed overwrite did not reproduce saved rows',35)
        wait_for(lambda: str(destination) in read(js,'.report-message'),'Replacement path missing')
        shutil.copyfile(destination,output/'发行桌面样表.csv')
        click(js,'.close-comparison')
        assert not js("return !!document.querySelector('.dirty-dot')")
        close(js)
    assert all(sha256((city/name).read_bytes()).digest()==digest for name,digest in before.items())
    print('Unpacked Tauri desktop: pinned two trips, cancelled the native CSV picker, confirmed the completed extension, parsed both rows, declined replacement without touching the old report, and confirmed a replacement with identical snapshot bytes. Source files and clean document stayed intact.',flush=True)


if __name__=='__main__':
    binary,fixture,output=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp:
        verify(binary.resolve(),fixture,output,Path(tmp))
