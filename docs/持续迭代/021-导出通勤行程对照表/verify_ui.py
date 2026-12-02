"""Drive the production review panel; compare parsed disk CSV against independent core queries."""
import csv
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from threading import Thread

from playwright.sync_api import expect, sync_playwright

sys.dont_write_bytecode = True
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'tests'))
from library_import import client, hashes
from service_periods import make_line, period
from commute_comparison import query

TIMES = [('08:00:05',28805),('07:00',25200),('23:59:55',86395)]
RENAMED = '北港,\n"东岸"'
LINE = '复线, "支线"'


def arrival_text(depart, elapsed):
    days, millis = divmod(round((depart + elapsed)*1000),86400000)
    hours, millis = divmod(millis,3600000)
    minutes, millis = divmod(millis,60000)
    seconds, fraction = divmod(millis,1000)
    clock = f'{hours:02}:{minutes:02}:{seconds:02}'
    if fraction:
        clock += f'.{fraction:03}'
    return clock + (f'（+{days} 天）' if days else '')


def choose(page, field, name):
    page.locator(field).fill(name)
    page.get_by_role('option',name=name,exact=True).click()


def check(browser, url, exe, temp, out):
    city = temp/'city'
    report = temp/'核对结果.csv'
    invalid = temp/'无法导出.csv'
    invalid.mkdir()
    with client(exe) as call:
        make_line(call,city)
        call('command',command=dict(op='addStation',x=20,y=0,name='待移站'))
        call('command',command=dict(op='setServicePeriods',line=0,headway=[period(28800,86400,300)]))
        call('saveCity',path=str(city))
        doc = call('document')['document']
        a,b,c = doc['stations']
        queries = [query(a,b,sec) for _,sec in TIMES] + [query(a,c,28800)]
        before = call('measureCommutes',journeys=queries)['measurements']
        ctx = browser.new_context(viewport={'width':1280,'height':900})
        page = ctx.new_page()
        errors = []
        page.on('pageerror',lambda e: errors.append(str(e)))
        def invoke(cmd,args):
            if cmd=='city_root': return str(temp)
            if cmd=='list_cities': return [dict(json.loads((city/'manifest.json').read_bytes()),path=str(city))]
            if cmd=='plugin:event|listen': return 1
            if cmd=='uc_request':
                data=json.loads(args['payload'])
                kind=data.pop('type')
                return json.dumps(call(kind,ok=data.get('path')!=str(invalid),**data),ensure_ascii=False)
        page.expose_function('nativeInvoke',invoke)
        page.add_init_script("""window.__TAURI_INTERNALS__={metadata:{currentWindow:{label:'main'}},transformCallback:()=>1,
          invoke:async(cmd,args={})=>{
            if(cmd==='choose_commute_report_path'){window.dialogArgs=args;return await new Promise(r=>window.pickReport=r)}
            const result=await window.nativeInvoke(cmd,args);
            if(cmd==='uc_request' && JSON.parse(args.payload).type==='measureCommutes' && window.holdMeasure){
              window.holdMeasure=false;await new Promise(r=>window.releaseMeasure=r)
            }return result}};
          window.__TAURI_EVENT_PLUGIN_INTERNALS__={unregisterListener(){}};""")
        page.goto(url+'/#/studio?city=city')
        inspect=page.locator('.open-commutes')
        dlg=page.locator('.commute-dialog')
        export=dlg.locator('.export-report')
        inspect.click()
        expect(export).to_be_disabled()
        page.keyboard.press('Escape')
        expect(inspect).to_be_focused()
        choose(page,'#nav-from','东站')
        choose(page,'#nav-to','西站')
        for i,(value,_) in enumerate(TIMES,1):
            page.locator('input[type=time]').fill(value)
            page.locator('.add-trip').click()
            expect(inspect).to_contain_text(f'({i})')
        choose(page,'#nav-to','待移站')
        page.locator('input[type=time]').fill('08:00')
        page.locator('.add-trip').click()
        expect(inspect).to_contain_text('(4)')
        with client(exe) as peer:
            peer('loadCity',path=str(city))
            for index,name in enumerate((RENAMED,'@西岸')):
                peer('command',command=dict(op='renameStation',index=index,value=name))
            peer('command',command=dict(op='renameLine',line=0,value=LINE))
            peer('command',command=dict(op='removeStation',index=2))
            peer('saveCity',path=str(city))
        original=hashes(city)
        page.reload()
        page.locator('.mode-tab').filter(has_text='规划').click()
        page.locator('.item-row .item-name').get_by_text(LINE,exact=True).click()
        page.get_by_role('button',name='编辑时段').click()
        schedule=page.locator('.period')
        for label,value in [('开始时刻','07:00'),('结束时刻','09:00'),('间隔（秒）','121')]:
            schedule.get_by_label(label).fill(value)
        page.get_by_role('button',name='应用时段').click()
        expect(page.locator('.dirty-dot')).to_be_visible()
        page.locator('.mode-tab').filter(has_text='预览').click()
        page.evaluate('window.holdMeasure=true')
        inspect.click()
        page.wait_for_function("typeof window.releaseMeasure==='function'")
        expect(export).to_be_disabled()
        page.evaluate('window.releaseMeasure()')
        expect(export).to_be_enabled()
        order=dlg.locator('.trip-details small').all_text_contents()
        predictions=call('measureCommutes',journeys=queries)['measurements']
        saved_state=call('document')['state']
        def pick(path):
            export.click()
            page.wait_for_function("typeof window.pickReport==='function'")
            page.evaluate("p=>{const r=window.pickReport; delete window.pickReport;r(p)}",str(path) if path else None)
        pick(None)
        expect(export).to_be_focused()
        assert not report.exists()
        pick(invalid)
        expect(dlg.get_by_role('alert')).to_contain_text('cannot export')
        pick(report)
        expect(dlg.locator('.report-message[role=status]')).to_contain_text(str(report))
        raw=report.read_bytes()
        assert raw.startswith(b'\xef\xbb\xbf') and b'\r\n' in raw
        with report.open(encoding='utf-8-sig',newline='') as f: rows=list(csv.DictReader(f))
        assert [row['出发时刻'] for row in rows] == order
        by_time={row['出发时刻']:row for row in rows}
        assert len(by_time)==4 and len(rows[0])==24
        for i,clock in enumerate([time for time,_ in TIMES]+['08:00']):
            row=by_time[clock]
            assert row['城市编号']=='city' and row['城市名称']=='两站测试线' and row['基准记录时间（UTC）'].endswith('Z')
            assert row['基准起点']=='东站' and row['当前起点']==RENAMED
            assert row['基准终点']==('待移站' if i==3 else '西站') and row['当前终点']==('' if i==3 else "'@西岸")
            for prefix,side in [('基准',before[i]),('当前',predictions[i])]:
                if side['status']=='available':
                    assert row[prefix+'状态']=='可达' and row[prefix+'线路']==' → '.join(side['lines'])
                    assert row[prefix+'到达时刻']==arrival_text(queries[i]['departSec'],side['totalSec'])
                    for column,field in [('总用时（秒）','totalSec'),('候车（秒）','waitSec'),('换乘步行（秒）','walkSec'),('换乘次数','transfers')]:
                        assert float(row[prefix+column])==side[field]
                else:
                    assert row[prefix+'状态']=={'originClosed':'起点未运营','stationMissing':'原车站已移除','destinationUnserved':'终点无线路'}[side['status']]
                    assert all(row[prefix+column]=='' for column in ('总用时（秒）','候车（秒）','换乘步行（秒）','换乘次数','到达时刻','线路'))
            assert row['变化']==dlg.locator('tbody').filter(has_text=clock if i!=3 else '待移站').locator('.trip-delta').first.inner_text()
        assert float(by_time['08:00:05']['用时差（当前减基准，秒）'])==-89.5
        assert '（+1 天）' in by_time['23:59:55']['基准到达时刻']
        assert by_time['07:00']['用时差（当前减基准，秒）']==''
        (out/'通勤评审样表.csv').write_bytes(raw)
        dlg.screenshot(path=str(out/'通勤对照导出.png'))
        page.keyboard.press('Escape')
        expect(inspect).to_be_focused()
        page.locator('.locale-toggle').click()
        page.set_viewport_size({'width':600,'height':800})
        inspect.click()
        expect(export).to_have_accessible_name('Export CSV…')
        expect(export).to_be_enabled()
        assert export.evaluate("e=>{const r=e.getBoundingClientRect();return r.left>=0 && r.right<=innerWidth}")
        # Another window removes a baseline after the system dialog opens.
        export.click()
        page.wait_for_function("typeof window.pickReport==='function'")
        assert page.evaluate('window.dialogArgs.suggestedName')=='commute-comparison.csv'
        page.evaluate("""async()=>{const db=await new Promise(resolve=>{const q=indexedDB.open('urbanchain-commutes');q.onsuccess=()=>resolve(q.result)});
          await new Promise(resolve=>{const tx=db.transaction('baselines','readwrite');const s=tx.objectStore('baselines');
          s.openCursor().onsuccess=e=>e.target.result.delete();tx.oncomplete=resolve});db.close();window.dispatchEvent(new Event('focus'))}""")
        expect(dlg.locator('tbody')).to_have_count(3)
        page.evaluate('p=>window.pickReport(p)',str(report))
        expect(dlg.locator('.report-message[role=status]')).to_contain_text('Exported to')
        with report.open(encoding='utf-8-sig',newline='') as f: english=list(csv.DictReader(f))
        assert len(english)==4 and [row['Departure time'] for row in english]==order
        assert all(row['Current origin']==RENAMED for row in english)
        assert hashes(city)==original and call('document')['state']==saved_state and not errors,errors
        ctx.close()
        print('Four parsed CSV records match independent C++ calculations and UI order for faster, newly reachable, no longer reachable and deleted-station trips. Checked signed numeric difference, zero, blanks, cross-midnight arrival, renamed/quoted text and spreadsheet text labels. Empty and calculating states, cancel, retry, English, 600px layout and a frozen export while another window changed a baseline passed. City bytes and dirty/undo state were preserved.')


if __name__=='__main__':
    dist,exe,chrome,out=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp, sync_playwright() as pw, ThreadingHTTPServer(
            ('127.0.0.1',0),partial(SimpleHTTPRequestHandler,directory=str(dist))) as server:
        Thread(target=server.serve_forever,daemon=True).start()
        try:
            browser=pw.chromium.launch(executable_path=str(chrome))
            check(browser,f'http://127.0.0.1:{server.server_port}',exe,Path(tmp),out)
            browser.close()
        finally: server.shutdown()
