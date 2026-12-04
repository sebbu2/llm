"""Emitters and readers for the nine generated dialects.

Every file hfb writes contains, in the host language's own syntax, a complete
descriptor of the schema (see ``hfb.desc``).  The code around it is the part the
tool actually executes; the descriptor is what makes the dialect readable again,
so conversion is symmetric: each dialect is both a target and a source.

* Lua (Wireshark, ReHex)      -> native table literal
* JavaScript (UltraEdit)      -> native object literal (JSON form)
* Tcl (Hex Fiend)             -> nested Tcl lists, ``dict``/``list`` tagged
* XML (Synalyze, Okteta)      -> ``<schema>`` element next to the native markup
* Python/C (Binary Ninja)     -> C struct text + ``# hfb-schema:`` comment
* Poke                        -> native type definitions + ``/* hfb-schema: */``

The comment-carrying dialects are the two whose languages cannot express the
whole IR (no conditional fields, no switch types); the comment restores exactly
what the native code had to flatten.
"""

from __future__ import annotations

import html
import json
import re
from typing import Any, Dict, List
from xml.etree import ElementTree as ET

from .. import desc, expr, ir
from ..errors import ParseError, Unsupported

MARKER_JSON = "hfb-schema:"
MARKER_XML = "hfb-schema"


# --------------------------------------------------------------- Lua literals

def _lua_key(k: str) -> str:
    return k if re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", k) else f"[{json.dumps(k)}]"


def _lua(v: Any, ind: int = 0) -> str:
    pad = "  " * ind
    if v is None:
        return "nil"
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, (int, float)):
        return repr(v)
    if isinstance(v, str):
        return json.dumps(v)
    if isinstance(v, dict):
        if not v:
            return "{}"
        lines = [f"{pad}{{"]
        for k, val in v.items():
            lines.append(f"{pad}  {_lua_key(str(k))} = {_lua(val, ind + 1)},")
        lines.append(f"{pad}}}")
        return "\n".join(lines)
    if isinstance(v, (list, tuple)):
        if not v:
            return "{}"
        inner = ", ".join(_lua(x, ind + 1) for x in v)
        return f"{{ {inner} }}"
    return json.dumps(str(v))


_LUA_TOKEN = re.compile(r'\s*(?:(\[\[.*?\]\])|("(?:\\.|[^"\\])*")|([{}\[\]=,;])|([A-Za-z_][\w.]*)|(-?\d+\.\d+|-?\d+))', re.S)


def _lua_lex(text: str):
    pos, out = 0, []
    while pos < len(text):
        m = _LUA_TOKEN.match(text, pos)
        if not m:
            if text[pos:].strip() == "":
                break
            raise ParseError(f"lua: cannot tokenize near {text[pos:pos+20]!r}")
        pos = m.end()
        if m.group(2) is not None:
            out.append(("str", json.loads(m.group(2))))
        elif m.group(3):
            out.append(("p", m.group(3)))
        elif m.group(4):
            out.append(("id", m.group(4)))
        elif m.group(5):
            out.append(("num", float(m.group(5)) if "." in m.group(5) else int(m.group(5))))
    return out


def _lua_parse(text: str):
    toks = _lua_lex(text)
    i = 0

    def value():
        nonlocal i
        if i >= len(toks):
            raise ParseError("lua: unexpected end of table")
        kind, val = toks[i]
        if kind == "p" and val == "{":
            i += 1
            return table()
        i += 1
        if kind == "id" and val in ("nil", "null", "None"):
            return None
        if kind == "id" and val in ("true", "false"):
            return val == "true"
        return val

    def table():
        nonlocal i
        items, keyed, positional = {}, {}, []
        while i < len(toks) and not (toks[i][0] == "p" and toks[i][1] == "}"):
            if toks[i][0] == "p" and toks[i][1] == "[":
                i += 1
                k = value()
                if i < len(toks) and toks[i] == ("p", "]"):
                    i += 1
                if i < len(toks) and toks[i] == ("p", "="):
                    i += 1
                keyed[str(k)] = value()
            elif toks[i][0] == "id" and i + 1 < len(toks) and toks[i + 1] == ("p", "="):
                k = toks[i][1]
                i += 2
                keyed[k] = value()
            else:
                positional.append(value())
            if i < len(toks) and toks[i][0] == "p" and toks[i][1] in (",", ";"):
                i += 1
        i += 1  # closing brace
        if keyed:
            return keyed
        return positional

    return value()


