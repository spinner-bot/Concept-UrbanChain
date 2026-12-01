"""Inspect a real 5.16.0 desktop and independently query its two unequal travel times."""
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root/'tests'))
sys.path.insert(0, str(root/'docs/持续迭代/016-通勤行程基准与运营对照'))
from library_import import client
from verify_native import close, desktop_session, read, wait_for


def check(binary, temp):
    for key in ('DATA', 'CONFIG', 'CACHE'):
        folder = temp/key
        folder.mkdir()
        os.environ['XDG_' + key + '_HOME'] = str(folder)
    os.environ['UC_DATA_DIR'] = str(temp/'data')
    city = temp/'data/cities/city'
    city.parent.mkdir(parents=True)
    with client(binary.with_name('uc_sidecar')) as call:
        call('newCity', name='区间时间验收')
        for i, name in enumerate(('山门', '书院', '西渡')):
            call('command', command=dict(op='addStation', name=name, x=10*i, y=0))
        call('command', command=dict(op='createLine', name='山渡线', stops=[0, 1, 2]))
        call('saveCity', path=str(city))

    # Older city files can carry unequal durations set by the Qt editor.
    network_file = city/'network.cuc5n'
    network = json.loads(network_file.read_text())
    ops = network['lines'][0]['ops']
    ops.update(segmentRunSec=[90, 240], dwellSec=15)
    network_file.write_text(json.dumps(network, ensure_ascii=False))
    with client(binary.with_name('uc_sidecar')) as call:
        line = call('loadCity', path=str(city))['document']['lines'][0]
        assert 'segmentRunSec' not in line and line['dwellSec'] == 15
        for start, end, ride in ((0, 1, 105), (1, 2, 255), (0, 2, 360), (2, 0, 360)):
            route = call('route', **{'from': start, 'to': end, 'departSec': 28800})['routes'][0]
            assert route['rideSec'] == ride, route
            print(f'From {start} to {end}: {ride} seconds aboard, {route["totalSec"]} seconds including wait.', flush=True)

    with desktop_session(binary) as js:
        js("location.hash='/studio?city=city&mode=plan'")
        match = "Array.from(document.querySelectorAll('.item-row')).find(e=>e.textContent.includes('山渡线'))"
        wait_for(lambda: js("return !!(" + match + ")"), 'Line did not appear')
        js(match + ".click()")
        wait_for(lambda: '西渡' in read(js, '.stop-list'), 'Stop order did not appear')
        card = "document.querySelector('.stop-list').closest('.detail-card')"
        dwell = js("return " + card + ".querySelector('.detail-row b').textContent")
        assert dwell == '15 s'
        labels = js("return Array.from(" + card + ".querySelectorAll('label')).map(e=>e.textContent.trim())")
        assert not js("return !!" + card + ".querySelector('input[type=number]')")
        assert not any('运行' in label or '停站' in label for label in labels)
        print('5.16.0 planning inspector showed dwell', dwell, 'and stops', read(js, '.stop-list'),
              'with field labels', labels, 'and no running-time inputs.', flush=True)
        close(js)


if __name__ == '__main__':
    with TemporaryDirectory() as tmp:
        check(Path(sys.argv[1]).resolve(), Path(tmp))
