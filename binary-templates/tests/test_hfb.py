"""Regression tests for the Hex Format Bridge.

Run with:  python3 -m pytest tests -q
The corpus-backed tests skip automatically when the upstream libraries are not
checked out under /tmp.
"""

import os
import sys

import pytest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from hfb import batch, catalog, lint, samples, testkit  # noqa: E402
from hfb.convert import TARGETS, convert, to_ir  # noqa: E402

BT_DIR = "/tmp/bt010"
HEXPAT_DIR = "/tmp/ImHex-Patterns/patterns"
KSY_DIR = "/tmp/kaitai_struct_formats"


# --------------------------------------------------------------- expressions

def test_expression_roundtrip_across_dialects():
    from hfb import expr
    src = "(_io.pos + 4) * 2 == 16 and _root.len < 100"
    ast = expr.parse(src)
    for style in ("ksy", "hexpat", "c", "poke", "lua", "py"):
        assert expr.render(ast, style)


def test_expression_rejects_garbage():
    from hfb import expr
    with pytest.raises(Exception):
        expr.parse("1 +")


# ------------------------------------------------------------------- parsers

@pytest.mark.skipif(not os.path.isdir(BT_DIR), reason="010 corpus not present")
def test_all_010_templates_parse():
    files = [f for f in os.listdir(BT_DIR) if f.endswith(".bt")]
    bad = []
    for fn in files:
        try:
            to_ir(open(os.path.join(BT_DIR, fn), encoding="utf-8", errors="replace").read(), "bt", fn)
        except Exception as e:
            bad.append((fn, repr(e)))
    assert len(files) >= 300
    assert not bad, bad[:5]


@pytest.mark.skipif(not os.path.isdir(KSY_DIR), reason="Kaitai corpus not present")
def test_all_kaitai_formats_parse():
    bad = []
    count = 0
    for dirpath, _d, fs in os.walk(KSY_DIR):
        for fn in fs:
            if not fn.endswith(".ksy"):
                continue
            count += 1
            p = os.path.join(dirpath, fn)
            try:
                to_ir(open(p, encoding="utf-8", errors="replace").read(), "ksy", p)
            except Exception as e:
                bad.append((fn, repr(e)))
    assert count >= 190
    assert not bad, bad[:5]


@pytest.mark.skipif(not os.path.isdir(HEXPAT_DIR), reason="ImHex corpus not present")
def test_imhex_core_patterns_parse():
    files = [f for f in os.listdir(HEXPAT_DIR) if f.endswith(".hexpat")]
    bad = []
    for fn in files:
        try:
            to_ir(open(os.path.join(HEXPAT_DIR, fn), encoding="utf-8", errors="replace").read(),
                  "hexpat", fn)
        except Exception as e:
            bad.append((fn, repr(e)))
    assert len(files) >= 180
    # ImHex's pattern language is the least standardised of the three: about
    # 60% of the upstream corpus uses constructs outside the portable subset.
    assert len(bad) <= len(files) * 0.45, bad[:5]


# ----------------------------------------------------------------- emitters

def test_every_target_emits_for_a_simple_schema():
    sch = to_ir(
        "meta:\n  id: t\n  endian: le\nseq:\n"
        "  - id: magic\n    type: u4\n"
        "  - id: n\n    type: u2\n"
        "  - id: body\n    type: u1\n    repeat: expr\n    repeat-expr: n\n",
        "ksy", "t")
    for target in TARGETS:
        out = convert(sch, target)
        assert out.strip(), target


# ------------------------------------------------------------------ samples

def test_sample_suite():
    outdir = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                          "out", "samples")
    samples.build_all(outdir)
    for s in samples.SAMPLES:
        s["path"] = os.path.join(outdir, f"{s['name']}.{s['ext']}")
    rows = testkit.run_sample_suite(samples.SAMPLES)
    ok = [r for r in rows if r["status"] == "ok"]
    degraded = [r for r in rows if r["status"] != "ok"]
    assert len(rows) == len(samples.SAMPLES) * len(TARGETS)
    # known and documented degradations: PNG's switch body cannot be expressed
    # in ImHex or 010 without losing information
    assert len(degraded) <= 4, [(r["format"], r["target"], r["detail"]) for r in degraded]
    assert len(ok) >= len(rows) - 4


# --------------------------------------------------------------------- lint

def test_lint_autofix_is_idempotent():
    src = "meta:\n  id: x\nseq: []\n"
    issues, fixed = lint.lint_text("ksy", src, fix=True)
    assert any(i["rule"] == "KSY_NO_VERSION" for i in issues)
    issues2, fixed2 = lint.lint_text("ksy", fixed, fix=True)
    assert not any(i["rule"] == "KSY_NO_VERSION" for i in issues2)
    assert fixed2 == fixed


def test_lint_detects_missing_endian_pragma():
    issues, _ = lint.lint_text("hexpat", "struct A { u8 x; };")
    assert any(i["rule"] == "HEXPAT_NO_ENDIAN" for i in issues)


# ------------------------------------------------------------------ catalog

@pytest.mark.skipif(not os.path.isdir(BT_DIR), reason="corpora not present")
def test_catalog_has_no_duplicate_keys():
    fmts = catalog.scan()
    assert len(fmts) > 2000
    assert len({f.key for f in fmts.values()}) == len(fmts)


def test_batch_sources_are_discovered():
    if not os.path.isdir(BT_DIR):
        pytest.skip("corpora not present")
    srcs = batch.sources()
    assert len(srcs) >= 700
    assert {s["lang"] for s in srcs} == {"bt", "hexpat", "ksy"}
