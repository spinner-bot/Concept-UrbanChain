"""Integration test for reviewing, discarding and applying automatic plans."""

import json
from pathlib import Path
import subprocess
import sys


def check(process):
    def call(kind, ok=True, **fields):
        process.stdin.write(json.dumps({"type": kind, **fields}) + "\n")
        process.stdin.flush()
        response = json.loads(process.stdout.readline())
        assert response["ok"] is ok, (kind, response.get("error"))
        return response

    def prepare():
        return call("preparePlan", speed="full", maxLines=3)

    def assert_stale(token):
        assert call("applyPlan", ok=False, proposalId=token)["error"] == "stale plan proposal"

    demo = Path(__file__).resolve().parents[1] / "archive/legacy-cities/cities/demo"
    original = call("loadCity", path=str(demo))
    result = prepare()
    comparison = result["comparison"]
    print("demo", json.dumps(comparison, ensure_ascii=False))
    assert comparison["existing"]["lineCount"] == original["state"]["lineCount"]
    assert comparison["existing"]["coveredStations"] == 7
    assert comparison["existing"]["unreachablePairs"] == 0
    assert comparison["proposed"]["coveredStations"] == result["metrics"]["coveredStations"]
    same = call("document")
    assert same["state"] == original["state"] and same["document"] == original["document"]
    call("discardPlan", proposalId=result["proposalId"])
    assert_stale(result["proposalId"])
    assert call("document")["state"] == original["state"]

    old, current = prepare(), prepare()
    assert_stale(old["proposalId"])
    preview = call("planPreview", speed="full", maxLines=1)
    assert preview["document"] == original["document"]
    applied = call("applyPlan", proposalId=current["proposalId"])
    assert applied["state"]["dirty"] and applied["state"]["canUndo"]
    assert applied["state"]["lineCount"] == current["comparison"]["proposed"]["lineCount"]
    assert_stale(current["proposalId"])
    assert not call("applyPreview", ok=False)["ok"]
    assert prepare()["comparison"]["existing"] == current["comparison"]["proposed"]
    undo = call("command", command={"op": "undo"})
    assert undo["document"] == original["document"] and not undo["state"]["canUndo"]
    assert call("command", command={"op": "redo"})["document"] == applied["document"]

    old = prepare()
    call("command", command={"op": "renameStation", "index": 0, "value": "Renamed"})
    assert_stale(old["proposalId"])
    old = prepare()
    call("loadCity", path=str(demo))
    assert_stale(old["proposalId"])
    empty = call("newCity", name="Three stations")
    assert empty["state"]["lineCount"] == 0
    assert not call("preparePlan", ok=False)["ok"]
    for index in range(3):
        call("command", command={"op": "addStation", "name": str(index), "x": index, "y": 0})
    blank = prepare()["comparison"]["existing"]
    assert blank == dict(lineCount=0, coveredStations=0, buildCost=0,
                         unreachablePairs=3, travelSec=None), blank
    print("empty network", json.dumps(blank))
    call("command", command={"op": "addStation", "name": "3", "x": 3, "y": 0})
    for stops in ([0, 1], [2, 3]):
        call("command", command={"op": "createLine", "name": "Local", "stops": stops})
    separate = prepare()["comparison"]["existing"]
    assert separate["coveredStations"] == 4 and separate["unreachablePairs"] == 4
    assert separate["travelSec"] == 300
    print("disconnected services", json.dumps(separate))
    assert call("plan", speed="full")["state"]["lineCount"] > 0


if __name__ == "__main__":
    with subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          text=True, encoding="utf-8") as sidecar:
        try:
            assert json.loads(sidecar.stdout.readline())["ready"]
            check(sidecar)
        finally:
            sidecar.stdin.close()
        assert sidecar.wait() == 0
    print("planning session passed")
