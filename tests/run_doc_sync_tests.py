#!/usr/bin/env python3
"""Lightweight documentation drift checks backed by structured repo sources.

Zero compiler dependencies: verifies markdown links, host test inventory,
icon assets, module bitmask, HTTP routes, partition table, and banned stale
references directly against source files and directory structure.
"""

from __future__ import annotations

import ast
import csv
import re
import sys
from pathlib import Path
from urllib.parse import unquote

TESTS_DIR = Path(__file__).resolve().parent
PROJECT_ROOT = TESTS_DIR.parent
REPO_ROOT = PROJECT_ROOT if (PROJECT_ROOT / "AGENTS.md").is_file() else PROJECT_ROOT.parent.parent
EXCLUDED_DIRS = {"build", "managed_components", ".git", ".artifacts"}


def iter_doc_files() -> list[Path]:
    docs: list[Path] = []
    root_agents = REPO_ROOT / "AGENTS.md"
    if root_agents.is_file():
        docs.append(root_agents)
    for path in sorted(PROJECT_ROOT.rglob("*.md")):
        if any(part in EXCLUDED_DIRS for part in path.relative_to(PROJECT_ROOT).parts):
            continue
        if path != root_agents:
            docs.append(path)
    return docs


def strip_code_fences(text: str) -> str:
    out: list[str] = []
    in_fence = False
    for line in text.splitlines():
        if line.lstrip().startswith("```"):
            in_fence = not in_fence
            continue
        if not in_fence:
            out.append(line)
    return "\n".join(out)


def check_markdown_links(docs: list[Path]) -> list[str]:
    errors: list[str] = []
    link_re = re.compile(r"!?\[[^\]]*\]\(([^)]+)\)")
    for doc in docs:
        body = strip_code_fences(doc.read_text(encoding="utf-8"))
        for match in link_re.finditer(body):
            raw = match.group(1).strip()
            if not raw or raw.startswith(("#", "http://", "https://", "mailto:")):
                continue
            target = unquote(raw.split("#", 1)[0].split(" ", 1)[0])
            if not target:
                continue
            resolved = (doc.parent / target).resolve()
            if not resolved.exists():
                rel_doc = doc.relative_to(REPO_ROOT)
                errors.append(f"Broken link in {rel_doc}: ({raw}) -> {resolved}")
    return errors


def check_test_inventory() -> list[str]:
    errors: list[str] = []
    actual = sorted(p.name for p in TESTS_DIR.glob("run_*.py"))
    readme = (TESTS_DIR / "README.md").read_text(encoding="utf-8")
    documented = sorted(set(re.findall(r"`(run_[a-z0-9_]+\.py)`", readme)))
    missing = sorted(set(actual) - set(documented))
    extra = sorted(set(documented) - set(actual))
    if missing:
        errors.append(f"tests/README.md missing host test scripts: {missing}")
    if extra:
        errors.append(f"tests/README.md lists non-existent scripts: {extra}")
    return errors


def load_icons_from_ast() -> list[str]:
    script = PROJECT_ROOT / "assets" / "icons" / "make_icons.py"
    tree = ast.parse(script.read_text(encoding="utf-8"), filename=str(script))
    for node in tree.body:
        if isinstance(node, ast.Assign):
            for target in node.targets:
                if isinstance(target, ast.Name) and target.id == "ICONS":
                    value = ast.literal_eval(node.value)
                    return [str(item) for item in value]
    raise RuntimeError(f"ICONS tuple not found in {script}")


def check_icons() -> list[str]:
    errors: list[str] = []
    icons = load_icons_from_ast()
    icons_dir = PROJECT_ROOT / "assets" / "icons"
    for name in icons:
        if not (icons_dir / f"icon-{name}.rgb565a8").is_file():
            errors.append(f"Missing generated icon blob for '{name}'")
        if not (icons_dir / "source" / f"{name}.png").is_file():
            errors.append(f"Missing source glyph PNG for '{name}'")

    ui_cmake = (PROJECT_ROOT / "components" / "ui" / "CMakeLists.txt").read_text(encoding="utf-8")
    embedded = sorted(set(re.findall(r"icon-([a-z0-9_-]+)\.rgb565a8", ui_cmake)))
    if embedded != sorted(icons):
        errors.append(f"UI CMake EMBED_FILES icons {embedded} != make_icons.py ICONS {sorted(icons)}")

    for doc_rel in ("docs/构建与素材.md", "assets/LICENSING.zh-CN.md", "assets/LICENSING.md"):
        text = (PROJECT_ROOT / doc_rel).read_text(encoding="utf-8")
        for name in icons:
            if name not in text:
                errors.append(f"{doc_rel} does not mention icon '{name}'")
    return errors


