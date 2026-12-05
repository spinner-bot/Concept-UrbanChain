"""Check city-library import through the desktop protocol in an isolated library."""

from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from hashlib import sha256
import json
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from threading import Barrier


@contextmanager
def client(executable, **process_options):
    with subprocess.Popen([str(executable)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          encoding="utf-8", **process_options) as process:
        try:
            assert json.loads(process.stdout.readline())["ready"]

            def call(kind, ok=True, **fields):
                process.stdin.write(json.dumps({"type": kind, **fields}, ensure_ascii=False) + "\n")
                process.stdin.flush()
                reply = json.loads(process.stdout.readline())
                assert reply["ok"] is ok, (kind, reply.get("error"))
                return reply

            yield call
        finally:
            process.stdin.close()
        assert process.wait() == 0


def hashes(directory):
    return {path.name: sha256(path.read_bytes()).hexdigest() for path in directory.iterdir()}


def check(executable, root):
    source = Path(__file__).resolve().parents[1]
    data = source / "data"
    archive = source / "archive/legacy-cities"
    library = root / "cities"
    existing = library / "city60"
    shutil.copytree(archive / "cities/city60", existing)
    package = root / "北港 #1 & 支线+.cuc5"
    shutil.copyfile(data / "鹤汀兰都.cuc5", package)
    original_package = sha256(package.read_bytes()).digest()
    legacy = dict(path=str(archive / "legacy/city60.cuc4m"), lines=str(archive / "legacy/city60.cuc3l"),
                  format="legacy", library=str(library))
    fields = dict(path=str(package), library=str(library), format="package")
    with client(executable) as call:
        call("loadCity", path=str(existing))
        call("command", command=dict(op="renameStation", index=0, value="保留的城市站名"))
        call("saveCity", path=str(existing))
        original_files = hashes(existing)
        existing_copy = call("importToLibrary", **legacy)
        assert existing_copy["state"]["meta"]["id"] == "city60 (2)"
        assert existing_copy["state"]["meta"]["name"] == "city60"
        assert existing_copy["state"]["stationCount"] == json.loads((existing / "manifest.json").read_bytes())["stationCount"]
        assert hashes(existing) == original_files
        renamed = library / package.stem
        renamed.mkdir()
        (renamed / "notes").write_text("keep", encoding="utf-8")
        occupied = library / (package.stem + " (2)")
        occupied.write_bytes(b"reserved")
        barrier = Barrier(2)

        def import_package(_):
            with client(executable) as other:
                barrier.wait(timeout=15)
                return other("importToLibrary", **fields)

        with ThreadPoolExecutor(max_workers=2) as pool:
            copies = list(pool.map(import_package, range(2)))
        ids = {reply["state"]["meta"]["id"] for reply in copies}
        assert ids == {package.stem + " (3)", package.stem + " (4)"}, ids
        for reply in copies:
            state = reply["state"]
            assert state["meta"]["name"] == "鹤汀兰都" and not state["dirty"]
            reopened = call("loadCity", path=str(library / state["meta"]["id"]))
            assert reopened["state"] == state and reopened["document"] == reply["document"]
            assert call("route", **{"from": 0, "to": 1, "departSec": 28800})["routes"]
        assert (renamed / "notes").read_bytes() == b"keep" and occupied.read_bytes() == b"reserved"
        print("Concurrent imports reserved distinct copies:", sorted(ids))
        other_name = root / "镜浦.cuc5"
        shutil.copyfile(package, other_name)
        assert call("importToLibrary", **{**fields, "path": str(other_name)})["state"]["meta"]["id"] == "镜浦"
        call("loadCity", path=str(archive / "cities/demo"))
        saved = call("command", command=dict(op="renameStation", index=0, value="未保存"))
        proposal = call("preparePlan", speed="full")
        names_before = set(library.iterdir())
        bad = root / "无效.cuc5"
        bad.write_bytes(b"invalid")
        for changed in (dict(path=str(bad)), dict(library=str(occupied)), dict(format="unknown"),
                        dict(library=""), dict(path="")):
            call("importToLibrary", ok=False, **{**fields, **changed})
            current = call("document")
            assert saved["document"] == current["document"] and saved["state"] == current["state"]
        assert set(library.iterdir()) == names_before
        call("applyPlan", proposalId=proposal["proposalId"])
        proposal = call("preparePlan", speed="full")
        call("planPreview", speed="full")
        call("importToLibrary", **legacy)
        call("applyPlan", ok=False, proposalId=proposal["proposalId"])
        call("applyPreview", ok=False)
        assert hashes(existing) == original_files
        assert sha256(package.read_bytes()).digest() == original_package
        print("Original city files and source package SHA-256 unchanged; failed imports kept unsaved edits and proposal.")


if __name__ == "__main__":
    with TemporaryDirectory() as temporary:
        check(Path(sys.argv[1]), Path(temporary))
