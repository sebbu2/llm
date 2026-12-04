from __future__ import annotations

import base64
from datetime import datetime
import gzip
import json
import os
from pathlib import Path
import zlib
from typing import Any

from .models import EquippedItem, SaveState

try:
    from .rgss_marshal import decode_rgss_file
except ImportError:
    decode_rgss_file = None  # type: ignore

RGSS_DATA_EXTS = (".rvdata2", ".rvdata", ".rxdata")
RGSS_SAVE_EXTS = {".rvsave", ".rvdata2", ".rvdata", ".rxdata"}
META_SAVE_NAMES = {
    "global.rpgsave",
    "config.rpgsave",
    "global.rmmzsave",
    "config.rmmzsave",
}

NON_SAVE_JSON_NAMES = {
    "manualtransfile.json",
    "package.json",
    "tsconfig.json",
    "jsconfig.json",
}


def _looks_like_save_json(path: Path) -> bool:
    if path.name.lower() in NON_SAVE_JSON_NAMES:
        return False
    if path.suffix.lower() != ".json":
        return True
    parsed = _try_parse_json_text(path.read_text(encoding="utf-8", errors="ignore"))
    if not isinstance(parsed, dict):
        return False
    save_markers = {"system", "switches", "variables", "party", "actors", "mapId", "_mapId"}
    return any(k in parsed for k in save_markers)


def detect_engine(data_dir: Path) -> str:
    """Detect whether data_dir is MV/MZ (.json) or XP/VX/VX Ace (RGSS Marshal)."""
    if (data_dir / "System.json").exists():
        return "mv_mz"
    for ext in RGSS_DATA_EXTS:
        if (data_dir / f"System{ext}").exists():
            return ext.lstrip(".")
    return "unknown"


def find_data_dir(root: Path) -> Path:
    """Locate RPG Maker data directory across MV/MZ and XP/VX/VX Ace."""
    candidates = [root / "Data", root / "data", root / "www" / "data", root / "www" / "Data"]
    for c in candidates:
        if (c / "System.json").exists():
            return c
        for ext in RGSS_DATA_EXTS:
            if (c / f"System{ext}").exists():
                return c
    raise FileNotFoundError(
        f"Could not find System data under {root} (checked Data/, data/, www/data/)"
    )


def find_save_files(root: Path) -> tuple[Path | None, Path | None, Path | None]:
    """Return (latest_slot_save, global_save, config_save)."""
    save_dirs = [root / "save", root / "Save", root / "www" / "save", root / "www" / "Save", root]
    slot_files: list[Path] = []
    global_files: list[Path] = []
    config_files: list[Path] = []
    valid_exts = {".rmmzsave", ".rpgsave", ".rvsave", ".rvdata2", ".rvdata", ".rxdata", ".json", ".save"}

    for sdir in save_dirs:
        if not sdir.exists():
            continue
        for p in sdir.iterdir():
            if not p.is_file() or p.suffix.lower() not in valid_exts:
                continue
            low = p.name.lower()
            if low.startswith("global."):
                global_files.append(p)
            elif low.startswith("config."):
                config_files.append(p)
            elif low.startswith(("shared.", "achievements.")):
                continue
            else:
                slot_files.append(p)

    latest_slot = max(
        (p for p in slot_files if _looks_like_save_json(p)),
        key=lambda p: p.stat().st_mtime,
        default=None,
    )
    latest_global = max(global_files, key=lambda p: p.stat().st_mtime) if global_files else None
    latest_config = max(config_files, key=lambda p: p.stat().st_mtime) if config_files else None
    return latest_slot, latest_global, latest_config


def _key_to_str(k: Any) -> str:
    if isinstance(k, bytes):
        s = k.decode("utf-8", errors="ignore")
    else:
        s = str(getattr(k, "name", k))
    return s.lstrip("@")


def _unwrap_rgss_obj(obj: Any, active_stack: set[int] | None = None) -> Any:
    """Convert RubyObject / RGSS Marshal structures into plain dicts, lists, and primitives."""
    if obj is None or isinstance(obj, (bool, int, float, str)):
        return obj
    if isinstance(obj, bytes):
        return obj.decode("utf-8", errors="replace")
    if isinstance(obj, (list, tuple)):
        return [_unwrap_rgss_obj(x, active_stack) for x in obj]
    if isinstance(obj, dict):
        unwrapped = {_key_to_str(k): _unwrap_rgss_obj(v, active_stack) for k, v in obj.items()}
        if str(unwrapped.get("__class__") or "").lower() == "str" and isinstance(unwrapped.get("text"), str):
            return unwrapped["text"]
        return unwrapped

    if active_stack is None:
        active_stack = set()
    oid = id(obj)
    if oid in active_stack:
        return None
    active_stack.add(oid)
    try:
        out: dict[str, Any] = {}
        cls_name = getattr(obj, "ruby_class_name", None) or getattr(obj, "class_name", None)
        if cls_name:
            out["__class__"] = str(cls_name)

        attrs = getattr(obj, "attributes", None)
        if isinstance(attrs, dict):
            for k, v in attrs.items():
                out[_key_to_str(k)] = _unwrap_rgss_obj(v, active_stack)

        inst_dict = getattr(obj, "__dict__", None)
        if isinstance(inst_dict, dict):
            for k, v in inst_dict.items():
                if k in ("attributes", "ruby_class_name", "class_name"):
                    continue
                out[_key_to_str(k)] = _unwrap_rgss_obj(v, active_stack)

        if out.get("__class__") == "str" and isinstance(out.get("text"), str):
            return out["text"]
        return out if out else obj
    finally:
        active_stack.discard(oid)


def _deref_graph(val: Any, ref_table: dict[int, Any] | None = None, seen: set[int] | None = None) -> Any:
    """Resolve @c / @a / @ serialized references and normalize plain dicts/lists."""
    if seen is None:
        seen = set()

    if isinstance(val, dict):
        if "@c" in val and len(val) <= 3:
            cid = val.get("@c")
            if isinstance(cid, int) and ref_table and cid in ref_table and cid not in seen:
                seen.add(cid)
                try:
                    return _deref_graph(ref_table[cid], ref_table, seen)
                finally:
                    seen.discard(cid)

        if "@a" in val and isinstance(val["@a"], list):
            return [_deref_graph(x, ref_table, seen) for x in val["@a"]]

        out: dict[str, Any] = {}
        if "@" in val:
            out["__class__"] = val["@"]
        for k, v in val.items():
            if k in ("@c", "@a", "@"):
                continue
            out[str(k)] = _deref_graph(v, ref_table, seen)
        return out

    if isinstance(val, list):
        return [_deref_graph(x, ref_table, seen) for x in val]

    return val


