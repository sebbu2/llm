from __future__ import annotations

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


class RPGMakerAnalyzer:
    """Indexes RPG Maker commands, detects quests, and resolves state dependencies."""

    def __init__(self, game_data: dict[str, Any], save: SaveState | None) -> None:
        self.game_data = game_data
        self.save = save
        self.map_names: dict[int, str] = game_data["map_names"]
        self.maps: dict[int, dict[str, Any]] = game_data["maps"]
        self.common_events: list[Any] = game_data["common_events"]
        self.items: list[Any] = game_data["items"]
        self.skills: list[Any] = game_data["skills"]
        self.system: dict[str, Any] = game_data["system"]

        self.switch_names: list[str] = self.system.get("switches") or []
        self.variable_names: list[str] = self.system.get("variables") or []

        self.writers_by_state: dict[StateKey, list[StateWriter]] = {}
        self.event_index: dict[str, list[dict[str, Any]]] = {}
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
            # eventId attached by caller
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
        # Track active branch conditions by indent level
        branch_stack: list[tuple[int, Condition]] = []

        for idx, cmd in enumerate(commands):
            if not isinstance(cmd, dict):
                continue
            code = cmd.get("code", 0)
            indent = cmd.get("indent", 0)
            params = cmd.get("parameters") or []

            # Pop conditions for indents >= current indent
            while branch_stack and branch_stack[-1][0] >= indent:
                branch_stack.pop()

            current_conds = list(active_conditions) + [c for _, c in branch_stack]

            # Conditional Branch (code 111)
            if code == 111 and params:
                btype = params[0]
                cond: Condition | None = None
                if btype == 0 and len(params) >= 3:
                    # Switch: [0, switchId, 0=ON / 1=OFF]
                    sid = int(params[1])
                    want = params[2] == 0
                    sk = StateKey("switch", str(sid))
                    cond = Condition(
                        f"Switch {self._switch_label(sid)} == {'ON' if want else 'OFF'}",
                        [(sk, want)],
                    )
                elif btype == 1 and len(params) >= 5:
                    # Variable: [1, varId, 0=const/1=var, valueOrVarId, op]
                    vid = int(params[1])
                    rhs = params[3] if params[2] == 0 else f"Var[{params[3]}]"
                    op_map = {0: "==", 1: ">=", 2: "<=", 3: ">", 4: "<", 5: "!="}
                    op = op_map.get(params[4], "==")
                    sk = StateKey("variable", str(vid))
                    cond = Condition(f"Variable {self._var_label(vid)} {op} {rhs}", [(sk, (op, rhs))])
                elif btype == 2 and len(params) >= 3 and map_id is not None and event_id is not None:
                    # Self-switch: [2, ch, 0=ON / 1=OFF]
                    ch = str(params[1])
                    want = params[2] == 0
                    sk = StateKey("self_switch", f"{map_id}:{event_id}:{ch}")
                    cond = Condition(f"Self-Switch [{ch}] == {'ON' if want else 'OFF'}", [(sk, want)])
                elif btype == 4 and len(params) >= 4 and params[2] == 2:
                    # Actor has Skill: [4, actorId, 2, skillId]
                    aid = int(params[1])
                    skid = int(params[3])
                    cond = Condition(
                        f"Actor #{aid} knows Skill: {self._skill_name(skid)}",
                        [],
                        [],
                        [(aid, skid)],
                    )
                elif btype == 8 and len(params) >= 2:
                    # Party has Item: [8, itemId]
                    iid = int(params[1])
                    cond = Condition(f"Party has Item: {self._item_name(iid)}", [], [iid], [])

                if cond:
                    branch_stack.append((indent, cond))

            # Control Switches (code 121): [startId, endId, 0=ON/1=OFF]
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

            # Control Variables (code 122): [startId, endId, op, operandType, operand]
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

            # Control Self Switch (code 123): [ch, 0=ON/1=OFF]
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

            # Call Common Event (code 117): [commonEventId]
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
        # 1. Common Events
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

        # 2. Map Events (including item/skill/event command lists)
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
                    # Add self-switch condition with full key if set on page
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

        # 3. Items & Skills with effect commands (common events)
        for iid, item in enumerate(self.items):
            if not isinstance(item, dict):
                continue
            iname = item.get("name") or f"Item #{iid}"
            for eff in item.get("effects") or []:
                if isinstance(eff, dict) and eff.get("code") == 44:  # Common Event effect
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

    def detect_quests(self) -> list[QuestInfo]:
        """
        Detect quest, story, route, and progression trackers from:
        1. Switch/variable names matching story/quest/character/progression patterns
        2. Variables/switches modified across multiple maps or gating multiple events
        """
        # Broaden naming heuristic beyond just "quest"
        tracker_pattern = re.compile(
            r"(quest|stage|progress|eventprogress|phase|chapter|route|arc|ending|day|week)",
            re.IGNORECASE,
        )
        tracker_pattern = re.compile(
            r"\b(quest|mission|task|contract|bounty|objective|story|main|chapter|act|day|week|"
            r"eventprogress|"
            r"route|arc|ending|prologue|epilogue|stage|step|phase|progress|plot|event|scene)\b"
            r"|^(q|ch|st|ev|sq|mq)[_\-\s#\d]",
            re.IGNORECASE,
        )

        candidate_states: list[StateKey] = []
        seen: set[StateKey] = set()

        for idx, name in enumerate(self.switch_names):
            if name and tracker_pattern.search(name):
                sk = StateKey("switch", str(idx))
                candidate_states.append(sk)
                seen.add(sk)

        for idx, name in enumerate(self.variable_names):
            if name and tracker_pattern.search(name):
                sk = StateKey("variable", str(idx))
                candidate_states.append(sk)
                seen.add(sk)

        # Fallback: if few/no keyword matches, surface named switches/variables
        # that are both written by events AND checked as conditions elsewhere
        if len(candidate_states) < 3:
            conditioned_states: set[StateKey] = set()
            for wlist in self.writers_by_state.values():
                for w in wlist:
                    for c in w.conditions:
                        for req_sk, _ in c.required_states:
                            conditioned_states.add(req_sk)

            for sk, wlist in self.writers_by_state.items():
                if sk in seen or sk.kind == "self_switch":
                    continue
                if sk in conditioned_states and len(wlist) >= 1:
                    # Only include if it has a non-empty name in System.json
                    idx = int(sk.key)
                    raw_name = (
                        self.switch_names[idx]
                        if sk.kind == "switch" and idx < len(self.switch_names)
                        else self.variable_names[idx]
                        if sk.kind == "variable" and idx < len(self.variable_names)
                        else ""
                    )
                    if raw_name.strip():
                        candidate_states.append(sk)
                        seen.add(sk)

        quests: list[QuestInfo] = []
        for sk in candidate_states:
            writers = self.writers_by_state.get(sk, [])
            locs = [
                {
                    "map_id": w.map_id,
                    "map_name": w.map_name,
                    "event_id": w.event_id,
                    "event_name": w.event_name,
                    "x": w.x,
                    "y": w.y,
                    "operation": w.operation,
                    "trigger": w.trigger_hint,
                }
                for w in writers
            ]
            current_val = self._read_state_value(sk)
            actions = self._suggest_actions_for_state(sk, current_val)
            label = (
                f"Switch {self._switch_label(int(sk.key))}"
                if sk.kind == "switch"
                else f"Variable {self._var_label(int(sk.key))}"
            )
            quests.append(
                QuestInfo(
                    quest_id=f"{sk.kind}:{sk.key}",
                    title=label,
                    tracked_states=[sk],
                    current_summary=f"Current value: {current_val!r}",
                    next_actions=actions,
                    related_locations=locs,
                )
            )
        return quests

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
                if op == "==" and not (cur == rhs_val):
                    return False
                if op == ">=" and not (cur >= rhs_val):
                    return False
                if op == "<=" and not (cur <= rhs_val):
                    return False
                if op == ">" and not (cur > rhs_val):
                    return False
                if op == "<" and not (cur < rhs_val):
                    return False
                if op == "!=" and not (cur != rhs_val):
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

    def _suggest_actions_for_state(self, sk: StateKey, current_val: Any) -> list[str]:
        writers = self.writers_by_state.get(sk, [])
        if not writers:
            return [f"No direct event writer found for {sk.label()} (may be script-driven)."]
        hints: list[str] = []
        for w in writers[:3]:
            loc = (
                f"Map {w.map_id} ({w.map_name}) at ({w.x}, {w.y}) — Event '{w.event_name}' [ID {w.event_id}]"
                if w.source_type == "map_event"
                else f"Common Event '{w.event_name}' [ID {w.event_id}]"
            )
            hints.append(f"{w.trigger_hint} at {loc} -> {w.operation}")
        return hints

    def trace_state_recursive(
        self,
        target: StateKey,
        depth: int = 0,
        max_depth: int = 8,
        visited: set[StateKey] | None = None,
    ) -> dict[str, Any]:
        """Recursively trace where `target` is modified and what conditions gate it."""
        if visited is None:
            visited = set()

        cur_val = self._read_state_value(target)
        node: dict[str, Any] = {
            "state": target.label(),
            "current_value": cur_val,
            "depth": depth,
            "writers": [],
            "cycle": target in visited,
        }
        if target in visited or depth >= max_depth:
            return node

        next_visited = visited | {target}
        for w in self.writers_by_state.get(target, []):
            cond_nodes: list[dict[str, Any]] = []
            for c in w.conditions:
                met = self._is_condition_met(c)
                sub_traces = [
                    self.trace_state_recursive(req_sk, depth + 1, max_depth, next_visited)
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
        return node

    def inspect_target(self, target_spec: str) -> dict[str, Any]:
        """
        Inspect a specific target:
          - `common:<id>` (e.g., `common:12`)
          - `map:<mapId>:<x>:<y>:<index>` (e.g., `map:3:14:8:0`)
        Returns requirements, conditions, and actionable steps to fulfill them.
        """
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

            # Collect all branches & writers on this page
            all_conds: list[Condition] = list(pconds)
            page_writers: list[StateWriter] = []
            for wlist in self.writers_by_state.values():
                for w in wlist:
                    if w.source_type == "map_event" and w.map_id == mid and w.event_id == eid and w.page_index == idx:
                        page_writers.append(w)
                        all_conds.extend(w.conditions)

            steps: list[str] = [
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

    def _lookup_global_flag(self, key: str) -> Any:
        """Search global_data and config_data for a matching flag/key if not in slot state."""
        if not self.save:
            return None
        for blob in (self.save.global_data, self.save.config_data):
            if not isinstance(blob, dict):
                continue
            if key in blob:
                return blob[key]
            # Common containers for seen events / persistent flags
            for container_name in ("seenEvents", "seen_events", "persistent", "flags", "data"):
                sub = blob.get(container_name)
                if isinstance(sub, dict) and key in sub:
                    return sub[key]
        return None