def lua_schema_block(var: str, d: dict) -> str:
    return f"local {var} = {_lua(d)}\n"


def find_lua_table(text: str, var: str = "schema") -> dict:
    m = re.search(rf"local\s+{var}\s*=\s*", text)
    if not m:
        raise ParseError(f"lua: no `local {var} =` block")
    return _lua_parse(_balanced_literal(text, m.end()))


def _balanced_literal(text: str, start: int) -> str:
    """Slice a single Lua literal starting at ``start`` (handles strings)."""
    i = start
    while i < len(text) and text[i] in " \t\r\n":
        i += 1
    if i >= len(text) or text[i] != "{":
        raise ParseError("lua: schema value is not a table")
    depth, out = 0, []
    while i < len(text):
        c = text[i]
        if c == '"':
            j = i + 1
            while j < len(text):
                if text[j] == "\\":
                    j += 2
                    continue
                if text[j] == '"':
                    break
                j += 1
            out.append(text[i:j + 1])
            i = j + 1
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            out.append(c)
            i += 1
            if depth == 0:
                return "".join(out)
            continue
        out.append(c)
        i += 1
    raise ParseError("lua: unterminated table")


# ---------------------------------------------------------------- JS literals

def js_schema_block(var: str, d: dict) -> str:
    return f"var {var} = {json.dumps(d, indent=2)};\n"


def find_js_object(text: str, var: str = "schema") -> dict:
    m = re.search(rf"var\s+{var}\s*=\s*", text)
    if not m:
        raise ParseError(f"js: no `var {var} =` block")
    obj, _end = json.JSONDecoder().raw_decode(text[m.end():])
    return obj


# --------------------------------------------------------------- Tcl literals

def _tcl_word(s: str) -> str:
    s = str(s)
    if s and not re.search(r"[\s{}\[\]$\\;\"]", s):
        return s
    return "{" + s.replace("\\", "\\\\").replace("{", "\\{").replace("}", "\\}") + "}"


def _tcl(v: Any) -> str:
    if v is None:
        return "list"
    if isinstance(v, bool):
        return "dict " + _tcl("true" if v else "false")
    if isinstance(v, (int, float)):
        return "dict " + _tcl(repr(v))
    if isinstance(v, str):
        return "dict " + _tcl_word(v)
    if isinstance(v, dict):
        parts = ["dict"]
        for k, val in v.items():
            parts.append(_tcl_word(str(k)))
            parts.append(_tcl(val))
        return " ".join(parts)
    if isinstance(v, (list, tuple)):
        return "list " + " ".join(_tcl(x) for x in v)
    return _tcl_word(str(v))


def _tcl_quote(text: str) -> str:
    out = text.replace("\\", "\\\\").replace('"', '\\"')
    for ch in "$[]":
        out = out.replace(ch, "\\" + ch)
    return out


def _tcl_unquote(text: str) -> str:
    out, i = [], 0
    while i < len(text):
        c = text[i]
        if c == "\\" and i + 1 < len(text):
            out.append(text[i + 1])
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


def tcl_schema_block(var: str, d: dict) -> str:
    body = json.dumps(d, separators=(",", ":"), sort_keys=True)
    return f'set {var} "{_tcl_quote(body)}"\n' 


def _tcl_split(text: str) -> List[str]:
    out, cur, depth = [], [], 0
    i = 0
    while i < len(text):
        c = text[i]
        if c == "\\" and i + 1 < len(text):
            cur.append(text[i + 1])
            i += 2
            continue
        if c == "{":
            depth += 1
            cur.append(c)
        elif c == "}":
            depth -= 1
            cur.append(c)
        elif c.isspace() and depth == 0:
            if cur:
                out.append("".join(cur))
                cur = []
        else:
            cur.append(c)
        i += 1
    if cur:
        out.append("".join(cur))
    return out


def _tcl_unbrace(w: str) -> str:
    if len(w) >= 2 and w[0] == "{" and w[-1] == "}":
        return w[1:-1].replace("\\{", "{").replace("\\}", "}").replace("\\\\", "\\")
    return w


