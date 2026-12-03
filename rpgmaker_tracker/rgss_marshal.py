from __future__ import annotations

import io
import json
import struct
import subprocess
import tempfile
from pathlib import Path
from typing import Any
import zlib


def _decode_user_defined(cls_name: str, data: bytes) -> dict[str, Any]:
    """Decode standard RPG Maker user-defined Marshal structs (Table, Tone, Color)."""
    if cls_name == "Table" and len(data) >= 20:
        dims, xsize, ysize, zsize, total = struct.unpack("<IIIII", data[:20])
        expected = 20 + total * 2
        if len(data) >= expected:
            vals = list(struct.unpack(f"<{total}h", data[20:expected]))
            return {
                "__class__": "Table",
                "dims": dims,
                "xsize": xsize,
                "ysize": ysize,
                "zsize": zsize,
                "data": vals,
            }
    elif cls_name in ("Tone", "Color") and len(data) >= 32:
        r, g, b, a = struct.unpack("<dddd", data[:32])
        return {"__class__": cls_name, "r": r, "g": g, "b": b, "a": a}
    return {"__class__": cls_name, "__raw_len__": len(data)}


def _normalize_py_marshal(obj: Any, active_stack: set[int] | None = None) -> Any:
    """Convert rubymarshal objects, symbols, UserDefined structs, and bytes into plain Python structures."""
    if obj is None or isinstance(obj, (bool, int, float, str)):
        return obj
    if isinstance(obj, bytes):
        return obj.decode("utf-8", errors="replace")
    if isinstance(obj, (list, tuple)):
        return [_normalize_py_marshal(x, active_stack) for x in obj]
    if isinstance(obj, dict):
        out_d: dict[str, Any] = {}
        for k, v in obj.items():
            if isinstance(k, bytes):
                ks = k.decode("utf-8", errors="replace")
            else:
                ks = str(getattr(k, "name", k))
            out_d[ks.lstrip("@")] = _normalize_py_marshal(v, active_stack)
        return out_d

    if active_stack is None:
        active_stack = set()
    oid = id(obj)
    if oid in active_stack:
        return None
    active_stack.add(oid)
    try:
        cls_name = str(getattr(obj, "ruby_class_name", None) or getattr(obj, "class_name", None) or "")
        # Handle rubymarshal UserDefined (e.g., Table, Tone, Color)
        raw_ud = getattr(obj, "data", None)
        if cls_name and isinstance(raw_ud, (bytes, bytearray)):
            return _decode_user_defined(cls_name, bytes(raw_ud))

        out: dict[str, Any] = {}
        if cls_name:
            out["__class__"] = cls_name

        attrs = getattr(obj, "attributes", None)
        if isinstance(attrs, dict):
            for k, v in attrs.items():
                ks = k.decode("utf-8", errors="replace") if isinstance(k, bytes) else str(getattr(k, "name", k))
                out[ks.lstrip("@")] = _normalize_py_marshal(v, active_stack)

        inst_dict = getattr(obj, "__dict__", None)
        if isinstance(inst_dict, dict):
            for k, v in inst_dict.items():
                if k in ("attributes", "ruby_class_name", "class_name"):
                    continue
                ks = k.decode("utf-8", errors="replace") if isinstance(k, bytes) else str(getattr(k, "name", k))
                out[ks.lstrip("@")] = _normalize_py_marshal(v, active_stack)

        return out if out else str(obj)
    finally:
        active_stack.discard(oid)


def _merge_marshal_dumps(dumps: list[Any]) -> Any:
    """Merge multiple sequential Ruby Marshal dumps (e.g. VX/VX Ace header + contents + extra dumps)."""
    if not dumps:
        return {}
    if len(dumps) == 1:
        return dumps[0]

    merged: dict[str, Any] = {"__dumps__": dumps}
    extra_list: list[Any] = []
    for idx, item in enumerate(dumps):
        if isinstance(item, dict):
            for k, v in item.items():
                if k not in merged:
                    merged[k] = v
                elif isinstance(merged[k], dict) and isinstance(v, dict):
                    comb = dict(merged[k])
                    comb.update(v)
                    merged[k] = comb
                else:
                    merged[f"{k}__dump{idx}"] = v
        else:
            extra_list.append(item)
    if extra_list:
        merged["__extra_dumps__"] = extra_list
    return merged


