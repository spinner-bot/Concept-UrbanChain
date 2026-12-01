"""Exercise directed station transfer edits, timing and persistence on a synthetic interchange."""

from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from library_import import client


def make_interchange(call, city):
    call("newCity", name="换乘回归")
    for name, x, y in (("中心", 0, 0), ("西", -10, 0), ("东", 10, 0), ("北", 0, 10), ("远北", 0, 20)):
        call("command", command=dict(op="addStation", name=name, x=x, y=y))
    for name, stops in (("A", [1, 0]), ("B", [0, 2]), ("C", [0, 3]), ("D", [3, 4])):
        call("command", command=dict(op="createLine", name=name, stops=stops))
    call("saveCity", path=str(city))
    return call("loadCity", path=str(city))


def check(call, city):
    initial = make_interchange(call, city)
    hub = initial["document"]["stations"][0]["id"]
    north = initial["document"]["stations"][3]["id"]

    def pair(a, b, ok=True, station=hub, **times):
        return call("command", ok=ok, command=dict(op="setTransferPair", station=station, fromLine=a, toLine=b, **times))

    def route(a, b):
        result = call("route", **{"from": a, "to": b, "departSec": 28800})
        return result["routes"][0] if result["routes"] else None

    assert initial["document"]["defaultTransferSec"] == 120
    assert initial["document"]["transfers"] == []
    pair(0, 2, forwardSeconds=18)
    pair(2, 3, station=north, reverseSeconds=77.5)
    call("saveCity", path=str(city))
    before = call("loadCity", path=str(city))
    baseline = route(1, 2)
    assert baseline["walkSec"] == 120
    changed = pair(0, 1, forwardSeconds=45.5, reverseSeconds=240)
    entries = changed["document"]["transfers"]
    assert len(entries) == 4
    assert all(record in entries for record in before["document"]["transfers"])
    for a, b, seconds in ((1, 2, 45.5), (2, 1, 240)):
        result = route(a, b)
        assert result["walkSec"] == seconds
        assert result["totalSec"] == baseline["totalSec"] + seconds - 120
        assert result["legs"][1]["boardTime"] - result["legs"][0]["alightTime"] == seconds + 150
        print(f"{a} -> {b}: walk {seconds} s, total {result['totalSec']} s")
    for a, b, fields in ((0, 0, dict(forwardSeconds=2)), (0, 9, dict(forwardSeconds=2)),
                         (0, 3, dict(forwardSeconds=2)), (0.5, 1, dict(forwardSeconds=2)),
                         (0, 1, dict(forwardSeconds=1, reverseSeconds=-1)),
                         (0, 1, dict(forwardSeconds=None)), (0, 1, {})):
        pair(a, b, ok=False, **fields)
    assert call("document")["document"] == changed["document"]
    undo = call("command", command=dict(op="undo"))
    assert undo["document"] == before["document"] and not undo["state"]["canUndo"]
    assert call("command", command=dict(op="redo"))["document"] == changed["document"]
    zero = pair(0, 1, reverseSeconds=0)
    assert route(2, 1)["walkSec"] == 0 and route(1, 2)["walkSec"] == 45.5
    call("saveCity", path=str(city))
    assert call("loadCity", path=str(city))["document"] == zero["document"]
    package = city.parent / "换乘.cuc5"
    call("exportCuc5", path=str(package))
    assert call("importCuc5", path=str(package))["document"] == zero["document"]
    assert route(2, 1)["walkSec"] == 0
    # The next boarding time is beyond all periods and beyond a 32-bit time.
    pair(0, 1, forwardSeconds=3e9)
    # Other hub transfers could provide a bypass, so check the isolated end of D instead.
    pair(2, 3, station=north, forwardSeconds=3e9)
    assert route(0, 4) is None
    print("Unrelated records, single-direction and pair updates, invalid input, undo/redo and round trips passed.")


if __name__ == "__main__":
    with TemporaryDirectory() as tmp, client(sys.argv[1]) as call:
        check(call, Path(tmp) / "city")