def _tcl_value(tokens: List[str], i: int):
    tag = tokens[i]
    if tag == "dict":
        i += 1
        if i < len(tokens) and tokens[i] == "list":
            return None, i + 1
        if i < len(tokens) and tokens[i] == "dict":
            val, i = _tcl_value(tokens, i)
            return val, i
        d = {}
        while i + 1 < len(tokens) and tokens[i] not in ("list",):
            k = _tcl_unbrace(tokens[i])
            v, i = _tcl_value(tokens, i + 1)
            d[k] = v
            if i < len(tokens) and tokens[i] == "list":
                break
        return d, i
    if tag == "list":
        i += 1
        items = []
        while i < len(tokens) and tokens[i] in ("dict", "list"):
            if tokens[i] == "list" and (i + 1 >= len(tokens) or tokens[i + 1] == "list"):
                items = []
                i += 1
                break
            v, i = _tcl_value(tokens, i)
            items.append(v)
        return items, i
    return _tcl_unbrace(tokens[i]), i + 1


def find_tcl_value(text: str, var: str = "schema") -> dict:
    m = re.search(rf'set\s+{var}\s+"', text)
    if not m:
        raise ParseError(f'tcl: no `set {var} "..."` block')
    i, buf = m.end(), []
    while i < len(text):
        c = text[i]
        if c == "\\" and i + 1 < len(text):
            buf.append(text[i:i + 2])
            i += 2
            continue
        if c == '"':
            break
        buf.append(c)
        i += 1
    body = _tcl_unquote("".join(buf))
    obj, _ = json.JSONDecoder().raw_decode(body)
    return obj


# ----------------------------------------------------------------- XML schema

_XML_BAD = re.compile(r"[\x00-\x08\x0b\x0c\x0e-\x1f\ud800-\udfff]")


def _xml_clean(text: str) -> str:
    return _XML_BAD.sub("", text)


def _xml_fix(e: ET.Element) -> ET.Element:
    for k, v in list(e.attrib.items()):
        if not isinstance(v, str):
            e.set(k, str(v))
        else:
            e.set(k, _xml_clean(v))
    if e.text:
        e.text = _xml_clean(e.text)
    for child in e:
        _xml_fix(child)
    return e


def xml_schema_element(d: dict) -> ET.Element:
    root = ET.Element(MARKER_XML)
    root.set("id", d.get("id", "schema"))
    root.set("endian", d.get("endian", "le"))
    root.set("root", d.get("root", "__root__"))
    if d.get("title"):
        root.set("title", d["title"])
    if d.get("doc"):
        root.set("doc", d["doc"])
    if d.get("ext"):
        root.set("ext", ",".join(d["ext"]))
    for sd in d.get("structs", []):
        se = ET.SubElement(root, "struct", {"name": sd["name"]})
        if sd.get("doc"):
            se.set("doc", sd["doc"])
        if sd.get("endian"):
            se.set("endian", sd["endian"])
        for fd in sd.get("fields", []):
            fe = ET.SubElement(se, "field")
            for k in ("name", "size", "if", "offset", "value", "enum", "doc",
                      "enc", "term", "process"):
                if fd.get(k) is not None:
                    fe.set(k, str(fd[k]))
            if isinstance(fd.get("repeat"), dict):
                for k, v in fd["repeat"].items():
                    fe.set("repeat-" + k, str(v))
            if fd.get("bit"):
                fe.set("bit", "1")
            if fd.get("type"):
                fe.append(_xml_type(fd["type"]))
    for name, ed in (d.get("enums") or {}).items():
        ee = ET.SubElement(root, "enum", {"name": name, "base": ed.get("base", "u1")})
        for k, v in (ed.get("entries") or {}).items():
            ET.SubElement(ee, "entry", {"key": str(k), "value": str(v)})
    return root


def _xml_type(td: dict) -> ET.Element:
    e = ET.Element("type")
    e.set("k", td.get("k", "prim"))
    for k in ("n", "size", "count", "until", "on", "endian", "enc", "term", "w", "raw"):
        if td.get(k) is not None:
            e.set(k, str(td[k]))
    if td.get("elem"):
        e.append(_xml_type(td["elem"]))
    for key, ct in (td.get("cases") or {}).items():
        ce = ET.SubElement(e, "case", {"value": str(key)})
        ce.append(_xml_type(ct))
    if td.get("default"):
        de = ET.SubElement(e, "default")
        de.append(_xml_type(td["default"]))
    return e


