from __future__ import annotations

import base64
import json
#import lzstring
import lz_string as lzstring
import os
import zlib
from pathlib import Path
from typing import Any

from .models import SaveState


def find_data_dir(root: Path) -> Path:
    """Locate RPG Maker MV/MZ data directory."""
    candidates = [root / "data", root / "www" / "data"]
    for c in candidates:
        if (c / "System.json").exists():
            return c
    raise FileNotFoundError(f"Could not find System.json under {root} (checked data/ and www/data/)")


def find_latest_save(root: Path) -> Path | None:
    """Return the most recently modified save file."""
    save_dirs = [root / "save", root / "www" / "save"]
    save_files: list[Path] = []
    for sdir in save_dirs:
        if sdir.exists():
            for p in sdir.iterdir():
                if p.is_file() and p.suffix.lower() in {".rmmzsave", ".rpgsave", ".json"}:
                    if p.name != "file0.rpgsave" or True:
                        save_files.append(p)
    if not save_files:
        return None
    return max(save_files, key=lambda p: p.stat().st_mtime)


def _decode_rpgmaker_save(raw_text: str) -> dict[str, Any]:
    """Decode MV (.rpgsave) or MZ (.rmmzsave) save payload."""
    stripped = raw_text.strip()
    if stripped.startswith("{"):
        return json.loads(stripped)

    # MV saves are often LZString-compressed; MZ saves are often zlib-compressed base64 or plain JSON
    try:
        raw_bytes = base64.b64decode(stripped)
        decompressed = zlib.decompress(raw_bytes).decode("utf-8")
        return json.loads(decompressed)
    except Exception:
        pass

    # Fallback: try LZString if installed
    if hasattr(lzstring, "LZString"):
        lz = lzstring.LZString()
        for fn in ("decompressFromBase64", "decompress"):
            if hasattr(lz, fn):
                out = getattr(lz, fn)(stripped)
                if out:
                    try:
                        return json.loads(out)
                    except Exception:
                        pass

    raise ValueError("Unable to decode save file format. Expected JSON or zlib/LZString payload.")


def load_save_state(root: Path) -> SaveState | None:
    """Load the latest save file into a normalized SaveState."""
    save_path = find_latest_save(root)
    if save_path is None:
        return None

    content = save_path.read_text(encoding="utf-8", errors="replace")
    data = _decode_rpgmaker_save(content)

    # Normalize MV and MZ save structures
    switches_raw = data.get("switches") or data.get("system", {}).get("switches") or []
    variables_raw = data.get("variables") or data.get("system", {}).get("variables") or []
    self_sw_raw = data.get("selfSwitches") or {}

    switches: dict[int, bool] = {}
    if isinstance(switches_raw, list):
        for idx, val in enumerate(switches_raw):
            switches[idx] = bool(val)
    elif isinstance(switches_raw, dict):
        for k, v in switches_raw.items():
            switches[int(k)] = bool(v)

    variables: dict[int, Any] = {}
    if isinstance(variables_raw, list):
        for idx, val in enumerate(variables_raw):
            variables[idx] = val
    elif isinstance(variables_raw, dict):
        for k, v in variables_raw.items():
            variables[int(k)] = v

    self_switches: dict[str, bool] = {str(k): bool(v) for k, v in self_sw_raw.items()}

    player_data = data.get("player") or {}
    map_id = int(player_data.get("_mapId") or player_data.get("mapId") or data.get("mapId") or 1)
    player_x = int(player_data.get("_x") or player_data.get("x") or 0)
    player_y = int(player_data.get("_y") or player_data.get("y") or 0)

    # Party items
    party_items: dict[int, int] = {}
    party = data.get("party") or {}
    items_obj = party.get("_items") or party.get("items") or {}
    if isinstance(items_obj, dict):
        for item_id, qty in items_obj.items():
            if int(qty) > 0:
                party_items[int(item_id)] = int(qty)

    # Actor skills
    actor_skills: dict[int, set[int]] = {}
    actors = data.get("actors") or {}
    actor_list = actors.get("_data") if isinstance(actors, dict) else actors
    if isinstance(actor_list, list):
        for actor in actor_list:
            if not isinstance(actor, dict):
                continue
            aid = int(actor.get("_actorId") or actor.get("actorId") or 0)
            skills_arr = actor.get("_skills") or actor.get("skills") or []
            if aid:
                actor_skills[aid] = {int(s) for s in skills_arr if s is not None}

    mtime = os.path.getmtime(save_path)
    from datetime import datetime
    ts = datetime.fromtimestamp(mtime).strftime("%Y-%m-%d %H:%M:%S")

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


def load_game_data(data_dir: Path) -> dict[str, Any]:
    """Load System, MapInfos, Maps, CommonEvents, Items, and Skills."""
    def read_json(name: str, default: Any) -> Any:
        p = data_dir / name
        if not p.exists():
            return default
        return json.loads(p.read_text(encoding="utf-8"))

    system = read_json("System.json", {})
    map_infos = read_json("MapInfos.json", [])
    common_events = read_json("CommonEvents.json", [])
    items = read_json("Items.json", [])
    skills = read_json("Skills.json", [])

    maps: dict[int, dict[str, Any]] = {}
    map_names: dict[int, str] = {}
    if isinstance(map_infos, list):
        for info in map_infos:
            if isinstance(info, dict) and info.get("id"):
                mid = int(info["id"])
                map_names[mid] = info.get("name") or f"Map {mid}"

    for p in sorted(data_dir.glob("Map*.json")):
        stem = p.stem.replace("Map", "")
        if stem.isdigit():
            mid = int(stem)
            maps[mid] = json.loads(p.read_text(encoding="utf-8"))
            map_names.setdefault(mid, maps[mid].get("displayName") or f"Map {mid}")

    return {
        "system": system,
        "map_names": map_names,
        "maps": maps,
        "common_events": common_events,
        "items": items,
        "skills": skills,
    }
