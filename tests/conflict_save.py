"""Verify optimistic concurrency using real independent cores and on-disk city files."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from threading import Barrier

sys.dont_write_bytecode = True
from recovery_drafts import hashes, session
from service_periods import make_line

CONFLICT = "city changed on disk"


def check(exe, root):
    library, drafts = root/"城市 工作库", root/"草稿"
    city = library/"city"
    with session(exe,drafts) as (_,one), session(exe,drafts) as (_,two):
        make_line(one,city)
        one("loadCity",path=city)
        two("loadCity",path=city)
        one("command",command=dict(op="renameLine",line=0,value="第一窗口"))
        one("saveCity",path=city)
        latest = hashes(city)
        changes = two("command",command=dict(op="setNearestX",value=7))["document"]
        failed = two("saveCity",ok=False,path=city)
        assert failed["error"] == CONFLICT and failed["state"]["dirty"] and failed["state"]["canUndo"]
        assert two("document")["document"] == changes and hashes(city) == latest
        two("command",command=dict(op="undo"))
        two("command",command=dict(op="redo"))
        assert two("saveCity",ok=False,path=city)["error"] == CONFLICT
        reserved = library/"city-copy"
        reserved.mkdir()
        (reserved/"notes").write_text("keep")
        assert two("saveConflictCopy",ok=False,library=root/"offline")["state"]["dirty"]
        assert not (root/"offline").exists()
        reply = two("saveConflictCopy",library=library,suffix="（编辑副本）")
        saved = reply["state"]
        copy = library/saved["meta"]["id"]
        assert copy.name == "city-copy (2)" and saved["meta"]["name"].endswith("（编辑副本）")
        assert not saved["dirty"] and (reserved/"notes").read_text() == "keep"
        two("command",command=dict(op="setNearestX",value=8))
        two("saveCity",path=copy)
        assert hashes(city) == latest
        assert one("loadCity",path=city)["document"]["lines"][0]["name"] == "第一窗口"
        reopened = one("loadCity",path=copy)
        assert reopened["document"]["lines"][0]["name"] == "东西线" and reopened["state"]["nearestX"] == 8
        # A content change with the same size and timestamps must still be detected.
        network = copy/"network.cuc5n"
        times = network.stat()
        before = network.read_bytes()
        after = before.replace("东西线".encode(), "南北线".encode())
        assert before != after and len(before) == len(after)
        network.write_bytes(after)
        os.utime(network, ns=(times.st_atime_ns, times.st_mtime_ns))
        assert two("saveCity",ok=False,path=copy)["error"] == CONFLICT and network.read_bytes() == after
        network.write_bytes(before)
        two("saveCity",path=copy)
        two("loadCity",path=str(copy)+"/")
        # Loading a missing city must not change the base of the last successful load.
        two("loadCity",ok=False,path=root/"missing")
        moved = root/"moved"
        copy.rename(moved)
        assert two("saveCity",ok=False,path=copy)["error"] == CONFLICT and not copy.exists()
        moved.rename(copy)
        two("saveCity",path=copy)
        # A brand-new UI document explicitly requests that its ID be unused.
        two("newCity",id="city",name="同号新建")
        assert two("saveCity",ok=False,path=city,newOnly=True)["error"] == CONFLICT
        assert hashes(city) == latest
        other = root/"其他库"/"city"
        two("saveCity",path=other,newOnly=True)
        assert two("loadCity",path=other)["state"]["meta"]["name"] == "同号新建"
    print("Sequential stale save, dirty and undo/redo, reserved copy ID, failed copy retry, independent subsequent save, same-size same-time external change, moved source, new-ID collision and separate library all passed.")


def interrupted(exe, root):
    drafts, library = root/"crash-drafts", root/"crash-library"
    city = library/"city"
    with session(exe,drafts) as (_,first), session(exe,drafts) as (process,second):
        make_line(first,city)
        second("loadCity",path=city)
        first("command",command=dict(op="renameLine",line=0,value="已保存"))
        first("saveCity",path=city)
        before = hashes(city)
        second("command",command=dict(op="renameLine",line=0,value="冲突草稿"))
        assert second("saveCity",ok=False,path=city)["error"] == CONFLICT
        process.kill()
        process.wait()
    with session(exe,drafts) as (_,again):
        record, = again("listDrafts")["drafts"]
        restored = again("recoverDraft",key=record["key"],library=library,suffix="（恢复）")
        assert again("loadCity",path=library/restored["cityId"])["document"]["lines"][0]["name"] == "冲突草稿"
        assert again("listDrafts")["drafts"] == [] and hashes(city) == before
    print("Killing a workspace after a rejected save retained its independent recovery draft and the other window's saved version.")


def race(exe, root):
    city = root/"legacy"/"city"
    with session(exe,root/"drafts") as (_,call):
        make_line(call,city)
    (city/".uc-city.lock").unlink()
    barrier = Barrier(2)
    def writer(name):
        with session(exe,root/"drafts") as (_,call):
            call("loadCity",path=city)
            call("command",command=dict(op="renameLine",line=0,value=name))
            barrier.wait(timeout=30)
            reply = call("saveCity",ok=None,path=city)
            if not reply["ok"]:
                assert reply["error"] == CONFLICT and reply["state"]["dirty"]
                return None
            return name
    with ThreadPoolExecutor(2) as pool:
        winners = list(filter(None,pool.map(writer,("甲线路","乙线路"))))
    assert len(winners) == 1, winners
    with session(exe,root/"drafts") as (_,call):
        assert call("loadCity",path=city)["document"]["lines"][0]["name"] == winners[0]
    print("Two legacy-directory readers raced their first write. Exactly one save succeeded, the other retained its edits, and the reopened file matched the winning window.")


if __name__ == "__main__":
    with TemporaryDirectory() as temp:
        check(sys.argv[1],Path(temp))
        race(sys.argv[1],Path(temp))
        interrupted(sys.argv[1],Path(temp))
