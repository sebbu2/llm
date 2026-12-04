"""Hex Format Bridge command line."""

from __future__ import annotations

import argparse
import json
import os
import sys

from . import batch, catalog, coverage, crossmatrix, lint, samples, testkit, validate
from .convert import LANG_ALIASES, PARSERS, TARGETS, convert, to_ir

FROM_CHOICES = sorted(set(PARSERS) | set(LANG_ALIASES) | {"json"})


def cmd_list(args):
    fmts = catalog.scan()
    rows = [f for f in fmts.values() if args.category in ("all", f.category)]
    for f in sorted(rows, key=lambda x: x.key):
        tools = ",".join(sorted(f.impl)) or "-"
        print(f"{f.key:28s} {','.join(f.ext):18s} {tools}")
    print(f"\n{len(rows)} formats", file=sys.stderr)


def cmd_matrix(args):
    fmts = catalog.scan()
    coverage.apply(fmts, coverage.load_results())
    coverage.write_matrix(fmts)
    catalog.write_formats(fmts)
    s = coverage.summarise(fmts, only_files=False)
    coverage.write_json(s)
    print(json.dumps({k: v for k, v in s.items() if k != "top_gains"}, indent=1))


def cmd_convert(args):
    text = open(args.input, encoding="utf-8", errors="replace").read()
    sch = to_ir(text, args.from_lang, args.input)
    targets = args.targets or list(TARGETS)
    os.makedirs(args.outdir, exist_ok=True)
    for t in targets:
        try:
            out = convert(sch, t)
        except Exception as e:
            print(f"{t}: {type(e).__name__}: {e}", file=sys.stderr)
            continue
        ext = TARGETS[t].ext.lstrip(".")
        p = os.path.join(args.outdir, f"{sch.id or 'schema'}.{ext}")
        open(p, "w", encoding="utf-8").write(out)
        print(f"{t:10s} {len(out):7d} bytes  {p}")


def cmd_samples(args):
    out = samples.build_all(args.outdir)
    print(f"{len(out)} samples in {args.outdir}")


def cmd_test(args):
    if not any("path" in s for s in samples.SAMPLES):
        samples.build_all(args.samples)
    for s in samples.SAMPLES:
        s["path"] = os.path.join(args.samples, f"{s['name']}.{s['ext']}")
    rep = testkit.run_sample_suite(samples.SAMPLES)
    asserts = testkit.run_assertion_suite(samples.SAMPLES)
    print(json.dumps(testkit.summarise(rep), indent=1))
    cells = len(rep)
    ok = sum(1 for r in rep if r["status"] == "ok")
    decl = sum(len(s.get("checks") or []) for s in samples.SAMPLES)
    print(f"\n{cells} cells, {ok} ok; {decl} declared assertions, "
          f"{len(asserts)} failing")
    for a in asserts:
        print(f"  {a['sample']}: {a['path']} want {a['want']} got {a['got']}")
    return 0 if all(r["status"] == "ok" for r in rep) and not asserts else 1


def cmd_batch(args):
    res = batch.run(outdir=args.outdir, limit=args.limit,
                    targets=args.targets, globs=args.source)
    batch.write_csv("report/conversions.csv", res)
    batch.write_csv("out/conversion_results.csv", res)
    print(json.dumps(batch.stats(res), indent=1))


def cmd_cross(args):
    s = crossmatrix.run(root=args.root, per_lang=args.per_lang, seed=args.seed)
    print(json.dumps({k: v for k, v in s.items() if k not in ("matrix", "failures")}, indent=1))


def cmd_lint(args):
    res = lint.lint_tree(args.root, args.lang, fix=args.fix, limit=args.limit,
                         outdir=args.outdir)
    print(json.dumps(res, indent=1))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hfb", description="Convert structure definitions between hex editors")
    sub = ap.add_subparsers(dest="cmd", required=True)


    p = sub.add_parser("list", help="list every known format")
    p.add_argument("--category", default="file", choices=["file", "protocol", "all"])
    p.set_defaults(func=cmd_list)

    p = sub.add_parser("matrix", help="write the support matrix")
    p.set_defaults(func=cmd_matrix)

    p = sub.add_parser("convert", help="convert one schema to every target language")
    p.add_argument("input")
    p.add_argument("--from", dest="from_lang", required=True, choices=FROM_CHOICES,
                   help="input dialect (all twelve dialects are accepted)")
    p.add_argument("--targets", nargs="*", choices=list(TARGETS))
    p.add_argument("--outdir", default="out/converted")
    p.set_defaults(func=cmd_convert)

    p = sub.add_parser("samples", help="write the reference sample corpus")
    p.add_argument("--outdir", default="out/samples")
    p.set_defaults(func=cmd_samples)

    p = sub.add_parser("test", help="parse the sample corpus with every emitted schema")
    p.add_argument("--samples", default="out/samples")
    p.set_defaults(func=cmd_test)

    p = sub.add_parser("batch", help="convert a whole tree of schemas to all targets")
    p.add_argument("--source", action="append", metavar="LANG:GLOB",
                   help="source files, e.g. poke:out/converted/poke/*.pk "
                        "(default: the upstream bt/hexpat/ksy libraries)")
    p.add_argument("--targets", nargs="*", choices=list(TARGETS))
    p.add_argument("--outdir", default="out/converted")
    p.add_argument("--limit", type=int)
    p.set_defaults(func=cmd_batch)

    p = sub.add_parser("cross", help="run the full 12x12 source/target matrix")
    p.add_argument("--root", default="out/converted")
    p.add_argument("--per-lang", dest="per_lang", type=int, default=40)
    p.add_argument("--seed", type=int, default=7)
    p.set_defaults(func=cmd_cross)

    p = sub.add_parser("lint", help="check schemas for stale or missing metadata")
    p.add_argument("--root", required=True)
    p.add_argument("--lang", required=True, choices=sorted(set(["ksy", "hexpat", "bt"]) | set(LANG_ALIASES)))
    p.add_argument("--fix", action="store_true")
    p.add_argument("--outdir")
    p.add_argument("--limit", type=int)
    p.set_defaults(func=cmd_lint)

    args = ap.parse_args(argv)
    return args.func(args) or 0


if __name__ == "__main__":
    raise SystemExit(main())
