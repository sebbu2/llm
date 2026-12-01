from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Any

from .analyzer import RPGMakerAnalyzer
from .loader import find_data_dir, load_game_data, load_save_state
from .models import StateKey

def _format_ref_location(hit: dict[str, Any]) -> str:
    src = hit.get("source_type")
    eid = hit.get("event_id")
    ename = hit.get("event_name") or f"Event #{eid}"
    pidx = hit.get("page_index")
    cidx = hit.get("command_index", hit.get("idx", 0))

    if src == "map_event":
        mid = hit.get("map_id")
        mname = hit.get("map_name") or f"Map {mid}"
        x = hit.get("x")
        y = hit.get("y")
        page_part = f" p{pidx}" if pidx is not None else ""
        return f"Map {mid} ({mname}) @ ({x}, {y}) — '{ename}' [ID {eid}]{page_part} @{cidx}"
    if src == "common_event":
        return f"Common Event '{ename}' [ID {eid}] @{cidx}"
    if src in ("item", "skill"):
        return f"{src.capitalize()} '{ename}' [ID {eid}] @{cidx}"
    return hit.get("location") or f"{src or 'ref'}:{eid} @{cidx}"


def format_ref_hit(hit: Any) -> str:
    """Format a recorded event_index entry (dict, tuple, or object) cleanly for CLI output."""
    if isinstance(hit, dict):
        loc = _format_ref_location(hit)
        summary = hit.get("trigger_hint") or hit.get("summary") or hit.get("detail") or ""
        conds = hit.get("conditions") or hit.get("cond_stack") or []
    elif isinstance(hit, (tuple, list)):
        loc = str(hit[0]) if len(hit) > 0 else "?"
        summary = str(hit[1]) if len(hit) > 1 else ""
        conds = hit[2] if len(hit) > 2 and isinstance(hit[2], (list, tuple)) else []
    else:
        loc = getattr(hit, "location", None) or (
            f"{getattr(hit, 'source_type', '')} "
            f"M{getattr(hit, 'map_id', '')} EV{getattr(hit, 'event_id', '')} "
            f"p{getattr(hit, 'page_index', '')} @{getattr(hit, 'cmd_index', getattr(hit, 'idx', ''))}"
        ).strip()
        summary = getattr(hit, "trigger_hint", None) or getattr(hit, "summary", None) or str(hit)
        conds = getattr(hit, "conditions", None) or getattr(hit, "cond_stack", None) or []

    cond_labels = [
        getattr(c, "description", str(c)) for c in conds
    ] if isinstance(conds, (list, tuple)) else []
    cond_str = " && ".join(cond_labels) if cond_labels else "<unconditional>"
    return f"  [{loc}] {summary}\n      conds: {cond_str}"


def _serialize_ref_hit(hit: Any) -> Any:
    if not isinstance(hit, dict):
        return hit
    out = dict(hit)
    conds = out.get("conditions")
    if isinstance(conds, list):
        out["conditions"] = [
            getattr(c, "description", str(c)) for c in conds
        ]
    return out


def handle_trace_or_inspect(
    analyzer: RPGMakerAnalyzer,
    target: str,
    as_json: bool = False,
) -> int:
    matched_key, hits = analyzer.find_refs_for_query(target)
    if not matched_key:
        if as_json:
            print(json.dumps({"error": f"No references found for '{target}'."}, indent=2))
        else:
            print(f"No references found for '{target}'.")
        return 1

    if as_json:
        print(
            json.dumps(
                {
                    "query": target,
                    "matched_key": matched_key,
                    "hit_count": len(hits),
                    "hits": [_serialize_ref_hit(h) for h in hits],
                },
                indent=2,
                default=str,
            )
        )
        return 0

    print(f"=== {matched_key} ({len(hits)} hit(s)) ===")
    for h in hits:
        print(format_ref_hit(h))
    return 0

