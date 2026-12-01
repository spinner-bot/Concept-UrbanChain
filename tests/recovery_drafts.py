"""Drive independent editing processes and kill them after acknowledged edits."""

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


@contextmanager
def session(exe, drafts):
    with subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8",
                          env=dict(os.environ, UC_DRAFT_DIRECTORY=str(drafts))) as process:
        try:
            assert json.loads(process.stdout.readline())["ready"]
            def call(kind, ok=True, **fields):
                process.stdin.write(json.dumps(dict(type=kind, **fields), ensure_ascii=False) + "\n")
                process.stdin.flush()
                reply = json.loads(process.stdout.readline())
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
        assert record["cityId"] == "city" and record["name"] == "两站测试线" and record["updatedAt"] > 0
        recovery = call("recoverDraft", key=record["key"], library=str(library), suffix="（恢复）")
        copy_id = recovery["cityId"]
        assert copy_id != "city" and (library / copy_id).is_dir()
        assert call("listDrafts")["drafts"] == []
        assert call("loadCity", path=str(library / copy_id))["document"] == changed["document"]
        assert hashes(city) == before
        print("Recovered unacknowledged-to-disk rename as an independent city with original-file hashes intact.")


if __name__ == "__main__":
    with TemporaryDirectory() as tmp:
        verify(sys.argv[1], Path(tmp), "--baseline" in sys.argv)
