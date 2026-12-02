"""Compare undo/redo, disk, session metadata and recovery records across savepoints."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from recovery_drafts import hashes, session
from service_periods import make_line


def check_state(reply, dirty, undo, redo):
    state = reply["state"]
    assert (state["dirty"],state["canUndo"],state["canRedo"]) == (dirty,undo,redo), state
    for field in ("nearestX","lineCount","stationCount"):
        assert state["meta"][field] == state[field], (field,state)
    return reply


def actions(call):
    def edit(operation, ok=True, **fields):
        return call("command",ok=ok,command=dict(op=operation,**fields))
    return edit


def check_history(exe, root):
    city, drafts = root/"city",root/"drafts"
    with session(exe,drafts) as (_,call):
        edit = actions(call)
        original = check_state(make_line(call,city),False,False,False)["document"]
        before = hashes(city)
        changed = check_state(edit("renameStation",index=0,value="北港"),True,True,False)["document"]
        assert check_state(edit("undo"),False,False,True)["document"] == original
        for op,fields in [("setNearestX",dict(value=1)),("renameStation",dict(index=0,value="东站")),
                          ("moveStation",dict(index=0,x=0,y=0))]:
            assert check_state(edit(op,**fields),False,False,True)["document"] == original
        for bad in (0, -1, 1.5, 2**31, "2", None):
            edit("setNearestX",ok=False,value=bad)
            check_state(call("document"),False,False,True)
        assert edit("undo",ok=False)["error"] == "no edit to undo"
        assert hashes(city) == before
        assert check_state(edit("redo"),True,True,False)["document"] == changed
        check_state(call("saveCity",path=city),False,True,False)
        saved = hashes(city)
        assert check_state(edit("undo"),True,False,True)["document"] == original
        assert check_state(edit("redo"),False,True,False)["document"] == changed
        check_state(edit("undo"),True,False,True)
        branch = check_state(edit("renameStation",index=0,value="另一个北港"),True,True,False)["document"]
        assert branch != changed and hashes(city) == saved
        # The abandoned saved revision had exactly the same undo depth as this branch.
        blocked = root/"occupied"
        blocked.write_text("keep")
        call("saveCity",ok=False,path=blocked)
        check_state(call("document"),True,True,False)
        assert check_state(edit("undo"),True,False,True)["document"] == original
        check_state(edit("redo"),True,True,False)
        check_state(call("saveCity",path=city),False,True,False)
        assert check_state(call("loadCity",path=city),False,False,False)["document"] == branch
        assert blocked.read_text() == "keep"
    print("History restored the saved version in both directions. Branch at identical depth stayed dirty; failed save preserved the actual savepoint and disk files.")


def check_metadata(exe, root):
    city = root/"nearest"
    with session(exe,root/"metadata-drafts") as (_,call):
        edit = actions(call)
        make_line(call,city)
        edit("addStation",name="南站",x=20,y=0)
        call("saveCity",path=city)
        old = check_state(call("loadCity",path=city),False,False,False)
        assert old["state"]["edgeCount"] == 2
        added = check_state(edit("setNearestX",value=2),True,True,False)
        assert added["addedEdges"] == 1
        assert (added["state"]["edgeCount"],added["state"]["nearestX"]) == (3,2)
        assert check_state(edit("undo"),False,False,True)["document"] == old["document"]
        # addEdge fails inside Map::addEdge after a tentative undo snapshot.
        edit("addEdge",ok=False,**{"from":0,"to":2,"unitCost":-1})
        check_state(call("document"),False,False,True)
        assert check_state(edit("redo"),True,True,False)["document"] == added["document"]
        call("saveCity",path=city)
        meta_only = check_state(edit("setNearestX",value=8),True,True,False)
        assert meta_only["addedEdges"] == 0
        assert meta_only["document"] == added["document"] and meta_only["state"]["nearestX"] == 8
        assert check_state(edit("undo"),False,True,True)["state"]["nearestX"] == 2
        assert check_state(edit("undo"),True,False,True)["state"]["nearestX"] == 1
        assert check_state(edit("redo"),False,True,True)["state"]["nearestX"] == 2
        assert check_state(edit("redo"),True,True,False)["state"]["nearestX"] == 8
        snapshot = call("snapshot")["snapshot"]
        for key in ("stations","manifest"):
            assert json.loads(snapshot[key])["nearestX"] == 8
        call("saveCity",path=city)
        reopened = check_state(call("loadCity",path=city),False,False,False)
        assert reopened["state"]["nearestX"] == 8 and reopened["document"] == added["document"]
    print("Nearest-count and new edges undo in one step; a metadata-only change also undoes. Failed edge edit preserved redo. Snapshot, manifest, station file and reopened city agree.")


def check_recovery(exe, root):
    city, drafts = root/"recover",root/"history-recovery"
    with session(exe,drafts) as (process,call):
        edit = actions(call)
        make_line(call,city)
        edit("renameStation",index=0,value="临时")
        check_state(edit("undo"),False,False,True)
        process.kill()
        process.wait()
    with session(exe,drafts) as (process,call):
        assert call("listDrafts")["drafts"] == []
        call("loadCity",path=city)
        edit = actions(call)
        edit("setNearestX",value=5)
        call("saveCity",path=city)
        assert check_state(edit("undo"),True,False,True)["state"]["nearestX"] == 1
        process.kill()
        process.wait()
    with session(exe,drafts) as (_,call):
        draft, = call("listDrafts")["drafts"]
        result = call("recoverDraft",key=draft["key"],library=root/"copies",suffix="（恢复）")
        copy = call("loadCity",path=root/"copies"/result["cityId"])
        assert copy["state"]["nearestX"] == 1
        assert call("loadCity",path=city)["state"]["nearestX"] == 5
    print("Forced core exit at the savepoint left no recovery entry. Away from the savepoint it recovered the undone setting independently, retaining the saved source.")


if __name__ == "__main__":
    with TemporaryDirectory() as temp:
        for check in (check_history,check_metadata,check_recovery):
            check(sys.argv[1],Path(temp))
