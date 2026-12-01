"""Verify multi-file city saves against actual sidecar processes and isolated directories."""

from hashlib import sha256
import os
from pathlib import Path
import signal
import sys
from tempfile import TemporaryDirectory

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
        retry = call("command", command=dict(op="renameLine", line=0, value="南港线"))["document"]
        assert not call("saveCity", path=str(city))["state"]["dirty"]
        with client(exe) as other:
            assert other("loadCity", path=str(city))["document"] == retry
        assert notes.read_text(encoding="utf-8") == "保留"
        print("Prior four SHA-256 digests, original document, extra file, first-save failure and retry verified.")


if __name__ == "__main__":
    with TemporaryDirectory() as tmp:
        if os.name == "posix":
            verify_write_failure(sys.argv[1], Path(tmp), "--baseline" in sys.argv)