def _try_parse_json_text(text: str | None) -> dict[str, Any] | None:
    if not text:
        return None
    s = text.strip()
    if not s:
        return None
    start = s.find("{")
    end = s.rfind("}")
    if start != -1 and end != -1 and end > start:
        candidate = s[start : end + 1]
        try:
            parsed = json.loads(candidate)
            if isinstance(parsed, dict):
                return parsed
        except Exception:
            pass
    return None


def _decode_rpgmaker_save(raw_bytes: bytes, path: Path) -> dict[str, Any]:
    """Decode MV (.rpgsave), MZ (.rmmzsave), or RGSS (.rvsave, .rvdata2, .rvdata, .rxdata) save payload."""
    if path.suffix.lower() in RGSS_SAVE_EXTS and decode_rgss_file is not None:
        obj = _unwrap_rgss_obj(decode_rgss_file(path))
        if isinstance(obj, list):
            merged: dict[str, Any] = {}
            for idx, entry in enumerate(obj):
                if isinstance(entry, dict):
                    for k, v in entry.items():
                        if k not in merged:
                            merged[k] = v
                        else:
                            merged[f"{k}__dump{idx}"] = v
            return merged
        return obj if isinstance(obj, dict) else {"raw": obj}

    # 1. Direct JSON bytes
    text_utf8 = raw_bytes.decode("utf-8", errors="replace")
    parsed = _try_parse_json_text(text_utf8)
    if parsed is not None:
        return parsed

    # 2. Gzip
    try:
        gunzipped = gzip.decompress(raw_bytes).decode("utf-8", errors="replace")
        parsed = _try_parse_json_text(gunzipped)
        if parsed is not None:
            return parsed
    except Exception:
        pass

    # 2b. UTF-8 text representing Latin-1 raw binary (e.g., zlib/gzip/deflate bytes)
    try:
        latin1_bytes = text_utf8.encode("latin-1")
        parsed = _try_parse_json_text(latin1_bytes.decode("utf-8", errors="replace"))
        if parsed is not None:
            return parsed
        try:
            gunzipped = gzip.decompress(latin1_bytes).decode("utf-8", errors="replace")
            parsed = _try_parse_json_text(gunzipped)
            if parsed is not None:
                return parsed
        except Exception:
            pass
        for wbits in (zlib.MAX_WBITS, -zlib.MAX_WBITS, zlib.MAX_WBITS + 32):
            try:
                inflated = zlib.decompress(latin1_bytes, wbits).decode("utf-8", errors="replace")
                parsed = _try_parse_json_text(inflated)
                if parsed is not None:
                    return parsed
            except Exception:
                pass
    except UnicodeEncodeError:
        pass

    # 3. Zlib / raw deflate
    for wbits in (zlib.MAX_WBITS, -zlib.MAX_WBITS, zlib.MAX_WBITS + 32):
        try:
            inflated = zlib.decompress(raw_bytes, wbits).decode("utf-8", errors="replace")
            parsed = _try_parse_json_text(inflated)
            if parsed is not None:
                return parsed
        except Exception:
            pass

    # 4. Base64 -> zlib / JSON
    stripped = text_utf8.strip()
    try:
        b64_bytes = base64.b64decode(stripped, validate=False)
        parsed = _try_parse_json_text(b64_bytes.decode("utf-8", errors="replace"))
        if parsed is not None:
            return parsed
        for wbits in (zlib.MAX_WBITS, -zlib.MAX_WBITS, zlib.MAX_WBITS + 32):
            try:
                inflated = zlib.decompress(b64_bytes, wbits).decode("utf-8", errors="replace")
                parsed = _try_parse_json_text(inflated)
                if parsed is not None:
                    return parsed
            except Exception:
                pass
    except Exception:
        pass

    # 5. LZString (all standard encodings; supports both lz_string and lzstring)
    for mod_name in ("lz_string", "lzstring"):
        try:
            lz_mod = __import__(mod_name)
            lz_cls = getattr(lz_mod, "LZString", lz_mod)
            lz = lz_cls() if callable(lz_cls) else lz_cls
            variants = [stripped]
            try:
                utf16_str = raw_bytes.decode("utf-16-le", errors="ignore")
                if utf16_str and utf16_str not in variants:
                    variants.append(utf16_str)
            except Exception:
                pass

            methods = (
                "decompress_from_base64",
                "decompressFromBase64",
                "decompress_from_utf16",
                "decompressFromUTF16",
                "decompress_from_encoded_uri_component",
                "decompressFromEncodedURIComponent",
                "decompress",
            )
            for text_var in variants:
                for method_name in methods:
                    fn = getattr(lz, method_name, None)
                    if callable(fn):
                        try:
                            out = fn(text_var)
                            parsed = _try_parse_json_text(out)
                            if parsed is not None:
                                return parsed
                        except Exception:
                            pass
        except Exception:
            pass

    preview_hex = raw_bytes[:24].hex(" ")
    preview_ascii = "".join(chr(b) if 32 <= b < 127 else "." for b in raw_bytes[:32])
    raise ValueError(
        f"Unable to decode save file '{path.name}' ({len(raw_bytes)} bytes; "
        f"head hex: {preview_hex}; ascii: {preview_ascii!r}). "
        f"The game may use custom save encryption or compression."
    )


def _extract_rgss_switch_var_list(raw_obj: Any) -> dict[int, Any]:
    """Normalize RGSS Game_Switches / Game_Variables."""
    if isinstance(raw_obj, dict):
        if "data" in raw_obj:
            return _extract_rgss_switch_var_list(raw_obj["data"])
        out: dict[int, Any] = {}
        for k, v in raw_obj.items():
            if str(k).isdigit():
                out[int(k)] = v
        return out
    if isinstance(raw_obj, list):
        return {idx: val for idx, val in enumerate(raw_obj)}
    return {}


def _unwrap_data_array(container: Any) -> list[Any] | dict[Any, Any] | None:
    """Unwrap RPG Maker MV/MZ/RGSS wrapper objects like {'__class__': 'Game_Switches', 'data': [...]}."""
    if isinstance(container, list):
        return container
    if isinstance(container, dict):
        if "_data" in container:
            return _unwrap_data_array(container["_data"])
        if "data" in container:
            return _unwrap_data_array(container["data"])
        return container
    return None


def _parse_item_bag(raw_bag: Any) -> dict[int, int]:
    """Normalize MV/MZ (_items) and RGSS (@items) dicts or arrays into {id: count}."""
    out: dict[int, int] = {}
    if isinstance(raw_bag, dict):
        for k, v in raw_bag.items():
            if str(k).isdigit() and isinstance(v, (int, float)) and int(v) > 0:
                out[int(k)] = int(v)
    elif isinstance(raw_bag, list):
        for idx, entry in enumerate(raw_bag):
            if isinstance(entry, (int, float)) and int(entry) > 0:
                out[idx] = int(entry)
            elif isinstance(entry, dict):
                eid = entry.get("id") or entry.get("item_id") or entry.get("_itemId")
                cnt = entry.get("count") or entry.get("quantity") or entry.get("amount") or 1
                if eid is not None and str(eid).isdigit() and int(cnt) > 0:
                    out[int(eid)] = int(cnt)
    return out


