from __future__ import annotations

import json
from pathlib import Path
import re
from typing import Any

from .models import Condition, QuestInfo, SaveState, StateKey, StateWriter

TRIGGER_NAMES = {
    0: "Action Button (Talk / Interact)",
    1: "Player Touch",
    2: "Event Touch",
    3: "Autorun",
    4: "Parallel",
}

_SCRIPT_OBJ_RE = re.compile(
    r"\b(reveal|complete|fail|hide|remove)_objective\s*\(\s*['\"]([^'\"]+)['\"]\s*(?:,\s*([^\)]*))?\)",
    re.IGNORECASE,
)

_TEMPLATE_QUEST_KEYS = {
    "Challenge_Plugin_Switches",
    "Challenge_Plugin_Variables",
    "Plugin_Tutorial_Description",
    "Plugin_Tutorial_Difficulty",
    "Plugin_Tutorial_Objectives",
    "Plugin_Tutorial_Quote",
    "Plugin_Tutorial_Rewards",
    "Plugin_Tutorial_Subtext",
    "Plugin_Tutorial_Title",
}


class RPGMakerAnalyzer:
    """Indexes RPG Maker commands, detects quests, and resolves state dependencies."""

    _QUEST_NAME_RE = re.compile(
        r"\b(quest|mission|task|contract|bounty|objective|story|main|chapter|act|"
        r"route|arc|ending|prologue|epilogue|stage|step|phase|fase|progress|plot|"
        r"challenge|job|done|completed|finished|start|end|count|track)\b"
        r"|(quest|mission|stage|phase|fase|progress|challenge|done|start|end|track)",
        re.IGNORECASE,
    )
    _DONE_TOKEN_RE = re.compile(
        r"(^|[^a-z])(done|completed|finished|end|ended|cleared|removed)([^a-z]|$)",
        re.IGNORECASE,
    )
    _STRIP_SUFFIX_RE = re.compile(
        r"(quest|mission|task|challenge|stage|step|phase|fase|progress|track|"
        r"done|completed|finished|start|end|ended|count|trigger|event|job|loop|temp)"
        r"[_-]?\d*$",
        re.IGNORECASE,
    )
    _TIME_NAME_RE = re.compile(
        r"\b(time|period|phase|hour|clock|day|weekday|week|morning|afternoon|evening|night|midnight|noon)\b",
        re.IGNORECASE,
    )
    _TIME_TEXT_RE = re.compile(
        r"\b(morning|afternoon|evening|night|midnight|noon|monday|tuesday|wednesday|thursday|friday|saturday|sunday|weekend|weekday)s?\b",
        re.IGNORECASE,
    )
    _DEFAULT_TIME_SLOTS = {
        0: "Morning",
        1: "Afternoon",
        2: "Evening",
        3: "Night",
    }
    _DEFAULT_DAY_SLOTS = {
        1: "Monday",
        2: "Tuesday",
        3: "Wednesday",
        4: "Thursday",
        5: "Friday",
        6: "Saturday",
        7: "Sunday",
    }
    _H_STAT_RE = re.compile(
        r"(エロ|Ｈステ|Hステ|Hステータス|淫乱|絶頂|射精|潮吹き|処女|童貞|経験|回数|感度|欲情|堕落|精液|フェラ|セックス|中出し|"
        r"lewd|erotic|h_?stat|hentai|orgasm|climax|cum|creampie|virgin|lust|arousal|corruption|anal|oral)",
        re.IGNORECASE,
    )
    _ACHIEVEMENT_RE = re.compile(
        r"(実績|トロフィー|称号|達成|アチーブ|achievement|trophy|title|medal|unlock)",
        re.IGNORECASE,
    )
    _OBJECTIVE_CE_RE = re.compile(
        r"(目的|目的地|次の目的|次やる|目標|攻略|クエスト|objective|destination|next_?step|next_?mission|goal|quest|journal)",
        re.IGNORECASE,
    )
    _H_STAT_CE_RE = re.compile(
        r"(エロステ|Ｈステ|Hステ|エロステータス|汎用エロ|実績・エロ|lewd|erotic|h_?stat|hentai|lust|corruption)",
        re.IGNORECASE,
    )

    def __init__(
        self,
        game_data: dict[str, Any],
        save: SaveState | None,
        translations: dict[str, str] | None = None,
    ) -> None:
        self.game_data = game_data
        self.save = save
        self.translations: dict[str, str] = translations or {}
        self.map_names: dict[int, str] = game_data["map_names"]
        self.maps: dict[int, dict[str, Any]] = game_data["maps"]
        self.common_events: list[Any] = game_data["common_events"]
        self.items: list[Any] = game_data["items"]
        self.skills: list[Any] = game_data["skills"]
        self.system: Any = game_data["system"]

        def _sys_field(sys_obj: Any, name: str) -> list[str]:
            if isinstance(sys_obj, dict):
                val = sys_obj.get(name)
            else:
                attrs = getattr(sys_obj, "attributes", None)
                if isinstance(attrs, dict):
                    val = attrs.get(name) or attrs.get(name.encode("utf-8"))
                else:
                    val = getattr(sys_obj, name, None)
            return list(val) if isinstance(val, (list, tuple)) else []

        self.switch_names: list[str] = _sys_field(self.system, "switches")
        self.variable_names: list[str] = _sys_field(self.system, "variables")

        self.writers_by_state: dict[StateKey, list[StateWriter]] = {}
        self.event_index: dict[str, list[dict[str, Any]]] = {}
        self.event_refs = self.event_index
        self._index_all()

    def _switch_label(self, sid: int) -> str:
        name = self.switch_names[sid] if 0 <= sid < len(self.switch_names) else ""
        return f"{sid} ({name})" if name else str(sid)

    def _var_label(self, vid: int) -> str:
        name = self.variable_names[vid] if 0 <= vid < len(self.variable_names) else ""
        return f"{vid} ({name})" if name else str(vid)

    def _item_name(self, iid: int) -> str:
        if 0 <= iid < len(self.items) and isinstance(self.items[iid], dict):
            return self.items[iid].get("name") or f"Item #{iid}"
        return f"Item #{iid}"

    def _skill_name(self, skid: int) -> str:
        if 0 <= skid < len(self.skills) and isinstance(self.skills[skid], dict):
            return self.skills[skid].get("name") or f"Skill #{skid}"
        return f"Skill #{skid}"

    def _weapon_name(self, wid: int) -> str:
        weapons = self.game_data.get("weapons")
        if isinstance(weapons, list) and 0 <= wid < len(weapons) and isinstance(weapons[wid], dict):
            return weapons[wid].get("name") or f"Weapon #{wid}"
        return f"Weapon #{wid}"

    def _armor_name(self, aid: int) -> str:
        armors = self.game_data.get("armors")
        if isinstance(armors, list) and 0 <= aid < len(armors) and isinstance(armors[aid], dict):
            return armors[aid].get("name") or f"Armor #{aid}"
        return f"Armor #{aid}"

    def _actor_name(self, aid: int) -> str:
        actors = self.game_data.get("actors")
        if isinstance(actors, list) and 0 <= aid < len(actors) and isinstance(actors[aid], dict):
            return actors[aid].get("name") or f"Actor #{aid}"
        return f"Actor #{aid}"

    def get_actor_name(self, aid: int) -> str:
        return self._actor_name(aid)

    def _tr(self, text: str) -> str:
        if not text or not self.translations:
            return text
        if text in self.translations:
            return self.translations[text]
        norm = text.replace("\r\n", "\n").replace("\r", "\n")
        if norm in self.translations:
            return self.translations[norm]
        stripped = norm.strip()
        if stripped in self.translations:
            return self.translations[stripped]
        if "\n" in norm:
            lines = norm.split("\n")
            changed = False
            out_lines: list[str] = []
            for line in lines:
                if line in self.translations:
                    out_lines.append(self.translations[line])
                    changed = True
                elif line.strip() in self.translations:
                    out_lines.append(self.translations[line.strip()])
                    changed = True
                else:
                    out_lines.append(line)
            if changed:
                return "\n".join(out_lines)
        return text

    def resolve_equipped_items(self) -> list[dict[str, Any]]:
        """Return equipped items enriched with resolved database names."""
        if not self.save:
            return []
        resolved: list[dict[str, Any]] = []
        for eq in getattr(self.save, "equipped_items", []) or []:
            if eq.kind == "weapon":
                name = self._weapon_name(eq.item_id)
            elif eq.kind == "armor":
                name = self._armor_name(eq.item_id)
            elif eq.kind == "item":
                name = self._item_name(eq.item_id)
            else:
                name = self._weapon_name(eq.item_id) if eq.slot_index == 0 else self._armor_name(eq.item_id)
            resolved.append(
                {
                    "actor_id": eq.actor_id,
                    "slot_index": eq.slot_index,
                    "kind": eq.kind,
                    "item_id": eq.item_id,
                    "name": name,
                }
            )
        return resolved

    def _find_matching_common_event_ids(self, pattern: re.Pattern[str]) -> list[int]:
        """Find common event indices whose current or pre-translation names match a generic regex pattern."""
        orig_names = self.game_data.get("_orig_common_event_names") or []
        matched_ids: list[int] = []
        for ce_id, ce in enumerate(self.common_events):
            if not isinstance(ce, dict):
                continue
            ce_name = str(ce.get("name") or "").strip()
            orig_name = str(orig_names[ce_id] or "").strip() if ce_id < len(orig_names) else ""
            if (ce_name and pattern.search(ce_name)) or (orig_name and pattern.search(orig_name)):
                matched_ids.append(ce_id)
        return matched_ids

    def _collect_ce_signals(self, ce_ids: list[int]) -> dict[str, Any]:
        """Inspect common events for referenced switches, variables, and displayed text."""
        switches_seen: dict[int, dict[str, Any]] = {}
        variables_seen: dict[int, dict[str, Any]] = {}
        text_lines: list[dict[str, Any]] = []
        events_found: list[dict[str, Any]] = []

        def _touch_switch(sid: int, src_tag: str) -> None:
            switches_seen.setdefault(
                sid,
                {
                    "id": sid,
                    "name": self.switch_names[sid] if 0 <= sid < len(self.switch_names) else "",
                    "label": self._switch_label(sid),
                    "value": self.save.switches.get(sid, False) if self.save else None,
                    "sources": [],
                },
            )["sources"].append(src_tag)

        def _touch_var(vid: int, src_tag: str) -> None:
            raw_val = self.save.variables.get(vid, 0) if self.save else None
            if isinstance(raw_val, str):
                raw_val = self._tr(raw_val)
            variables_seen.setdefault(
                vid,
                {
                    "id": vid,
                    "name": self.variable_names[vid] if 0 <= vid < len(self.variable_names) else "",
                    "label": self._var_label(vid),
                    "value": raw_val,
                    "sources": [],
                },
            )["sources"].append(src_tag)

        for ce_id in ce_ids:
            if not (0 <= ce_id < len(self.common_events)):
                continue
            ce = self.common_events[ce_id]
            if not isinstance(ce, dict):
                continue
            ce_name = str(ce.get("name") or f"CommonEvent #{ce_id}").strip()
            events_found.append({"id": ce_id, "name": ce_name})

            cmds = ce.get("list") or []
            for idx, cmd in enumerate(cmds):
                if not isinstance(cmd, dict):
                    continue
                code = cmd.get("code", 0)
                params = cmd.get("parameters") or []
                tag = f"CE[{ce_id}]@{idx}"

                if code == 111 and params:
                    btype = params[0]
                    if btype == 0 and len(params) >= 2:
                        _touch_switch(int(params[1]), tag)
                    elif btype == 1 and len(params) >= 2:
                        _touch_var(int(params[1]), tag)
                elif code == 121 and len(params) >= 2:
                    for sid in range(int(params[0]), int(params[1]) + 1):
                        _touch_switch(sid, tag)
                elif code == 122 and len(params) >= 2:
                    for vid in range(int(params[0]), int(params[1]) + 1):
                        _touch_var(vid, tag)
                elif code in (401, 405, 108, 408) and params:
                    line = self._tr(str(params[0]).strip())
                    if line:
                        text_lines.append({"ce_id": ce_id, "ce_name": ce_name, "line": line})

        return {
            "events": events_found,
            "switches": sorted(switches_seen.values(), key=lambda x: x["id"]),
            "variables": sorted(variables_seen.values(), key=lambda x: x["id"]),
            "text_lines": text_lines,
        }

    def get_objective_status(self) -> dict[str, Any]:
        """Generic current objective / next mission detection across games and quest plugins."""
        matched_ce_ids = self._find_matching_common_event_ids(self._OBJECTIVE_CE_RE)
        signals = self._collect_ce_signals(matched_ce_ids)

        active_vars = [v for v in signals["variables"] if v["value"] not in (None, 0, "", False)]
        active_switches = [s for s in signals["switches"] if bool(s["value"]) is True]

        objective_text: str | None = None
        for v in active_vars:
            if isinstance(v["value"], str) and v["value"].strip():
                objective_text = v["value"].strip()
                break
        if not objective_text and signals["text_lines"]:
            objective_text = " / ".join(t["line"] for t in signals["text_lines"][:4])
        if not objective_text and active_vars:
            objective_text = ", ".join(f"{v['label']}={v['value']!r}" for v in active_vars[:4])
        if not objective_text and active_switches:
            objective_text = ", ".join(s["label"] for s in active_switches[:4])

        next_mission: str | None = objective_text
        if not next_mission:
            journal = self.get_journal_quests(include_templates=False)
            active_jq = [q for q in journal if q.get("status") == "active"]
            if active_jq:
                q0 = active_jq[0]
                active_objs = [o["text"] for o in (q0.get("objectives") or []) if o.get("state") == "active"]
                if active_objs:
                    objective_text = f"{q0['title']}: {active_objs[0]}"
                    next_mission = objective_text
                else:
                    objective_text = q0["title"]
                    next_mission = q0["title"]

        if not next_mission:
            quests = self.detect_quests()
            active_quests = [q for q in quests if not q.current_summary.startswith("Tracked states:")]
            if active_quests:
                step = self.simplify_quest_step(active_quests[0])
                next_mission = f"{active_quests[0].title}: {step.get('next_step')}"

        return {
            "current_objective": objective_text,
            "next_mission": next_mission,
            "source_common_events": signals["events"],
            "active_variables": active_vars,
            "active_switches": active_switches,
            "text_lines": signals["text_lines"],
        }

    def get_h_stats(self) -> dict[str, Any]:
        """Generic H-stat extraction using common event name matching + variable/switch name matching."""
        matched_ce_ids = self._find_matching_common_event_ids(self._H_STAT_CE_RE)
        signals = self._collect_ce_signals(matched_ce_ids)

        entries: list[dict[str, Any]] = []
        seen: set[tuple[str, int]] = set()

        for v in signals["variables"]:
            key = ("variable", v["id"])
            if key not in seen:
                seen.add(key)
                entries.append({"kind": "variable", **v})

        for s in signals["switches"]:
            key = ("switch", s["id"])
            if key not in seen:
                seen.add(key)
                entries.append({"kind": "switch", **s})

        orig_vars = self.game_data.get("_orig_variables") or []
        for idx, name in enumerate(self.variable_names):
            orig_vname = str(orig_vars[idx] or "") if idx < len(orig_vars) else ""
            if ((name and self._H_STAT_RE.search(name)) or (orig_vname and self._H_STAT_RE.search(orig_vname))) and ("variable", idx) not in seen:
                seen.add(("variable", idx))
                raw_v = self.save.variables.get(idx, 0) if self.save else None
                if isinstance(raw_v, str):
                    raw_v = self._tr(raw_v)
                entries.append(
                    {
                        "kind": "variable",
                        "id": idx,
                        "name": name,
                        "label": self._var_label(idx),
                        "value": raw_v,
                        "sources": ["var_name_match"],
                    }
                )

        orig_sws = self.game_data.get("_orig_switches") or []
        for idx, name in enumerate(self.switch_names):
            orig_sname = str(orig_sws[idx] or "") if idx < len(orig_sws) else ""
            if ((name and self._H_STAT_RE.search(name)) or (orig_sname and self._H_STAT_RE.search(orig_sname))) and ("switch", idx) not in seen:
                seen.add(("switch", idx))
                entries.append(
                    {
                        "kind": "switch",
                        "id": idx,
                        "name": name,
                        "label": self._switch_label(idx),
                        "value": self.save.switches.get(idx, False) if self.save else None,
                        "sources": ["switch_name_match"],
                    }
                )

        return {
            "source_common_events": signals["events"],
            "entries": entries,
            "text_lines": signals["text_lines"],
        }

    def get_achievements(self) -> dict[str, Any]:
        """Generic achievement/unlock extraction using common event names + switch/variable names."""
        matched_ce_ids = self._find_matching_common_event_ids(self._ACHIEVEMENT_RE)
        signals = self._collect_ce_signals(matched_ce_ids)

        items: list[dict[str, Any]] = []
        seen: set[tuple[str, int]] = set()

        for s in signals["switches"]:
            key = ("switch", s["id"])
            if key not in seen:
                seen.add(key)
                items.append(
                    {
                        "kind": "switch",
                        "unlocked": bool(s["value"]) if s["value"] is not None else False,
                        **s,
                    }
                )

        for v in signals["variables"]:
            key = ("variable", v["id"])
            if key not in seen:
                seen.add(key)
                val = v["value"]
                unlocked = isinstance(val, (int, float)) and val > 0
                items.append(
                    {
                        "kind": "variable",
                        "unlocked": unlocked,
                        **v,
                    }
                )

        orig_sws = self.game_data.get("_orig_switches") or []
        for idx, name in enumerate(self.switch_names):
            orig_sname = str(orig_sws[idx] or "") if idx < len(orig_sws) else ""
            if ((name and self._ACHIEVEMENT_RE.search(name)) or (orig_sname and self._ACHIEVEMENT_RE.search(orig_sname))) and ("switch", idx) not in seen:
                seen.add(("switch", idx))
                cur = self.save.switches.get(idx, False) if self.save else False
                items.append(
                    {
                        "kind": "switch",
                        "id": idx,
                        "name": name,
                        "label": self._switch_label(idx),
                        "value": cur,
                        "unlocked": bool(cur),
                        "sources": ["switch_name_match"],
                    }
                )

        orig_vars = self.game_data.get("_orig_variables") or []
        for idx, name in enumerate(self.variable_names):
            orig_vname = str(orig_vars[idx] or "") if idx < len(orig_vars) else ""
            if ((name and self._ACHIEVEMENT_RE.search(name)) or (orig_vname and self._ACHIEVEMENT_RE.search(orig_vname))) and ("variable", idx) not in seen:
                seen.add(("variable", idx))
                cur_v = self.save.variables.get(idx, 0) if self.save else 0
                if isinstance(cur_v, str):
                    cur_v = self._tr(cur_v)
                unlocked = (isinstance(cur_v, (int, float)) and cur_v > 0) or (isinstance(cur_v, str) and bool(cur_v.strip()))
                items.append(
                    {
                        "kind": "variable",
                        "id": idx,
                        "name": name,
                        "label": self._var_label(idx),
                        "value": cur_v,
                        "unlocked": unlocked,
                        "sources": ["var_name_match"],
                    }
                )

        unlocked_count = sum(1 for it in items if it.get("unlocked"))
        return {
            "source_common_events": signals["events"],
            "unlocked_count": unlocked_count,
            "total_count": len(items),
            "achievements": items,
            "text_lines": signals["text_lines"],
        }

    def _page_conditions(self, map_id: int | None, page: dict[str, Any]) -> list[Condition]:
        cond = page.get("conditions") or {}
        out: list[Condition] = []
        if cond.get("switch1Valid"):
            sid = int(cond.get("switch1Id", 0))
            sk = StateKey("switch", str(sid))
            out.append(Condition(f"Page Switch 1 ON: {self._switch_label(sid)}", [(sk, True)]))
        if cond.get("switch2Valid"):
            sid = int(cond.get("switch2Id", 0))
            sk = StateKey("switch", str(sid))
            out.append(Condition(f"Page Switch 2 ON: {self._switch_label(sid)}", [(sk, True)]))
        if cond.get("variableValid"):
            vid = int(cond.get("variableId", 0))
            val = cond.get("variableValue", 0)
            sk = StateKey("variable", str(vid))
            out.append(Condition(f"Page Variable >= {val}: {self._var_label(vid)}", [(sk, (">=", val))]))
        if cond.get("selfSwitchValid") and map_id is not None:
            ch = cond.get("selfSwitchCh", "A")
            out.append(Condition(f"Page Self-Switch [{ch}] ON", []))
        if cond.get("itemValid"):
            iid = int(cond.get("itemId", 0))
            out.append(Condition(f"Party has Item: {self._item_name(iid)}", [], [iid], []))
        return out

    def _walk_commands(
        self,
        commands: list[dict[str, Any]],
        source_type: str,
        map_id: int | None,
        map_name: str,
        event_id: int | None,
        event_name: str,
        x: int | None,
        y: int | None,
        page_index: int | None,
        trigger_hint: str,
        active_conditions: list[Condition],
    ) -> None:
        """Walk RPG Maker event command list, tracking nested branch conditions."""
        branch_stack: list[tuple[int, Condition]] = []

        for idx, cmd in enumerate(commands):
            if not isinstance(cmd, dict):
                continue
            code = cmd.get("code", 0)
            indent = cmd.get("indent", 0)
            params = cmd.get("parameters") or []

            while branch_stack and branch_stack[-1][0] >= indent:
                branch_stack.pop()

            current_conds = list(active_conditions) + [c for _, c in branch_stack]

            if code == 111 and params:
                btype = params[0]
                cond: Condition | None = None
                if btype == 0 and len(params) >= 3:
                    sid = int(params[1])
                    want = params[2] == 0
                    sk = StateKey("switch", str(sid))
                    cond = Condition(
                        f"Switch {self._switch_label(sid)} == {'ON' if want else 'OFF'}",
                        [(sk, want)],
                    )
                elif btype == 1 and len(params) >= 5:
                    vid = int(params[1])
                    rhs = params[3] if params[2] == 0 else f"Var[{params[3]}]"
                    op_map = {0: "==", 1: ">=", 2: "<=", 3: ">", 4: "<", 5: "!="}
                    op = op_map.get(params[4], "==")
                    sk = StateKey("variable", str(vid))
                    cond = Condition(f"Variable {self._var_label(vid)} {op} {rhs}", [(sk, (op, rhs))])
                elif btype == 2 and len(params) >= 3 and map_id is not None and event_id is not None:
                    ch = str(params[1])
                    want = params[2] == 0
                    sk = StateKey("self_switch", f"{map_id}:{event_id}:{ch}")
                    cond = Condition(f"Self-Switch [{ch}] == {'ON' if want else 'OFF'}", [(sk, want)])
                elif btype == 4 and len(params) >= 4 and params[2] == 2:
                    aid = int(params[1])
                    skid = int(params[3])
                    cond = Condition(
                        f"Actor #{aid} knows Skill: {self._skill_name(skid)}",
                        [],
                        [],
                        [(aid, skid)],
                    )
                elif btype == 8 and len(params) >= 2:
                    iid = int(params[1])
                    cond = Condition(f"Party has Item: {self._item_name(iid)}", [], [iid], [])
                elif btype == 12 and len(params) >= 2:
                    expr = str(params[1] or "").strip()
                    req_items: list[int] = []
                    for m in re.finditer(r"\$dataItems\[(\d+)\]", expr):
                        req_items.append(int(m.group(1)))
                    cond = Condition(f"Script: {expr}", [], req_items, [])

                if cond:
                    branch_stack.append((indent, cond))

            elif code == 121 and len(params) >= 3:
                start_id, end_id, op_flag = int(params[0]), int(params[1]), params[2]
                state_val = op_flag == 0
                for sid in range(start_id, end_id + 1):
                    sk = StateKey("switch", str(sid))
                    w = StateWriter(
                        target=sk,
                        operation="ON" if state_val else "OFF",
                        value=state_val,
                        source_type=source_type,
                        map_id=map_id,
                        map_name=map_name,
                        event_id=event_id,
                        event_name=event_name,
                        x=x,
                        y=y,
                        page_index=page_index,
                        command_index=idx,
                        conditions=list(current_conds),
                        trigger_hint=trigger_hint,
                    )
                    self.writers_by_state.setdefault(sk, []).append(w)

            elif code == 122 and len(params) >= 5:
                start_id, end_id, op_code, op_type, operand = (
                    int(params[0]),
                    int(params[1]),
                    int(params[2]),
                    int(params[3]),
                    params[4],
                )
                op_names = {0: "SET", 1: "ADD", 2: "SUB", 3: "MUL", 4: "DIV", 5: "MOD"}
                op_label = op_names.get(op_code, f"OP{op_code}")
                val_desc = str(operand) if op_type == 0 else f"Type({op_type}):{operand}"
                for vid in range(start_id, end_id + 1):
                    sk = StateKey("variable", str(vid))
                    w = StateWriter(
                        target=sk,
                        operation=f"{op_label} {val_desc}",
                        value=operand if op_type == 0 else val_desc,
                        source_type=source_type,
                        map_id=map_id,
                        map_name=map_name,
                        event_id=event_id,
                        event_name=event_name,
                        x=x,
                        y=y,
                        page_index=page_index,
                        command_index=idx,
                        conditions=list(current_conds),
                        trigger_hint=trigger_hint,
                    )
                    self.writers_by_state.setdefault(sk, []).append(w)

            elif code == 123 and len(params) >= 2 and map_id is not None and event_id is not None:
                ch = str(params[0])
                state_val = params[1] == 0
                sk = StateKey("self_switch", f"{map_id}:{event_id}:{ch}")
                w = StateWriter(
                    target=sk,
                    operation="ON" if state_val else "OFF",
                    value=state_val,
                    source_type=source_type,
                    map_id=map_id,
                    map_name=map_name,
                    event_id=event_id,
                    event_name=event_name,
                    x=x,
                    y=y,
                    page_index=page_index,
                    command_index=idx,
                    conditions=list(current_conds),
                    trigger_hint=trigger_hint,
                )
                self.writers_by_state.setdefault(sk, []).append(w)

            elif code == 117 and params:
                ce_id = int(params[0])
                self._record_event_ref(
                    f"common:{ce_id}",
                    source_type,
                    map_id,
                    map_name,
                    event_id,
                    event_name,
                    x,
                    y,
                    page_index,
                    idx,
                    trigger_hint,
                    current_conds,
                )

            elif code in (355, 655) and params:
                self._record_script_quest_hooks(
                    code,
                    params,
                    source_type,
                    map_id,
                    map_name,
                    event_id,
                    event_name,
                    x,
                    y,
                    page_index,
                    idx,
                    trigger_hint,
                    current_conds,
                )

            elif code == 357 and len(params) >= 2:
                plugin_name = str(params[0] or "").strip()
                cmd_name = str(params[1] or "").strip()
                cmd_args = params[3] if len(params) >= 4 and isinstance(params[3], dict) else {}

                plugin_key = f"plugin:{plugin_name}:{cmd_name}"
                arg_preview = ", ".join(f"{k}={v}" for k, v in cmd_args.items())
                self._record_event_ref(
                    plugin_key,
                    source_type,
                    map_id,
                    map_name,
                    event_id,
                    event_name,
                    x,
                    y,
                    page_index,
                    idx,
                    f"{trigger_hint} -> {plugin_name}.{cmd_name}({arg_preview})",
                    list(current_conds),
                )

                if plugin_name == "VisuMZ_2_QuestSystem":
                    raw_keys = cmd_args.get("Keys:arraystr", "[]")
                    try:
                        keys = json.loads(raw_keys) if isinstance(raw_keys, str) else list(raw_keys or [])
                    except Exception:
                        keys = [str(raw_keys)] if raw_keys else []

                    targets = cmd_args.get("TargetIDs:arrayeval", "")
                    status = cmd_args.get("Status:str", "")
                    detail = f"{cmd_name} (targets={targets}, status={status})"

                    for qk in keys:
                        qk_clean = str(qk).strip()
                        if qk_clean:
                            self._record_event_ref(
                                f"quest:{qk_clean}",
                                source_type,
                                map_id,
                                map_name,
                                event_id,
                                event_name,
                                x,
                                y,
                                page_index,
                                idx,
                                f"{trigger_hint} -> {detail}",
                                list(current_conds),
                            )

    def _record_event_ref(
        self,
        target_key: str,
        source_type: str,
        map_id: int | None,
        map_name: str,
        event_id: int | None,
        event_name: str,
        x: int | None,
        y: int | None,
        page_index: int | None,
        command_index: int,
        trigger_hint: str,
        conditions: list[Condition],
    ) -> None:
        self.event_index.setdefault(target_key, []).append(
            {
                "source_type": source_type,
                "map_id": map_id,
                "map_name": map_name,
                "event_id": event_id,
                "event_name": event_name,
                "x": x,
                "y": y,
                "page_index": page_index,
                "command_index": command_index,
                "trigger_hint": trigger_hint,
                "conditions": conditions,
            }
        )

    def _index_all(self) -> None:
        for ce_id, ce in enumerate(self.common_events):
            if not isinstance(ce, dict):
                continue
            ce_name = ce.get("name") or f"CommonEvent #{ce_id}"
            cmds = ce.get("list") or []
            trig = TRIGGER_NAMES.get(ce.get("trigger", 0), "Common Event")
            self._walk_commands(
                cmds,
                source_type="common_event",
                map_id=None,
                map_name="(Common)",
                event_id=ce_id,
                event_name=ce_name,
                x=None,
                y=None,
                page_index=None,
                trigger_hint=trig,
                active_conditions=[],
            )

        for mid, mdata in self.maps.items():
            mname = self.map_names.get(mid, f"Map {mid}")
            events = mdata.get("events") or []
            for ev in events:
                if not isinstance(ev, dict):
                    continue
                eid = int(ev.get("id", 0))
                ename = ev.get("name") or f"Event #{eid}"
                ex = int(ev.get("x", 0))
                ey = int(ev.get("y", 0))
                pages = ev.get("pages") or []
                for pidx, page in enumerate(pages):
                    if not isinstance(page, dict):
                        continue
                    trig = TRIGGER_NAMES.get(page.get("trigger", 0), "Action Button")
                    pconds = self._page_conditions(mid, page)
                    p_raw = page.get("conditions") or {}
                    if p_raw.get("selfSwitchValid"):
                        ch = str(p_raw.get("selfSwitchCh", "A"))
                        sk = StateKey("self_switch", f"{mid}:{eid}:{ch}")
                        pconds = [
                            Condition(f"Page Self-Switch [{ch}] ON", [(sk, True)])
                            if "Page Self-Switch" in c.description
                            else c
                            for c in pconds
                        ]
                    cmds = page.get("list") or []
                    self._walk_commands(
                        cmds,
                        source_type="map_event",
                        map_id=mid,
                        map_name=mname,
                        event_id=eid,
                        event_name=ename,
                        x=ex,
                        y=ey,
                        page_index=pidx,
                        trigger_hint=trig,
                        active_conditions=pconds,
                    )

        for iid, item in enumerate(self.items):
            if not isinstance(item, dict):
                continue
            iname = item.get("name") or f"Item #{iid}"
            for eff in item.get("effects") or []:
                if isinstance(eff, dict) and eff.get("code") == 44:
                    ce_id = int(eff.get("dataId", 0))
                    self._record_event_ref(
                        f"common:{ce_id}",
                        "item",
                        None,
                        "(Inventory)",
                        iid,
                        iname,
                        None,
                        None,
                        None,
                        0,
                        f"Use Item: {iname}",
                        [],
                    )

        for skid, skill in enumerate(self.skills):
            if not isinstance(skill, dict):
                continue
            sname = skill.get("name") or f"Skill #{skid}"
            for eff in skill.get("effects") or []:
                if isinstance(eff, dict) and eff.get("code") == 44:
                    ce_id = int(eff.get("dataId", 0))
                    self._record_event_ref(
                        f"common:{ce_id}",
                        "skill",
                        None,
                        "(Skills)",
                        skid,
                        sname,
                        None,
                        None,
                        None,
                        0,
                        f"Use Skill: {sname}",
                        [],
                    )

    def _state_raw_name(self, sk: StateKey) -> str:
        if sk.kind == "switch":
            idx = int(sk.key)
            return self.switch_names[idx] if 0 <= idx < len(self.switch_names) else ""
        if sk.kind == "variable":
            idx = int(sk.key)
            return self.variable_names[idx] if 0 <= idx < len(self.variable_names) else ""
        return sk.label()

    def _cluster_key_for_name(self, name: str) -> str:
        cleaned = re.sub(r"[^a-zA-Z0-9]+", " ", name).strip().lower()
        if not cleaned:
            return ""
        tokens = [t for t in cleaned.split() if not t.isdigit()]
        if not tokens:
            return cleaned
        stem = "".join(tokens)
        prev = None
        while prev != stem and len(stem) > 3:
            prev = stem
            stem = self._STRIP_SUFFIX_RE.sub("", stem)
        return stem or "".join(tokens)

    def _collect_conditioned_states(self) -> dict[StateKey, int]:
        counts: dict[StateKey, int] = {}
        for wlist in self.writers_by_state.values():
            for w in wlist:
                for c in w.conditions:
                    for req_sk, _ in c.required_states:
                        counts[req_sk] = counts.get(req_sk, 0) + 1
        return counts

    def _score_state_as_quest(self, sk: StateKey, cond_counts: dict[StateKey, int]) -> int:
        if sk.kind == "self_switch":
            return 0
        name = self._state_raw_name(sk).strip()
        if not name:
            return 0

        score = 0
        if self._QUEST_NAME_RE.search(name):
            score += 3

        writer_count = len(self.writers_by_state.get(sk, []))
        cond_count = cond_counts.get(sk, 0)
        if writer_count > 0 and cond_count > 0:
            score += 2
        elif writer_count >= 2:
            score += 1

        if re.search(r"\b(loop|temp|tmp|angle|opacity|scale|peek|cam|menu|status|autosave)\b", name, re.IGNORECASE):
            if not re.search(r"\b(quest|mission|stage|progress|challenge)\b", name, re.IGNORECASE):
                score -= 3

        return score

    def _describe_time_constraint(self, cond: Condition) -> str | None:
        desc = cond.description or ""
        for sk, req in cond.required_states:
            raw_name = self._state_raw_name(sk)
            if not self._TIME_NAME_RE.search(raw_name):
                continue
            cur = self._read_state_value(sk)
            met = self._is_condition_met(cond)
            status_tag = "" if self.save is None else (" [MET]" if met else f" [CURRENT: {cur!r}]")

            if sk.kind == "switch":
                want_str = "ON" if req else "OFF"
                return f"Time/Day Switch '{raw_name}' must be {want_str}{status_tag}"

            if sk.kind == "variable" and isinstance(req, tuple):
                op, rhs = req
                label_hint = ""
                if isinstance(rhs, int) and not isinstance(rhs, bool):
                    if re.search(r"\b(day|weekday)\b", raw_name, re.IGNORECASE) and rhs in self._DEFAULT_DAY_SLOTS:
                        label_hint = f" ({self._DEFAULT_DAY_SLOTS[rhs]}?)"
                    elif re.search(r"\b(time|period|phase)\b", raw_name, re.IGNORECASE) and rhs in self._DEFAULT_TIME_SLOTS:
                        label_hint = f" ({self._DEFAULT_TIME_SLOTS[rhs]}?)"
                return f"Time/Day '{raw_name}' {op} {rhs}{label_hint}{status_tag}"

        if desc.startswith("Script:") and self._TIME_NAME_RE.search(desc):
            return f"Time/Day check ({desc})"
        return None

    def _extract_objective_time_hints(self, quest_title: str, quest_key: str) -> list[str]:
        hints: list[str] = []
        journal = self.get_journal_quests(include_templates=False)
        target_low = quest_key.lower()
        title_low = quest_title.lower()

        for jq in journal:
            if jq["key"].lower() == target_low or jq["title"].lower() in title_low:
                for obj in jq.get("objectives") or []:
                    if obj.get("state") == "active":
                        txt = str(obj.get("text") or "")
                        if self._TIME_TEXT_RE.search(txt):
                            clean_txt = " ".join(txt.split())
                            hints.append(f"Objective hint: {clean_txt}")
                break
        return hints

    def _rank_writer_for_state(self, sk: StateKey, cur_val: Any, w: StateWriter) -> tuple[int, str]:
        score = 0
        conds_met = all(self._is_condition_met(c) for c in w.conditions) if w.conditions else True
        if conds_met:
            score += 4

        op_upper = w.operation.upper()
        if sk.kind == "variable" and isinstance(cur_val, (int, float)):
            if "ADD" in op_upper:
                score += 3
            elif op_upper.startswith("SET "):
                try:
                    target_num = float(w.operation.split(" ", 1)[1])
                    if target_num > cur_val:
                        score += 3
                    elif target_num == cur_val:
                        score -= 1
                except ValueError:
                    pass
        elif sk.kind == "switch":
            if not bool(cur_val) and w.value is True:
                score += 2

        loc = (
            f"Map {w.map_id} ({w.map_name}) at ({w.x}, {w.y}) — Event '{w.event_name}' [ID {w.event_id}]"
            if w.source_type == "map_event"
            else f"Common Event '{w.event_name}' [ID {w.event_id}]"
        )
        time_notes = [t for c in w.conditions if (t := self._describe_time_constraint(c)) is not None]
        time_tag = f" [Time: {'; '.join(time_notes)}]" if time_notes else ""
        status_tag = " [conditions met]" if conds_met else ""
        return score, f"[{sk.label()}] {w.trigger_hint} at {loc} -> {w.operation}{time_tag}{status_tag}"

    def detect_quests(self) -> list[QuestInfo]:
        cond_counts = self._collect_conditioned_states()
        clusters: dict[str, list[tuple[int, StateKey]]] = {}

        all_candidate_keys: list[StateKey] = [
            StateKey("switch", str(i)) for i in range(len(self.switch_names))
        ] + [
            StateKey("variable", str(i)) for i in range(len(self.variable_names))
        ]

        for sk in all_candidate_keys:
            sc = self._score_state_as_quest(sk, cond_counts)
            if sc < 3:
                continue
            raw_name = self._state_raw_name(sk)
            ckey = self._cluster_key_for_name(raw_name) or f"{sk.kind}:{sk.key}"
            clusters.setdefault(ckey, []).append((sc, sk))

        quests: list[QuestInfo] = []
        for ckey, items in clusters.items():
            items.sort(key=lambda pair: (-pair[0], pair[1].kind, int(pair[1].key)))
            states = [sk for _, sk in items]
            max_score = items[0][0]

            active_parts: list[str] = []
            has_non_default_value = False
            has_done_flag_set = False
            has_active_stage_or_progress = False

            for sk in states:
                val = self._read_state_value(sk)
                rname = self._state_raw_name(sk)
                is_done_name = bool(self._DONE_TOKEN_RE.search(rname))

                if val not in (None, False, 0, ""):
                    has_non_default_value = True
                    active_parts.append(f"{sk.label()}={val!r}")
                    if is_done_name:
                        has_done_flag_set = True
                    else:
                        has_active_stage_or_progress = True

            if has_done_flag_set and not has_active_stage_or_progress:
                continue

            if not has_non_default_value and max_score < 4 and len(states) < 2:
                continue

            ranked_actions: list[tuple[int, str]] = []
            locs: list[dict[str, Any]] = []
            for sk in states:
                cur_val = self._read_state_value(sk)
                for w in self.writers_by_state.get(sk, []):
                    locs.append(
                        {
                            "map_id": w.map_id,
                            "map_name": w.map_name,
                            "event_id": w.event_id,
                            "event_name": w.event_name,
                            "x": w.x,
                            "y": w.y,
                            "operation": w.operation,
                            "trigger": w.trigger_hint,
                            "state": sk.label(),
                        }
                    )
                    rscore, rtext = self._rank_writer_for_state(sk, cur_val, w)
                    ranked_actions.append((rscore, rtext))

            ranked_actions.sort(key=lambda t: -t[0])
            dedup_actions: list[str] = []
            for _, text in ranked_actions:
                if text not in dedup_actions:
                    dedup_actions.append(text)
                if len(dedup_actions) >= 5:
                    break

            lead_name = self._state_raw_name(states[0]).strip() or ckey
            title = f"{lead_name} ({ckey})" if lead_name.lower() != ckey else lead_name
            summary = (
                ", ".join(active_parts[:6])
                if active_parts
                else f"Tracked states: {', '.join(s.label() for s in states[:4])}"
            )

            quests.append(
                QuestInfo(
                    quest_id=f"cluster:{ckey}",
                    title=title,
                    tracked_states=states,
                    current_summary=summary,
                    next_actions=dedup_actions,
                    related_locations=locs,
                )
            )

        quests.sort(
            key=lambda q: (
                0 if "Current value:" not in q.current_summary and not q.current_summary.startswith("Tracked states:") else 1,
                -len(q.tracked_states),
                q.title.lower(),
            )
        )
        return quests

    def _collect_writer_requirements(
        self,
        w: StateWriter,
        depth: int = 0,
        visited: set[StateKey] | None = None,
    ) -> dict[str, list[str]]:
        if visited is None:
            visited = set()

        items: list[str] = []
        skills: list[str] = []
        times: list[str] = []
        prereqs: list[str] = []

        for c in w.conditions:
            t_note = self._describe_time_constraint(c)
            if t_note and t_note not in times:
                times.append(t_note)

            for iid in c.required_items:
                iname = self._item_name(iid)
                if iname not in items:
                    items.append(iname)

            for aid, skid in c.required_skills:
                sname = f"{self._skill_name(skid)} (Actor #{aid})" if aid else self._skill_name(skid)
                if sname not in skills:
                    skills.append(sname)

            if self.save is not None and self._is_condition_met(c):
                continue

            for req_sk, _ in c.required_states:
                if req_sk in visited or depth >= 2:
                    continue
                visited.add(req_sk)
                for up_w in self.writers_by_state.get(req_sk, []):
                    if up_w.source_type == "map_event":
                        step_str = (
                            f"Trigger '{up_w.event_name}' [ID {up_w.event_id}] at "
                            f"Map {up_w.map_id} ({up_w.map_name}) ({up_w.x}, {up_w.y}) ({up_w.trigger_hint})"
                        )
                    else:
                        step_str = f"Run Common Event '{up_w.event_name}' [ID {up_w.event_id}]"
                    if step_str not in prereqs:
                        prereqs.append(step_str)
                    sub_req = self._collect_writer_requirements(up_w, depth + 1, visited)
                    for x in sub_req["items"]:
                        if x not in items:
                            items.append(x)
                    for x in sub_req["skills"]:
                        if x not in skills:
                            skills.append(x)
                    for x in sub_req["times"]:
                        if x not in times:
                            times.append(x)
                    break

        return {"items": items, "skills": skills, "times": times, "prereqs": prereqs}

    def simplify_quest_step(self, quest: QuestInfo) -> dict[str, Any]:
        best_score = -10**9
        best_sk: StateKey | None = None
        best_writer: StateWriter | None = None

        for sk in quest.tracked_states:
            cur_val = self._read_state_value(sk)
            for w in self.writers_by_state.get(sk, []):
                rscore, _ = self._rank_writer_for_state(sk, cur_val, w)
                if sk.kind == "switch" and w.value is False:
                    rscore -= 5
                if rscore > best_score:
                    best_score = rscore
                    best_sk = sk
                    best_writer = w

        ckey = quest.quest_id.removeprefix("cluster:")
        time_hints = self._extract_objective_time_hints(quest.title, ckey)

        if best_writer is None or best_sk is None:
            return {
                "quest": quest.title,
                "status": quest.current_summary,
                "next_step": "No direct event writer found (may be triggered by script or plugin command).",
                "where": None,
                "common_event": None,
                "invoked_via": [],
                "use_items": [],
                "use_skills": [],
                "time_restrictions": time_hints,
                "prerequisites": [],
            }

        reqs = self._collect_writer_requirements(best_writer)
        for th in time_hints:
            if th not in reqs["times"]:
                reqs["times"].append(th)

        where_str: str | None = None
        ce_str: str | None = None
        invoked_via: list[str] = []

        if best_writer.source_type == "map_event":
            where_str = (
                f"Map {best_writer.map_id} ({best_writer.map_name}) at ({best_writer.x}, {best_writer.y}) — "
                f"Event '{best_writer.event_name}' [ID {best_writer.event_id}] ({best_writer.trigger_hint})"
            )
            next_step = f"Go to {where_str}"
        else:
            ce_str = f"Common Event '{best_writer.event_name}' [ID {best_writer.event_id}]"
            callers = self.event_index.get(f"common:{best_writer.event_id}", [])
            seen_callers: set[str] = set()
            for cl in callers:
                stype = cl.get("source_type")
                if stype == "item":
                    iname = cl.get("event_name") or f"Item #{cl.get('event_id')}"
                    if iname not in reqs["items"]:
                        reqs["items"].append(iname)
                    c_desc = f"Use Item: {iname}"
                elif stype == "skill":
                    sname = cl.get("event_name") or f"Skill #{cl.get('event_id')}"
                    if sname not in reqs["skills"]:
                        reqs["skills"].append(sname)
                    c_desc = f"Use Skill: {sname}"
                elif stype == "map_event":
                    c_desc = (
                        f"Map {cl['map_id']} ({cl['map_name']}) at ({cl['x']}, {cl['y']}) — "
                        f"Event '{cl['event_name']}' [ID {cl['event_id']}] ({cl['trigger_hint']})"
                    )
                else:
                    c_desc = f"{cl.get('trigger_hint')} — {cl.get('event_name')}"

                if c_desc not in seen_callers:
                    seen_callers.add(c_desc)
                    invoked_via.append(c_desc)

            if invoked_via:
                next_step = f"Trigger {ce_str} via {invoked_via[0]}"
            else:
                next_step = f"Trigger {ce_str} (runs automatically or via script/menu)"

        return {
            "quest": quest.title,
            "status": quest.current_summary,
            "target_state": f"{best_sk.label()} -> {best_writer.operation}",
            "next_step": next_step,
            "where": where_str,
            "common_event": ce_str,
            "invoked_via": invoked_via,
            "use_items": reqs["items"],
            "use_skills": reqs["skills"],
            "time_restrictions": reqs["times"],
            "prerequisites": reqs["prereqs"],
        }

    def _read_state_value(self, sk: StateKey) -> Any:
        if self.save is None:
            return None
        if sk.kind == "switch":
            return self.save.switches.get(int(sk.key), False)
        if sk.kind == "variable":
            return self.save.variables.get(int(sk.key), 0)
        if sk.kind == "self_switch":
            return self.save.self_switches.get(sk.key, False)
        return None

    def _is_condition_met(self, cond: Condition) -> bool:
        if self.save is None:
            return False
        for sk, req in cond.required_states:
            cur = self._read_state_value(sk)
            if isinstance(req, tuple):
                op, rhs = req
                rhs_val = (
                    self.save.variables.get(int(rhs[4:-1]), 0)
                    if isinstance(rhs, str) and rhs.startswith("Var[") and rhs.endswith("]")
                    else rhs
                )
                if sk.kind == "variable" and cur is None and isinstance(rhs_val, (int, float)):
                    cur = 0
                if rhs_val is None and isinstance(cur, (int, float)):
                    rhs_val = 0

                if op == "==":
                    if not (cur == rhs_val):
                        return False
                elif op == "!=":
                    if not (cur != rhs_val):
                        return False
                else:
                    c_num = self._try_number(cur)
                    r_num = self._try_number(rhs_val)
                    if c_num is None or r_num is None:
                        return False
                    if op == ">=" and not (c_num >= r_num):
                        return False
                    if op == "<=" and not (c_num <= r_num):
                        return False
                    if op == ">" and not (c_num > r_num):
                        return False
                    if op == "<" and not (c_num < r_num):
                        return False
            else:
                if cur != req:
                    return False
        for iid in cond.required_items:
            if self.save.party_items.get(iid, 0) <= 0:
                return False
        for aid, skid in cond.required_skills:
            if aid is not None:
                if skid not in self.save.actor_skills.get(aid, set()):
                    return False
            else:
                if not any(skid in sset for sset in self.save.actor_skills.values()):
                    return False
        return True

    @staticmethod
    def _try_number(val: Any) -> float | None:
        if isinstance(val, bool) or val is None:
            return None
        if isinstance(val, (int, float)):
            return float(val)
        if isinstance(val, str):
            try:
                return float(val.strip())
            except ValueError:
                return None
        return None

    def trace_state_recursive(
        self,
        target: StateKey,
        depth: int = 0,
        max_depth: int = 5,
        max_writers_per_state: int = 12,
        max_conds_per_writer: int = 8,
        path: frozenset[StateKey] = frozenset(),
        expanded: set[StateKey] | None = None,
    ) -> dict[str, Any]:
        if expanded is None:
            expanded = set()

        cur_val = self._read_state_value(target)
        in_cycle = target in path
        already_seen = target in expanded

        node: dict[str, Any] = {
            "state": target.label(),
            "current_value": cur_val,
            "depth": depth,
            "writers": [],
            "cycle": in_cycle,
            "deduplicated": already_seen and not in_cycle,
        }
        if in_cycle or already_seen or depth >= max_depth:
            return node

        expanded.add(target)
        next_path = path | {target}

        writers = self.writers_by_state.get(target, [])
        for w in writers[:max_writers_per_state]:
            cond_nodes: list[dict[str, Any]] = []
            for c in w.conditions[:max_conds_per_writer]:
                met = self._is_condition_met(c)
                sub_traces = [
                    self.trace_state_recursive(
                        req_sk,
                        depth=depth + 1,
                        max_depth=max_depth,
                        max_writers_per_state=max_writers_per_state,
                        max_conds_per_writer=max_conds_per_writer,
                        path=next_path,
                        expanded=expanded,
                    )
                    for req_sk, _ in c.required_states
                ]
                cond_nodes.append(
                    {
                        "description": c.description,
                        "met_in_save": met if self.save else None,
                        "required_items": [self._item_name(i) for i in c.required_items],
                        "required_skills": [self._skill_name(s) for _, s in c.required_skills],
                        "state_dependencies": sub_traces,
                    }
                )

            node["writers"].append(
                {
                    "operation": w.operation,
                    "source_type": w.source_type,
                    "map_id": w.map_id,
                    "map_name": w.map_name,
                    "event_id": w.event_id,
                    "event_name": w.event_name,
                    "x": w.x,
                    "y": w.y,
                    "trigger": w.trigger_hint,
                    "conditions": cond_nodes,
                }
            )

        if len(writers) > max_writers_per_state:
            node["truncated_writers"] = len(writers) - max_writers_per_state
        return node

    def inspect_target(self, target_spec: str) -> dict[str, Any]:
        parts = target_spec.split(":")
        if parts[0] == "common" and len(parts) == 2:
            ce_id = int(parts[1])
            ce = self.common_events[ce_id] if 0 <= ce_id < len(self.common_events) else None
            if not isinstance(ce, dict):
                return {"error": f"Common event {ce_id} not found."}
            cmds = ce.get("list") or []
            writers_in_ce = [
                w
                for wlist in self.writers_by_state.values()
                for w in wlist
                if w.source_type == "common_event" and w.event_id == ce_id
            ]
            callers = self.event_index.get(f"common:{ce_id}", [])

            steps: list[str] = [
                f"Common Event #{ce_id} ({ce.get('name') or 'Unnamed'}) — {len(cmds)} commands."
            ]
            if callers:
                for cl in callers[:10]:
                    if cl["source_type"] == "map_event":
                        steps.append(
                            f"Triggered via {cl['trigger_hint']} at Map {cl['map_id']} ({cl['map_name']}) "
                            f"@ ({cl['x']}, {cl['y']}) — '{cl['event_name']}' [ID {cl['event_id']}]"
                        )
                    else:
                        steps.append(
                            f"Triggered via {cl['trigger_hint']} — '{cl['event_name']}' [ID {cl['event_id']}]"
                        )
            else:
                steps.append("Not directly called by an indexed event/item/skill (may run as Parallel/Autorun or via Script).")

            for w in writers_in_ce:
                cond_desc = ", ".join(c.description for c in w.conditions) if w.conditions else "no branch conditions"
                steps.append(f"Modifies {w.target.label()} -> {w.operation} (under: {cond_desc})")
                for c in w.conditions:
                    met_str = "" if self.save is None else (" [MET]" if self._is_condition_met(c) else " [NOT MET]")
                    steps.append(f"  Condition: {c.description}{met_str}")
                    for iid in c.required_items:
                        steps.append(f"    -> Obtain/carry item: {self._item_name(iid)}")
                    for _, skid in c.required_skills:
                        steps.append(f"    -> Ensure party/actor has skill: {self._skill_name(skid)}")

            return {
                "target": f"Common Event #{ce_id} ({ce.get('name') or 'Unnamed'})",
                "command_count": len(cmds),
                "called_by": callers,
                "state_modifications": [
                    {
                        "state": w.target.label(),
                        "operation": w.operation,
                        "conditions": [c.description for c in w.conditions],
                    }
                    for w in writers_in_ce
                ],
                "how_to_fulfill": steps,
            }

        if parts[0] == "map" and len(parts) == 5:
            mid, x, y, idx = int(parts[1]), int(parts[2]), int(parts[3]), int(parts[4])
            mdata = self.maps.get(mid)
            if not mdata:
                return {"error": f"Map {mid} not found."}
            mname = self.map_names.get(mid, f"Map {mid}")
            events = mdata.get("events") or []
            matched_ev = None
            for ev in events:
                if isinstance(ev, dict) and int(ev.get("x", -1)) == x and int(ev.get("y", -1)) == y:
                    matched_ev = ev
                    break
            if not matched_ev:
                return {"error": f"No event at Map {mid} ({mname}) position ({x}, {y})."}

            eid = int(matched_ev.get("id", 0))
            ename = matched_ev.get("name") or f"Event #{eid}"
            pages = matched_ev.get("pages") or []
            if idx < 0 or idx >= len(pages):
                return {"error": f"Page index {idx} out of range (0..{len(pages)-1}) for event {eid}."}

            page = pages[idx]
            pconds = self._page_conditions(mid, page)
            cmds = page.get("list") or []

            all_conds: list[Condition] = list(pconds)
            page_writers: list[StateWriter] = []
            for wlist in self.writers_by_state.values():
                for w in wlist:
                    if w.source_type == "map_event" and w.map_id == mid and w.event_id == eid and w.page_index == idx:
                        page_writers.append(w)
                        all_conds.extend(w.conditions)

            steps = [
                f"Go to Map {mid} ({mname}) at coordinates ({x}, {y}).",
                f"Interact via '{TRIGGER_NAMES.get(page.get('trigger', 0), 'Action Button')}' on '{ename}' (Event ID {eid}, Page {idx}).",
            ]
            for c in all_conds:
                met_str = "" if self.save is None else (" [MET]" if self._is_condition_met(c) else " [NOT MET]")
                steps.append(f"Satisfy condition: {c.description}{met_str}")
                for iid in c.required_items:
                    steps.append(f"  -> Obtain/carry item: {self._item_name(iid)}")
                for _, skid in c.required_skills:
                    steps.append(f"  -> Ensure party/actor has skill: {self._skill_name(skid)}")
                for req_sk, _ in c.required_states:
                    tr = self.trace_state_recursive(req_sk, depth=1, max_depth=5)
                    for w in tr.get("writers", []):
                        wloc = (
                            f"Map {w['map_id']} ({w['map_name']}) at ({w['x']}, {w['y']}) — {w['event_name']}"
                            if w["source_type"] == "map_event"
                            else f"Common Event {w['event_name']}"
                        )
                        steps.append(f"  -> State {req_sk.label()} can be set via {w['operation']} at {wloc}")

            return {
                "target": f"Map {mid} ({mname}) @ ({x}, {y}), Page {idx} — Event '{ename}' [ID {eid}]",
                "trigger": TRIGGER_NAMES.get(page.get("trigger", 0), "Action Button"),
                "command_count": len(cmds),
                "page_conditions": [
                    {
                        "description": c.description,
                        "met_in_save": self._is_condition_met(c) if self.save else None,
                    }
                    for c in pconds
                ],
                "page_state_modifications": [
                    {
                        "state": w.target.label(),
                        "operation": w.operation,
                        "conditions": [c.description for c in w.conditions],
                    }
                    for w in page_writers
                ],
                "how_to_fulfill": steps,
            }

        return {"error": "Invalid target format. Use `common:<id>` or `map:<mapId>:<x>:<y>:<pageIndex>`."}

    @staticmethod
    def normalize_lookup_key(raw_key: str) -> list[str]:
        k = (raw_key or "").strip()
        if not k:
            return []
        if k.startswith(("quest:", "plugin:")):
            return [k]
        return [k, f"quest:{k}", f"plugin:{k}"]

    def find_refs_for_query(self, query: str) -> tuple[str | None, list]:
        event_refs = getattr(self, "event_refs", {}) or {}
        for candidate in self.normalize_lookup_key(query):
            if candidate in event_refs:
                return candidate, list(event_refs[candidate])

        q = (query or "").strip()
        if q.startswith("plugin:"):
            prefix = q if q.endswith(":") else f"{q}:"
            matched = []
            for ref_key, refs in event_refs.items():
                if ref_key == q or ref_key.startswith(prefix):
                    matched.extend(refs)
            if matched:
                return q, matched

        return None, []

    def list_quest_keys(self, include_templates: bool = False) -> list[str]:
        keys: set[str] = set()
        gd = getattr(self, "game_data", {}) or {}

        all_lists = []
        for ce in gd.get("common_events") or []:
            if isinstance(ce, dict) and isinstance(ce.get("list"), list):
                all_lists.append(ce["list"])
        for m in (gd.get("maps") or {}).values():
            if isinstance(m, dict):
                for ev in m.get("events") or []:
                    if isinstance(ev, dict):
                        for p in ev.get("pages") or []:
                            if isinstance(p, dict) and isinstance(p.get("list"), list):
                                all_lists.append(p["list"])

        for clist in all_lists:
            for cmd in clist:
                if not isinstance(cmd, dict) or cmd.get("code") != 357:
                    continue
                params = cmd.get("parameters") or []
                if len(params) < 4 or params[0] != "VisuMZ_2_QuestSystem":
                    continue
                args = params[3]
                if not isinstance(args, dict):
                    continue
                raw_keys = args.get("Keys:arraystr")
                if isinstance(raw_keys, str) and raw_keys.strip():
                    try:
                        parsed = json.loads(raw_keys)
                        if isinstance(parsed, list):
                            for item in parsed:
                                s = str(item).strip()
                                if s:
                                    keys.add(s)
                    except Exception:
                        keys.add(raw_keys.strip())

        if not include_templates:
            keys = {k for k in keys if k not in _TEMPLATE_QUEST_KEYS}
        return sorted(keys, key=str.lower)

    def _record_script_quest_hooks(
        self,
        code: int,
        params: list,
        source_type: str,
        map_id,
        map_name: str,
        event_id,
        event_name: str,
        x,
        y,
        page_index,
        idx: int,
        trigger_hint: str,
        current_conds: list,
    ) -> None:
        if code not in (355, 655) or not params:
            return
        script_line = str(params[0] or "")
        for match in _SCRIPT_OBJ_RE.finditer(script_line):
            action = match.group(1).lower()
            qk = match.group(2).strip()
            extra_args = (match.group(3) or "").strip()
            if not qk:
                continue
            status_map = {
                "reveal": "show",
                "complete": "complete",
                "fail": "fail",
                "hide": "remove",
                "remove": "remove",
            }
            mapped_status = status_map.get(action, action)
            detail = f"Script {action}_objective(args={extra_args or 'default'}) -> status={mapped_status}"
            self._record_event_ref(
                f"quest:{qk}",
                source_type,
                map_id,
                map_name,
                event_id,
                event_name,
                x,
                y,
                page_index,
                idx,
                f"{trigger_hint} -> {detail}",
                list(current_conds),
            )

    @staticmethod
    def _unwrap_json_string(val: Any, max_depth: int = 4) -> Any:
        cur = val
        for _ in range(max_depth):
            if not isinstance(cur, str):
                break
            s = cur.strip()
            if not s:
                break
            try:
                parsed = json.loads(s)
            except Exception:
                break
            if parsed == cur:
                break
            cur = parsed
        return cur

    @staticmethod
    def _strip_mz_type_suffix(k: Any) -> str:
        s = str(k or "").strip()
        return s.split(":", 1)[0] if ":" in s else s

    def _decode_mz_value(self, val: Any) -> Any:
        unwrapped = self._unwrap_json_string(val)
        if isinstance(unwrapped, list):
            return [self._decode_mz_value(x) for x in unwrapped]
        if isinstance(unwrapped, dict):
            return {
                self._strip_mz_type_suffix(k): self._decode_mz_value(v)
                for k, v in unwrapped.items()
            }
        return unwrapped

    def _load_visumz_quest_definitions(self) -> dict[str, dict[str, Any]]:
        defs: dict[str, dict[str, Any]] = {}
        data_dir = self.game_data.get("data_dir")
        candidates: list[Path] = []
        if data_dir:
            p_root = Path(data_dir).parent
            candidates.extend([p_root / "js" / "plugins.js", p_root / "www" / "js" / "plugins.js"])

        plugins_js = next((p for p in candidates if p.is_file()), None)
        if not plugins_js:
            return defs

        raw_js = plugins_js.read_text(encoding="utf-8", errors="ignore")
        start = raw_js.find("[")
        end = raw_js.rfind("]")
        if start == -1 or end <= start:
            return defs

        try:
            plugins = json.loads(raw_js[start : end + 1])
        except Exception:
            return defs

        for entry in plugins:
            if not isinstance(entry, dict) or entry.get("name") != "VisuMZ_2_QuestSystem":
                continue
            raw_params = entry.get("parameters") or {}
            if not isinstance(raw_params, dict):
                continue

            cats = self._decode_mz_value(raw_params.get("Categories:arraystruct") or raw_params.get("Categories"))
            if not isinstance(cats, list):
                continue

            for cat in cats:
                if not isinstance(cat, dict):
                    continue
                cat_name = str(cat.get("CategoryName") or "").strip()
                quests_list = cat.get("Quests") or []
                if not isinstance(quests_list, list):
                    continue

                for qobj in quests_list:
                    if not isinstance(qobj, dict):
                        continue
                    qkey = str(qobj.get("Key") or "").strip()
                    if not qkey or qkey in _TEMPLATE_QUEST_KEYS:
                        continue

                    raw_objs = qobj.get("Objectives") or []
                    objectives: list[dict[str, Any]] = []
                    if isinstance(raw_objs, list):
                        for oidx, oitem in enumerate(raw_objs, start=1):
                            if isinstance(oitem, dict):
                                oid = str(oitem.get("ID") or oitem.get("id") or oidx).strip()
                                otext = str(
                                    oitem.get("Text") or oitem.get("Description") or oitem.get("text") or ""
                                ).strip()
                            else:
                                oid = str(oidx)
                                otext = str(self._unwrap_json_string(oitem) or "").strip()
                            objectives.append({"id": oid, "text": otext})

                    subtexts = qobj.get("Subtext") or []
                    subtext_str = (
                        ", ".join(str(self._unwrap_json_string(s) or "").strip() for s in subtexts if str(s).strip())
                        if isinstance(subtexts, list)
                        else str(self._unwrap_json_string(subtexts) or "").strip()
                    )

                    for obj_item in objectives:
                        if obj_item.get("text"):
                            obj_item["text"] = self._tr(obj_item["text"])
                    raw_title = str(self._unwrap_json_string(qobj.get("Title") or "") or qkey).strip()
                    raw_sub = subtext_str or cat_name
                    raw_diff = str(self._unwrap_json_string(qobj.get("Difficulty") or "") or "").strip()
                    defs[qkey] = {
                        "key": qkey,
                        "title": self._tr(raw_title),
                        "subtext": self._tr(raw_sub),
                        "difficulty": self._tr(raw_diff),
                        "objectives": objectives,
                    }
        return defs

    @staticmethod
    def _normalize_quest_id(raw_key: Any) -> str:
        return str(raw_key or "").strip().lower()

    def _extract_save_quest_states(
        self,
        canonical_keys: set[str] | None = None,
    ) -> dict[str, dict[str, Any]]:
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

        def _to_id_set(val: Any) -> set[str]:
            if not isinstance(val, list):
                return set()
            return {str(x).strip() for x in val if x is not None and str(x).strip()}

        qdata = getattr(self.save, "quest_save_data", None) or {}
        qsys = qdata.get("_quests") if isinstance(qdata.get("_quests"), dict) else {}
        if not qsys:
            return states

        known_keys = {_resolve_key(k) for k in (qsys.get("known") or []) if str(k).strip()}
        completed_keys = {_resolve_key(k) for k in (qsys.get("completed") or []) if str(k).strip()}
        failed_keys = {_resolve_key(k) for k in (qsys.get("failed") or []) if str(k).strip()}

        objs_revealed = qsys.get("objectives") if isinstance(qsys.get("objectives"), dict) else {}
        objs_completed = (
            qsys.get("objectivesCompleted") if isinstance(qsys.get("objectivesCompleted"), dict) else {}
        )
        objs_failed = qsys.get("objectivesFailed") if isinstance(qsys.get("objectivesFailed"), dict) else {}

        all_touched_keys = (
            known_keys
            | completed_keys
            | failed_keys
            | {_resolve_key(k) for k in objs_revealed.keys()}
            | {_resolve_key(k) for k in objs_completed.keys()}
            | {_resolve_key(k) for k in objs_failed.keys()}
        )

        rev_map: dict[str, str] = {}
        for raw_k in list(objs_revealed.keys()) + list(objs_completed.keys()) + list(objs_failed.keys()):
            rev_map[_resolve_key(raw_k)] = str(raw_k)

        for qk in all_touched_keys:
            if not qk:
                continue
            if qk in completed_keys or qk in failed_keys:
                status = "finished"
            elif qk in known_keys:
                status = "active"
            else:
                status = "not-started"

            raw_k = rev_map.get(qk, qk.upper())
            rev_set = _to_id_set(objs_revealed.get(raw_k))
            comp_set = _to_id_set(objs_completed.get(raw_k))
            fail_set = _to_id_set(objs_failed.get(raw_k))

            obj_states: dict[str, str] = {}
            for oid in rev_set | comp_set | fail_set:
                if oid in fail_set:
                    obj_states[oid] = "failed"
                elif oid in comp_set:
                    obj_states[oid] = "completed"
                elif oid in rev_set:
                    obj_states[oid] = "active"

            states[qk] = {
                "status": status,
                "failed": qk in failed_keys,
                "objectives": obj_states,
            }

        return states

    def get_journal_quests(self, include_templates: bool = False) -> list[dict[str, Any]]:
        defs = self._load_visumz_quest_definitions()
        event_keys = set(self.list_quest_keys(include_templates=include_templates))

        defs_by_lower: dict[str, str] = {k.lower(): k for k in defs.keys()}
        merged_by_lower: dict[str, str] = {}
        for k in list(defs.keys()) + sorted(event_keys, key=str.lower):
            if not k:
                continue
            if not include_templates and k in _TEMPLATE_QUEST_KEYS:
                continue
            low = k.lower()
            if low not in merged_by_lower:
                merged_by_lower[low] = defs_by_lower.get(low, k)

        all_keys = sorted(merged_by_lower.values(), key=str.lower)
        save_states = self._extract_save_quest_states(canonical_keys=set(all_keys))
        save_by_lower: dict[str, dict[str, Any]] = {
            k.lower(): v for k, v in save_states.items()
        }

        event_obj_ids: dict[str, set[str]] = {}
        for qk in all_keys:
            for ref in self.event_index.get(f"quest:{qk}", []) + self.event_index.get(f"quest:{qk.lower()}", []):
                hint = str(ref.get("trigger_hint") or "")
                m = re.search(r"targets=\[([^\]]*)\]", hint)
                if m:
                    for raw_id in re.findall(r"['\"]?(\d+)['\"]?", m.group(1)):
                        event_obj_ids.setdefault(qk.lower(), set()).add(raw_id)

        results: list[dict[str, Any]] = []
        for qk in all_keys:
            low = qk.lower()
            meta = defs.get(qk) or defs.get(defs_by_lower.get(low, ""), {})
            sv = save_by_lower.get(low, {})
            status = sv.get("status", "not-started")
            sv_objs: dict[str, str] = sv.get("objectives") or {}

            objectives = list(meta.get("objectives") or [])
            extra_obj_ids = set(sv_objs.keys()) | event_obj_ids.get(low, set())
            if not objectives and extra_obj_ids:
                objectives = [
                    {"id": oid, "text": ""}
                    for oid in sorted(extra_obj_ids, key=lambda x: (0, int(x)) if x.isdigit() else (1, x))
                ]
            else:
                existing_ids = {str(o["id"]) for o in objectives}
                for oid in sorted(extra_obj_ids - existing_ids, key=lambda x: (0, int(x)) if x.isdigit() else (1, x)):
                    objectives.append({"id": oid, "text": ""})

            enriched_objs: list[dict[str, Any]] = []
            for obj in objectives:
                oid = str(obj["id"])
                if oid in sv_objs:
                    ostate = sv_objs[oid]
                elif status == "finished":
                    ostate = "completed"
                else:
                    ostate = "unrevealed"

                otext = str(obj.get("text") or "").strip() or f"Objective #{oid}"
                enriched_objs.append(
                    {
                        "id": oid,
                        "text": otext,
                        "state": ostate,
                    }
                )

            subtext_val = str(meta.get("subtext") or "").strip()
            diff_val = str(meta.get("difficulty") or "").strip()
            title_val = str(meta.get("title") or qk).strip()
            hay_group = f"{qk} {title_val} {subtext_val} {diff_val}".lower()
            if re.search(r"\b(daily|dailies|repeatable|repeat)\b", hay_group):
                group_name = "Daily"
            elif subtext_val:
                group_name = subtext_val
            elif ":" in qk:
                group_name = qk.split(":", 1)[0].strip()
            elif "_" in qk and not qk.lower().startswith("quest_"):
                group_name = qk.split("_", 1)[0].strip()
            else:
                group_name = "General"

            results.append(
                {
                    "key": qk,
                    "title": title_val,
                    "group": group_name,
                    "subtext": subtext_val,
                    "difficulty": diff_val,
                    "status": status,
                    "objectives": enriched_objs,
                }
            )
        return results

    def summarize_static_databases(self) -> dict[str, Any]:
        stems = [
            "actors",
            "armors",
            "classes",
            "enemies",
            "items",
            "skills",
            "states",
            "troops",
            "weapons",
            "animations",
            "tilesets",
        ]
        db_counts: dict[str, int] = {}
        db_entries: dict[str, list[dict[str, Any]]] = {}

        for stem in stems:
            arr = self.game_data.get(stem)
            if not isinstance(arr, list):
                continue
            entries: list[dict[str, Any]] = []
            for idx, item in enumerate(arr):
                if not isinstance(item, dict):
                    continue
                eid = int(item.get("id") or idx)
                name = str(item.get("name") or f"{stem.capitalize()} #{eid}").strip()
                note = str(item.get("note") or "").strip()
                entry: dict[str, Any] = {"id": eid, "name": name}
                if note:
                    entry["note"] = note
                if stem == "troops":
                    pages = item.get("pages") or []
                    members = item.get("members") or []
                    entry["member_count"] = len(members) if isinstance(members, list) else 0
                    entry["page_count"] = len(pages) if isinstance(pages, list) else 0
                entries.append(entry)
            db_counts[stem] = len(entries)
            db_entries[stem] = entries

        map_meta: list[dict[str, Any]] = []
        for mid, mdata in sorted(self.maps.items()):
            if not isinstance(mdata, dict):
                continue
            enc_list = mdata.get("encounter_list") or mdata.get("encounterList") or []
            enc_summary: list[dict[str, Any]] = []
            if isinstance(enc_list, list):
                for enc in enc_list:
                    if isinstance(enc, dict):
                        enc_summary.append(
                            {
                                "troop_id": enc.get("troop_id", enc.get("troopId")),
                                "weight": enc.get("weight"),
                                "region_set": enc.get("region_set", enc.get("regionSet")),
                            }
                        )
            map_meta.append(
                {
                    "map_id": mid,
                    "name": self.map_names.get(mid, f"Map {mid}"),
                    "display_name": str(mdata.get("display_name") or mdata.get("displayName") or "").strip(),
                    "width": mdata.get("width"),
                    "height": mdata.get("height"),
                    "encounter_step": mdata.get("encounter_step", mdata.get("encounterStep")),
                    "encounters": enc_summary,
                    "note": str(mdata.get("note") or "").strip(),
                    "event_count": len(mdata.get("events") or []) if isinstance(mdata.get("events"), list) else 0,
                }
            )

        common_event_meta: list[dict[str, Any]] = []
        for ce_id, ce in enumerate(self.common_events):
            if not isinstance(ce, dict):
                continue
            common_event_meta.append(
                {
                    "id": ce_id,
                    "name": str(ce.get("name") or f"CommonEvent #{ce_id}").strip(),
                    "trigger": ce.get("trigger", 0),
                    "switch_id": ce.get("switch_id", ce.get("switchId", 0)),
                    "command_count": len(ce.get("list") or []) if isinstance(ce.get("list"), list) else 0,
                }
            )

        return {
            "counts": db_counts,
            "databases": db_entries,
            "maps": map_meta,
            "common_events": common_event_meta,
        }
