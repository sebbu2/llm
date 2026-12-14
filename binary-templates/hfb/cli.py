"""Hex Format Bridge command line.

Two ways in.  ``hfb -i schema.bt -o out/png.ksy -f bt -t kaitai`` is the
one-file converter; the subcommands (``list``, ``matrix``, ``batch``,
``cross``, ``test``, ``lint``) drive the corpus-wide reports.  ``-v`` narrates
what was parsed and what was written; ``-V`` prints the version.
"""

from __future__ import annotations

import argparse
import json
import os
import sys

from . import batch, catalog, coverage, crossmatrix, crypto, datatypes, digest, explore, lint, samples, testkit, validate
from .convert import LANG_ALIASES, PARSERS, TARGETS, convert, to_ir

VERSION = "0.6.0"

FROM_CHOICES = sorted(set(PARSERS) | set(LANG_ALIASES) | {"json"})

# extension -> dialect, used when -f / -t are left out
EXT_LANG = {
    ".ksy": "kaitai", ".hexpat": "hexpat", ".bt": "bt", ".pk": "poke",
    ".grammar": "synalyze", ".tcl": "hexfiend", ".osd": "okteta",
    ".py": "binja", ".json": "hexneo",
}



def _note(args, msg):
    """Progress lines for -v; silent otherwise."""
    if getattr(args, "verbose", 0):
        print(f"hfb: {msg}", file=sys.stderr)


def _lang_for(path, explicit, direction):
    if explicit:
        return explicit
    ext = os.path.splitext(path)[1].lower()
    lang = EXT_LANG.get(ext)
    if lang is None:
        raise SystemExit(f"hfb: cannot tell the {direction} format from {ext!r}; "
                         f"pass --{ 'from' if direction == 'input' else 'to' }")
    return lang


def _describe_schema(sch):
    total = sum(len(st.fields) for st in sch.types.values())
    named = [n for n in sch.types if n not in ("root", "__root__")]
    return (f"{len(sch.types)} type(s), {total} field(s), "
            f"{len(sch.enums)} enum(s), endian={sch.endian}"
            + (f", root={sch.root}" if sch.root else "")
            + (f", examples: {', '.join(named[:4])}" if named else ""))