def load_save_state(root: Path) -> SaveState | None:
    """Load the latest slot save plus global/config metadata into a normalized SaveState."""
    save_path, global_path, config_path = find_save_files(root)
    if save_path is None and global_path is None and config_path is None:
        return None

    global_data: dict[str, Any] = {}
    if global_path is not None:
        try:
            global_data = _decode_rpgmaker_save(global_path.read_bytes(), global_path)
        except Exception:
            global_data = {}

    config_data: dict[str, Any] = {}
    if config_path is not None:
        try:
            config_data = _decode_rpgmaker_save(config_path.read_bytes(), config_path)
        except Exception:
            config_data = {}

    if save_path is None:
        ref_path = global_path or config_path
        assert ref_path is not None
        ts = datetime.fromtimestamp(os.path.getmtime(ref_path)).strftime("%Y-%m-%d %H:%M:%S")
        return SaveState(
            save_path=f"(none; metadata from {ref_path.name})",
            timestamp=ts,
            map_id=1,
            player_x=0,
            player_y=0,
            switches={},
            variables={},
            self_switches={},
            party_items={},
            actor_skills={},
            party_weapons={},
            party_armors={},
            equipped_count=0,
            equipped_items=[],
            quest_save_data={},
            global_data=global_data,
            config_data=config_data,
        )

    raw_decoded = _decode_rpgmaker_save(save_path.read_bytes(), save_path)
    dumps = raw_decoded.get("__dumps__") if isinstance(raw_decoded, dict) and isinstance(raw_decoded.get("__dumps__"), list) else None
    header_dump = dumps[0] if dumps and len(dumps) > 0 and isinstance(dumps[0], dict) else {}
    state_dump = dumps[1] if dumps and len(dumps) > 1 and isinstance(dumps[1], dict) else {}

    data: dict[str, Any] = {}
    for src_d in (header_dump, state_dump, raw_decoded if isinstance(raw_decoded, dict) else {}):
        for dk, dv in src_d.items():
            if dk == "__dumps__":
                continue
            if dk not in data or data[dk] in (None, {}, []):
                data[dk] = dv

    ref_table: dict[int, Any] = {}
    for container in (raw_decoded, state_dump, header_dump):
        if isinstance(container, dict):
            for rk, rv in container.items():
                if str(rk).isdigit():
                    ref_table[int(rk)] = rv

    sys_obj = (
        state_dump.get("system")
        if isinstance(state_dump.get("system"), dict)
        else data.get("system")
        if isinstance(data.get("system"), dict)
        else header_dump.get("system")
        if isinstance(header_dump.get("system"), dict)
        else {}
    )

    switches_raw = (
        _unwrap_data_array(data.get("switches"))
        or _unwrap_data_array(sys_obj.get("_switches"))
        or _unwrap_data_array(sys_obj.get("switches"))
        or _extract_rgss_switch_var_list(data.get("game_switches"))
    )
    variables_raw = (
        _unwrap_data_array(data.get("variables"))
        or _unwrap_data_array(sys_obj.get("_variables"))
        or _unwrap_data_array(sys_obj.get("variables"))
        or _extract_rgss_switch_var_list(data.get("game_variables"))
    )

    switches: dict[int, bool] = {}
    if isinstance(switches_raw, list):
        for idx, val in enumerate(switches_raw):
            switches[idx] = bool(val)
    elif isinstance(switches_raw, dict):
        for k, v in switches_raw.items():
            if str(k).isdigit():
                switches[int(k)] = bool(v)

    variables: dict[int, Any] = {}
    if isinstance(variables_raw, list):
        for idx, val in enumerate(variables_raw):
            variables[idx] = val
    elif isinstance(variables_raw, dict):
        for k, v in variables_raw.items():
            if str(k).isdigit():
                variables[int(k)] = v

    self_switches: dict[str, bool] = {}
    ss_container = data.get("selfSwitches") or data.get("self_switches") or {}
    if isinstance(ss_container, dict):
        inner = (
            ss_container.get("_data")
            if isinstance(ss_container.get("_data"), dict)
            else ss_container.get("data")
            if isinstance(ss_container.get("data"), dict)
            else ss_container
        )
        for k, v in inner.items():
            if str(k) == "__class__":
                continue
            norm_k = str(k).replace(",", ":").replace("[", "").replace("]", "").replace(" ", "")
            self_switches[norm_k] = bool(v)

    map_data = data.get("map") or data.get("game_map") or {}
    player_data = data.get("player") or data.get("game_player") or {}

    raw_map_id = None
    if isinstance(map_data, dict):
        for mk in ("_mapId", "mapId", "map_id"):
            if map_data.get(mk) not in (None, 0):
                raw_map_id = map_data.get(mk)
                break
    if raw_map_id is None and isinstance(player_data, dict):
        for pk in ("_newMapId", "new_map_id", "_mapId", "mapId", "map_id"):
            if player_data.get(pk) not in (None, 0):
                raw_map_id = player_data.get(pk)
                break
    if raw_map_id is None:
        raw_map_id = data.get("mapId") or data.get("map_id") or 1

    map_id = int(raw_map_id)
    player_x = 0
    player_y = 0
    if isinstance(player_data, dict):
        for xk in ("_x", "x", "_realX", "real_x"):
            if player_data.get(xk) is not None:
                player_x = int(player_data[xk])
                break
        for yk in ("_y", "y", "_realY", "real_y"):
            if player_data.get(yk) is not None:
                player_y = int(player_data[yk])
                break

    party = data.get("party") or data.get("game_party") or {}
    if not isinstance(party, dict):
        party = {}

    party_items = _parse_item_bag(party.get("_items") if party.get("_items") is not None else party.get("items"))
    party_weapons = _parse_item_bag(party.get("_weapons") if party.get("_weapons") is not None else party.get("weapons"))
    party_armors = _parse_item_bag(party.get("_armors") if party.get("_armors") is not None else party.get("armors"))

    raw_party_actors = _deref_graph(
        party.get("_actors") if party.get("_actors") is not None else party.get("actors"),
        ref_table,
    )
    if isinstance(raw_party_actors, dict):
        raw_party_actors = raw_party_actors.get("_data") or raw_party_actors.get("data") or list(raw_party_actors.values())
    active_party_ids: list[int] = []
    if isinstance(raw_party_actors, list):
        for entry in raw_party_actors:
            if isinstance(entry, (int, float)) and int(entry) > 0:
                aid_val = int(entry)
                if aid_val not in active_party_ids:
                    active_party_ids.append(aid_val)
            elif isinstance(entry, dict):
                aid_raw = entry.get("_actorId") or entry.get("actorId") or entry.get("actor_id") or entry.get("id")
                if aid_raw is not None and str(aid_raw).isdigit() and int(aid_raw) > 0:
                    aid_val = int(aid_raw)
                    if aid_val not in active_party_ids:
                        active_party_ids.append(aid_val)

    actor_skills: dict[int, set[int]] = {}
    actors = _deref_graph(data.get("actors") or data.get("game_actors") or {}, ref_table)
    actor_list = actors.get("_data") or actors.get("data") if isinstance(actors, dict) else actors
    if isinstance(actor_list, dict):
        actor_list = list(actor_list.values())
    if isinstance(actor_list, list):
        actor_list = [_deref_graph(a, ref_table) for a in actor_list]

    equipped_items: list[EquippedItem] = []
    equipped_count = 0
    if isinstance(actor_list, list):
        for actor in actor_list:
            if not isinstance(actor, dict):
                continue
            aid = int(
                actor.get("_actorId")
                or actor.get("actorId")
                or actor.get("actor_id")
                or actor.get("id")
                or 0
            )
            skills_arr = _deref_graph(
                actor.get("_skills") if actor.get("_skills") is not None else actor.get("skills"),
                ref_table,
            )
            if aid and isinstance(skills_arr, list):
                actor_skills[aid] = {
                    int(s) for s in skills_arr if isinstance(s, (int, float)) or str(s).isdigit()
                }

            equips = _deref_graph(
                actor.get("_equips") if actor.get("_equips") is not None else actor.get("equips"),
                ref_table,
            )
            if isinstance(equips, list):
                for slot_idx, raw_eq in enumerate(equips):
                    eq = _deref_graph(raw_eq, ref_table)
                    if isinstance(eq, dict):
                        data_cls = str(
                            eq.get("_dataClass") or eq.get("dataClass") or eq.get("kind") or ""
                        ).lower()
                        eq_id = (
                            eq.get("_itemId")
                            or eq.get("itemId")
                            or eq.get("item_id")
                            or eq.get("id")
                            or 0
                        )
                        if isinstance(eq_id, (int, float)) and int(eq_id) > 0:
                            equipped_count += 1
                            kind = (
                                "weapon"
                                if "weapon" in data_cls
                                else "armor"
                                if "armor" in data_cls
                                else "item"
                                if "item" in data_cls
                                else ("weapon" if slot_idx == 0 else "armor")
                            )
                            equipped_items.append(
                                EquippedItem(
                                    actor_id=aid,
                                    slot_index=slot_idx,
                                    kind=kind,
                                    item_id=int(eq_id),
                                )
                            )
                    elif isinstance(eq, (int, float)) and int(eq) > 0:
                        equipped_count += 1
                        equipped_items.append(
                            EquippedItem(
                                actor_id=aid,
                                slot_index=slot_idx,
                                kind="weapon" if slot_idx == 0 else "armor",
                                item_id=int(eq),
                            )
                        )

    # VisuMZ_2_QuestSystem / custom quest structures
    quest_save_data: dict[str, Any] = {}
    if isinstance(sys_obj, dict):
        for k, v in sys_obj.items():
            if "quest" in str(k).lower():
                quest_save_data[str(k)] = v
    if isinstance(data, dict):
        for k, v in data.items():
            if "quest" in str(k).lower() and str(k) not in quest_save_data:
                quest_save_data[str(k)] = v

    ts = datetime.fromtimestamp(os.path.getmtime(save_path)).strftime("%Y-%m-%d %H:%M:%S")
    return SaveState(
        save_path=str(save_path),
        timestamp=ts,
        map_id=map_id,
        player_x=player_x,
        player_y=player_y,
        switches=switches,
        variables=variables,
        self_switches=self_switches,
        party_items=party_items,
        actor_skills=actor_skills,
        party_weapons=party_weapons,
        party_armors=party_armors,
        equipped_count=equipped_count,
        equipped_items=equipped_items,
        active_party_ids=active_party_ids,
        quest_save_data=quest_save_data,
        global_data=global_data,
        config_data=config_data,
    )