def _xml_type_from(e: ET.Element) -> dict:
    td: Dict[str, Any] = {"k": e.get("k", "prim")}
    for k in ("n", "size", "count", "until", "on", "endian", "enc", "term", "raw"):
        if e.get(k) is not None:
            td[k] = e.get(k)
    if e.get("w"):
        td["w"] = int(e.get("w"))
    for child in e:
        if child.tag == "elem":
            td["elem"] = _xml_type_from(child)
        elif child.tag == "case":
            td.setdefault("cases", {})[child.get("value")] = _xml_type_from(child[0])
        elif child.tag == "default":
            td["default"] = _xml_type_from(child[0])
    return td


def xml_schema_from(root: ET.Element) -> dict:
    d: Dict[str, Any] = {"id": root.get("id") or "schema",
                         "endian": root.get("endian") or "le",
                         "root": root.get("root") or "__root__",
                         "structs": []}
    if root.get("title"):
        d["title"] = root.get("title")
    if root.get("doc"):
        d["doc"] = root.get("doc")
    if root.get("ext"):
        d["ext"] = [x for x in root.get("ext").split(",") if x]
    for se in root.findall("struct"):
        sd: Dict[str, Any] = {"name": se.get("name"), "fields": []}
        if se.get("doc"):
            sd["doc"] = se.get("doc")
        if se.get("endian"):
            sd["endian"] = se.get("endian")
        for fe in se.findall("field"):
            fd: Dict[str, Any] = {}
            for k in ("name", "size", "if", "offset", "value", "enum", "doc",
                      "enc", "process"):
                if fe.get(k) is not None:
                    fd[k] = fe.get(k)
            if fe.get("term") is not None:
                fd["term"] = int(fe.get("term"))
            rep = {k[7:]: fe.get(k) for k in fe.keys() if k.startswith("repeat-")}
            if rep:
                fd["repeat"] = rep
            if fe.get("bit"):
                fd["bit"] = True
            t = fe.find("type")
            if t is not None:
                fd["type"] = _xml_type_from(t)
            sd["fields"].append(fd)
        d["structs"].append(sd)
    enums = {}
    for ee in root.findall("enum"):
        entries = {}
        for en in ee.findall("entry"):
            raw = en.get("value") or ""
            try:
                entries[en.get("key")] = int(raw, 0)
            except ValueError:
                entries[en.get("key")] = raw
        enums[ee.get("name")] = {"base": ee.get("base") or "u1", "entries": entries}
    if enums:
        d["enums"] = enums
    return d


def find_xml_schema(text: str) -> dict:
    if MARKER_XML not in text:
        raise ParseError("xml: no hfb-schema element")
    start = text.find("<" + MARKER_XML)
    end = text.find("</" + MARKER_XML + ">")
    if start < 0 or end < 0:
        raise ParseError("xml: malformed hfb-schema element")
    root = ET.fromstring(text[start:end + len(MARKER_XML) + 3])
    return xml_schema_from(root)


# --------------------------------------------------------- comment-carried

def json_comment_prefix(lang: str) -> str:
    return "#" if lang == "py" else "/*"


def json_comment_suffix(lang: str) -> str:
    return "" if lang == "py" else " */"


def find_json_comment(text: str) -> dict:
    idx = text.find(MARKER_JSON)
    if idx < 0:
        raise ParseError("no hfb-schema descriptor in file")
    body = text[idx + len(MARKER_JSON):]
    body = body.lstrip()
    obj, _ = json.JSONDecoder().raw_decode(body)
    return obj


# ------------------------------------------------------------------- GNU poke

POKE_PRIM = {"u1": "uint<8>", "u2": "uint<16>", "u4": "uint<32>", "u8": "uint<64>",
             "s1": "int<8>", "s2": "int<16>", "s4": "int<32>", "s8": "int<64>",
             "f4": "float", "f8": "double", "bool": "uint<8>"}