def cmd_convert_file(args):
    """`hfb -i IN -o OUT -f LANG -t LANG` -- convert a single file."""
    src = args.input
    if not os.path.isfile(src):
        raise SystemExit(f"hfb: no such file: {src}")
    from_lang = _lang_for(src, args.from_lang, "input")
    if from_lang not in FROM_CHOICES:
        raise SystemExit(f"hfb: unknown input format {from_lang!r}; "
                         f"choose from {', '.join(FROM_CHOICES)}")
    text = open(src, encoding="utf-8", errors="replace").read()
    _note(args, f"read {len(text)} bytes from {src}")
    _note(args, f"parsing as {from_lang}")
    sch = to_ir(text, from_lang, src)
    _note(args, "schema: " + _describe_schema(sch))
    for w in sch.warnings:
        _note(args, f"warning: {w.replace(chr(10), ' ')[:160]}")

    out_path = args.output
    to_lang = args.to
    if to_lang is None:
        if out_path:
            to_lang = _lang_for(out_path, None, "output")
        else:
            to_lang = "kaitai"
            _note(args, "no --to given, emitting kaitai")
    if to_lang not in TARGETS and to_lang not in LANG_ALIASES:
        raise SystemExit(f"hfb: unknown output format {to_lang!r}; "
                         f"choose from {', '.join(sorted(TARGETS))}")

    _note(args, f"converting {from_lang} -> {to_lang}")
    out = convert(sch, to_lang)
    _note(args, f"emitted {len(out)} bytes, {out.count(chr(10)) + 1} lines")

    if out_path is None:
        out_path = os.path.join(".", f"{sch.id or 'schema'}.{TARGETS[to_lang].ext.lstrip('.')}")
    if os.path.isdir(out_path) or out_path.endswith(os.sep):
        os.makedirs(out_path, exist_ok=True)
        out_path = os.path.join(out_path, f"{sch.id or 'schema'}.{TARGETS[to_lang].ext.lstrip('.')}")
    else:
        parent = os.path.dirname(os.path.abspath(out_path))
        os.makedirs(parent, exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as fh:
        fh.write(out)
    _note(args, f"wrote {out_path}")
    if not args.verbose:
        print(out_path)
    return 0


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


def cmd_gui(args):
    """`hfb gui FILE` -- open the template explorer."""
    try:
        from . import guiapp
    except ImportError as e:
        raise SystemExit(f"hfb: the explorer needs tkinter: {e}")
    session = None
    if args.file:
        if not os.path.isfile(args.file):
            raise SystemExit(f"hfb: no such file: {args.file}")
        session = explore.Session(open(args.file, "rb").read(), args.file)
        _note(args, f"loaded {len(session.data)} bytes")
    for spec in (args.template or []):
        lang, _, fname = spec.partition(":")
        if not fname:
            fname, lang = lang, None
        sch = session.add_template_file(fname, lang)
        _note(args, f"template {sch.id} loaded ({lang or 'guessed'})")
    guiapp.launch(session=session, path=args.file)
    return 0


def cmd_dt(args):
    """`hfb dt VALUE --from SPEC --to SPEC` -- convert one value."""
    raw = datatypes.encode_text(args.from_spec, args.value)
    value = datatypes.decode_bytes(args.to_spec, raw)
    from datetime import datetime as _dt
    print(value.isoformat() if isinstance(value, _dt) else value)
    return 0


def cmd_hash(args):
    data = args.text.encode("utf-8") if args.text is not None \
        else open(args.file, "rb").read()
    if args.algo in digest.HASH_ALGOS:
        print(digest.hash_hex(data, args.algo))
    else:
        width = digest.crc_width(args.algo)
        print("0x%0*x" % ((width + 7) // 8, digest.checksum(data, args.algo)))
    return 0


def cmd_crypt(args):
    data = open(args.file, "rb").read()
    key = crypto.load_secret(args.key)
    iv = crypto.load_secret(args.iv) if args.iv else None
    out = crypto.transform(data, args.alg, key, iv, decrypt=args.decrypt)
    out_path = args.output or (args.file + ".out")
    open(out_path, "wb").write(out)
    print(out_path)
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(
        prog="hfb",
        description="Hex Format Bridge -- convert binary structure definitions "
                    "between hex editors and reverse-engineering tools.",
        epilog="Run `hfb <command> --help` for the corpus-wide reports.")
    ap.add_argument("-V", "--version", action="version",
                    version=f"hfb {VERSION}")
    ap.add_argument("-v", "--verbose", action="count", default=0,
                    help="explain the parse and the conversion (repeat for more)")
    ap.add_argument("-i", "--input", metavar="FILE",
                    help="schema to read")
    ap.add_argument("-o", "--output", metavar="FILE",
                    help="file to write (a directory is also accepted)")
    ap.add_argument("-f", "--from", dest="from_lang", metavar="LANG",
                    choices=FROM_CHOICES,
                    help="input dialect; guessed from the extension when omitted")
    ap.add_argument("-t", "--to", metavar="LANG", choices=sorted(TARGETS),
                    help="output dialect; guessed from -o, else kaitai")
    # `-v` before or after the subcommand
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("-v", "--verbose", action="count", default=0,
                        help=argparse.SUPPRESS)
    sub = ap.add_subparsers(dest="cmd")

    p = sub.add_parser("list", help="list every known format", parents=[common])
    p.add_argument("--category", default="file", choices=["file", "protocol", "all"])
    p.set_defaults(func=cmd_list)

    p = sub.add_parser("matrix", help="write the support matrix", parents=[common])
    p.set_defaults(func=cmd_matrix)

    p = sub.add_parser("convert", help="convert one schema to every target language", parents=[common])
    p.add_argument("input")
    p.add_argument("--from", dest="from_lang", required=True, choices=FROM_CHOICES,
                   help="input dialect (all twelve dialects are accepted)")
    p.add_argument("--targets", nargs="*", choices=list(TARGETS))
    p.add_argument("--outdir", default="out/converted")
    p.set_defaults(func=cmd_convert)

    p = sub.add_parser("samples", help="write the reference sample corpus", parents=[common])
    p.add_argument("--outdir", default="out/samples")
    p.set_defaults(func=cmd_samples)

    p = sub.add_parser("test", help="parse the sample corpus with every emitted schema", parents=[common])
    p.add_argument("--samples", default="out/samples")
    p.set_defaults(func=cmd_test)

    p = sub.add_parser("batch", help="convert a whole tree of schemas to all targets", parents=[common])
    p.add_argument("--source", action="append", metavar="LANG:GLOB",
                   help="source files, e.g. poke:out/converted/poke/*.pk "
                        "(default: the upstream bt/hexpat/ksy libraries)")
    p.add_argument("--targets", nargs="*", choices=list(TARGETS))
    p.add_argument("--outdir", default="out/converted")
    p.add_argument("--limit", type=int)
    p.set_defaults(func=cmd_batch)

    p = sub.add_parser("cross", help="run the full 12x12 source/target matrix", parents=[common])
    p.add_argument("--root", default="out/converted")
    p.add_argument("--per-lang", dest="per_lang", type=int, default=40)
    p.add_argument("--seed", type=int, default=7)
    p.set_defaults(func=cmd_cross)

    p = sub.add_parser("lint", help="check schemas for stale or missing metadata", parents=[common])
    p.add_argument("--root", required=True)
    p.add_argument("--lang", required=True, choices=sorted(set(["ksy", "hexpat", "bt"]) | set(LANG_ALIASES)))
    p.add_argument("--fix", action="store_true")
    p.add_argument("--outdir")
    p.add_argument("--limit", type=int)
    p.set_defaults(func=cmd_lint)

    p = sub.add_parser("gui", help="explore a file with one or several templates (tkinter)",
                       parents=[common])
    p.add_argument("file", nargs="?")
    p.add_argument("--template", action="append", metavar="[LANG:]FILE",
                   help="load a template, e.g. kaitai:png.ksy")
    p.set_defaults(func=cmd_gui)

    p = sub.add_parser("dt", help="convert a value between representations", parents=[common])
    p.add_argument("value")
    p.add_argument("--from", dest="from_spec", required=True, metavar="SPEC",
                   help="e.g. u32le, f64be, posit16e1, unix_ms, filetime, utf-16-le")
    p.add_argument("--to", dest="to_spec", required=True, metavar="SPEC")
    p.set_defaults(func=cmd_dt)

    p = sub.add_parser("hash", help="hash or checksum a file / text", parents=[common])
    p.add_argument("file", nargs="?")
    p.add_argument("--text")
    p.add_argument("--algo", default="sha256",
                   help="any hashlib name, any RevEng catalogue CRC name "
                        "(crc32, CRC-32/ISO-HDLC, CRC-64/XZ, ...), or "
                        "adler32, fletcher16/32, sum8/16/32, xor8, tar")
    p.set_defaults(func=cmd_hash)

    p = sub.add_parser("crypt", help="encrypt / decrypt a file", parents=[common])
    p.add_argument("file")
    p.add_argument("--alg", default="aes-128-cbc", choices=crypto.ALGORITHMS)
    p.add_argument("--key", required=True, help="hex:ABCD, text:..., b64:... or pass:...")
    p.add_argument("--iv", help="hex:ABCD or text:... (16 bytes AES, 12 bytes chacha20)")
    p.add_argument("--decrypt", action="store_true")
    p.add_argument("-o", "--output")
    p.set_defaults(func=cmd_crypt)

    args = ap.parse_args(argv)
    # `-v` is a global flag, so let it follow the subcommand too
    if args.cmd is None:
        if args.input:
            return cmd_convert_file(args) or 0
        ap.print_help(sys.stderr)
        return 2
    if not hasattr(args, "verbose"):
        args.verbose = 0
    return args.func(args) or 0


if __name__ == "__main__":
    raise SystemExit(main())