def _read_asset(data_dir: Path, stem: str, default: Any) -> Any:
    json_p = data_dir / f"{stem}.json"
    if json_p.exists():
        return json.loads(json_p.read_text(encoding="utf-8"))
    for ext in RGSS_DATA_EXTS:
        rgss_p = data_dir / f"{stem}{ext}"
        if rgss_p.exists() and decode_rgss_file is not None:
            return _unwrap_rgss_obj(decode_rgss_file(rgss_p))
    return default


def _normalize_rgss_names(raw_names: Any) -> list[str]:
    if isinstance(raw_names, list):
        return [str(x or "") for x in raw_names]
    if isinstance(raw_names, dict):
        max_id = max([int(k) for k in raw_names.keys() if str(k).isdigit()] + [0])
        out = [""] * (max_id + 1)
        for k, v in raw_names.items():
            if str(k).isdigit():
                out[int(k)] = str(v or "")
        return out
    return []


def load_game_data(data_dir: Path) -> dict[str, Any]:
    """Load System, MapInfos, Maps, CommonEvents, Items, and Skills for MV/MZ or XP/VX/VX Ace."""
    engine = detect_engine(data_dir)
    system = _unwrap_rgss_obj(_read_asset(data_dir, "System", {}))
    map_infos = _unwrap_rgss_obj(_read_asset(data_dir, "MapInfos", []))
    common_events = _unwrap_rgss_obj(_read_asset(data_dir, "CommonEvents", []))
    items = _unwrap_rgss_obj(_read_asset(data_dir, "Items", []))
    skills = _unwrap_rgss_obj(_read_asset(data_dir, "Skills", []))
    actors = _unwrap_rgss_obj(_read_asset(data_dir, "Actors", []))
    armors = _unwrap_rgss_obj(_read_asset(data_dir, "Armors", []))
    classes = _unwrap_rgss_obj(_read_asset(data_dir, "Classes", []))
    enemies = _unwrap_rgss_obj(_read_asset(data_dir, "Enemies", []))
    states = _unwrap_rgss_obj(_read_asset(data_dir, "States", []))
    troops = _unwrap_rgss_obj(_read_asset(data_dir, "Troops", []))
    weapons = _unwrap_rgss_obj(_read_asset(data_dir, "Weapons", []))
    animations = _unwrap_rgss_obj(_read_asset(data_dir, "Animations", []))
    tilesets = _unwrap_rgss_obj(_read_asset(data_dir, "Tilesets", []))

    if isinstance(system, dict):
        system = dict(system)
        system["switches"] = _normalize_rgss_names(system.get("switches"))
        system["variables"] = _normalize_rgss_names(system.get("variables"))

    maps: dict[int, dict[str, Any]] = {}
    map_names: dict[int, str] = {}
    if isinstance(map_infos, dict):
        for k, info in map_infos.items():
            if isinstance(info, dict) and str(k).isdigit():
                mid = int(k)
                map_names[mid] = info.get("name") or f"Map {mid}"
    elif isinstance(map_infos, list):
        for idx, info in enumerate(map_infos):
            if isinstance(info, dict):
                mid = int(info.get("id") or idx)
                if mid > 0:
                    map_names[mid] = info.get("name") or f"Map {mid}"

    for p in sorted(data_dir.glob("Map*")):
        if p.stem.startswith("MapInfos"):
            continue
        num_part = p.stem.replace("Map", "")
        if num_part.isdigit():
            mid = int(num_part)
            if p.suffix.lower() in RGSS_DATA_EXTS and decode_rgss_file is not None:
                mobj = _unwrap_rgss_obj(decode_rgss_file(p))
            else:
                mobj = json.loads(p.read_text(encoding="utf-8"))
            if isinstance(mobj, dict):
                if isinstance(mobj.get("events"), dict):
                    ev_list: list[Any] = []
                    for eid_str, ev in mobj["events"].items():
                        if isinstance(ev, dict):
                            ev_copy = dict(ev)
                            ev_copy.setdefault("id", int(eid_str) if eid_str.isdigit() else 0)
                            ev_list.append(ev_copy)
                    mobj["events"] = ev_list
                maps[mid] = mobj
                map_names.setdefault(mid, mobj.get("display_name") or mobj.get("displayName") or f"Map {mid}")

    return {
        "data_dir": str(data_dir),
        "engine": engine,
        "system": system,
        "map_names": map_names,
        "maps": maps,
        "common_events": common_events,
        "items": items,
        "skills": skills,
        "actors": actors,
        "armors": armors,
        "classes": classes,
        "enemies": enemies,
        "states": states,
        "troops": troops,
        "weapons": weapons,
        "animations": animations,
        "tilesets": tilesets,
    }