def check_module_mask() -> list[str]:
    errors: list[str] = []
    header = (
        PROJECT_ROOT / "components" / "settings_store" / "include" / "settings_store.h"
    ).read_text(encoding="utf-8")
    bits = [int(b) for b in re.findall(r"SETTINGS_MODULE_[A-Z0-9_]+\s*=\s*1u?\s*<<\s*(\d+)", header)]
    if not bits:
        return ["Failed to parse SETTINGS_MODULE_* bits from settings_store.h"]
    full_mask = 0
    for b in bits:
        full_mask |= 1 << b
    expected_hex = f"0x{full_mask:02X}"
    expected_hex_lower = f"0x{full_mask:02x}"

    for doc_rel in ("docs/框架.md", "docs/界面.md", "docs/烧录与验收.md"):
        text = (PROJECT_ROOT / doc_rel).read_text(encoding="utf-8")
        if expected_hex not in text and expected_hex_lower not in text:
            errors.append(f"{doc_rel} missing full module mask {expected_hex}/{expected_hex_lower}")
        if "0x3F" in text or "0x3f" in text or "SETTINGS_MODULE_PLANS" in text:
            errors.append(f"{doc_rel} contains stale 6-bit/Plans module mask reference")
    return errors


def check_http_routes() -> list[str]:
    errors: list[str] = []
    src = (
        PROJECT_ROOT / "components" / "remote_control" / "src" / "remote_control.c"
    ).read_text(encoding="utf-8")
    routes = sorted(set(re.findall(r'\.uri\s*=\s*"([^"]+)"', src)))
    if not routes:
        return ["Failed to parse httpd_uri_t routes from remote_control.c"]
    doc = (PROJECT_ROOT / "docs" / "手机控制.md").read_text(encoding="utf-8")
    for uri in routes:
        if uri not in doc:
            errors.append(f"docs/手机控制.md missing HTTP route '{uri}'")
    if "/api/plans" in doc:
        errors.append("docs/手机控制.md contains removed route '/api/plans'")
    return errors


def check_partitions() -> list[str]:
    errors: list[str] = []
    part_file = PROJECT_ROOT / "partitions.csv"
    doc = (PROJECT_ROOT / "docs" / "构建与素材.md").read_text(encoding="utf-8")
    with part_file.open(encoding="utf-8", newline="") as fh:
        for row in csv.reader(fh):
            if not row or row[0].strip().startswith("#"):
                continue
            name, _ptype, _subtype, offset, size = (c.strip() for c in row[:5])
            for token in (name, offset, size):
                if token not in doc:
                    errors.append(f"docs/构建与素材.md missing partition field '{token}' (row {name})")
    return errors


def check_hygiene(docs: list[Path]) -> list[str]:
    errors: list[str] = []
    personal_path_re = re.compile(r"[A-Za-z]:\\(?:Users|ESP-IDF|Vibe-coding)")
    stale_tokens = ("CONTEXT.md", "STATE.md", "docs/en/", "docs/notes/")
    for doc in docs:
        text = doc.read_text(encoding="utf-8")
        rel_doc = doc.relative_to(REPO_ROOT)
        for ref in re.findall(r"\b[\w-]+\.txt\b", text, re.IGNORECASE):
            if ref != "CMakeLists.txt" and not (doc.parent / ref).is_file():
                errors.append(f"Unknown text file '{ref}' in {rel_doc}")
        if personal_path_re.search(text):
            errors.append(f"Personal/host absolute path found in {rel_doc}")
        for token in stale_tokens:
            if token in text:
                errors.append(f"Stale reference '{token}' found in {rel_doc}")
    return errors


def main() -> int:
    docs = iter_doc_files()
    all_errors: list[str] = []
    all_errors.extend(check_markdown_links(docs))
    all_errors.extend(check_test_inventory())
    all_errors.extend(check_icons())
    all_errors.extend(check_module_mask())
    all_errors.extend(check_http_routes())
    all_errors.extend(check_partitions())
    all_errors.extend(check_hygiene(docs))

    if all_errors:
        print("FAIL: documentation sync checks found drift:")
        for err in all_errors:
            print(f"  - {err}")
        return 1

    print(
        f"PASS: doc sync verified ({len(docs)} markdown files, links, tests, icons, module mask, HTTP routes, partitions, hygiene)"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
