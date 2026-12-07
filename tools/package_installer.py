#!/usr/bin/env python3
"""Copy the NSIS setup into out/ with the release name and print its SHA-256."""

from __future__ import annotations

import shutil
import sys
from hashlib import sha256
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STAGE = Path(r'F:/dev-tools/build/uc-installer')
NAME = 'Concept UrbanChain 概念都市链 v5.23.1-setup.exe'


def main() -> int:
    source = STAGE / NAME
    if not source.is_file():
        print(f'[installer] missing setup: {source}', file=sys.stderr)
        return 1
    target = ROOT / 'out' / NAME
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)
    print(f'{sha256(target.read_bytes()).hexdigest()}  {target}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
