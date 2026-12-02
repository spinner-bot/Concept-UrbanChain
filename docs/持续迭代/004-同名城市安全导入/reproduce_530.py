"""Reproduce the 5.3.0 home import path on a temporary copy using the old core."""

from pathlib import Path
import re
import shutil
import sys
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(repo / "tests"))
from library_import import client, hashes


def old_home_id(name):
    return re.sub(r"[^a-zA-Z0-9._-]+", "-", name)


with TemporaryDirectory() as tmp, client(sys.argv[1]) as call:
    data = repo / "data"
    print("5.3.0 home IDs:", [(name, old_home_id(name)) for name in ("鹤汀兰都", "镜浦")])
    assert old_home_id("鹤汀兰都") == old_home_id("镜浦")
    target = Path(tmp) / old_home_id("city60")
    shutil.copytree(data / "cities/city60", target)
    call("loadCity", path=str(target))
    call("command", command=dict(op="renameStation", index=0, value="已保存的个人修改"))
    call("saveCity", path=str(target))
    before = hashes(target)
    call("importLegacy", map=str(data / "city60.cuc4m"), lines=str(data / "city60.cuc3l"),
         outDir=str(target), name="city60")
    after = hashes(target)
    assert before["stations.cuc5s"] != after["stations.cuc5s"]
    print("Previously edited stations.cuc5s before reimport:", before["stations.cuc5s"])
    print("Same file after reimport:", after["stations.cuc5s"])
    print("The saved station name was overwritten in the temporary city library.")
