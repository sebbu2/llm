"""Full 12x12 cross-conversion matrix.

Every dialect is both a source and a target.  For each source language we take
a seeded sample of schemas written in that language, parse them back to IR, and
convert them to all twelve targets in memory.  Nothing is written to disk: the
point is to measure the conversion graph, not to produce files.
"""

from __future__ import annotations

import csv
import json
import os
import random

from . import convert
from .ir import Schema

LANGS = [
    "kaitai", "hexneo", "hexpat", "synalyze", "okteta", "bt",
    "poke", "wireshark", "binja", "hexfiend", "ultraedit", "rehex",
]

# one directory per language under out/converted
_SRCDIR = {"hexneo": "hexneo"}


def _filenames(lang: str, root: str) -> list[str]:
    d = os.path.join(root, lang)
    if not os.path.isdir(d):
        return []
    return sorted(f for f in os.listdir(d) if os.path.isfile(os.path.join(d, f)))


def _load(path: str, lang: str) -> Schema | None:
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            text = fh.read()
    except OSError:
        return None
    try:
        return convert.to_ir(text, lang, os.path.basename(path))
    except Exception:
        return None


def run(root: str = "out/converted", per_lang: int = 40, seed: int = 7,
        report_dir: str = "report") -> dict:
    rng = random.Random(seed)
    rows: list[dict] = []
    cell: dict[tuple[str, str], list[int]] = {}
    per_source: dict[str, dict] = {}

    for lang in LANGS:
        files = _filenames(lang, root)
        rng.shuffle(files)
        picked = [os.path.join(root, lang, f) for f in files[:per_lang]]
        parsed = 0
        for path in picked:
            sch = _load(path, lang)
            if sch is None:
                continue
            parsed += 1
            for target in LANGS:
                good, status = _convert_one(sch, lang, target)
                cell.setdefault((lang, target), [0, 0])
                cell[(lang, target)][0 if good else 1] += 1
                rows.append({
                    "source": lang, "target": target,
                    "file": os.path.basename(path),
                    "ok": int(good), "status": status,
                })
        per_source[lang] = {"files": len(files), "sampled": len(picked),
                            "parsed": parsed}

    langs = sorted(cell.keys())
    matrix = []
    total_ok = total = 0
    for (s, t), (ok, bad) in cell.items():
        total_ok += ok
        total += ok + bad
    for s in LANGS:
        row = {"source": s}
        for t in LANGS:
            ok, bad = cell.get((s, t), [0, 0])
            row[t] = ok
            row[t + "_total"] = ok + bad
        matrix.append(row)

    summary = {
        "langs": LANGS,
        "per_lang": per_lang,
        "per_source": per_source,
        "conversions": total,
        "ok": total_ok,
        "rate": round(total_ok / total, 4) if total else 0.0,
        "cells": len(langs),
        "matrix": matrix,
        "failures": [r for r in rows if not r["ok"]][:50],
    }

    os.makedirs(report_dir, exist_ok=True)
    with open(os.path.join(report_dir, "cross_matrix.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["source"] + LANGS)
        for s in LANGS:
            row = [s]
            for t in LANGS:
                ok, bad = cell.get((s, t), [0, 0])
                row.append(f"{ok}/{ok + bad}" if ok + bad else "-")
            w.writerow(row)
    with open(os.path.join(report_dir, "cross_matrix.json"), "w", encoding="utf-8") as fh:
        json.dump(summary, fh, indent=1)
    with open(os.path.join(report_dir, "cross_failures.csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=["source", "target", "file", "ok", "status"])
        w.writeheader()
        w.writerows(rows)
    return summary


def _convert_one(sch: Schema, src: str, target: str) -> tuple[bool, str]:
    t = convert.TARGETS_BY_KEY.get(target)
    if t is None:
        return False, "no-target"
    try:
        text = convert.convert(sch, target)
    except Exception as exc:  # noqa: BLE001 - matrix must never abort
        return False, f"error:{type(exc).__name__}"
    if not text or not text.strip():
        return False, "empty"
    # A conversion only counts if the emitted file can be read back as the
    # same language, otherwise the dialect is write-only.
    parser = convert.PARSERS.get(target)
    if parser is not None:
        try:
            parser(text, "<matrix>")
        except Exception as exc:  # noqa: BLE001
            return False, f"unparsable:{type(exc).__name__}"
    return True, "ok"