def _candidate_translation_dirs(root: Path, data_dir: Path | None = None) -> list[Path]:
    dirs: list[Path] = [
        root,
        root.parent,
        root / "www",
        root / "translation",
        root / "Translations",
        root / "www" / "translation",
        root / "www" / "Translations",
    ]
    if data_dir is not None:
        dirs.extend([
            data_dir,
            data_dir.parent,
            data_dir.parent.parent,
            data_dir.parent / "translation",
            data_dir.parent / "Translations",
        ])
    out: list[Path] = []
    seen: set[Path] = set()
    for d in dirs:
        try:
            rd = d.resolve()
        except Exception:
            rd = d
        if rd not in seen:
            seen.add(rd)
            out.append(d)
    return out


def find_manual_trans_file(root: Path, data_dir: Path | None = None) -> Path | None:
    """Locate ManualTransFile.json in standard RPG Maker / MTool / Translator++ locations."""
    search_dirs = _candidate_translation_dirs(root, data_dir)
    for d in search_dirs:
        c = d / "ManualTransFile.json"
        if c.is_file():
            return c

    for d in search_dirs:
        if not d.is_dir():
            continue
        try:
            for p in sorted(d.iterdir()):
                if p.is_file() and p.suffix.lower() == ".json" and "manualtransfile" in p.name.lower():
                    return p
        except Exception:
            continue
    return None


def find_trs_data_file(root: Path, data_dir: Path | None = None) -> Path | None:
    """Locate MTool's TrsData.bin in standard RPG Maker / MTool locations."""
    search_dirs = _candidate_translation_dirs(root, data_dir)
    for d in search_dirs:
        for name in ("TrsData.bin", "trsdata.bin", "TrsData.dat", "trsdata.dat"):
            c = d / name
            if c.is_file():
                return c

    for d in search_dirs:
        if not d.is_dir():
            continue
        try:
            for p in sorted(d.iterdir()):
                if p.is_file() and "trsdata" in p.name.lower() and p.suffix.lower() in (".bin", ".dat", ".json"):
                    return p
        except Exception:
            continue
    return None


import unicodedata

_CHARSET_FALLBACKS: tuple[str, ...] = (
    "utf-8-sig",
    "utf-8",
    "utf-16",
    "utf-16-le",
    "utf-16-be",
    "cp932",
    "shift_jis",
    "euc-jp",
    "cp1252",
    "latin-1",
)


def _repair_mojibake(text: str) -> list[str]:
    """Generate candidate strings if text suffered encoding/charset drift or replacement chars."""
    candidates: list[str] = [text]
    if "\ufffd" in text or "\u00c3" in text or "\u00e3" in text:
        for src_enc in ("cp932", "shift_jis", "cp1252", "latin-1"):
            try:
                raw_b = text.encode(src_enc)
                for dst_enc in ("utf-8", "cp932", "shift_jis", "utf-16-le"):
                    try:
                        decoded = raw_b.decode(dst_enc)
                        if decoded and decoded not in candidates:
                            candidates.append(decoded)
                    except Exception:
                        continue
            except Exception:
                continue
    return candidates


def _norm_trans_key(text: str) -> str:
    s = text.replace("\r\n", "\n").replace("\r", "\n")
    return unicodedata.normalize("NFC", s)


def _norm_compat_key(text: str) -> str:
    s = text.replace("\r\n", "\n").replace("\r", "\n")
    return unicodedata.normalize("NFKC", s)


def _try_decode_json_bytes(raw_bytes: bytes) -> tuple[Any | None, str | None]:
    for enc in _CHARSET_FALLBACKS:
        try:
            text = raw_bytes.decode(enc)
            parsed = json.loads(text)
            if isinstance(parsed, (dict, list)):
                return parsed, enc
        except Exception:
            continue

    # Try extracting outermost JSON object/array if surrounded by binary header/footer bytes
    for enc in ("utf-8", "utf-16-le", "cp932"):
        try:
            text = raw_bytes.decode(enc, errors="ignore")
            s_obj = text.find("{")
            e_obj = text.rfind("}")
            if s_obj != -1 and e_obj > s_obj:
                parsed = json.loads(text[s_obj : e_obj + 1])
                if isinstance(parsed, dict):
                    return parsed, enc
        except Exception:
            continue
    return None, None


MTOOL_TRSDATA_MAGIC = b"\x99\x99\x99\x98"


