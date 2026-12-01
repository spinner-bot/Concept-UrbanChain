#!/usr/bin/env python3
"""Assemble a standalone archive from a production desktop and core built from this checkout."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
from shutil import copyfileobj
import stat
import struct
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

ROOT = Path(__file__).resolve().parents[1]


def platform_of(path):
    with path.open('rb') as binary:
        header = binary.read(64)
        if len(header) == 64 and header[:4] == b'\x7fELF' and header[5] == 1:
            machine = struct.unpack_from('<H', header, 18)[0]
            platform = 'linux'
            architectures = {62: 'x86_64', 183: 'aarch64'}
        elif len(header) == 64 and header[:2] == b'MZ':
            binary.seek(struct.unpack_from('<I', header, 60)[0])
            coff = binary.read(6)
            if len(coff) != 6 or coff[:4] != b'PE\x00\x00':
                raise ValueError(f'Invalid Windows executable: {path}')
            machine = struct.unpack_from('<H', coff, 4)[0]
            platform = 'windows'
            architectures = {0x8664: 'x86_64', 0xAA64: 'aarch64'}
        else:
            raise ValueError(f'Expected a Linux ELF or Windows PE executable: {path}')
        if machine not in architectures:
            raise ValueError(f'Unsupported machine code {machine:#x}: {path}')
        return platform, architectures[machine]


def package(desktop, core, output, include_example):
    platform, arch = platform_of(desktop)
    if platform_of(core) != (platform, arch):
        raise ValueError('The host and core must target the same operating system and architecture.')
    version = json.loads((ROOT / 'web/public/version-history.json').read_bytes())['current']
    stem = f'Concept-UrbanChain-{version}-{platform}-{arch}'
    suffix = '.exe' if platform == 'windows' else ''
    members = [(desktop, 'Concept-UrbanChain' + suffix), (core, 'uc_sidecar' + suffix),
               (ROOT / 'docs/独立桌面.md', 'README.md')]
    if platform == 'windows':
        loader = desktop.with_name('WebView2Loader.dll')
        # Tauri's GNU build stages a dynamic loader. Its MSVC build links the loader statically.
        if loader.is_file() or b'webview2loader.dll\0' in desktop.read_bytes().lower():
            if not loader.is_file() or platform_of(loader) != (platform, arch):
                raise ValueError('Expected a matching WebView2Loader.dll beside the desktop binary.')
            members.append((loader, loader.name))
    if include_example:
        example = ROOT / 'data/鹤汀兰都.cuc5'
        members.append((example, 'data/' + example.name))

    output.mkdir(parents=True, exist_ok=True)
    target = output / (stem + '.zip')
    with TemporaryDirectory(dir=output) as temp:
        staging = Path(temp) / target.name
        with ZipFile(staging, 'w', compression=ZIP_DEFLATED) as archive:
            for source, name in members:
                entry = ZipInfo.from_file(source, stem + '/' + name)
                entry.create_system = 3  # Keep launch permissions even on a non-POSIX staging volume.
                mode = 0o755 if source in (desktop, core) else 0o644
                entry.external_attr = (stat.S_IFREG | mode) << 16
                entry.compress_type = ZIP_DEFLATED
                with source.open('rb') as src, archive.open(entry, 'w') as dest:
                    copyfileobj(src, dest)
        with ZipFile(staging) as archive:
            bad = archive.testzip()
            if bad:
                raise ValueError(f'Archive verification failed for {bad}')
        staging.replace(target)
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('desktop', type=Path, help='production Tauri executable with embedded frontend')
    parser.add_argument('core', type=Path, help='uc_sidecar for the same platform and release')
    parser.add_argument('--output', type=Path, default=ROOT / 'out')
    parser.add_argument('--no-example', action='store_true')
    args = parser.parse_args()
    try:
        target = package(args.desktop, args.core, args.output, not args.no_example)
    except (OSError, ValueError) as error:
        parser.exit(1, f'{error}\n')
    print(f'{sha256(target.read_bytes()).hexdigest()}  {target}')


if __name__ == '__main__':
    main()
