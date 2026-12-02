"""Run with python3 verify_transfers.py /path/to/uc_sidecar."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile


DATA = Path(__file__).resolve().parents[3] / "data"


def request(process, kind, **fields):
    process.stdin.write(json.dumps({"type": kind, **fields}) + "\n")
    process.stdin.flush()
    response = json.loads(process.stdout.readline())
    if not response["ok"]:
        raise ValueError(response["error"])
    return response


def journeys(process, stations):
    results = []
    for start, end in (("NORTH", "WEST"), ("WEST", "NORTH")):
        fields = {"from": stations[start], "to": stations[end], "departSec": 28800}
        route = request(process, "route", **fields)["routes"][0]
        results.append((route["walkSec"], route["totalSec"]))
    return results


def verify(process, root):
    source = (DATA / "demo.cuc3l").read_text(encoding="utf-8")
    legacy = root / "有向换乘.cuc3l"
    legacy.write_text(source.replace("\nEND", "\nTRANSFER CENTRAL 0 1 45\n"
                                     "TRANSFER CENTRAL 1 0 240\nEND"), encoding="utf-8")
    city = request(process, "importLegacy", map=str(DATA / "demo.cuc4m"), lines=str(legacy))
    stations = {s["id"]: s["index"] for s in city["document"]["stations"]}
    package = root / "换乘.cuc5"
    directory = root / "换乘"
    snapshot = request(process, "snapshot")["snapshot"]
    request(process, "exportCuc5", path=str(package))
    request(process, "saveCity", path=str(directory))
    expected = [(45, 645), (240, 840)]
    ok = True
    for label, operation, fields in (
        ("legacy", None, {}),
        ("directory", "loadCity", {"path": str(directory)}),
        ("package", "importCuc5", {"path": str(package)}),
        ("snapshot", "loadSnapshot", {"snapshot": snapshot}),
    ):
        if operation:
            request(process, operation, **fields)
        actual = journeys(process, stations)
        print(f"{label}: {actual} expected {expected}")
        ok &= actual == expected
    old = request(process, "loadCity", path=str(DATA / "cities/demo"))
    stations = {s["id"]: s["index"] for s in old["document"]["stations"]}
    actual = journeys(process, stations)
    print(f"existing v5: {actual} expected [(120, 720), (120, 720)]")
    return ok and actual == [(120, 720), (120, 720)]


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp, subprocess.Popen(
        [str(Path(sys.argv[1]).resolve())], stdin=subprocess.PIPE,
        stdout=subprocess.PIPE, text=True, encoding="utf-8",
    ) as sidecar:
        try:
            if not json.loads(sidecar.stdout.readline())["ready"]:
                raise RuntimeError("sidecar did not start")
            passed = verify(sidecar, Path(temp))
        finally:
            sidecar.stdin.close()
        sys.exit(0 if sidecar.wait() == 0 and passed else 1)
