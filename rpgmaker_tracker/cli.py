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

    cond_labels = (
        [getattr(c, "description", str(c)) for c in conds]
        if isinstance(conds, (list, tuple))
        else []
    )
    cond_str = " && ".join(cond_labels) if cond_labels else "<unconditional>"
    return f"  [{loc}] {summary}\n      conds: {cond_str}"


def _serialize_ref_hit(hit: Any) -> Any:
    if not isinstance(hit, dict):
        return hit
    out = dict(hit)
    conds = out.get("conditions")
    if isinstance(conds, list):
        out["conditions"] = [getattr(c, "description", str(c)) for c in conds]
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


def _build_parser() -> argparse.ArgumentParser:
    fmt = argparse.ArgumentDefaultsHelpFormatter
    parser = argparse.ArgumentParser(
        prog="rpgmaker_tracker",
        description=(
            "Inspect RPG Maker MV/MZ/RGSS project data, save state, quests, and event dependencies."
        ),
        formatter_class=fmt,
    )
    parser.add_argument(
        "--root",
        default=".",
        help="RPG Maker project root directory",
    )
    parser.add_argument(
        "--json",
        action="store_true",
        help="Output raw JSON instead of formatted text",
    )

    sub = parser.add_subparsers(
        dest="command",
        required=True,
        metavar="COMMAND",
        help="Subcommand to run (pass COMMAND -h for command-specific options)",
    )

    sub.add_parser(
        "status",
        help="Show save location, inventory/equipment counts, and quest status summary",
        description="Show latest save location, inventory/equipment counts, and active/finished/not-started quest counts.",
        formatter_class=fmt,
    )

    quests_p = sub.add_parser(
        "quests",
        help="Detect switch/variable quest clusters, next actions, and writers",
        description="Detect switch/variable quest clusters with filtering, action/writer toggles, --simplify, and JSON output.",
        formatter_class=fmt,
    )
    quests_p.add_argument(
        "--filter",
        choices=["all", "active", "unstarted", "completed"],
        default="all",
        help="Filter quest clusters by progress state",
    )
    quests_p.add_argument(
        "--actions",
        action=argparse.BooleanOptionalAction,
        default=True,
        help="Show (--actions) or hide (--no-actions) ranked next actions",
    )
    quests_p.add_argument(
        "--writers",
        action=argparse.BooleanOptionalAction,
        default=True,
        help="Show (--writers) or hide (--no-writers) event writer locations",
    )
    quests_p.add_argument(
        "--simplify",
        action="store_true",
        help="Show only the single next actionable step per quest (map/common event, item, skill, and time restrictions)",
    )
    quests_p.add_argument(
        "--with-save",
        action="store_true",
        help="Include save metadata wrapper when using --json",
    )

    list_q_p = sub.add_parser(
        "list-quests",
        help="List VisuMZ_2_QuestSystem quests, subquests/objectives, and save progress",
        description="List VisuMZ_2_QuestSystem quests along with plugin metadata, objectives, and save state.",
        formatter_class=fmt,
    )
    list_q_p.add_argument(
        "--status",
        choices=["all", "active", "finished", "not-started"],
        default="all",
        help="Filter journal quests by save progression state",
    )
    list_q_p.add_argument(
        "--include-templates",
        action="store_true",
        help="Include Plugin_Tutorial_* and Challenge_Plugin_* template keys",
    )

    trace_p = sub.add_parser(
        "trace",
        help="Recursively trace a switch, variable, self_switch, quest, or plugin command",
        description="Trace state dependencies recursively or locate event references for a quest or plugin command.",
        formatter_class=fmt,
    )
    trace_p.add_argument(
        "kind",
        choices=["switch", "variable", "self_switch", "quest", "plugin"],
        help="Target type to trace",
    )
    trace_p.add_argument(
        "key",
        help="Switch/Variable ID (15), Self-Switch (3:7:A), Quest key (exposure), or Plugin (VisuMZ_2_QuestSystem[:QuestSet])",
    )

    insp_p = sub.add_parser(
        "inspect",
        help="Inspect a common event, map event page, quest key, or plugin command",
        description="Inspect common:<id>, map:<mapId>:<x>:<y>:<pageIndex>, quest:<key>, or plugin:<name>[:<cmd>].",
        formatter_class=fmt,
    )
    insp_p.add_argument(
        "target",
        help="Target specifier (common:12, map:3:14:8:0, quest:exposure, or plugin:VisuMZ_2_QuestSystem:QuestObjectives)",
    )

    sub.add_parser(
        "discover",
        help="List named switches/variables and events on the current save's map",
        description="Dump named switches, named variables, and events on the active map from the latest save.",
        formatter_class=fmt,
    )

    return parser