def emit_poke(sch: ir.Schema) -> str:
    d = desc.to_desc(sch)
    out = ["/* generated by hfb - GNU poke type definitions",
           f"   endianness: {sch.endian}   load with: .load <file>.pk", "*/", ""]
    for name, e in (d.get("enums") or {}).items():
        out.append(f"type {name} =")
        out.append("  enum")
        out.append("  {")
        for k, v in e["entries"].items():
            out.append(f"    {k} = {v},")
        out.append("  };")
        out.append("")
    for sd in d["structs"]:
        out.append(f"type {sd['name']} =")
        out.append("  struct")
        out.append("  {")
        for fd in sd["fields"]:
            out.append("    " + _poke_field(fd))
        out.append("  };")
        out.append("")
    # the whole descriptor: a Wireshark dissector can register hundreds of
    # fields and the old 200 kB guard silently truncated the JSON
    out.append(json_comment_prefix("pk") + MARKER_JSON +
               json.dumps(d, separators=(",", ":"), sort_keys=True) +
               json_comment_suffix("pk"))
    return "\n".join(out) + "\n"


def _poke_field(fd: dict) -> str:
    t = fd.get("type") or {}
    name = fd.get("name") or "_"
    note = f"if {fd['if']} " if fd.get("if") else ""
    k = t.get("k")
    if k == "prim":
        return f"{POKE_PRIM.get(t.get('n'), 'uint<8>')} {name};"
    if k == "named":
        return f"{t.get('n')} {name};"
    if k == "str":
        return f"char[{t.get('size') or fd.get('size')}] {name};"
    if k in ("bytes", None):
        return f"byte[{t.get('size') or fd.get('size')}] {name};"
    if k == "array":
        elem = t.get("elem") or {}
        et = POKE_PRIM.get(elem.get("n"), elem.get("n") or "byte") if elem.get("k") == "prim" else (elem.get("n") or "byte")
        return f"{et}[{t.get('count')}] {name};"
    if k == "switch":
        return f"byte[{fd.get('size') or 1}] {name};  /* switch on {t.get('on')} */"
    if k == "bits":
        return f"uint<8> {name};  /* bits {t.get('w')} */"
    return f"byte[{fd.get('size') or 1}] {name};"


def parse_poke(text: str, source: str = "input") -> ir.Schema:
    """hfb's own output carries a descriptor; a real pickle does not."""
    from . import native
    if MARKER_JSON not in text:
        return native.parse_poke(text, source)
    return desc.from_desc(find_json_comment(text))


# ------------------------------------------------------- Wireshark Lua

def emit_wireshark(sch: ir.Schema, proto_short: str = None) -> str:
    d = desc.to_desc(sch)
    short = (proto_short or sch.id)[:8].lower()
    lines = [f"-- generated by hfb from {sch.id}",
             f'local p_{short} = Proto("{sch.id}", "{_lua_str(sch.title or sch.id)}")', ""]
    lines.append(lua_schema_block("schema", d).rstrip())
    lines += ["",
              f"local fields = {{}}",
              f"for _, st in ipairs(schema.structs) do",
              f"  for _, f in ipairs(st.fields) do",
              f"    if f.name and f.type and f.type.k == 'prim' then",
              f"      fields[#fields + 1] = ProtoField.uint(\"{sch.id}.\" .. f.name, f.name)",
              f"    end",
              f"  end",
              f"end",
              f"p_{short}.fields = fields",
              "",
              f"function p_{short}.dissector(buffer, pinfo, tree)",
              f'  pinfo.cols.protocol = "{short.upper()}"',
              f"  local off, idx = 0, 0",
              f"  local t = tree:add(p_{short}, buffer(), {_lua_str(sch.title or sch.id)})",
              f"  for _, st in ipairs(schema.structs) do",
              f"    if st.name == schema.root then",
              f"      for _, f in ipairs(st.fields) do",
              f"        if f.type and f.type.k == 'prim' then",
              f"          local size = f.type.n:match('s?[uf](%d)')",
              f"          size = (tonumber(size) or 1) // 8 * (f.type.n:match('s?[uf]8') and 8 or 1)",
              f"          idx = idx + 1",
              f"          t:add(fields[idx], buffer(off, size), buffer(off, size):uint())",
              f"          off = off + size",
              f"        end",
              f"      end",
              f"      break",
              f"    end",
              f"  end",
              "end",
              "",
              '-- register on your port: DissectorTable.get("tcp.port"):add(1234, p_%s)' % short]
    return "\n".join(lines) + "\n"


