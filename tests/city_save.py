"""Verify multi-file city saves against actual sidecar processes and isolated directories."""

from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory
from threading import Barrier

sys.dont_write_bytecode = True
from library_import import client
from service_periods import make_line

FILES = ("map.cuc5m", "stations.cuc5s", "network.cuc5n", "manifest.json")


def digests(city):
    return {name: sha256((city / name).read_bytes()).hexdigest() for name in FILES}


def limit_file_size():
    import resource
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (1024, 1024))


def verify_write_failure(exe, root, baseline):
    city = root / "南港 & 支线"
    with client(exe) as call:
        original = make_line(call, city)["document"]
    before = digests(city)
    notes = city / "设计说明.txt"
    notes.write_text("保留", encoding="utf-8")
    with client(exe, preexec_fn=limit_file_size) as call:
        call("loadCity", path=str(city))
        call("command", command=dict(op="renameStation", index=0, value="港口站"))
        changed = call("command", command=dict(op="renameLine", line=0, value="南" * 600))
        reply = call("saveCity", ok=False, path=str(city))
        assert reply["error"]
        pending = call("document")
        assert pending["state"]["dirty"] and pending["document"] == changed["document"]
        after = digests(city)
        modified = [name for name in FILES if before[name] != after[name]]
        with client(exe) as other:
            reopened = other("loadCity", ok=not baseline, path=str(city))
        print("1024-byte file limit: returned failure, dirty edits retained, changed files =", modified,
              "reopened =", reopened["ok"])
        if baseline:
            assert modified == ["stations.cuc5s", "network.cuc5n"]
            return
        assert before == after and reopened["document"] == original
        first = root / "first"
        call("saveCity", ok=False, path=str(first))
        assert all(not (first / name).exists() for name in FILES)
        package = root / "import.cuc5"
        with client(exe) as other:
            other("loadCity", path=str(city))
            other("command", command=dict(op="renameLine", line=0, value="南" * 600))
            other("exportCuc5", path=str(package))
        library = root / "library"
        dest = dict(path=str(package), library=str(library), format="package")
        call("importToLibrary", ok=False, **dest)
        assert not list(library.iterdir())
        assert call("document")["document"] == changed["document"]
        with client(exe) as other:
            assert other("importToLibrary", **dest)["state"]["meta"]["id"] == "import"
        retry = call("command", command=dict(op="renameLine", line=0, value="南港线"))["document"]
        assert not call("saveCity", path=str(city))["state"]["dirty"]
        with client(exe) as other:
            assert other("loadCity", path=str(city))["document"] == retry
        assert notes.read_text(encoding="utf-8") == "保留"
        print("Prior four SHA-256 digests, original document, extra file, first-save failure and retry verified.")


def make_revision(call, label):
    call("newCity", id="city", name=label)
    call("command", command=dict(op="addElement", element=dict(type="place", name=label, points=[[0, 0]])))
    for index in range(2):
        call("command", command=dict(op="addStation", name=f"{label}-{index}", x=index * 10, y=0))
    call("command", command=dict(op="createLine", name=label, stops=[0, 1]))
    return call("document")["document"]


def check_revision(call, city):
    reply = call("loadCity", path=str(city))
    label = reply["state"]["meta"]["name"]
    document = reply["document"]
    assert document["elements"][0]["name"] == label
    assert document["lines"][0]["name"] == label
    assert [s["name"] for s in document["stations"]] == [f"{label}-0", f"{label}-1"]
    return label


def verify_readonly_legacy(exe, root):
    city = root / "legacy"
    with client(exe) as call:
        make_revision(call, "只读旧城")
        call("saveCity", path=str(city))
    (city / ".uc-city.lock").unlink()
    for name in FILES:
        (city / name).chmod(0o444)
    city.chmod(0o555)
    try:
        with client(exe) as call:
            assert check_revision(call, city) == "只读旧城"
        assert {p.name for p in city.iterdir()} == set(FILES)
    finally:
        city.chmod(0o755)
    print("Read-only legacy city opened without creating files.")


def verify_concurrent(exe, root):
    city = root / "shared"
    with client(exe) as call:
        make_revision(call, "initial")
        call("saveCity", path=str(city))
    (city / ".uc-city.lock").unlink()  # A legacy directory, including its first concurrent save.
    with client(exe) as call:
        assert check_revision(call, city) == "initial"
    assert {p.name for p in city.iterdir()} == set(FILES)
    barrier = Barrier(5)

    def writer(i):
        with client(exe) as call:
            barrier.wait(timeout=30)
            for revision in range(12):
                make_revision(call, f"writer{i}/{revision}")
                call("saveCity", path=str(city))

    def reader():
        with client(exe) as call:
            barrier.wait(timeout=30)
            for _ in range(100):
                check_revision(call, city)

    with ThreadPoolExecutor(5) as pool:
        jobs = [pool.submit(writer, i) for i in range(2)] + [pool.submit(reader) for _ in range(3)]
        for job in jobs:
            job.result()
    with client(exe) as call:
        assert check_revision(call, city) in ("writer0/11", "writer1/11")
    assert {p.name for p in city.iterdir()} == set(FILES) | {".uc-city.lock"}
    print("Three independent readers, 300 loads, two writers and 24 saves: every document matched its manifest.")