def main() -> None:
    parser = _build_parser()
    args = parser.parse_args()
    root = Path(args.root).resolve()
    data_dir = find_data_dir(root)
    game_data = load_game_data(data_dir)
    save = load_save_state(root)
    analyzer = RPGMakerAnalyzer(game_data, save)

    if args.command == "list-quests":
        journal = analyzer.get_journal_quests(include_templates=args.include_templates)
        if args.status != "all":
            journal = [q for q in journal if q.get("status") == args.status]
        if args.json:
            print(json.dumps(journal, indent=2, default=str))
        else:
            for q in journal:
                header = f"{q['key']}"
                if q["title"] and q["title"] != q["key"]:
                    header += f" — {q['title']}"
                extras = [x for x in (q["subtext"], q["difficulty"], f"[{q['status']}]") if x]
                print(f"{header} ({', '.join(extras)})")
                for obj in q["objectives"]:
                    print(f"  - [{obj['id']}] {obj['text']} ({obj['state']})")
        return

    if args.command == "status":
        journal = analyzer.get_journal_quests(include_templates=False)
        item_kinds = len(save.party_items) if save else 0
        item_total = sum(save.party_items.values()) if save else 0
        weapon_total = sum(getattr(save, "party_weapons", {}).values()) if save else 0
        armor_total = sum(getattr(save, "party_armors", {}).values()) if save else 0
        equipped_total = getattr(save, "equipped_count", 0) if save else 0
        equip_total = weapon_total + armor_total + equipped_total

        counts = {"active": 0, "finished": 0, "not-started": 0}
        for q in journal:
            st = q.get("status", "not-started")
            counts[st] = counts.get(st, 0) + 1

        if args.json:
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
                "inventory": {
                    "unique_items": item_kinds,
                    "total_items": item_total,
                    "bag_weapons": weapon_total,
                    "bag_armors": armor_total,
                    "equipped_items": equipped_total,
                    "total_equipment": equip_total,
                },
                "quests_summary": counts,
                "quests": [
                    {"key": q["key"], "title": q["title"], "status": q["status"]}
                    for q in journal
                ],
            }
            print(json.dumps(payload, indent=2, default=str))
            return

        if save:
            mname = analyzer.map_names.get(save.map_id, f"Map {save.map_id}")
            print(f"Latest Save: {save.save_path} ({save.timestamp})")
            print(f"Current Location: Map {save.map_id} ({mname}) at ({save.player_x}, {save.player_y})")
            print(
                f"Inventory: {item_total} item(s) ({item_kinds} unique) | "
                f"Equipment: {equip_total} total ({equipped_total} equipped, {weapon_total} weapons, {armor_total} armors)"
            )
        else:
            print("Latest Save: None found (analyzing static game data only)")

        print(
            f"Quests ({len(journal)}): "
            f"{counts.get('active', 0)} active, "
            f"{counts.get('finished', 0)} finished, "
            f"{counts.get('not-started', 0)} not-started"
        )
        for q in journal:
            label = f"{q['key']} ({q['title']})" if q["title"] != q["key"] else q["key"]
            print(f"  * {label}: {q['status']}")

    elif args.command == "quests":
        all_quests = analyzer.detect_quests()
        if args.filter == "active":
            quests = [q for q in all_quests if not q.current_summary.startswith("Tracked states:")]
        elif args.filter == "unstarted":
            quests = [q for q in all_quests if q.current_summary.startswith("Tracked states:")]
        elif args.filter == "completed":
            quests = [q for q in all_quests if "done" in q.title.lower() or "completed" in q.title.lower()]
        else:
            quests = all_quests

        if args.simplify:
            simplified = [analyzer.simplify_quest_step(q) for q in quests]
            if args.json:
                if args.with_save:
                    out_payload = {
                        "save": None
                        if save is None
                        else {
                            "path": save.save_path,
                            "updated": save.timestamp,
                            "map_id": save.map_id,
                            "map_name": analyzer.map_names.get(save.map_id, f"Map {save.map_id}"),
                            "position": [save.player_x, save.player_y],
                        },
                        "quest_count": len(simplified),
                        "quests": simplified,
                    }
                    print(json.dumps(out_payload, indent=2, default=str))
                else:
                    print(json.dumps(simplified, indent=2, default=str))
                return

            for item in simplified:
                print(f"=== {item['quest']} ({item['status']}) ===")
                print(f"  Next step: {item['next_step']}")
                if item.get("common_event") and len(item.get("invoked_via") or []) > 1:
                    for extra_caller in item["invoked_via"][1:4]:
                        print(f"  Or via:    {extra_caller}")
                if item.get("use_items"):
                    print(f"  Item(s):   {', '.join(item['use_items'])}")
                if item.get("use_skills"):
                    print(f"  Skill(s):  {', '.join(item['use_skills'])}")
                if item.get("time_restrictions"):
                    print(f"  Time/Day:  {'; '.join(item['time_restrictions'])}")
                if item.get("prerequisites"):
                    for pre in item["prerequisites"]:
                        print(f"  First do:  {pre}")
            return

        if args.json:
            q_dicts = []
            for q in quests:
                d = dict(q.__dict__)
                if not args.actions:
                    d.pop("next_actions", None)
                if not args.writers:
                    d.pop("related_locations", None)
                q_dicts.append(d)

            if args.with_save:
                out_payload = {
                    "save": None
                    if save is None
                    else {
                        "path": save.save_path,
                        "updated": save.timestamp,
                        "map_id": save.map_id,
                        "map_name": analyzer.map_names.get(save.map_id, f"Map {save.map_id}"),
                        "position": [save.player_x, save.player_y],
                    },
                    "quest_count": len(q_dicts),
                    "quests": q_dicts,
                }
                print(json.dumps(out_payload, indent=2, default=str))
            else:
                print(json.dumps(q_dicts, indent=2, default=str))
            return

        for q in quests:
            print(f"=== {q.title} ({q.current_summary}) ===")
            if args.actions:
                for act in q.next_actions:
                    print(f"  Action: {act}")
            if args.writers:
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
                        for caller in analyzer.event_index.get(f"common:{ce_id}", []):
                            if caller.get("source_type") == "map_event":
                                print(
                                    f"    -> Called from Map {caller['map_id']} ({caller['map_name']}) "
                                    f"at ({caller['x']}, {caller['y']}) — '{caller['event_name']}' [ID {caller['event_id']}]"
                                )
                    else:
                        print(
                            f"  Writer: {loc['operation']} ({loc['trigger']}) @ "
                            f"Map {loc['map_id']} ({loc['map_name']}) ({loc['x']}, {loc['y']}) — "
                            f"{loc['event_name']} [ID {loc['event_id']}]"
                        )

    elif args.command == "trace":
        if args.kind in ("quest", "plugin"):
            query = (
                f"{args.kind}:{args.key}"
                if not args.key.startswith(f"{args.kind}:")
                else args.key
            )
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
