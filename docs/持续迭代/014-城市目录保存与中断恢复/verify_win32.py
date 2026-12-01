"""Drive the actual Windows sidecar and a handle that denies FILE_SHARE_DELETE under Wine."""

from contextlib import contextmanager
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


@contextmanager
def client(wine, sidecar):
    with subprocess.Popen([wine, sidecar], stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8") as p:
        assert json.loads(p.stdout.readline())["ready"]
        def call(kind, ok=True, **fields):
            p.stdin.write(json.dumps(dict(type=kind, **fields), ensure_ascii=False) + "\n")
            p.stdin.flush()
            result = json.loads(p.stdout.readline())
            assert result["ok"] == ok, result.get("error")
            return result
        try:
            yield call
        finally:
            p.stdin.close()
        assert p.wait() == 0


if __name__ == "__main__":
    wine, sidecar, holder = sys.argv[1:]
    with TemporaryDirectory() as tmp, client(wine, sidecar) as call:
        city = Path(tmp) / "河港 & 支线"
        target = "Z:" + city.as_posix()
        call("newCity", name="河港")
        for i in range(2):
            call("command", command=dict(op="addStation", name=f"站{i}", x=i*10, y=0))
        call("command", command=dict(op="createLine", name="原线", stops=[0,1]))
        call("saveCity", path=target)
        def hashes():
            return {p.name: sha256(p.read_bytes()).digest() for p in city.iterdir() if not p.name.startswith(".")}
        old = hashes()
        call("command", command=dict(op="renameStation", index=0, value="港口"))
        call("command", command=dict(op="renameLine", line=0, value="支线"))
        with subprocess.Popen([wine, holder, target + "/network.cuc5n"],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as lock:
            try:
                assert lock.stdout.readline().strip() == "held"
                reply = call("saveCity", ok=False, path=target)
                print("Win32 denied replacement of network.cuc5n:", reply["error"])
                assert "new-network.cuc5n" in reply["error"], reply
                assert "recovery:" not in reply["error"]
                assert not any((city / n).exists() for n in (".uc-city-stage", ".uc-city-publishing"))
                assert hashes() == old and call("document")["state"]["dirty"]
                with client(wine, sidecar) as other:
                    doc = other("loadCity", path=target)["document"]
                    assert doc["stations"][0]["name"] == "站0" and doc["lines"][0]["name"] == "原线"
            finally:
                lock.stdin.close()
            assert lock.wait() == 0
        call("saveCity", path=target)
        with client(wine, sidecar) as other:
            doc = other("loadCity", path=target)["document"]
            assert doc["stations"][0]["name"] == "港口" and doc["lines"][0]["name"] == "支线"
        assert not any((city / name).exists() for name in (".uc-city-stage", ".uc-city-publishing"))
        print("Four original hashes preserved while locked; independent Windows reader reopened original; unlock, retry and reopen returned both edits.")
