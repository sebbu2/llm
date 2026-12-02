from __future__ import annotations

import base64
from datetime import datetime
import gzip
import json
import os
from pathlib import Path
import zlib
from typing import Any

from .models import SaveState

try:
    from .rgss_marshal import decode_rgss_file
except ImportError:
    decode_rgss_file = None  # type: ignore

RGSS_DATA_EXTS = (".rvdata2", ".rvdata", ".rxdata")
RGSS_SAVE_EXTS = {".rvsave"}
META_SAVE_NAMES = {
    "global.rpgsave",
    "config.rpgsave",
    "global.rmmzsave",
    "config.rmmzsave",
}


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
    valid_exts = {".rmmzsave", ".rpgsave", ".rvsave", ".json", ".save"}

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
            else:
                slot_files.append(p)

    latest_slot = max(slot_files, key=lambda p: p.stat().st_mtime) if slot_files else None
    latest_global = max(global_files, key=lambda p: p.stat().st_mtime) if global_files else None
    latest_config = max(config_files, key=lambda p: p.stat().st_mtime) if config_files else None
    return latest_slot, latest_global, latest_config


def _try_parse_json_text(text: str | None) -> dict[str, Any] | None:
    if not text:
        return None
    s = text.strip()
    if not s:
        return None
    # Strip any leading/trailing garbage before/after outer braces if present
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
    """Decode MV (.rpgsave), MZ (.rmmzsave), or RGSS (.rvsave) save payload."""
    if path.suffix.lower() in RGSS_SAVE_EXTS and decode_rgss_file is not None:
        obj = decode_rgss_file(path)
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

    # 5. LZString (all standard encodings)
    try:
        import lzstring  # type: ignore

        lz = lzstring.LZString()
        # Try UTF-16 string interpretation as well as UTF-8
        variants = [stripped]
        try:
            utf16_str = raw_bytes.decode("utf-16-le", errors="ignore")
            if utf16_str and utf16_str not in variants:
                variants.append(utf16_str)
        except Exception:
            pass

        methods = (
            "decompressFromBase64",
            "decompressFromUTF16",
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
    """Unwrap RPG Maker MV/MZ/RGSS wrapper objects like {'@': 'Game_Switches', '_data': [...]}."""
    if isinstance(container, list):
        return container
    if isinstance(container, dict):
        if "_data" in container:
            return _unwrap_data_array(container["_data"])
        if "data" in container:
            return _unwrap_data_array(container["data"])
        return container
    return None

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
        # No slot save yet, but global/config exist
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
            party_weapons=party_weapons,
            party_armors=party_armors,
            equipped_count=equipped_count,
            quest_save_data=quest_save_data,
            global_data=global_data,
            config_data=config_data,
        )

    data = _decode_rpgmaker_save(save_path.read_bytes(), save_path)
    # ... existing slot extraction logic ...
    # Pass global_data=global_data, config_data=config_data into SaveState(...)

    sys_obj = data.get("system") if isinstance(data.get("system"), dict) else {}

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
            norm_k = str(k).replace(",", ":").replace("[", "").replace("]", "").replace(" ", "")
            self_switches[norm_k] = bool(v)

    map_data = data.get("map") or data.get("game_map") or {}
    player_data = data.get("player") or data.get("game_player") or {}

    raw_map_id = (
        map_data.get("_mapId")
        if isinstance(map_data, dict) and map_data.get("_mapId") is not None
        else map_data.get("mapId")
        if isinstance(map_data, dict) and map_data.get("mapId") is not None
        else player_data.get("_newMapId")
        if isinstance(player_data, dict) and player_data.get("_newMapId") not in (None, 0)
        else player_data.get("_mapId")
        or player_data.get("mapId")
        or player_data.get("map_id")
        or data.get("mapId")
        or 1
    )
    map_id = int(raw_map_id)
    player_x = int(player_data.get("_x") or player_data.get("x") or 0)
    player_y = int(player_data.get("_y") or player_data.get("y") or 0)

    party_items: dict[int, int] = {}
    party = data.get("party") or data.get("game_party") or {}
    items_obj = party.get("_items") or party.get("items") or {}
    if isinstance(items_obj, dict):
        for item_id, qty in items_obj.items():
            if str(item_id).isdigit() and int(qty) > 0:
                party_items[int(item_id)] = int(qty)

    actor_skills: dict[int, set[int]] = {}
    actors = data.get("actors") or data.get("game_actors") or {}
    actor_list = actors.get("_data") or actors.get("data") if isinstance(actors, dict) else actors
    if isinstance(actor_list, list):
        for actor in actor_list:
            if not isinstance(actor, dict):
                continue
            aid = int(actor.get("_actorId") or actor.get("actorId") or actor.get("id") or 0)
            skills_arr = actor.get("_skills") or actor.get("skills") or []
            if aid:
                actor_skills[aid] = {int(s) for s in skills_arr if s is not None}

    party_weapons: dict[int, int] = {}
    weapons_obj = party.get("_weapons") or party.get("weapons") or {}
    if isinstance(weapons_obj, dict):
        for wid, qty in weapons_obj.items():
            if str(wid).isdigit() and int(qty) > 0:
                party_weapons[int(wid)] = int(qty)

    party_armors: dict[int, int] = {}
    armors_obj = party.get("_armors") or party.get("armors") or {}
    if isinstance(armors_obj, dict):
        for aid_str, qty in armors_obj.items():
            if str(aid_str).isdigit() and int(qty) > 0:
                party_armors[int(aid_str)] = int(qty)

    equipped_count = 0
    if isinstance(actor_list, list):
        for actor in actor_list:
            if not isinstance(actor, dict):
                continue
            equips = actor.get("_equips") or actor.get("equips") or []
            if isinstance(equips, list):
                for eq in equips:
                    if isinstance(eq, dict) and int(eq.get("_itemId") or eq.get("itemId") or 0) > 0:
                        equipped_count += 1

    # VisuMZ_2_QuestSystem stores quest arrays on $gameSystem (_questData / _questsKnown / etc.)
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
            return decode_rgss_file(rgss_p)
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
    system = _read_asset(data_dir, "System", {})
    map_infos = _read_asset(data_dir, "MapInfos", [])
    common_events = _read_asset(data_dir, "CommonEvents", [])
    items = _read_asset(data_dir, "Items", [])
    skills = _read_asset(data_dir, "Skills", [])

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
                mobj = decode_rgss_file(p)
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
    }

    @staticmethod
    def _normalize_quest_id(raw_key: Any) -> str:
        return str(raw_key or "").strip().lower()

    def _extract_save_quest_states(
        self,
        canonical_keys: set[str] | None = None,
    ) -> dict[str, dict[str, Any]]:
        """
        Read active/finished quest states and objective progress from save.quest_save_data
        (such as $gameSystem._quests with uppercase keys like 'EXPOSURE' or 'DANIEL').
        """
        states: dict[str, dict[str, Any]] = {}
        if not self.save:
            return states

        canon_by_norm: dict[str, str] = {}
        for ck in canonical_keys or set():
            nk = self._normalize_quest_id(ck)
            if nk:
                canon_by_norm.setdefault(nk, ck)

        def _resolve_key(raw_k: Any) -> str:
            s = str(raw_k or "").strip()
            nk = self._normalize_quest_id(s)
            return canon_by_norm.get(nk, s)

        def _unwrap_list(obj: Any) -> list[Any]:
            if isinstance(obj, list):
                return obj
            if isinstance(obj, dict):
                for k in ("_data", "data", "@a", "list", "items"):
                    if isinstance(obj.get(k), list):
                        return obj[k]
            return []

        def _normalize_obj_state(raw_val: Any) -> str:
            if isinstance(raw_val, bool):
                return "completed" if raw_val else "unrevealed"
            if isinstance(raw_val, (int, float)):
                if raw_val >= 2:
                    return "completed"
                if raw_val == 1:
                    return "active"
                return "unrevealed"
            s = str(raw_val or "").strip().lower()
            if s in ("complete", "completed", "done", "finish", "finished", "true"):
                return "completed"
            if s in ("fail", "failed"):
                return "failed"
            if s in ("reveal", "revealed", "show", "shown", "active", "known", "in_progress", "progress"):
                return "active"
            if s in ("hide", "hidden", "remove", "removed", "unrevealed", "false", "none", ""):
                return "unrevealed"
            return s

        def _merge_objectives(target_qk: str, raw_objs: Any) -> None:
            if not raw_objs:
                return
            obj_store: dict[str, str] = states.setdefault(target_qk, {}).setdefault("objectives", {})
            if isinstance(raw_objs, dict):
                for oid, ostate in raw_objs.items():
                    oid_s = str(oid).strip()
                    if oid_s:
                        obj_store[oid_s] = _normalize_obj_state(ostate)
            elif isinstance(raw_objs, list):
                for idx, entry in enumerate(raw_objs, start=1):
                    if isinstance(entry, dict):
                        oid_s = str(
                            entry.get("id")
                            or entry.get("ID")
                            or entry.get("objId")
                            or entry.get("objectiveId")
                            or idx
                        ).strip()
                        ostate = (
                            entry.get("status")
                            or entry.get("state")
                            or entry.get("completed")
                            or entry.get("revealed")
                            or entry.get("value")
                        )
                        if oid_s:
                            obj_store[oid_s] = _normalize_obj_state(ostate)
                    elif entry is not None:
                        obj_store[str(idx)] = _normalize_obj_state(entry)

        qdata = getattr(self.save, "quest_save_data", None) or {}

        for field_name, raw_val in qdata.items():
            low = field_name.lower()

            # Primary VisuMZ container: $gameSystem._quests
            if isinstance(raw_val, dict) and field_name in ("_quests", "quests"):
                for bucket_name, bucket_val in raw_val.items():
                    blow = str(bucket_name).lower()
                    if blow in ("known", "active", "revealed"):
                        for raw_qk in _unwrap_list(bucket_val):
                            qk = _resolve_key(raw_qk)
                            if qk:
                                states.setdefault(qk, {}).setdefault("status", "active")
                    elif blow in ("completed", "complete", "finished", "done"):
                        for raw_qk in _unwrap_list(bucket_val):
                            qk = _resolve_key(raw_qk)
                            if qk:
                                states.setdefault(qk, {})["status"] = "finished"
                    elif blow in ("failed", "fail"):
                        for raw_qk in _unwrap_list(bucket_val):
                            qk = _resolve_key(raw_qk)
                            if qk:
                                states.setdefault(qk, {})["status"] = "finished"
                                states[qk]["failed"] = True
                    elif "obj" in blow:
                        if isinstance(bucket_val, dict):
                            for raw_qk, obj_container in bucket_val.items():
                                qk = _resolve_key(raw_qk)
                                if qk:
                                    _merge_objectives(qk, obj_container)
                        elif isinstance(bucket_val, list):
                            for entry in bucket_val:
                                if isinstance(entry, dict):
                                    qk = _resolve_key(
                                        entry.get("key") or entry.get("questKey") or entry.get("id")
                                    )
                                    if qk:
                                        _merge_objectives(
                                            qk,
                                            entry.get("objectives") or entry.get("data") or entry,
                                        )
                continue

            # Fallback for other quest* fields on system/save
            if "known" in low or "active" in low:
                for raw_qk in _unwrap_list(raw_val):
                    qk = _resolve_key(raw_qk)
                    if qk:
                        states.setdefault(qk, {}).setdefault("status", "active")
            elif "complete" in low or "finished" in low:
                for raw_qk in _unwrap_list(raw_val):
                    qk = _resolve_key(raw_qk)
                    if qk:
                        states.setdefault(qk, {})["status"] = "finished"
            elif "fail" in low:
                for raw_qk in _unwrap_list(raw_val):
                    qk = _resolve_key(raw_qk)
                    if qk:
                        states.setdefault(qk, {})["status"] = "finished"
                        states[qk]["failed"] = True
            elif "obj" in low and isinstance(raw_val, dict):
                for raw_qk, obj_map in raw_val.items():
                    qk = _resolve_key(raw_qk)
                    if qk:
                        _merge_objectives(qk, obj_map)

        return states

    def _strip_mz_type_suffix(k: Any) -> str:
        s = str(k or "").strip()
        return s.split(":", 1)[0] if ":" in s else s

    def _decode_json_deep(val: Any) -> Any:
        if isinstance(val, str):
            s = val.strip()
            if (s.startswith("{") and s.endswith("}")) or (s.startswith("[") and s.endswith("]")):
                try:
                    return _decode_json_deep(json.loads(s))
                except Exception:
                    return val
            return val
        if isinstance(val, list):
            return [_decode_json_deep(x) for x in val]
        if isinstance(val, dict):
            return {self._strip_mz_type_suffix(k): _decode_json_deep(v) for k, v in val.items()}
        return val