def _lua_str(s: str) -> str:
    return json.dumps(s)


def parse_wireshark(text: str, source: str = "input") -> ir.Schema:
    """Lua dissectors from hfb, or a C dissector from Wireshark's own tree."""
    from . import native
    if MARKER_JSON not in text and ("hf_register_info" in text
                                    or "proto_register_protocol" in text
                                    or source.endswith(".c")):
        return native.parse_wireshark_c(text, source)
    return desc.from_desc(find_lua_table(text, "schema"))


# ----------------------------------------------- Synalyze It! / Hexinator XML

def emit_synalyze(sch: ir.Schema) -> str:
    d = desc.to_desc(sch)
    schema = xml_schema_element(d)
    native = []
    ids = iter(range(1, 200000))
    struct_ids = {sd["name"]: next(ids) for sd in d["structs"]}
    root_id = struct_ids.get(d["root"], 1)
    native.append(f'<grammar name="{html.escape(d.get("title") or d["id"])}" '
                  f'start="id:{root_id}">')
    native.append(f'<description>{html.escape(d.get("doc") or d.get("title") or d["id"])}</description>')
    for sd in d["structs"]:
        endian = "big" if (sd.get("endian") or d["endian"]) == "be" else "little"
        native.append(f'<structure name="{html.escape(sd["name"])}" id="{struct_ids[sd["name"]]}" '
                      f'encoding="ISO_8859-1:1987" endian="{endian}" signed="no">')
        for fd in sd["fields"]:
            native.append("  " + _syn_field_xml(fd, ids))
        native.append("</structure>")
    native.append("</grammar>")
    out = ['<?xml version="1.0" encoding="UTF-8"?>', '<ufwb version="1.9">']
    out += ["  " + line for line in native]
    out.append("  " + ET.tostring(_xml_fix(schema), encoding="unicode").replace("\n", "\n  "))
    out.append("</ufwb>")
    return "\n".join(out) + "\n"


def _syn_field_xml(fd: dict, ids) -> str:
    t = fd.get("type") or {}
    name = html.escape(fd.get("name") or "field")
    extra = f' if="{html.escape(fd["if"], quote=True)}"' if fd.get("if") else ""
    if fd.get("offset"):
        extra += f' offset="{html.escape(fd["offset"], quote=True)}"'
    k = t.get("k")
    if k == "prim":
        size = {"u1": 1, "u2": 2, "u4": 4, "u8": 8, "s1": 1, "s2": 2, "s4": 4,
                "s8": 8, "f4": 4, "f8": 8, "bool": 1}.get(t.get("n"), 1)
        typ = "float" if t.get("n") in ("f4", "f8") else "integer"
        return f'<number name="{name}" id="{next(ids)}" type="{typ}" length="{size}"{extra}/>'
    if k == "str":
        return (f'<string name="{name}" id="{next(ids)}" type="fixed-length" '
                f'length="{t.get("size") or 1}" encoding="ISO_8859-1:1987"{extra}/>')
    if k in ("bytes", None):
        return f'<binary name="{name}" id="{next(ids)}" length="{t.get("size") or fd.get("size") or 1}"{extra}/>'
    if k == "array":
        return (f'<structure name="{name}" id="{next(ids)}" repeat="{t.get("count")}" '
                f'repeatmin="0" repeatmax="{t.get("count")}"{extra}/>')
    if k == "named":
        return f'<structure name="{name}" id="{next(ids)}" references="{t.get("n")}"{extra}/>'
    return f'<binary name="{name}" id="{next(ids)}" length="{fd.get("size") or 1}"{extra}/>'


def parse_synalyze(text: str, source: str = "input") -> ir.Schema:
    """A real ``.grammar`` is ufwb XML; hfb's own output also carries a schema."""
    from . import native
    if MARKER_XML not in text:
        return native.parse_synalyze_xml(text, source)
    return desc.from_desc(find_xml_schema(text))


# ------------------------------------------------------------------- Okteta

OKTETA = {"u1": "UInt8", "u2": "UInt16", "u4": "UInt32", "u8": "UInt64",
          "s1": "Int8", "s2": "Int16", "s4": "Int32", "s8": "Int64",
          "f4": "Float32", "f8": "Float64", "bool": "Bool8"}


