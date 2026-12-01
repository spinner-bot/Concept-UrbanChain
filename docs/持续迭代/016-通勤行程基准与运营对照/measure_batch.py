"""Compare a repeatable panel of existing-city trips against individual route requests."""
from pathlib import Path
from statistics import median
from time import perf_counter
import json
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from commute_comparison import query
from library_import import client


def encoded_size(replies):
    return sum(len(json.dumps(row, ensure_ascii=False, separators=(',', ':')).encode()) for row in replies)


def timed(action):
    start = perf_counter()
    result = action()
    return result, (perf_counter() - start) * 1000


with client(sys.argv[1]) as call:
    doc = call('loadCity',path=sys.argv[2])['document']
    stations = doc['stations']
    pairs = [(i*7 % len(stations), (i*11+17) % len(stations), 25200+i*60*50) for i in range(12)]
    cases = [query(stations[a],stations[b],sec) for a,b,sec in pairs]
    def singles():
        return [call('route', **{'from': a,'to': b,'departSec':sec}) for a,b,sec in pairs]
    def batch():
        return call('measureCommutes',journeys=cases)
    baseline = singles()
    sample = batch()
    for single, row in zip(baseline,sample['measurements']):
        if single['routes']:
            fastest = min(single['routes'],key=lambda r:r['totalSec'])
            assert abs(fastest['totalSec'] - row['totalSec']) < 1e-6
            assert fastest['walkSec'] == row['walkSec'] and fastest['transfers'] == row['transfers']
        else:
            assert single['diagnosis']['code'] == row['status']
    times = {'single':[], 'batch':[]}
    for order in ((singles,batch),(batch,singles),(singles,batch),(batch,singles)):
        for action in order:
            _, ms = timed(action)
            times['batch' if action is batch else 'single'].append(round(ms,2))
    print(f"{len(stations)} stations, {len(doc['lines'])} lines, {len(cases)} ordered trips, all metrics agree.")
    print(f"Normalized UTF-8 JSON bytes: {encoded_size(baseline)} (single responses) / {encoded_size([sample])} (batch response).")
    for name,runs in times.items():
        print(name, 'round-trip milliseconds', runs, 'median', round(median(runs),2))
