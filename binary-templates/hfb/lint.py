"""Freshness / conformance lint for structure-definition files.

Each rule encodes something the owning tool changed, deprecated or started
requiring.  ``fix=True`` rewrites the file where the repair is mechanical.
"""

from __future__ import annotations

import os
import re
from typing import Dict, List, Tuple

RULES = {
    "KSY_NO_VERSION": "Kaitai file has no meta/ks-version (compiler assumes oldest)",
    "KSY_NO_DOC": "Kaitai root type has no doc string",
    "KSY_LEGACY_ENCODING": "Kaitai uses a legacy upper-case encoding name",
    "HEXPAT_NO_ENDIAN": "ImHex pattern has no #pragma endian (silently defaults to little)",
    "HEXPAT_PADDING": "ImHex pattern uses bare padding[] instead of a named field",
    "BT_NO_ENDIAN": "010 template never calls BigEndian()/LittleEndian()",
    "EMPTY_ROOT": "Schema root declares no fields",
    "UNNAMED_FIELD": "Field has neither a name nor a comment",
}

FIXABLE = {"KSY_NO_VERSION", "KSY_LEGACY_ENCODING", "HEXPAT_NO_ENDIAN"}


def lint_text(lang: str, text: str, fix: bool = False) -> Tuple[List[dict], str]:
    issues: List[dict] = []
    out = text

    def add(rule, line=0, hint=""):
        issues.append({"rule": rule, "line": line, "hint": hint,
                       "fixable": rule in FIXABLE})

    if lang == "ksy":
        if not re.search(r"^\s*ks-version\s*:", text, re.M):
            add("KSY_NO_VERSION", _line_of(text, "meta:"),
                "insert meta/ks-version: '0.11'")
            if fix:
                if re.search(r"^meta:\s*$", out, re.M):
                    out = re.sub(r"^meta:\s*$", "meta:\n  ks-version: '0.11'", out,
                                 count=1, flags=re.M)
                else:
                    out = "meta:\n  ks-version: '0.11'\n" + out
        m = re.search(r"encoding:\s*['\"]?(UTF-8|ASCII|UTF-16LE|UTF-16BE)['\"]?", text)
        if m:
            add("KSY_LEGACY_ENCODING", _line_of(text, "encoding:"),
                f"use the lower-case spelling {m.group(1).lower()}")
            if fix:
                out = re.sub(r"(encoding:\s*['\"]?)(UTF-8|ASCII|UTF-16LE|UTF-16BE)",
                             lambda mm: mm.group(1) + mm.group(2).lower(), out)
        if not re.search(r"^\s*doc\s*:", text, re.M):
            add("KSY_NO_DOC", 0, "add a doc: string on the root type")

    elif lang == "hexpat":
        if not re.search(r"^\s*#pragma\s+endian\b", text, re.M):
            add("HEXPAT_NO_ENDIAN", 0, "add #pragma endian little")
            if fix:
                if re.search(r"^\s*#pragma\s+description", out, re.M):
                    out = re.sub(r"^(\s*#pragma\s+description[^\n]*\n)",
                                 r"\1#pragma endian little\n", out, count=1, flags=re.M)
                else:
                    out = "#pragma endian little\n" + out
        if re.search(r"^\s*padding\s*\[", text, re.M):
            add("HEXPAT_PADDING", _line_of(text, "padding"), "name the skipped bytes")
        if not re.search(r"\b(u8|u16|u32|u64|char|float|double)\b", text):
            add("EMPTY_ROOT", 0, "no field types at all")

    elif lang == "bt":
        if not re.search(r"\b(BigEndian|LittleEndian)\s*\(", text):
            add("BT_NO_ENDIAN", 0, "call BigEndian()/LittleEndian() before parsing")
        if not re.search(r"\b(uint8|uint16|uint32|uint64|uchar|char|byte)\b", text):
            add("EMPTY_ROOT", 0, "no field types at all")
    return issues, out


def _line_of(text: str, needle: str) -> int:
    for i, ln in enumerate(text.splitlines(), 1):
        if needle in ln:
            return i
    return 0


def lint_tree(root: str, lang: str, fix: bool = False, limit: int | None = None,
              outdir: str | None = None) -> dict:
    res = {"files": 0, "issues": 0, "by_rule": {}, "fixed": 0, "unfixable": 0,
           "samples": []}
    for dirpath, _dirs, files in os.walk(root):
        for fn in sorted(files):
            if not fn.endswith("." + lang):
                continue
            if limit is not None and res["files"] >= limit:
                return res
            p = os.path.join(dirpath, fn)
            try:
                text = open(p, encoding="utf-8", errors="replace").read()
            except OSError:
                continue
            res["files"] += 1
            issues, fixed = lint_text(lang, text, fix)
            res["issues"] += len(issues)
            for i in issues:
                res["by_rule"][i["rule"]] = res["by_rule"].get(i["rule"], 0) + 1
                if i["fixable"]:
                    res["fixed"] += 1
                else:
                    res["unfixable"] += 1
            if len(res["samples"]) < 8 and issues:
                res["samples"].append({"file": p, "rules": sorted({i["rule"] for i in issues})})
            if fix and fixed != text and outdir:
                rel = os.path.relpath(p, root)
                dest = os.path.join(outdir, rel)
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                open(dest, "w", encoding="utf-8").write(fixed)
    return res
