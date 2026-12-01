from __future__ import annotations

import base64
from datetime import datetime
import json
import os
from pathlib import Path
import zlib
from typing import Any

from .models import SaveState
from .rgss_marshal import decode_rgss_file

RGSS_DATA_EXTS = (".rvdata2", ".rvdata", ".rxdata")
RGSS_SAVE_EXTS = {".rvsave"}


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
    candidates = [root / "Data", root / "data", root / "www" / "data"]
    for c in candidates:
        if (c / "System.json").exists():
            return c
        for ext in RGSS_DATA_EXTS:
            if (c / f"System{ext}").exists():
                return c
    raise FileNotFoundError(
        f"Could not find System data under {root} (checked Data/, data/, www/data/)"
    )


def find_latest_save(root: Path) -> Path | None:
    """Return the most recently modified save file across MV/MZ and XP/VX/VX Ace."""
    save_dirs = [root / "save", root / "Save", root / "www" / "save", root]
    save_files: list[Path] = []
    valid_exts = {".rmmzsave", ".rpgsave", ".rvsave", ".json"}
    for sdir in save_dirs:
        if sdir.exists():
            for p in sdir.iterdir():
                if p.is_file() and p.suffix.lower() in valid_exts:
                    save_files.append(p)
    if not save_files:
        return None
    return max(save_files, key=lambda p: p.stat().st_mtime)


def _decode_rpgmaker_save(raw_bytes: bytes, path: Path) -> dict[str, Any]:
    """Decode MV (.rpgsave), MZ (.rmmzsave), or RGSS (.rvsave) save payload."""
    if path.suffix.lower() in RGSS_SAVE_EXTS:
        obj = decode_rgss_file(path)
        return obj if isinstance(obj, dict) else {"raw": obj}

    raw_text = raw_bytes.decode("utf-8", errors="replace").strip()
    if raw_text.startswith("{"):
        return json.loads(raw_text)

    try:
        decompressed = zlib.decompress(base64.b64decode(raw_text)).decode("utf-8")
        return json.loads(decompressed)
    except Exception:
        pass

    try:
        import lzstring  # type: ignore

        if hasattr(lzstring, "LZString"):
            lz = lzstring.LZString()
            for fn in ("decompressFromBase64", "decompress"):
                if hasattr(lz, fn):
                    out = getattr(lz, fn)(raw_text)
                    if out:
                        return json.loads(out)
    except Exception:
        pass

    raise ValueError("Unable to decode save file format.")


def _extract_rgss_switch_var_list(raw_obj: Any) -> dict[int, Any]:
    """Normalize RGSS Game_Switches / Game_Variables (which often wrap @data)."""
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


def load_save_state(root: Path) -> SaveState | None:
    """Load the latest save file into a normalized SaveState."""
    save_path = find_latest_save(root)
    if save_path is None:
        return None

    data = _decode_rpgmaker_save(save_path.read_bytes(), save_path)

    # RGSS saves often store Game_System, Game_Switches, Game_Variables, Game_SelfSwitches, Game_Player
    switches_raw = (
        data.get("switches")
        or data.get("system", {}).get("switches")
        or _extract_rgss_switch_var_list(data.get("switches") or data.get("game_switches"))
    )
    variables_raw = (
        data.get("variables")
        or data.get("system", {}).get("variables")
        or _extract_rgss_switch_var_list(data.get("variables") or data.get("game_variables"))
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

    # Self-switches: MV/MZ uses "mapId:eventId:A"; RGSS uses [map_id, event_id, "A"] or "mapId,eventId,A"
    self_switches: dict[str, bool] = {}
    ss_container = data.get("selfSwitches") or data.get("self_switches") or {}
    if isinstance(ss_container, dict):
        inner = ss_container.get("data") if isinstance(ss_container.get("data"), dict) else ss_container
        for k, v in inner.items():
            norm_k = str(k).replace(",", ":").replace("[", "").replace("]", "").replace(" ", "")
            self_switches[norm_k] = bool(v)

    player_data = data.get("player") or data.get("game_player") or {}
    map_id = int(
        player_data.get("_mapId")
        or player_data.get("mapId")
        or player_data.get("map_id")
        or data.get("mapId")
        or 1
    )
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
    )


def _read_asset(data_dir: Path, stem: str, default: Any) -> Any:
    json_p = data_dir / f"{stem}.json"
    if json_p.exists():
        return json.loads(json_p.read_text(encoding="utf-8"))
    for ext in RGSS_DATA_EXTS:
        rgss_p = data_dir / f"{stem}{ext}"
        if rgss_p.exists():
            return decode_rgss_file(rgss_p)
    return default


def _normalize_rgss_names(raw_names: Any) -> list[str]:
    """RGSS System switches/variables can be a list or a Hash {id: name}."""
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
            mobj = decode_rgss_file(p) if p.suffix.lower() in RGSS_DATA_EXTS else json.loads(p.read_text(encoding="utf-8"))
            if isinstance(mobj, dict):
                # Normalize RGSS events hash {event_id: RPG::Event} into a list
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
        "engine": engine,
        "system": system,
        "map_names": map_names,
        "maps": maps,
        "common_events": common_events,
        "items": items,
        "skills": skills,
    }