def _load_all_streams_rubymarshal(raw: bytes) -> list[Any]:
    import rubymarshal.reader as rm_reader  # type: ignore

    # Count top-level/candidate Marshal 4.8 headers; if rubymarshal fails mid-way,
    # fall back to Ruby so partial dumps do not mask complete multi-dump decoding.
    hdr = bytes([4, 8])
    hdr_offsets: list[int] = []
    search_from = 0
    while True:
        found = raw.find(hdr, search_from)
        if found == -1:
            break
        hdr_offsets.append(found)
        search_from = found + 2

    buf = io.BytesIO(raw)
    dumps: list[Any] = []
    had_error = False
    while buf.tell() < len(raw):
        pos = buf.tell()
        rem = raw[pos:]
        if not rem.strip(bytes([0]) + b" \r\n\t"):
            break
        try:
            obj = rm_reader.load(buf)
            dumps.append(_normalize_py_marshal(obj))
        except Exception:
            had_error = True
            next_hdr = raw.find(hdr, pos + 1)
            if next_hdr == -1:
                break
            buf.seek(next_hdr)

    if had_error and len(hdr_offsets) > 1 and len(dumps) < len(hdr_offsets):
        return []
    return dumps


def decode_rgss_file(path: Path) -> Any:
    """
    Decode an RPG Maker XP/VX/VX Ace data or save file (.rxdata, .rvdata, .rvdata2, .rvsave).
    Reads all sequential Ruby Marshal dumps in the file (e.g. save header + save contents + extra dumps).
    Uses `rubymarshal` when complete; falls back to `ruby -r marshal` with stubbing for custom/runtime classes.
    """
    raw = path.read_bytes()
    try:
        raw = zlib.decompress(raw)
    except zlib.error:
        pass

    # 1. Pure-Python rubymarshal
    try:
        dumps = _load_all_streams_rubymarshal(raw)
        if dumps:
            return _merge_marshal_dumps(dumps)
    except Exception:
        pass

    # 2. Fallback: native Ruby Marshal with dynamic class/module stubbing
    ruby_script = r"""
require 'json'
require 'stringio'

def define_stub_class(full_name)
  parts = full_name.to_s.split("::").reject(&:empty?)
  return Object if parts.empty?
  parent = Object
  parts[0...-1].each do |mod_name|
    if parent.const_defined?(mod_name, false)
      parent = parent.const_get(mod_name, false)
    else
      m = Module.new
      parent.const_set(mod_name, m)
      parent = m
    end
  end
  cls_name = parts.last
  return parent.const_get(cls_name, false) if parent.const_defined?(cls_name, false)
  k = Class.new do
    attr_accessor :__raw_data__, :__marshal_payload__
    def self._load(str)
      obj = new
      obj.__raw_data__ = str
      obj
    end
    def _dump(_depth = 0)
      @__raw_data__.to_s
    end
    def marshal_load(payload)
      @__marshal_payload__ = payload
    end
    def marshal_dump
      @__marshal_payload__
    end
  end
  parent.const_set(cls_name, k)
  k
end

%w[Tone Color Table Rect].each { |builtin| define_stub_class(builtin) }

def decode_user_defined_bytes(cls_name, data)
  if cls_name == "Table" && data.bytesize >= 20
    dims, xsize, ysize, zsize, total = data.byteslice(0, 20).unpack("V5")
    expected = 20 + total * 2
    if data.bytesize >= expected
      vals = data.byteslice(20, total * 2).unpack("s<#{total}")
      return { "__class__" => "Table", "dims" => dims, "xsize" => xsize, "ysize" => ysize, "zsize" => zsize, "data" => vals }
    end
  elsif (cls_name == "Tone" || cls_name == "Color") && data.bytesize >= 32
    r, g, b, a = data.byteslice(0, 32).unpack("E4")
    return { "__class__" => cls_name, "r" => r, "g" => g, "b" => b, "a" => a }
  end
  { "__class__" => cls_name, "__raw_len__" => data.bytesize }
end

def to_plain(obj, stack = {})
  return nil if obj.nil?
  return obj if obj.is_a?(TrueClass) || obj.is_a?(FalseClass) || obj.is_a?(Integer) || obj.is_a?(Float)
  return obj.encode('UTF-8', invalid: :replace, undef: :replace) if obj.is_a?(String)
  return obj.to_s if obj.is_a?(Symbol)
  return obj.map { |v| to_plain(v, stack) } if obj.is_a?(Array)

  oid = obj.object_id
  return nil if stack[oid]
  stack[oid] = true
  begin
    if obj.is_a?(Hash)
      h = {}
      obj.each { |k, v| h[to_plain(k, stack).to_s.sub(/^@/, '')] = to_plain(v, stack) }
      return h
    end
    out = { "__class__" => obj.class.name }
    if obj.respond_to?(:__raw_data__) && obj.__raw_data__
      decoded_ud = decode_user_defined_bytes(obj.class.name, obj.__raw_data__)
      decoded_ud.each { |dk, dv| out[dk] = dv }
    end
    if obj.respond_to?(:__marshal_payload__) && !obj.__marshal_payload__.nil?
      out["__marshal_payload__"] = to_plain(obj.__marshal_payload__, stack)
    end
    obj.instance_variables.each do |ivar|
      next if %i[@__raw_data__ @__marshal_payload__].include?(ivar)
      key = ivar.to_s.sub(/^@/, "")
      out[key] = to_plain(obj.instance_variable_get(ivar), stack)
    end
    out
  ensure
    stack.delete(oid)
  end
end

raw = File.binread(ARGV[0])
begin
  require 'zlib'
  raw = Zlib::Inflate.inflate(raw)
rescue StandardError
end

io = StringIO.new(raw)
dumps = []
hdr_sig = [4, 8].pack("C2")

until io.eof?
  pos = io.pos
  rem = raw.byteslice(pos, raw.bytesize - pos)
  break if rem.nil? || rem.gsub(/[\0 \r\n\t]/, "").empty?
  begin
    obj = Marshal.load(io)
    dumps << to_plain(obj)
  rescue ArgumentError => e
    msg = e.message.to_s
    cname = if msg.start_with?("undefined class/module ")
      msg.delete_prefix("undefined class/module ").strip
    elsif msg.start_with?("undefined class or module ")
      msg.delete_prefix("undefined class or module ").strip
    end
    if cname && !cname.empty?
      define_stub_class(cname)
      io.pos = pos
      retry
    end
    nxt = raw.index(hdr_sig, pos + 1)
    break if nxt.nil? || nxt <= pos
    io.pos = nxt
  rescue TypeError => e
    msg = e.message.to_s
    cname = if msg =~ /\Aclass (.+) needs to have method '_load'\z/
      $1.strip
    elsif msg =~ /\Ainstance of (.+) needs to have method 'marshal_load'\z/
      $1.strip
    end
    if cname && !cname.empty?
      define_stub_class(cname)
      io.pos = pos
      retry
    end
    nxt = raw.index(hdr_sig, pos + 1)
    break if nxt.nil? || nxt <= pos
    io.pos = nxt
  rescue StandardError
    nxt = raw.index(hdr_sig, pos + 1)
    break if nxt.nil? || nxt <= pos
    io.pos = nxt
  end
end

puts JSON.generate(dumps.length == 1 ? dumps[0] : dumps)
"""
    with tempfile.NamedTemporaryFile("wb", suffix=".rb", delete=False) as tf_rb:
        tf_rb.write(ruby_script.encode("utf-8"))
        rb_path = Path(tf_rb.name)

    try:
        proc = subprocess.run(
            ["ruby", str(rb_path), str(path)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=True,
        )
        parsed = json.loads(proc.stdout)
        if isinstance(parsed, list):
            return _merge_marshal_dumps(parsed)
        return parsed
    finally:
        rb_path.unlink(missing_ok=True)
