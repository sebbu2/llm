from __future__ import annotations

import zlib
from pathlib import Path
from typing import Any


def decode_rgss_file(path: Path) -> Any:
    """
    Decode an RPG Maker XP/VX/VX Ace data or save file (.rxdata, .rvdata, .rvdata2, .rvsave).
    Uses `rubymarshal` when installed; falls back to `ruby -r marshal` if Ruby is in PATH.
    """
    raw = path.read_bytes()
    # Some save/data files are zlib-compressed
    try:
        raw = zlib.decompress(raw)
    except zlib.error:
        pass

    try:
        import rubymarshal.reader as rm_reader  # type: ignore
        return rm_reader.loads(raw)
    except Exception:
        pass

    import json
    import subprocess
    import tempfile

    # Fallback using local Ruby interpreter to serialize Marshal object to JSON-like structure
    ruby_script = r"""
require 'json'

def to_plain(obj, seen={})
  return nil if obj.nil?
  return obj if obj.is_a?(TrueClass) || obj.is_a?(FalseClass) || obj.is_a?(Integer) || obj.is_a?(Float) || obj.is_a?(String)
  return obj.map { |v| to_plain(v, seen) } if obj.is_a?(Array)
  if obj.is_a?(Hash)
    h = {}
    obj.each { |k, v| h[k.to_s] = to_plain(v, seen) }
    return h
  end
  # RPG Maker objects / Ruby objects with instance variables
  out = { "__class__" => obj.class.name }
  obj.instance_variables.each do |ivar|
    key = ivar.to_s.sub(/^@/, "")
    out[key] = to_plain(obj.instance_variable_get(ivar), seen)
  end
  out
end

data = Marshal.load(File.binread(ARGV[0]))
puts JSON.generate(to_plain(data))
"""
    with tempfile.NamedTemporaryFile("wb", suffix=".rb", delete=False) as tf_rb:
        tf_rb.write(ruby_script.encode("utf-8"))
        rb_path = Path(tf_rb.name)

    try:
        proc = subprocess.run(
            ["ruby", str(rb_path), str(path)],
            capture_output=True,
            text=True,
            check=True,
        )
        return json.loads(proc.stdout)
    finally:
        rb_path.unlink(missing_ok=True)