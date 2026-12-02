#!/usr/bin/env python3
"""Regenerates the 'foreign' fixtures: saves produced by encoders other than ours
(Python's zlib/gzip), used to check that json -> .save reproduces them byte for byte."""
import base64, gzip, json, zlib, os
here = os.path.dirname(os.path.abspath(__file__))
doc = {"state": {"history": [{"title": "Start", "variables": {"gold": i, "name": "Zoë ✓", "txt": "abc " * 30}} for i in range(40)]}}
js = json.dumps(doc, ensure_ascii=False, separators=(",", ":")).encode()
open(f"{here}/foreign_gzip9.save", "wb").write(gzip.compress(js, 9, mtime=0))
open(f"{here}/foreign_gzip6_mtime.save", "wb").write(gzip.compress(js, 6, mtime=1700000000))
open(f"{here}/foreign_b64zlib6.save", "wb").write(base64.b64encode(zlib.compress(js, 6)))
open(f"{here}/foreign_b64zlib9.save", "wb").write(base64.b64encode(zlib.compress(js, 9)))
open(f"{here}/foreign_b64.save", "wb").write(base64.b64encode(js))