def _inspect_mtool_trsdata_header(raw: bytes) -> str | None:
    """Inspect MTool encrypted TrsData.bin header (magic 99 99 99 98 + version + 32-char hash)."""
    if len(raw) >= 37 and raw[:4] == MTOOL_TRSDATA_MAGIC:
        ver = raw[4]
        key_id = raw[5:37].decode("ascii", errors="replace")
        return f"MTool encrypted TrsData.bin v{ver} (magic 99999998, key_id={key_id!r}, payload={len(raw) - 37} bytes)"
    if len(raw) >= 4 and raw[:4] == MTOOL_TRSDATA_MAGIC:
        return f"MTool encrypted TrsData.bin (magic 99999998, {len(raw)} bytes)"
    return None


def _decode_trs_data_bin(path: Path) -> tuple[Any | None, str | None]:
    """Decode MTool TrsData.bin (raw JSON, zlib/gzip compressed, header+zlib stream, or XOR-obfuscated)."""
    raw = path.read_bytes()
    if not raw:
        return None, None

    # 1. Direct JSON bytes
    parsed, enc = _try_decode_json_bytes(raw)
    if parsed is not None:
        return parsed, f"raw:{enc}"

    # 2. Direct gzip / zlib / raw deflate at offset 0
    for wbits, label in (
        (zlib.MAX_WBITS + 32, "gzip/zlib"),
        (zlib.MAX_WBITS, "zlib"),
        (-zlib.MAX_WBITS, "deflate"),
    ):
        try:
            decomp = zlib.decompress(raw, wbits)
            parsed, enc = _try_decode_json_bytes(decomp)
            if parsed is not None:
                return parsed, f"{label}:{enc}"
        except Exception:
            pass

    # 3. Scan for embedded zlib/gzip headers after a binary prefix (MTool header + zlib payload)
    scan_limit = min(len(raw), 512)
    zlib_magics = (b"\x78\x9c", b"\x78\xda", b"\x78\x01", b"\x78\x5e", b"\x1f\x8b")
    for offset in range(1, scan_limit):
        if raw[offset : offset + 2] in zlib_magics:
            wbits = zlib.MAX_WBITS + 32 if raw[offset : offset + 2] == b"\x1f\x8b" else zlib.MAX_WBITS
            try:
                decomp = zlib.decompress(raw[offset:], wbits)
                parsed, enc = _try_decode_json_bytes(decomp)
                if parsed is not None:
                    return parsed, f"offset@{offset}:{enc}"
            except Exception:
                continue

    # 4. Single-byte XOR brute-force check on header (looking for `{` = 0x7B or zlib `78 9c` / `78 da`)
    first_b = raw[0]
    for target_b in (0x7B, 0x78, 0x1F):
        xor_key = first_b ^ target_b
        if xor_key == 0:
            continue
        xored = bytes(b ^ xor_key for b in raw)
        parsed, enc = _try_decode_json_bytes(xored)
        if parsed is not None:
            return parsed, f"xor(0x{xor_key:02x}):{enc}"
        for wbits in (zlib.MAX_WBITS + 32, zlib.MAX_WBITS, -zlib.MAX_WBITS):
            try:
                decomp = zlib.decompress(xored, wbits)
                parsed, enc = _try_decode_json_bytes(decomp)
                if parsed is not None:
                    return parsed, f"xor(0x{xor_key:02x})+zlib:{enc}"
            except Exception:
                continue

    mtool_hdr_info = _inspect_mtool_trsdata_header(raw)
    if mtool_hdr_info is not None:
        return None, mtool_hdr_info

    return None, None


def _decode_translation_file(path: Path) -> tuple[Any | None, str | None]:
    if path.suffix.lower() in (".bin", ".dat") or "trsdata" in path.name.lower():
        parsed, enc = _decode_trs_data_bin(path)
        if parsed is not None:
            return parsed, enc

    raw_bytes = path.read_bytes()
    parsed, enc = _try_decode_json_bytes(raw_bytes)
    if parsed is not None:
        return parsed, enc

    # Last-resort lossy UTF-8 decode so non-standard or partially corrupted files still load
    try:
        lossy_text = raw_bytes.decode("utf-8", errors="replace")
        parsed = json.loads(lossy_text)
        if isinstance(parsed, (dict, list)):
            return parsed, "utf-8(replace)"
    except Exception:
        pass
    return None, None


def _collect_translation_pairs(raw: Any, mapping: dict[str, str]) -> int:
    """Index valid (non-empty, changed) translation pairs from a parsed JSON dict/list into mapping."""
    added = 0

    def _index_pair(src_key: str, dst_val: str) -> None:
        nonlocal added
        added += 1
        for k_var in _repair_mojibake(src_key):
            nk = _norm_trans_key(k_var)
            ck = _norm_compat_key(k_var)
            nv = _norm_trans_key(dst_val)
            mapping.setdefault(k_var, dst_val)
            mapping.setdefault(nk, nv)
            mapping.setdefault(ck, nv)
            mapping.setdefault(nk.strip(), nv.strip())
            mapping.setdefault(ck.strip(), nv.strip())

            if "\n" in nk and "\n" in nv:
                k_lines = nk.split("\n")
                v_lines = nv.split("\n")
                if len(k_lines) == len(v_lines):
                    for kl, vl in zip(k_lines, v_lines):
                        kl_s = kl.strip()
                        vl_s = vl.strip()
                        if kl_s and vl_s and kl_s != vl_s:
                            mapping.setdefault(kl, vl)
                            mapping.setdefault(kl_s, vl_s)
                            mapping.setdefault(_norm_compat_key(kl), vl)
                            mapping.setdefault(_norm_compat_key(kl_s), vl_s)

    def _extract_val_str(v: Any) -> str | None:
        if isinstance(v, str):
            return v
        if isinstance(v, list) and v:
            for elem in v:
                s = _extract_val_str(elem)
                if s and s.strip():
                    return s
            return None
        if isinstance(v, dict):
            for subk in ("translation", "text", "en", "target", "value", "trans", "dst"):
                if isinstance(v.get(subk), str) and v[subk].strip():
                    return v[subk]
        return None

    # Handle nested MTool TrsData structures like {"data": {...}} or {"translations": {...}}
    target_obj = raw
    if isinstance(raw, dict):
        for wrapper_k in ("data", "translations", "trsData", "dict"):
            if isinstance(raw.get(wrapper_k), dict) and len(raw[wrapper_k]) > 0:
                # Only unwrap if top-level doesn't already look like a direct string map
                direct_str_vals = sum(1 for v in raw.values() if isinstance(v, str))
                if direct_str_vals == 0:
                    target_obj = raw[wrapper_k]
                    break

    if isinstance(target_obj, dict):
        items_iter = list(target_obj.items())
    elif isinstance(target_obj, list):
        items_iter = []
        for entry in target_obj:
            if isinstance(entry, dict):
                k_cand = entry.get("key") or entry.get("source") or entry.get("src") or entry.get("original") or entry.get("jp")
                v_cand = _extract_val_str(entry)
                if isinstance(k_cand, str) and isinstance(v_cand, str):
                    items_iter.append((k_cand, v_cand))
            elif isinstance(entry, (list, tuple)) and len(entry) >= 2 and isinstance(entry[0], str):
                items_iter.append((entry[0], entry[1]))
    else:
        items_iter = []

    for k, v in items_iter:
        if not isinstance(k, str):
            continue
        val_str = _extract_val_str(v)
        if not val_str or not val_str.strip() or val_str == k:
            continue
        _index_pair(k, val_str)

    return added


