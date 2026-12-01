"""Check production routes with python3 verify_timeline.py /path/to/uc_sidecar."""

import json
from pathlib import Path
import subprocess
import sys


def check_city(executable, city, trips):
    path = Path(__file__).resolve().parents[3] / "data/cities" / city
    stations = json.loads((path / "stations.cuc5s").read_text(encoding="utf-8"))["stations"]
    indices = {station["name"]: index for index, station in enumerate(stations)}
    requests = [dict(type="route", to=indices[end], departSec=hour, **{"from": indices[start]})
                for start, end, hour, _ in trips]
    result = subprocess.run([executable, "--city", str(path)], check=True,
                            input="".join(json.dumps(r) + "\n" for r in requests),
                            capture_output=True, text=True, encoding="utf-8")
    ready, *responses = map(json.loads, result.stdout.splitlines())
    assert ready["ready"] and len(responses) == len(trips)
    passed = True
    for (start, end, departure, expected), response in zip(trips, responses):
        assert response["ok"]
        options = response["routes"]
        totals = [route["totalSec"] for route in options]
        print(f"{city} {start} → {end} at {departure}: durations {totals}")
        passed &= totals == expected
        for route in options:
            legs = route["legs"]
            arrival = departure + route["totalSec"]
            actual = legs[-1]["alightTime"]
            print(f"  duration={route['totalSec']} arrival={arrival} last alight={actual}")
            passed &= actual == arrival
            passed &= route.get("departTime") == departure and route.get("arriveTime") == arrival
            passed &= sum(leg["alightTime"] - leg["boardTime"] for leg in legs) == route["rideSec"]
            passed &= all(leg["boardTime"] <= leg["alightTime"] for leg in legs)
            passed &= all(a["alightTime"] <= b["boardTime"] for a, b in zip(legs, legs[1:]))
            passed &= legs[0]["boardTime"] >= departure
    return passed


if __name__ == "__main__":
    ok = check_city(sys.argv[1], "hetin-landu", [
        ("锦岚中心", "鹤汀机场二号航站楼", 28800, [2973, 3835, 3868]),
        ("锦岚中心", "鹤汀机场二号航站楼", 43200, [3078, 3977.5, 4020.5]),
        ("风梳镇", "临川东站", 28800, [3502, 3862, 3896.5]),
    ])
    ok &= check_city(sys.argv[1], "demo", [("West", "South", 86340, [450])])
    sys.exit(0 if ok else 1)