def verify_paths(exe, root):
    city = root / "paths"
    with client(exe) as call:
        make_revision(call, "原版")
        call("saveCity", path=str(city))
        notes = city / "notes"
        notes.write_bytes(b"user")
        before = digests(city)
        make_revision(call, "更新")
        blocked = city / "network.cuc5n"
        if os.name == "posix":
            blocked.chmod(0o440)
            try:
                call("saveCity", ok=False, path=str(city))
            finally:
                blocked.chmod(0o640)
        else:
            with blocked.open("rb"):
                call("saveCity", ok=False, path=str(city))
        assert digests(city) == before
        if os.name == "posix":
            outside = root / "linked-network"
            blocked.rename(outside)
            blocked.symlink_to(outside)
        call("saveCity", path=str(city))
        assert check_revision(call, city) == "更新" and notes.read_bytes() == b"user"
        if os.name == "posix":
            assert blocked.is_symlink() and outside.stat().st_mode & 0o777 == 0o640
        collision = city / ".uc-city-stage"
        collision.mkdir()
        (collision / "user.txt").write_bytes(b"keep")
        make_revision(call, "another")
        call("saveCity", ok=False, path=str(city))
        assert (collision / "user.txt").read_bytes() == b"keep"
        assert check_revision(call, city) == "更新"
        collision.rename(city / ".uc-city-publishing")
        assert check_revision(call, city) == "更新"
        call("saveCity", ok=False, path=str(city))
        assert (city / ".uc-city-publishing" / "user.txt").read_bytes() == b"keep"
    print("Access failure, retry, reserved-name collision and user attachments verified.")


def verify_interrupts(exe, root, probe):
    old, updated = root / "old", root / "updated"
    for city, label in ((old, "原版"), (updated, "新版")):
        with client(exe) as call:
            make_revision(call, label)
            call("saveCity", path=str(city))
            # Reopened v5 cities serialize undirected supplemental edges in station order.
            call("loadCity", path=str(city))
            call("saveCity", path=str(city))
    env = dict(os.environ, LD_PRELOAD=str(Path(probe).resolve()))
    checkpoints = [("/.uc-city-stage", None, False)]
    checkpoints += [("new-" + name, None, name == "manifest.json") for name in FILES]
    checkpoints += [("restore-map.cuc5m", "new-network.cuc5n", False)]
    for i, (exit_after, deny, committed) in enumerate(checkpoints):
        city = root / f"interrupt-{i}"
        shutil.copytree(old, city)
        sequence = [{"type": "loadCity", "path": str(updated)}, {"type": "saveCity", "path": str(city)}]
        payload = "".join(json.dumps(op) + "\n" for op in sequence)
        result = subprocess.run([exe], input=payload, capture_output=True, text=True,
                                env=dict(env, UC_QA_EXIT_AFTER_RENAME=exit_after, UC_QA_DENY_RENAME=deny or ""))
        assert result.returncode == 91, (exit_after, result.returncode, result.stderr)
        with client(exe) as call:
            if exit_after == "new-network.cuc5n" and os.geteuid() != 0:
                lock_file = city / ".uc-city.lock"
                previous_mode = lock_file.stat().st_mode & 0o777
                lock_file.chmod(0o444)
                try:
                    assert check_revision(call, city) == "原版"
                    assert (city / ".uc-city-publishing").is_dir()
                finally:
                    lock_file.chmod(previous_mode)
            label = check_revision(call, city)
            assert label == ("新版" if committed else "原版")
            assert digests(city) == digests(updated if committed else old)
            assert not (city / ".uc-city-publishing").exists()
            call("saveCity", path=str(city))
        assert digests(city) == digests(updated if committed else old)
        assert not any((city / path).exists() for path in (".uc-city-stage", ".uc-city-publishing"))
        print(f"Exited after rename {exit_after}: reopened {label}; resaved all four original-format files.")
    first = root / "interrupted-first-save"
    messages = [dict(type="loadCity", path=str(updated)), dict(type="saveCity", path=str(first))]
    result = subprocess.run([exe], input="".join(json.dumps(m) + "\n" for m in messages),
                            capture_output=True, text=True, env=dict(env, UC_QA_EXIT_AFTER_RENAME="new-stations.cuc5s"))
    assert result.returncode == 91 and not (first / "manifest.json").exists()
    with client(exe) as call:
        call("loadCity", ok=False, path=str(first))
        call("loadCity", path=str(updated))
        call("saveCity", path=str(first))
        assert check_revision(call, first) == "新版"
    print("Interrupted first save stayed out of the library; the next save completed in the same directory.")
    # Return an ordinary OS permission error after two installs, without killing the writer.
    before = digests(old)
    with client(exe, env=dict(env, UC_QA_DENY_RENAME="new-network.cuc5n")) as call:
        call("loadCity", path=str(updated))
        call("saveCity", ok=False, path=str(old))
    assert digests(old) == before and not (old / ".uc-city-publishing").exists()
    print("Late publication failure rolled back the two installed components before returning.")


if __name__ == "__main__":
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        baseline = "--baseline" in sys.argv
        if os.name == "posix":
            verify_write_failure(sys.argv[1], root, baseline)
        if not baseline:
            if os.name == "posix":
                verify_readonly_legacy(sys.argv[1], root)
            verify_paths(sys.argv[1], root)
            verify_concurrent(sys.argv[1], root)
            if len(sys.argv) > 2:
                verify_interrupts(sys.argv[1], root, sys.argv[2])
