"""Compare read-only commuter measurements with the public single-route protocol."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from library_import import client
from service_periods import make_line, period
from transfer_pair import make_interchange


def query(a, b, seconds):
    return dict(fromId=a["id"], toId=b["id"], fromCreationId=a.get("creationId", ""),
                toCreationId=b.get("creationId", ""), departSec=seconds)


def verify(exe, directory, baseline):
    with client(exe) as call:
        loaded = make_line(call, directory)
        a, b = loaded["document"]["stations"]
        cases = [query(a, b, 8*3600+5), query(a, b, 21*3600), query(b, a, 7*3600)]
        def singles():
            return [call("route", **{"from": 0 if c["fromId"] == a["id"] else 1,
                                     "to": 1 if c["toId"] == b["id"] else 0,
                                     "departSec": c["departSec"]}) for c in cases]
        old = singles()
        call("command", command=dict(op="setServicePeriods", line=0, headway=[period(8*3600, 9*3600, 121)]))
        changed = singles()
        assert all(r["routes"] for r in old)
        assert changed[0]["routes"][0]["totalSec"] < old[0]["routes"][0]["totalSec"]
        assert all(not r["routes"] for r in changed[1:])
        reply = call("measureCommutes", ok=not baseline, journeys=cases)
        if baseline:
            assert "unknown request type" in reply["error"]
            print("5.10.0 required six individual queries; peak travel time fell, evening and early trips became unreachable; batch comparison unavailable.")
            return
        assert len(reply["measurements"]) == len(cases)
        for measurement, single in zip(reply["measurements"], changed):
            if single["routes"]:
                fastest = min(single["routes"], key=lambda r: r["totalSec"])
                assert measurement["status"] == "available"
                for key in ("totalSec", "transfers", "walkSec"):
                    assert measurement[key] == fastest[key]
                assert abs(measurement["waitSec"] - (fastest["totalSec"] - fastest["rideSec"] - fastest["walkSec"])) < 1e-6
                assert measurement["lines"] == ["东西线"]
            else:
                assert measurement == {"status": single["diagnosis"]["code"]}
        before = call("document")
        call("measureCommutes", journeys=cases)
        after = call("document")
        assert after["state"] == before["state"] and after["document"] == before["document"]
        assert call("measureCommutes", journeys=[])["measurements"] == []
        for invalid in (None, [None], [dict(cases[0], departSec=86400)], [dict(cases[0], departSec=1.5)],
                        [dict(cases[0], departSec="08:00")], [dict(cases[0], fromId="")]):
            call("measureCommutes", ok=False, journeys=invalid)
        print("Timed batch matches single-route metrics, half-second waits and service diagnostics; document and undo state are unchanged.")


def verify_identity(call, city):
    origin = make_line(call, city)["document"]["stations"][0]
    target = call("command", command=dict(op="addStation", name="预留站", x=20, y=0))["document"]["stations"][-1]
    trip = query(origin, target, 28800)
    def status():
        return call("measureCommutes", journeys=[trip])["measurements"][0]["status"]
    assert status() == "destinationUnserved"
    call("command", command=dict(op="renameStation", index=2, value="东港"))
    assert status() == "destinationUnserved"
    call("command", command=dict(op="removeStation", index=2))
    assert status() == "stationMissing"
    replaced = call("command", command=dict(op="addStation", name="东港", x=20, y=0))["document"]["stations"][-1]
    assert replaced["id"] == target["id"] and replaced["creationId"] != target["creationId"]
    assert status() == "stationMissing"
    call("command", command=dict(op="undo"))
    call("command", command=dict(op="undo"))
    assert status() == "destinationUnserved"
    call("saveCity", path=str(city))
    call("loadCity", path=str(city))
    assert status() == "destinationUnserved"
    package = city.parent / "行程标识.cuc5"
    call("exportCuc5", path=str(package))
    call("importCuc5", path=str(package))
    assert status() == "destinationUnserved"
    # Existing v5 cities omitted creation IDs. Opening and saving one preserves this identity.
    file = city / "stations.cuc5s"
    content = json.loads(file.read_bytes())
    for stop in content["stations"]:
        stop.pop("creationId")
    file.write_text(json.dumps(content, ensure_ascii=False), encoding="utf-8")
    legacy = call("loadCity", path=str(city))["document"]["stations"]
    trip = query(legacy[0], legacy[1], 28800)
    assert status() == "available"
    call("saveCity", path=str(city))
    call("loadCity", path=str(city))
    assert status() == "available"
    print("Station rename, delete, same-name/same-number replacement, undo, directory/package round trip and legacy identifiers passed.")


def verify_transfers(call, city):
    doc = make_interchange(call, city)["document"]
    a, b = doc["stations"][1:3]
    cases = [query(a, b, 28800), query(b, a, 28800)]
    before = call("measureCommutes", journeys=cases)["measurements"]
    assert all(row["transfers"] == 1 and row["walkSec"] == 120 and row["waitSec"] == 300 for row in before)
    call("command", command=dict(op="setTransferPair", station=doc["stations"][0]["id"], fromLine=0, toLine=1,
                                 forwardSeconds=45.5, reverseSeconds=240))
    after = call("measureCommutes", journeys=cases)["measurements"]
    assert [r["totalSec"] - old["totalSec"] for r, old in zip(after, before)] == [-74.5, 120]
    assert [r["lines"] for r in after] == [["A", "B"], ["B", "A"]]
    assert all(r["waitSec"] == 300 for r in after)
    print("Directed transfer changes: -74.5 and +120 seconds; walking excluded from waiting in both directions.")


if __name__ == "__main__":
    with TemporaryDirectory() as tmp:
        baseline = "--baseline" in sys.argv
        verify(Path(sys.argv[1]), Path(tmp) / "city", baseline)
        if not baseline:
            with client(Path(sys.argv[1])) as call:
                verify_identity(call, Path(tmp) / "identity")
                verify_transfers(call, Path(tmp) / "transfer")
