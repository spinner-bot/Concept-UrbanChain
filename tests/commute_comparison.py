"""Compare read-only commuter measurements with the public single-route protocol."""
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from library_import import client
from service_periods import make_line, period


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


if __name__ == "__main__":
    with TemporaryDirectory() as tmp:
        verify(Path(sys.argv[1]), Path(tmp) / "city", "--baseline" in sys.argv)
