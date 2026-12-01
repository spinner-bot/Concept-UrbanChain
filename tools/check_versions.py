#!/usr/bin/env python3
"""校验版本记录与项目版本号是否一致。

用法：
    python tools/check_versions.py
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HISTORY = ROOT / "web/public/version-history.json"
PACKAGE = ROOT / "web/package.json"
TAURI_CONF = ROOT / "web/src-tauri/tauri.conf.json"
CARGO = ROOT / "web/src-tauri/Cargo.toml"

SEMVER = re.compile(r"^(\d+)\.(\d+)\.(\d+)$")
DATE = re.compile(r"^\d{4}-\d{2}-\d{2}$")

errors: list[str] = []


def fail(message: str) -> None:
    errors.append(message)


def parse_version(value: str) -> tuple[int, int, int]:
    match = SEMVER.match(value)
    if not match:
        fail(f"非法版本号: {value!r}")
        return (0, 0, 0)
    return tuple(int(part) for part in match.groups())


def require_text(value: object, path: str, allow_empty: bool = False) -> None:
    if not isinstance(value, str):
        fail(f"{path} 必须是字符串")
    elif not allow_empty and not value.strip():
        fail(f"{path} 不能为空")


def load_json(path: Path) -> dict:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        fail(f"缺少文件: {path.relative_to(ROOT)}")
    except json.JSONDecodeError as error:
        fail(f"{path.relative_to(ROOT)} JSON 解析失败: {error}")
    return {}


def main() -> int:
    history = load_json(HISTORY)
    package = load_json(PACKAGE)
    tauri = load_json(TAURI_CONF)

    if history.get("schemaVersion") != 1:
        fail("schemaVersion 必须为 1")
    current = history.get("current", "")
    require_text(current, "current")
    if current and (package.get("version") != current or tauri.get("version") != current):
        fail(
            f"版本不一致: history={current}, package={package.get('version')}, "
            f"tauri={tauri.get('version')}"
        )

    cargo_text = CARGO.read_text(encoding="utf-8") if CARGO.exists() else ""
    cargo_match = re.search(r'^version\s*=\s*"([^"]+)"', cargo_text, re.MULTILINE)
    if cargo_match and current and cargo_match.group(1) != current:
        fail(f"Cargo.toml 版本 {cargo_match.group(1)} 与 history {current} 不一致")

    updated = history.get("updatedAt", "")
    if not DATE.match(updated):
        fail(f"updatedAt 不是 YYYY-MM-DD: {updated!r}")
    history_start = history.get("historyStart", "")
    if not SEMVER.match(history_start):
        fail(f"historyStart 非法: {history_start!r}")

    versions = history.get("versions")
    if not isinstance(versions, list) or not versions:
        fail("versions 必须是非空数组")
        versions = []

    seen: set[str] = set()
    previous: tuple[int, int, int] | None = None
    for index, record in enumerate(versions):
        prefix = f"versions[{index}]"
        if not isinstance(record, dict):
            fail(f"{prefix} 必须是对象")
            continue
        version = record.get("version", "")
        if not SEMVER.match(version):
            fail(f"{prefix}.version 非法: {version!r}")
        elif version in seen:
            fail(f"版本重复: {version}")
        seen.add(version)
        current_tuple = parse_version(version)
        if previous is not None and current_tuple > previous:
            fail(f"版本顺序错误: {version} 应排在前一版本之后（要求从新到旧）")
        previous = current_tuple

        date = record.get("date", "")
        if not DATE.match(date):
            fail(f"{prefix}.date 非法: {date!r}")
        for key in ("title", "channel"):
            if key in record:
                require_text(record.get(key), f"{prefix}.{key}")
        for audience in ("user", "developer"):
            note = record.get(audience)
            if not isinstance(note, dict):
                fail(f"{prefix}.{audience} 必须是对象")
                continue
            require_text(note.get("summary"), f"{prefix}.{audience}.summary")
            highlights = note.get("highlights")
            if not isinstance(highlights, list) or not highlights:
                fail(f"{prefix}.{audience}.highlights 必须是非空数组")
                continue
            for item_index, item in enumerate(highlights):
                require_text(item, f"{prefix}.{audience}.highlights[{item_index}]")

    if versions and versions[0].get("version") != current:
        fail("current 必须等于 versions[0].version（最新版本放在最前）")
    if current and current not in seen:
        fail("current 未出现在 versions 中")

    if errors:
        print("版本记录校验失败：")
        for error in errors:
            print(f"  - {error}")
        return 1

    print(
        f"版本记录校验通过：current={current}, "
        f"versions={len(versions)}, historyStart={history_start}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
