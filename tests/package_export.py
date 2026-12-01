"""Exercise package replacement and write failures in a temporary export directory."""

from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from library_import import client


def limit_file_size():
    import resource
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (96, 96))


def limited_export(executable, package):
    commands = ({"type":"newCity", "id":"limited", "name":"写入受限"},
                {"type":"exportCuc5", "path":str(package)})
    payload = "".join(json.dumps(cmd, ensure_ascii=False) + "\n" for cmd in commands)
    result = subprocess.run([executable], input=payload, capture_output=True, text=True,
                            preexec_fn=limit_file_size, check=True)
    return json.loads(result.stdout.splitlines()[-1])


def verify(executable, root, baseline):
    package = root / "河港 & 新线.cuc5"
    def export(name, target=package):
        with client(executable) as call:
            call("newCity", id="port", name=name)
            call("exportCuc5", path=str(target))
    def read_name(path):
        with client(executable) as call:
            return call("importCuc5", path=str(path))["state"]["meta"]["name"]
    export("首版")
    assert read_name(package) == "首版"
    digest = sha256(package.read_bytes()).hexdigest()
    if os.name == "posix":
        reply = limited_export(executable, package)
        intact = sha256(package.read_bytes()).hexdigest() == digest
        print("96-byte write limit: response ok =", reply["ok"], "original intact =", intact,
              "bytes after export =", package.stat().st_size)
        if baseline:
            assert reply["ok"] and not intact and package.stat().st_size == 96
            return
        assert not reply["ok"] and reply["error"] and intact and read_name(package) == "首版"
        early = root / "首次写满.cuc5"
        assert not limited_export(executable, early)["ok"] and not early.exists()
        assert set(root.iterdir()) == {package}
    assert not baseline, "Baseline reproduction requires POSIX file-size limits"
    export("重试")
    assert read_name(package) == "重试"
    if os.name == "posix":
        package.chmod(0o640)
        link = root / "指向城市包.cuc5"
        link.symlink_to(package.name)
        export("链接", link)
        assert link.is_symlink() and read_name(package) == "链接"
        assert package.stat().st_mode & 0o777 == 0o640
        link.unlink()
        previous = package.read_bytes()
        package.chmod(0o440)
        with client(executable) as call:
            call("newCity", name="只读")
            assert call("exportCuc5", ok=False, path=str(package))["error"]
        assert package.read_bytes() == previous
        package.chmod(0o640)
    if os.name == "nt":
        # An open CRT handle does not share deletion on Windows.
        with package.open("rb") as held, client(executable) as call:
            previous = held.read()
            call("newCity", name="持有句柄")
            assert call("exportCuc5", ok=False, path=str(package))["error"]
        assert package.read_bytes() == previous
        export("解锁重试")
        assert read_name(package) == "解锁重试"
    directory = root / "已有目录.cuc5"
    directory.mkdir()
    sentinel = directory / "保留"
    sentinel.write_text("untouched")
    with client(executable) as call:
        call("newCity", name="错误目标")
        assert call("exportCuc5", ok=False, path=str(directory))["error"]
    assert sentinel.read_text() == "untouched"
    with ThreadPoolExecutor(4) as pool:
        names = [f"提交-{i}" for i in range(16)]
        jobs = [pool.submit(export,name) for name in names]
        for job in jobs:
            if os.name != "nt":
                read_name(package)
            job.result()
    assert read_name(package) in names
    assert set(root.iterdir()) == {package, directory}
    print("First export, replacement, retry, directory preservation, concurrent publication and staging cleanup passed.")


if __name__ == "__main__":
    with TemporaryDirectory() as tmp:
        verify(sys.argv[1], Path(tmp), "--baseline" in sys.argv)
