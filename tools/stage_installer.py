#!/usr/bin/env python3
"""Stage installer inputs in an ASCII directory for makensis.

The NSIS `File` command handles absolute Windows paths with backslashes but
not forward slashes; keeping the staging directory ASCII also avoids any
code-page surprises when the repository path contains Chinese characters.
"""

from __future__ import annotations

import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STAGE = Path(r'F:/dev-tools/build/uc-installer')

HOST_CANDIDATES = [
    Path(r'F:/dev-tools/build/uc-tauri/release/Concept UrbanChain.exe'),
    ROOT / 'web/src-tauri/target/release/Concept UrbanChain.exe',
]


def main() -> int:
    host = next((path for path in HOST_CANDIDATES if path.is_file()), None)
    if host is None:
        print('[installer] Tauri release host not found. Run: npm run tauri build -- --no-bundle', file=sys.stderr)
        return 1

    required = {
        ROOT / 'build/uc_sidecar.exe': STAGE / 'uc_sidecar.exe',
        ROOT / 'docs/独立桌面.md': STAGE / 'README.md',
        ROOT / 'data/鹤汀兰都.cuc5': STAGE / 'example.cuc5',
        ROOT / 'web/src-tauri/icons/installer.ico': STAGE / 'installer.ico',
    }
    for source in required:
        if not source.is_file():
            print(f'[installer] missing input: {source}', file=sys.stderr)
            return 1

    (STAGE / 'data').mkdir(parents=True, exist_ok=True)
    shutil.copyfile(host, STAGE / 'host.exe')
    for source, target in required.items():
        shutil.copyfile(source, target)

    # Seed the example into the user's city library on first install.
    example = ROOT / 'data/cities/hetin-landu'
    example_target = STAGE / 'example-city'
    example_target.mkdir(parents=True, exist_ok=True)
    for name in ('manifest.json', 'map.cuc5m', 'stations.cuc5s', 'network.cuc5n'):
        source = example / name
        if not source.is_file():
            print(f'[installer] missing example city file: {source}', file=sys.stderr)
            return 1
        shutil.copyfile(source, example_target / name)

    print(f'[installer] staged in {STAGE}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
