"""Drive independent editing processes and kill them after acknowledged edits."""

from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from hashlib import sha256
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from service_periods import make_line


WINE_RUNNER = os.environ.get("UC_TEST_WINE")


def filesystem_path(path):
    return "Z:" + str(path) if WINE_RUNNER else str(path)


@contextmanager
def session(exe, drafts):
    with subprocess.Popen([WINE_RUNNER, exe] if WINE_RUNNER else [exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8",
                          env=dict(os.environ, UC_DRAFT_DIRECTORY=filesystem_path(drafts))) as process:
        try:
            assert json.loads(process.stdout.readline())["ready"]
            def call(kind, ok=True, **fields):
                for field in ("path", "library"):
                    if field in fields:
                        fields[field] = filesystem_path(fields[field])
                process.stdin.write(json.dumps(dict(type=kind, **fields), ensure_ascii=False) + "\n")
                process.stdin.flush()
                reply = json.loads(process.stdout.readline())
                if ok is not None:
                    assert reply["ok"] == ok, (kind, reply.get("error"))
                return reply
            yield process, call
        finally:
            if process.poll() is None:
                process.stdin.close()
                process.wait()


def hashes(city):
    return {p.name: sha256(p.read_bytes()).hexdigest() for p in city.iterdir() if p.is_file()}


def verify(exe, root, baseline):
    drafts, library = root / "用户草稿", root / "library"
    city = library / "city"
    with session(exe, drafts) as (process, call):
        original = make_line(call, city)["document"]
        before = hashes(city)
        changed = call("command", command=dict(op="renameLine", line=0, value="临港快线"))
        assert changed["state"]["dirty"]
        process.kill()
        process.wait()
    with session(exe, drafts) as (_, call):
        reopened = call("loadCity", path=str(city))["document"]
        assert reopened == original and hashes(city) == before
        listed = call("listDrafts", ok=not baseline)
        if baseline:
            assert "unknown request type" in listed["error"] and not drafts.exists()
            print("5.9.1: killed editing process after confirmed rename; reopening returned original; no recovery data or listing.")
            return
        record, = listed["drafts"]
        assert record["stationCount"] == 2 and record["lineCount"] == 1
        assert record["cityId"] == "city" and record["name"] == "两站测试线" and record["updatedAt"] > 0
        recovery = call("recoverDraft", key=record["key"], library=str(library), suffix="（恢复）")
        copy_id = recovery["cityId"]
        assert copy_id != "city" and (library / copy_id).is_dir()
        assert call("listDrafts")["drafts"] == []
        assert call("loadCity", path=str(library / copy_id))["document"] == changed["document"]
        assert hashes(city) == before
        print("Recovered confirmed, unsaved rename as an independent city with original-file hashes intact.")


def abandon(exe, drafts, label):
    with session(exe, drafts) as (process, call):
        call("newCity", id="untitled", name=label)
        call("command", command=dict(op="addStation", x=1, y=2, name=label))
        process.kill()
        process.wait()


def verify_lifetime(exe, root):
    drafts, library = root / "separate", root / "work"
    with session(exe, drafts) as (_, librarian), session(exe, drafts) as (one, first), session(exe, drafts) as (two, second):
        for call, name in ((first, "未命名甲"), (second, "未命名乙")):
            call("newCity", id="untitled", name=name)
            reply = call("command", command=dict(op="setNearestX", value=4))
            assert reply["state"]["dirty"] and not reply["recoveryWarning"]
        assert librarian("listDrafts")["drafts"] == []
        first_key = next(slot.name[6:] for slot in drafts.glob("draft-*")
                         if json.loads((slot / "city/manifest.json").read_bytes())["name"] == "未命名甲")
        for kind in ("discardDraft", "recoverDraft"):
            assert "in use" in librarian(kind, ok=False, key=first_key, library=str(library))["error"]
        one.kill()
        one.wait()
        item, = librarian("listDrafts")["drafts"]
        assert item["key"] == first_key and item["name"] == "未命名甲"
        two.kill()
        two.wait()
        assert len(librarian("listDrafts")["drafts"]) == 2
        for key in ("../untitled", "not-a-key", ""):
            librarian("discardDraft", ok=False, key=key)
        occupied = root / "file"
        occupied.write_bytes(b"keep")
        librarian("recoverDraft", ok=False, key=first_key, library=str(occupied))
        assert occupied.read_bytes() == b"keep" and len(librarian("listDrafts")["drafts"]) == 2
        # An existing user folder of the same name must survive publication.
        (library / "untitled-recovered").mkdir(parents=True)
        (library / "untitled-recovered/notes").write_bytes(b"user")
        copies = []
        for record in librarian("listDrafts")["drafts"]:
            result = librarian("recoverDraft", key=record["key"], library=str(library), suffix=" (copy)")
            copied = result["cityId"]
            assert copied not in ("untitled", "untitled-recovered") and copied not in copies
            copies.append(copied)
            assert librarian("loadCity", path=str(library / copied))["state"]["nearestX"] == 4
        assert (library / "untitled-recovered/notes").read_bytes() == b"user"
        assert librarian("listDrafts")["drafts"] == []
    with session(exe, drafts) as (_, call):
        call("newCity", id="fresh", name="新城")
        call("command", command=dict(op="addStation", x=0, y=0, name="A"))
        call("discardActiveDraft")
        assert not list(drafts.glob("draft-*"))
        call("command", command=dict(op="renameStation", index=0, value="B"))
        call("saveCity", path=str(root / "saved"))
        assert not list(drafts.glob("draft-*"))
        call("command", command=dict(op="renameStation", index=0, value="C"))
        call("saveCity", ok=False, path=str(occupied))
    with session(exe, drafts) as (_, call):
        record, = call("listDrafts")["drafts"]
        call("discardDraft", key=record["key"])
        assert not call("listDrafts")["drafts"]
        before = hashes(root / "saved")
        call("saveCity", ok=False, path=str(root / "saved"))
        assert hashes(root / "saved") == before
    print("Live editors hidden; independent sessions, new-city metadata, occupied names, save, discard and lost-core save guard passed.")


def verify_faults(exe, root):
    drafts, library = root / "faults", root / "recovered"
    for name in ("损坏", "可用"):
        abandon(exe, drafts, name)
    with session(exe, drafts) as (_, call):
        items = {r["name"]: r["key"] for r in call("listDrafts")["drafts"]}
        bad_slot = drafts / ("draft-" + items["损坏"])
        (bad_slot / "city/network.cuc5n").write_bytes(b"{broken")
        call("recoverDraft", ok=False, key=items["损坏"], library=str(library))
        assert not library.exists() and len(call("listDrafts")["drafts"]) == 2
        # Make retirement fail after successful publication, then retry the same restore.
        good_slot = drafts / ("draft-" + items["可用"])
        occupied = good_slot / "retired"
        occupied.mkdir()
        (occupied / "file").touch()
        call("recoverDraft", ok=False, key=items["可用"], library=str(library))
        copies = list(library.glob("*/manifest.json"))
        assert len(copies) == 1
        occupied.rename(root / "simulate-released")
        call("recoverDraft", key=items["可用"], library=str(library))
        assert list(library.glob("*/manifest.json")) == copies
        call("discardDraft", key=items["损坏"])
        assert call("listDrafts")["drafts"] == []
    unrelated = drafts / ("draft-" + "0" * 32)
    unrelated.mkdir()
    (unrelated / "notes").write_bytes(b"external")
    with session(exe, drafts) as (_, call):
        assert call("listDrafts")["drafts"] == []
        call("discardDraft", ok=False, key="0" * 32)
    assert list(unrelated.iterdir()) == [unrelated / "notes"]
    # A failed refresh must preserve the previous complete draft.
    with session(exe, drafts) as (process, call):
        call("newCity", name="最后可用草稿")
        call("command", command=dict(op="addStation", name="已保护", x=0, y=0))
        path, = drafts.glob("draft-*/city/network.cuc5n")
        path.chmod(0o444)
        try:
            changed = call("command", command=dict(op="renameStation", index=0, value="写满时"))
            assert changed["recoveryWarning"] and changed["document"]["stations"][0]["name"] == "写满时"
            process.kill()
            process.wait()
        finally:
            path.chmod(0o644)
    with session(exe, drafts) as (_, call):
        item, = call("listDrafts")["drafts"]
        saved = call("recoverDraft", key=item["key"], library=str(library))
        assert call("loadCity", path=str(library / saved["cityId"]))["document"]["stations"][0]["name"] == "已保护"
    # A regular file prevents creating the recovery root even under a privileged test runner.
    unavailable = root / "unavailable"
    unavailable.write_bytes(b"keep")
    with session(exe, unavailable) as (process, call):
        call("newCity", name="写入受限")
        changed = call("command", command=dict(op="addStation", name="A", x=0, y=0))
        assert changed["ok"] and changed["recoveryWarning"] and changed["state"]["dirty"]
        unavailable.rename(root / "original-file")
        changed = call("command", command=dict(op="renameStation", index=0, value="恢复写入"))
        assert not changed["recoveryWarning"]
        process.kill()
        process.wait()
    with session(exe, unavailable) as (_, call):
        item, = call("listDrafts")["drafts"]
    def restore():
        with session(exe, unavailable) as (_, call):
            try:
                return call("recoverDraft", key=item["key"], library=str(library))["cityId"]
            except AssertionError as failure:
                assert "no longer available" in str(failure)
                return None
    with ThreadPoolExecutor(2) as pool:
        copies = list(pool.map(lambda _: restore(), range(2)))
    assert sum(c is not None for c in copies) == 1
    print("Corrupt snapshot isolated; interrupted restore reused its receipt; warning and retry preserved edits; concurrent restore published once.")


def verify_planning(exe, root):
    source = Path(__file__).resolve().parents[1] / "archive/legacy-cities/cities/demo"
    drafts, library = root / "plans", root / "copies"
    for mode in ("applyPlan", "applyPreview", "plan"):
        with session(exe, drafts) as (process, call):
            original = call("loadCity", path=str(source))["document"]
            token = call("preparePlan", speed="full", maxLines=3)["proposalId"]
            call("planPreview", speed="full", maxLines=3)
            assert not list(drafts.glob("draft-*"))
            changed = call(mode, **({"proposalId": token} if mode == "applyPlan" else
                                   {"speed": "full", "maxLines": 3} if mode == "plan" else {}))
            assert changed["state"]["dirty"] and not changed["recoveryWarning"]
            assert call("command", command={"op": "undo"})["document"] == original
            restored = call("command", command={"op": "redo"})["document"]
            process.kill()
            process.wait()
        with session(exe, drafts) as (_, call):
            item, = call("listDrafts")["drafts"]
            copy = call("recoverDraft", key=item["key"], library=str(library))
            assert call("loadCity", path=str(library / copy["cityId"]))["document"] == restored
    print("Planning preview made no draft; accepted proposal, applied preview, direct plan and undo/redo recovered correctly.")


if __name__ == "__main__":
    with TemporaryDirectory() as tmp:
        baseline = "--baseline" in sys.argv
        verify(sys.argv[1], Path(tmp), baseline)
        if not baseline:
            verify_lifetime(sys.argv[1], Path(tmp))
            verify_faults(sys.argv[1], Path(tmp))
            verify_planning(sys.argv[1], Path(tmp))