def load_manual_translations_with_info(
    root: Path, data_dir: Path | None = None
) -> tuple[dict[str, str], Path | None, list[str]]:
    """Load translations from ManualTransFile.json and/or MTool TrsData.bin and return diagnostic notes."""
    json_path = find_manual_trans_file(root, data_dir)
    trs_path = find_trs_data_file(root, data_dir)

    mapping: dict[str, str] = {}
    used_path: Path | None = None
    notes: list[str] = []

    if trs_path is not None:
        sz = trs_path.stat().st_size
        raw_trs, trs_mode = _decode_translation_file(trs_path)
        if raw_trs is not None:
            before = len(mapping)
            added = _collect_translation_pairs(raw_trs, mapping)
            total_keys = len(raw_trs) if isinstance(raw_trs, (dict, list)) else 0
            notes.append(
                f"TrsData={trs_path} ({sz} bytes, {trs_mode}, {total_keys} entries, {added} non-empty translations, +{len(mapping) - before} indexed keys)"
            )
            if added > 0:
                used_path = trs_path
        else:
            head_hex = trs_path.read_bytes()[:16].hex(" ")
            detail_mode = trs_mode or f"unrecognized binary/text format (head: {head_hex})"
            notes.append(f"TrsData={trs_path} ({sz} bytes, {detail_mode}, 0 non-empty translations)")

    if json_path is not None:
        sz = json_path.stat().st_size
        raw_json, detected_enc = _decode_translation_file(json_path)
        if raw_json is not None:
            if detected_enc and detected_enc not in ("utf-8",) and not detected_enc.endswith("(replace)"):
                try:
                    normalized_json = json.dumps(raw_json, ensure_ascii=False, indent=2)
                    json_path.write_text(normalized_json + "\n", encoding="utf-8")
                except Exception:
                    pass
            before = len(mapping)
            added_json = _collect_translation_pairs(raw_json, mapping)
            total_keys = len(raw_json) if isinstance(raw_json, (dict, list)) else 0
            notes.append(
                f"ManualTransFile={json_path} ({sz} bytes, {detected_enc}, {total_keys} keys, {added_json} non-empty translations, +{len(mapping) - before} indexed keys)"
            )
            if added_json > 0 and used_path is None:
                used_path = json_path
        else:
            notes.append(f"ManualTransFile={json_path} ({sz} bytes, failed to decode)")

    if trs_path is None and json_path is None:
        notes.append("no TrsData.bin or ManualTransFile.json found")

    if used_path is None:
        used_path = trs_path or json_path

    return mapping, used_path, notes


def load_manual_translations(root: Path, data_dir: Path | None = None) -> tuple[dict[str, str], Path | None]:
    """Load translations from ManualTransFile.json and/or MTool TrsData.bin with charset & binary decompression."""
    json_path = find_manual_trans_file(root, data_dir)
    trs_path = find_trs_data_file(root, data_dir)

    mapping: dict[str, str] = {}
    used_path: Path | None = None

    # 1. Try TrsData.bin first if present (since MTool stores live/packed translations here)
    if trs_path is not None:
        raw_trs, _ = _decode_translation_file(trs_path)
        if raw_trs is not None:
            added = _collect_translation_pairs(raw_trs, mapping)
            if added > 0:
                used_path = trs_path

    # 2. Also load ManualTransFile.json (fills in any extra keys or serves as primary when TrsData.bin is absent)
    if json_path is not None:
        raw_json, detected_enc = _decode_translation_file(json_path)
        if raw_json is not None:
            if detected_enc and detected_enc not in ("utf-8",) and not detected_enc.endswith("(replace)"):
                try:
                    normalized_json = json.dumps(raw_json, ensure_ascii=False, indent=2)
                    json_path.write_text(normalized_json + "\n", encoding="utf-8")
                except Exception:
                    pass
            added_json = _collect_translation_pairs(raw_json, mapping)
            if added_json > 0 and used_path is None:
                used_path = json_path

    if used_path is None:
        used_path = trs_path or json_path

    return mapping, used_path


def _tr_str(val: Any, trans: dict[str, str]) -> Any:
    if not isinstance(val, str) or not val or not trans:
        return val

    for candidate in _repair_mojibake(val):
        if candidate in trans:
            return trans[candidate]
        norm = _norm_trans_key(candidate)
        if norm in trans:
            return trans[norm]
        compat = _norm_compat_key(candidate)
        if compat in trans:
            return trans[compat]
        stripped = norm.strip()
        if stripped in trans:
            lead = candidate[: len(candidate) - len(candidate.lstrip())]
            trail = candidate[len(candidate.rstrip()) :]
            return f"{lead}{trans[stripped]}{trail}"
        c_stripped = compat.strip()
        if c_stripped in trans:
            lead = candidate[: len(candidate) - len(candidate.lstrip())]
            trail = candidate[len(candidate.rstrip()) :]
            return f"{lead}{trans[c_stripped]}{trail}"
        if "\n" in norm:
            lines = norm.split("\n")
            changed = False
            out_lines: list[str] = []
            for line in lines:
                line_c = _norm_compat_key(line)
                if line in trans:
                    out_lines.append(trans[line])
                    changed = True
                elif line_c in trans:
                    out_lines.append(trans[line_c])
                    changed = True
                elif line.strip() in trans:
                    lead = line[: len(line) - len(line.lstrip())]
                    trail = line[len(line.rstrip()) :]
                    out_lines.append(f"{lead}{trans[line.strip()]}{trail}")
                    changed = True
                elif line_c.strip() in trans:
                    lead = line[: len(line) - len(line.lstrip())]
                    trail = line[len(line.rstrip()) :]
                    out_lines.append(f"{lead}{trans[line_c.strip()]}{trail}")
                    changed = True
                else:
                    out_lines.append(line)
            if changed:
                return "\n".join(out_lines)
    return val