def _print_trace(node: dict[str, Any], indent: int = 0) -> None:
    pad = "  " * indent
    val_str = f" (save={node['current_value']!r})" if node.get("current_value") is not None else ""
    cycle_str = " [CYCLE]" if node.get("cycle") else ""
    print(f"{pad}- {node['state']}{val_str}{cycle_str}")
    for w in node.get("writers", []):
        loc = (
            f"Map {w['map_id']} ({w['map_name']}) @ ({w['x']}, {w['y']}) — {w['event_name']} [ID {w['event_id']}]"
            if w["source_type"] == "map_event"
            else f"Common Event '{w['event_name']}' [ID {w['event_id']}]"
        )
        print(f"{pad}  Writer: {w['operation']} via {w['trigger']} at {loc}")
        for c in w.get("conditions", []):
            met = "" if c.get("met_in_save") is None else (" [MET]" if c["met_in_save"] else " [UNMET]")
            print(f"{pad}    Cond: {c['description']}{met}")
            for item_name in c.get("required_items", []):
                print(f"{pad}      Item required: {item_name}")
            for skill_name in c.get("required_skills", []):
                print(f"{pad}      Skill required: {skill_name}")
            for sub in c.get("state_dependencies", []):
                _print_trace(sub, indent + 4)


def main() -> None:
    parser = argparse.ArgumentParser(description="RPG Maker quest & event dependency tracker")
    parser.add_argument("--root", default=".", help="RPG Maker project root directory (default: .)")
    parser.add_argument("--json", action="store_true", help="Output raw JSON")

    sub = parser.add_subparsers(dest="command", required=True)

    status_p = sub.add_parser("status", help="Show latest save location and detected quests")
    status_p.add_argument("--all", action="store_true", help="Include unstarted/zero-state quest clusters")
    
    sub.add_parser("quests", help="List detected quests and where to continue")
    sub.add_parser("discover", help="List named switches/variables, current map events, and save keys")
    sub.add_parser("list-quests", help="List all VisuMZ_2_QuestSystem quest keys found in project events")

    trace_p = sub.add_parser("trace", help="Recursively trace a state key, quest key, or plugin command")
    trace_p.add_argument(
        "kind",
        choices=["switch", "variable", "self_switch", "quest", "plugin"],
        help="Target kind: switch, variable, self_switch, quest (<key>), or plugin (<PluginName>[:<CmdName>])",
    )
    trace_p.add_argument(
        "key",
        help="ID (e.g., 15), Self-Switch (3:7:A), Quest key (exposure), or Plugin (<Name>[:<Cmd>])",
    )

    insp_p = sub.add_parser("inspect", help="Inspect common:<id>, map:<mapId>:<x>:<y>:<pageIndex>, quest:<key>, or plugin:<name>[:<cmd>]")
    insp_p.add_argument("target", help="e.g. common:12, map:3:14:8:0, quest:exposure, or plugin:VisuMZ_2_QuestSystem:QuestObjectives")

    args = parser.parse_args()
    root = Path(args.root).resolve()
    data_dir = find_data_dir(root)
    game_data = load_game_data(data_dir)
    save = load_save_state(root)
    analyzer = RPGMakerAnalyzer(game_data, save)

    if args.command == "list-quests":
        qkeys = analyzer.list_quest_keys(include_templates=False)
        if args.json:
            print(json.dumps(qkeys, indent=2))
        else:
            for qk in qkeys:
                print(qk)
        return
    elif args.command == "status":
        quests = analyzer.detect_quests()
        payload = {
            "save": None
            if save is None
            else {
                "path": save.save_path,
                "updated": save.timestamp,
                "map_id": save.map_id,
                "map_name": analyzer.map_names.get(save.map_id, f"Map {save.map_id}"),
                "position": [save.player_x, save.player_y],
            },
            "quest_count": len(quests),
            "quests": [q.__dict__ for q in quests],
        }
        # Filtering active vs. all in status:
        shown_quests = (
            quests
            if args.all
            else [q for q in quests if not q.current_summary.startswith("Tracked states:")]
        )
        if args.json:
            print(json.dumps(payload, indent=2, default=str))
            return

        if save:
            mname = analyzer.map_names.get(save.map_id, f"Map {save.map_id}")
            print(f"Latest Save: {save.save_path} ({save.timestamp})")
            print(f"Current Location: Map {save.map_id} ({mname}) at ({save.player_x}, {save.player_y})")
        else:
            print("Latest Save: None found (analyzing static game data only)")
        print(f"Detected Quest Trackers: {len(shown_quests)}")
        for q in shown_quests:
            print(f"  * {q.title} — {q.current_summary}")
            for act in q.next_actions:
                print(f"      -> {act}")

    elif args.command == "quests":
        quests = analyzer.detect_quests()
        if args.json:
            print(json.dumps([q.__dict__ for q in quests], indent=2, default=str))
            return
        for q in quests:
            print(f"=== {q.title} ({q.current_summary}) ===")
            for act in q.next_actions:
                print(f"  Action: {act}")
            seen_locs: set[tuple[Any, ...]] = set()
            for loc in q.related_locations:
                sig = (
                    loc.get("operation"),
                    loc.get("trigger"),
                    loc.get("map_id"),
                    loc.get("event_id"),
                    loc.get("event_name"),
                    loc.get("x"),
                    loc.get("y"),
                )
                if sig in seen_locs:
                    continue
                seen_locs.add(sig)

                if loc.get("map_id") is None and loc.get("map_name") == "(Common)":
                    ce_id = loc.get("event_id")
                    print(
                        f"  Writer: {loc['operation']} ({loc['trigger']}) @ "
                        f"Common Event '{loc['event_name']}' [ID {ce_id}]"
                    )
                    # Resolve real Map ID & (x, y) callers for this Common Event
                    for caller in analyzer.event_index.get(f"common:{ce_id}", []):
                        if caller.get("source_type") == "map_event":
                            print(
                                f"    -> Called from Map {caller['map_id']} ({caller['map_name']}) "
                                f"at ({caller['x']}, {caller['y']}) — '{caller['event_name']}' [ID {caller['event_id']}]"
                            )
                        else:
                            print(
                                f"    -> Called via {caller['trigger_hint']} — "
                                f"'{caller['event_name']}' [ID {caller['event_id']}]"
                            )
                else:
                    print(
                        f"  Writer: {loc['operation']} ({loc['trigger']}) @ "
                        f"Map {loc['map_id']} ({loc['map_name']}) ({loc['x']}, {loc['y']}) — "
                        f"{loc['event_name']} [ID {loc['event_id']}]"
                    )

    elif args.command == "trace":
        if args.kind in ("quest", "plugin"):
            query = f"{args.kind}:{args.key}" if not args.key.startswith(f"{args.kind}:") else args.key
            handle_trace_or_inspect(analyzer, query, as_json=args.json)
            return
        sk = StateKey(args.kind, args.key)
        tree = analyzer.trace_state_recursive(sk)
        if args.json:
            print(json.dumps(tree, indent=2, default=str))
            return
        _print_trace(tree)

    elif args.command == "inspect":
        if args.target.startswith(("quest:", "plugin:")):
            handle_trace_or_inspect(analyzer, args.target, as_json=args.json)
            return
        info = analyzer.inspect_target(args.target)
        if args.json:
            print(json.dumps(info, indent=2, default=str))
            return
        if "error" in info:
            print(f"Error: {info['error']}")
            return
        print(f"Target: {info['target']}")
        if "trigger" in info:
            print(f"Trigger: {info['trigger']} | Commands: {info['command_count']}")
        for step in info.get("how_to_fulfill", []):
            print(f"  {step}")

    elif args.command == "discover":
        print("=== Named Switches ===")
        for i, name in enumerate(analyzer.switch_names):
            if name and name.strip():
                val = save.switches.get(i) if save else None
                print(f"  Switch[{i}] {name!r} = {val!r}")

        print("\n=== Named Variables ===")
        for i, name in enumerate(analyzer.variable_names):
            if name and name.strip():
                val = save.variables.get(i) if save else None
                print(f"  Variable[{i}] {name!r} = {val!r}")

        if save and save.map_id in analyzer.maps:
            mdata = analyzer.maps[save.map_id]
            mname = analyzer.map_names.get(save.map_id, f"Map {save.map_id}")
            print(f"\n=== Events on Current Map: {save.map_id} ({mname}) ===")
            for ev in mdata.get("events") or []:
                if isinstance(ev, dict):
                    print(
                        f"  Event[{ev.get('id')}] {ev.get('name')!r} @ ({ev.get('x')}, {ev.get('y')}) "
                        f"({len(ev.get('pages') or [])} pages)"
                    )

if __name__ == "__main__":
    main()