"""Check schedule edits, service boundaries and routing on an isolated two-stop line."""

import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from library_import import client


def period(start, end, headway):
    return {"start": start, "end": end, "headway": headway}


def make_line(call, directory):
    call("newCity", name="两站测试线")
    for index, name in enumerate(("东站", "西站")):
        call("command", command=dict(op="addStation", name=name, x=index * 10, y=0))
    call("command", command=dict(op="createLine", name="东西线", stops=[0, 1]))
    call("saveCity", path=str(directory))
    return call("loadCity", path=str(directory))


def check(call, directory):
    original = make_line(call, directory)
    old_line = original["document"]["lines"][0]
    snapshot = lambda: json.loads(call("snapshot")["snapshot"]["network"])
    before_network = snapshot()
    old_ops = before_network["lines"][0]["ops"]
    assert old_line["headway"] == old_ops["headway"]

    def set_periods(rows, ok=True):
        return call("command", ok=ok, command={"op": "setServicePeriods", "line": 0, "headway": rows})

    def wait(time):
        routes = call("route", **{"from": 0, "to": 1, "departSec": time})["routes"]
        return routes[0]["legs"][0]["boardTime"] - time if routes else None

    assert wait(7 * 3600) == 150
    changed = [period(6*3600, 7*3600, 300), period(7*3600, 9*3600, 120),
               period(12*3600 + 5, 24*3600, 321)]
    saved = set_periods(changed)
    assert saved["document"]["lines"][0]["headway"] == changed and saved["state"]["dirty"]
    revised = snapshot()
    revised["lines"][0]["ops"]["headway"] = old_ops["headway"]
    assert revised == before_network
    cases = [(6*3600-1, None), (6*3600, 150), (7*3600-1, 150), (7*3600, 60),
             (9*3600, None), (12*3600+4, None), (12*3600+5, 160.5), (24*3600, None)]
    for time, expected in cases:
        assert wait(time) == expected, (time, wait(time), expected)
    print("Seconds after midnight and expected first waits:", cases)
    for bad in (None, [], [period(1, 2, 0)], [period(1, 1, 90)], [period(-1, 10, 90)],
                [period(0, 90, 60), period(80, 95, 60)], [period(5, 8, 30), period(0, 4, 30)],
                [period(0, 3600, "90")], [period(1.5, 3600, 90)], [period(0, 2**32, 90)], [{}]):
        set_periods(bad, ok=False)
        assert call("document")["document"] == saved["document"]
    restored = call("command", command=dict(op="undo"))
    assert not restored["state"]["canUndo"] and restored["document"] == original["document"]
    assert wait(7*3600) == 150
    assert call("command", command=dict(op="redo"))["document"] == saved["document"]
    call("saveCity", path=str(directory))
    assert call("loadCity", path=str(directory))["document"] == saved["document"]
    assert wait(7*3600) == 60
    package = directory.parent / "roundtrip.cuc5"
    call("exportCuc5", path=str(package))
    assert call("importCuc5", path=str(package))["document"] == saved["document"]
    legacy = call("command", command=dict(op="setLineOps", line=0, headwaySec=200))
    assert legacy["document"]["lines"][0]["headway"] == [period(0, 86400, 200)]
    data = Path(__file__).resolve().parents[1] / "data/cities/hetin-landu"
    fixture = json.loads((data / "network.cuc5n").read_bytes())["lines"]
    lines = call("loadCity", path=str(data))["document"]["lines"]
    assert len(lines) == len(fixture)
    for line, record in zip(lines, fixture):
        assert line["headway"] == record["ops"]["headway"]
    print("Validated all periods for", len(lines), "sample lines; undo/redo, save/reopen, package and old protocol passed.")


if __name__ == "__main__":
    with TemporaryDirectory() as tmp, client(sys.argv[1]) as call:
        check(call, Path(tmp) / "city")