def _translate_script_literals(script: str, trans: dict[str, str]) -> str:
    """Translate double/single-quoted string literals inside RPG Maker script commands/operands."""
    if not script or not trans:
        return script
    import re

    def _repl(m: re.Match[str]) -> str:
        quote = m.group(1)
        inner = m.group(2)
        tr_inner = _tr_str(inner, trans)
        if tr_inner != inner:
            return f"{quote}{tr_inner}{quote}"
        return m.group(0)

    return re.sub(r"([\"'])([^\"'\r\n]+)\1", _repl, script)


def _translate_command_list(cmds: Any, trans: dict[str, str]) -> Any:
    if not isinstance(cmds, list) or not trans:
        return cmds
    for cmd in cmds:
        if not isinstance(cmd, dict):
            continue
        code = cmd.get("code", 0)
        params = cmd.get("parameters")
        if not isinstance(params, list):
            continue
        # 101: Show Text header (speaker name in MZ at index 4)
        if code == 101 and len(params) >= 5 and isinstance(params[4], str):
            params[4] = _tr_str(params[4], trans)
        # 401: Show Text line, 405: Scrolling Text line, 108/408: Comment lines
        elif code in (401, 405, 108, 408) and len(params) >= 1 and isinstance(params[0], str):
            params[0] = _tr_str(params[0], trans)
        # 102: Show Choices ([choices_list, ...])
        elif code == 102 and len(params) >= 1 and isinstance(params[0], list):
            params[0] = [_tr_str(ch, trans) if isinstance(ch, str) else ch for ch in params[0]]
        # 402: When [choice_idx, choice_text]
        elif code == 402 and len(params) >= 2 and isinstance(params[1], str):
            params[1] = _tr_str(params[1], trans)
        # 122: Control Variables (op_type == 4 is Script expression/string literal)
        elif code == 122 and len(params) >= 5 and params[3] == 4 and isinstance(params[4], str):
            params[4] = _translate_script_literals(params[4], trans)
        # 320: Change Name, 324: Change Nickname, 325: Change Profile
        elif code in (320, 324, 325) and len(params) >= 2 and isinstance(params[1], str):
            params[1] = _tr_str(params[1], trans)
        # 355/655: Script / Script continuation
        elif code in (355, 655) and len(params) >= 1 and isinstance(params[0], str):
            params[0] = _translate_script_literals(params[0], trans)
        # 356: MV Plugin Command string
        elif code == 356 and len(params) >= 1 and isinstance(params[0], str):
            params[0] = _tr_str(params[0], trans)
        # 357: MZ Plugin Command args dict
        elif code == 357 and len(params) >= 4 and isinstance(params[3], dict):
            for ak, av in list(params[3].items()):
                if isinstance(av, str):
                    params[3][ak] = _tr_str(av, trans)
    return cmds


def _translate_db_table(entries: Any, trans: dict[str, str]) -> Any:
    if not isinstance(entries, list) or not trans:
        return entries
    text_fields = ("name", "description", "nickname", "profile", "note", "message1", "message2", "message3", "message4")
    for entry in entries:
        if not isinstance(entry, dict):
            continue
        for f in text_fields:
            if isinstance(entry.get(f), str):
                entry[f] = _tr_str(entry[f], trans)
        if isinstance(entry.get("pages"), list):
            for page in entry["pages"]:
                if isinstance(page, dict) and isinstance(page.get("list"), list):
                    _translate_command_list(page["list"], trans)
    return entries


def apply_manual_translations(game_data: dict[str, Any], trans: dict[str, str]) -> dict[str, Any]:
    """Translate items, armors, weapons, switches, variables, common events, actors, maps, comments, and other DB entries in-place."""
    if not trans:
        return game_data

    # Snapshot untranslated names so regex detectors (achievements, hstats, quests) still match original JP keywords
    sys_orig = game_data.get("system")
    if isinstance(sys_orig, dict):
        game_data.setdefault("_orig_switches", list(sys_orig.get("switches") or []))
        game_data.setdefault("_orig_variables", list(sys_orig.get("variables") or []))
    ce_orig = game_data.get("common_events")
    if isinstance(ce_orig, list):
        game_data.setdefault(
            "_orig_common_event_names",
            [ce.get("name", "") if isinstance(ce, dict) else "" for ce in ce_orig],
        )

    system = game_data.get("system")
    if isinstance(system, dict):
        if isinstance(system.get("gameTitle"), str):
            system["gameTitle"] = _tr_str(system["gameTitle"], trans)
        if isinstance(system.get("switches"), list):
            system["switches"] = [_tr_str(s, trans) for s in system["switches"]]
        if isinstance(system.get("variables"), list):
            system["variables"] = [_tr_str(v, trans) for v in system["variables"]]
        for arr_key in ("elements", "skillTypes", "weaponTypes", "armorTypes", "equipTypes"):
            if isinstance(system.get(arr_key), list):
                system[arr_key] = [_tr_str(x, trans) for x in system[arr_key]]
        terms = system.get("terms")
        if isinstance(terms, dict):
            for tk, tv in list(terms.items()):
                if isinstance(tv, list):
                    terms[tk] = [_tr_str(x, trans) for x in tv]
                elif isinstance(tv, dict):
                    for mk, mv in list(tv.items()):
                        if isinstance(mv, str):
                            tv[mk] = _tr_str(mv, trans)

    map_names = game_data.get("map_names")
    if isinstance(map_names, dict):
        for mid, mname in list(map_names.items()):
            if isinstance(mname, str):
                map_names[mid] = _tr_str(mname, trans)

    maps = game_data.get("maps")
    if isinstance(maps, dict):
        for mid, mobj in maps.items():
            if not isinstance(mobj, dict):
                continue
            for dk in ("displayName", "display_name", "name", "note"):
                if isinstance(mobj.get(dk), str):
                    mobj[dk] = _tr_str(mobj[dk], trans)
            events = mobj.get("events")
            if isinstance(events, list):
                for ev in events:
                    if not isinstance(ev, dict):
                        continue
                    for ek in ("name", "note"):
                        if isinstance(ev.get(ek), str):
                            ev[ek] = _tr_str(ev[ek], trans)
                    pages = ev.get("pages")
                    if isinstance(pages, list):
                        for page in pages:
                            if isinstance(page, dict) and isinstance(page.get("list"), list):
                                _translate_command_list(page["list"], trans)

    common_events = game_data.get("common_events")
    if isinstance(common_events, list):
        for ce in common_events:
            if isinstance(ce, dict):
                if isinstance(ce.get("name"), str):
                    ce["name"] = _tr_str(ce["name"], trans)
                if isinstance(ce.get("list"), list):
                    _translate_command_list(ce["list"], trans)

    for stem in (
        "items",
        "armors",
        "weapons",
        "skills",
        "actors",
        "classes",
        "enemies",
        "states",
        "troops",
        "animations",
        "tilesets",
    ):
        _translate_db_table(game_data.get(stem), trans)

    return game_data