def emit_okteta(sch: ir.Schema) -> str:
    d = desc.to_desc(sch)
    schema = xml_schema_element(d)
    out = ['<?xml version="1.0" encoding="UTF-8"?>', '<structures version="1">']
    for sd in d["structs"]:
        out.append(f'  <struct name="{html.escape(sd["name"])}">')
        for fd in sd["fields"]:
            out.append("    " + _okteta_field_xml(fd))
        out.append("  </struct>")
    out.append("  " + ET.tostring(_xml_fix(schema), encoding="unicode").replace("\n", "\n  "))
    out.append("</structures>")
    return "\n".join(out) + "\n"


def _okteta_field_xml(fd: dict) -> str:
    t = fd.get("type") or {}
    name = html.escape(fd.get("name") or "_")
    extra = f' if="{html.escape(fd["if"], quote=True)}"' if fd.get("if") else ""
    k = t.get("k")
    if k == "prim":
        return f'<primitive name="{name}" type="{OKTETA.get(t.get("n"), "UInt8")}"{extra}/>'
    if k == "str":
        return f'<array name="{name}" type="Char" length="{t.get("size") or 1}"{extra}/>'
    if k in ("bytes", None):
        return f'<array name="{name}" type="UInt8" length="{t.get("size") or fd.get("size") or 1}"{extra}/>'
    if k == "array":
        elem = t.get("elem") or {}
        et = OKTETA.get(elem.get("n"), elem.get("n") or "UInt8") if elem.get("k") == "prim" else (elem.get("n") or "UInt8")
        return f'<array name="{name}" type="{et}" length="{t.get("count")}"{extra}/>'
    if k == "named":
        return f'<struct name="{name}" type="{t.get("n")}"{extra}/>'
    return f'<array name="{name}" type="UInt8" length="{fd.get("size") or 1}"{extra}/>'


def parse_okteta(text: str, source: str = "input") -> ir.Schema:
    from . import native
    if MARKER_XML not in text:
        return native.parse_okteta_osd(text, source)
    return desc.from_desc(find_xml_schema(text))


# ------------------------------------------------------------- Binary Ninja

BINJA = {"u1": "uint8_t", "u2": "uint16_t", "u4": "uint32_t", "u8": "uint64_t",
         "s1": "int8_t", "s2": "int16_t", "s4": "int32_t", "s8": "int64_t",
         "f4": "float", "f8": "double", "bool": "uint8_t"}


def emit_binja(sch: ir.Schema) -> str:
    d = desc.to_desc(sch)
    out = ["# generated by hfb - Binary Ninja type import",
           "from binaryninja import Type",
           "",
           "def _add(bv, name, c_type):",
           "    t, _ = Type.parse_type_string(c_type)",
           "    bv.define_user_type(name, t)",
           ""]
    for sd in d["structs"]:
        out.append(f"_add(bv, {sd['name']!r}, {_binja_struct(sd)!r})")
    out.append("")
    out.append("# " + MARKER_JSON +
               json.dumps(d, separators=(",", ":"), sort_keys=True))
    return "\n".join(out) + "\n"


def _binja_struct(sd: dict) -> str:
    parts = []
    for fd in sd["fields"]:
        c = _binja_field(fd)
        if c:
            parts.append("    " + c)
    return "struct " + sd["name"] + " {\n" + "\n".join(parts) + "\n};"


def _binja_field(fd: dict) -> str:
    t = fd.get("type") or {}
    name = fd.get("name") or "x"
    k = t.get("k")
    if k == "prim":
        return f"{BINJA.get(t.get('n'), 'uint8_t')} {name};"
    if k == "str":
        return f"char {name}[{t.get('size') or 1}];"
    if k in ("bytes", None):
        return f"uint8_t {name}[{t.get('size') or fd.get('size') or 1}];"
    if k == "array":
        elem = t.get("elem") or {}
        et = BINJA.get(elem.get("n"), elem.get("n") or "uint8_t") if elem.get("k") == "prim" else (elem.get("n") or "uint8_t")
        return f"{et} {name}[{t.get('count')}];"
    if k == "named":
        return f"{t.get('n')} {name};"
    return f"uint8_t {name};  /* flattened {kd(k)} */"


