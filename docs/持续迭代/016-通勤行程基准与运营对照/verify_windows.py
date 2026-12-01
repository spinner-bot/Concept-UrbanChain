"""Run Win32 core through Wine with an isolated city and native Windows paths."""
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tests"))
from commute_comparison import query, verify_transfers
from recovery_drafts import session
from service_periods import make_line, period


with TemporaryDirectory() as tmp:
    root = Path(tmp)
    city = root / "测试站点"
    with session(sys.argv[1], root / 'drafts') as (_, call):
        verify_transfers(call, city)
        doc = make_line(call,city)["document"]
        a,b = doc["stations"]
        cases = [query(a,b,h*3600+5) for h in (8,21)]
        before = call("measureCommutes",journeys=cases)["measurements"]
        call("command",command=dict(op="setServicePeriods",line=0,headway=[period(28800,32400,121)]))
        after = call("measureCommutes",journeys=cases)["measurements"]
        assert after[0]["totalSec"] == before[0]["totalSec"] - 89.5 and after[1]["status"] == "originClosed"
        call("saveCity",path=city)
        call("loadCity",path=city)
        assert call("measureCommutes",journeys=cases)["measurements"] == after
        print("Real PE sidecar: peak/evening service differences and station identity after directory save/reopen passed.")
