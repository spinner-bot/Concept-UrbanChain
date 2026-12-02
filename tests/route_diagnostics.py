"""Distinguish passenger connectivity, coverage and time constraints on synthetic services."""

from pathlib import Path
import sys

sys.dont_write_bytecode = True
from library_import import client
from service_periods import period


def check(call, baseline=False):
    call("newCity", name="诊断验收")
    for i in range(6):
        call("command", command=dict(op="addStation", name=f"站{i}", x=i * 10, y=0))

    def line(name, stops):
        call("command", command=dict(op="createLine", name=name, stops=stops))

    def query(a, b, time, code, next_start=None):
        reply = call("route", **{"from": a, "to": b, "departSec": time})
        print(a, b, time, len(reply["routes"]), reply.get("diagnosis"))
        assert not reply["routes"]
        if baseline:
            assert "diagnosis" not in reply
        else:
            expected = {"code": code}
            if next_start is not None:
                expected["nextOriginPeriodSec"] = next_start
            assert reply["diagnosis"] == expected, (reply["diagnosis"], expected)

    query(0, 5, 28800, "bothUnserved")
    line("A", [0, 1])
    query(5, 0, 28800, "originUnserved")
    query(0, 5, 28800, "destinationUnserved")
    line("B", [2, 3])
    # The editor connected these neighboring stations with construction edges.
    assert call("document")["state"]["edgeCount"] >= 5
    query(0, 3, 28800, "disconnected")
    line("C", [1, 2])
    rows = [period(28805, 30600, 120), period(36000, 36900, 300)]
    call("command", command=dict(op="setServicePeriods", line=0, headway=rows))
    query(0, 3, 28800, "originClosed", 28805)
    query(0, 3, 30600, "originClosed", 36000)
    query(0, 3, 36900, "originClosed")
    result = call("route", **{"from": 0, "to": 3, "departSec": 28805})
    assert result["routes"] and "diagnosis" not in result
    call("command", command=dict(op="setServicePeriods", line=2, headway=[period(1, 5, 120)]))
    query(0, 3, 28805, "noTimedJourney")
    query(0, 0, 28805, "sameStation")
    assert not call("route", ok=False, **{"from": -1, "to": 0, "departSec": 28805})["ok"]


if __name__ == "__main__":
    with client(Path(sys.argv[1])) as call:
        check(call, "--baseline" in sys.argv)