def kd(k: str) -> str:
    return k or "bytes"


def parse_binja(text: str, source: str = "input") -> ir.Schema:
    return desc.from_desc(find_json_comment(text))


# ---------------------------------------------------------------- Hex Fiend

def emit_hexfiend(sch: ir.Schema) -> str:
    d = desc.to_desc(sch)
    lines = ["# generated by hfb - Hex Fiend binary template (Tcl)",
             "# The schema value below drives the parser loop; `parse` walks the",
             "# root structure and returns a list of {name value offset size}.",
             tcl_schema_block("schema", d).rstrip(),
             "",
             "proc parse {data} {",
             "    set out {}",
             "    set off 0",
             "    foreach f [dict get $schema structs] {",
             "        if {[dict get $f name] ne [dict get $schema root]} { continue }",
             "        foreach fd [dict get $f fields] {",
             "            set t [dict get $fd type]",
             "            if {[dict get $t k] ne \"prim\"} { continue }",
             "            set n [dict get $t n]",
             "            set size [expr {[string index $n 1] / 8}]",
             "            binary scan $data @$off c v",
             "            lappend out [list [dict get $fd name] $v $off $size]",
             "            incr off $size",
             "        }",
             "    }",
             "    return $out",
             "}"]
    return "\n".join(lines) + "\n"


def parse_hexfiend(text: str, source: str = "input") -> ir.Schema:
    """Hex Fiend templates are Tcl; hfb's own output embeds a schema word."""
    from . import native
    if 'set schema' not in text:
        return native.parse_hexfiend(text, source)
    return desc.from_desc(find_tcl_value(text, "schema"))


# --------------------------------------------------------------- UltraEdit

def emit_ultraedit(sch: ir.Schema) -> str:
    d = desc.to_desc(sch)
    lines = ["// generated by hfb - UltraEdit scripting (JavaScript)",
             "// UltraEdit has no declarative schema language, so the script walks",
             "// the open hex document using the schema object below.",
             js_schema_block("schema", d).rstrip(),
             "",
             "function fieldSize(t) {",
             "    if (t.n) { return parseInt(t.n.substr(1), 10) / 8; }",
             "    return t.size ? parseInt(t.size, 10) : 0;",
             "}",
             "",
             "var root = null;",
             "for (var i = 0; i < schema.structs.length; i++) {",
             "    if (schema.structs[i].name === schema.root) { root = schema.structs[i]; }",
             "}",
             "var report = [];",
             "if (root) {",
             "    var off = 0;",
             "    for (var j = 0; j < root.fields.length; j++) {",
             "        var f = root.fields[j];",
             "        if (!f.type || f.type.k !== 'prim') { continue; }",
             "        report.push({name: f.name, offset: off, size: fieldSize(f.type)});",
             "        off += fieldSize(f.type);",
             "    }",
             "}",
             "UltraEdit.outputWindow.write(JSON.stringify(report, null, 2));"]
    return "\n".join(lines) + "\n"


def parse_ultraedit(text: str, source: str = "input") -> ir.Schema:
    return desc.from_desc(find_js_object(text, "schema"))


# -------------------------------------------------------------------- ReHex

def emit_rehex(sch: ir.Schema) -> str:
    d = desc.to_desc(sch)
    lines = ["-- generated by hfb - ReHex script (Lua)",
             "-- ReHex exposes documents, templates and annotations rather than a",
             "-- declarative schema; this walks the document using the table below.",
             lua_schema_block("schema", d).rstrip(),
             "",
             "local pos = 0",
             "local out = {}",
             "for _, st in ipairs(schema.structs) do",
             "  if st.name == schema.root then",
             "    for _, f in ipairs(st.fields) do",
             "      if f.type and f.type.k == 'prim' then",
             "        local n = tonumber(f.type.n:sub(2)) // 8",
             "        out[#out + 1] = {name = f.name, off = pos, size = n}",
             "        pos = pos + n",
             "      end",
             "    end",
             "  end",
             "end",
             'print("schema " .. schema.id .. ": " .. #out .. " fields")']
    return "\n".join(lines) + "\n"


def parse_rehex(text: str, source: str = "input") -> ir.Schema:
    return desc.from_desc(find_lua_table(text, "schema"))
