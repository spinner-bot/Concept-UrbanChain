"""Measure acknowledged edits with and without draft publication on the same executable."""
import argparse
from pathlib import Path
from statistics import median
import sys
from tempfile import TemporaryDirectory
from time import perf_counter

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tests"))
from library_import import client
import os

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("core")
    parser.add_argument("city", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as tmp:
        base = dict(os.environ)
        base.pop("UC_DRAFT_DIRECTORY", None)
        for scenario in ("normal", "drafts"):
            env = base.copy()
            if scenario == "drafts":
                env["UC_DRAFT_DIRECTORY"] = tmp
            with client(args.core, env=env) as call:
                loaded = call("loadCity", path=str(args.city))
                samples = []
                for i in range(35):
                    start = perf_counter()
                    reply = call("command", command=dict(op="renameStation", index=0, value="评估站-" + str(i)))
                    assert not reply.get("recoveryWarning")
                    elapsed = (perf_counter() - start) * 1000
                    if i >= 5:
                        samples.append(elapsed)
                print(f"{scenario}: {loaded['state']['stationCount']} stations, {loaded['state']['lineCount']} lines; "
                      f"30 acknowledged edits after 5 warmups; median {median(samples):.2f} ms, "
                      f"p95 {sorted(samples)[28]:.2f} ms; local filesystem.")
