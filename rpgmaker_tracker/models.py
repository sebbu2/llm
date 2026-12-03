from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any


@dataclass(frozen=True)
class StateKey:
    """Identifies a switch, variable, or self-switch."""

    kind: str  # "switch" | "variable" | "self_switch"
    key: str   # e.g., "12" or "3:7:A" (mapId:eventId:letter)

    def label(self) -> str:
        if self.kind == "self_switch":
            map_id, ev_id, ch = self.key.split(":")
            return f"SelfSwitch[{ch}] @ Map {map_id}, Event {ev_id}"
        return f"{self.kind.capitalize()}[{self.key}]"


@dataclass
class Condition:
    """Represents a gating condition in an event page or conditional branch."""

    description: str
    required_states: list[tuple[StateKey, Any]] = field(default_factory=list)
    required_items: list[int] = field(default_factory=list)
    required_skills: list[tuple[int | None, int]] = field(default_factory=list)  # (actorId|None, skillId)


@dataclass
class StateWriter:
    """A command that modifies a switch, variable, or self-switch."""

    target: StateKey
    operation: str  # e.g., "ON", "OFF", "SET 1", "ADD 1"
    value: Any
    source_type: str  # "map_event" | "common_event"
    map_id: int | None
    map_name: str
    event_id: int | None
    event_name: str
    x: int | None
    y: int | None
    page_index: int | None
    command_index: int
    conditions: list[Condition] = field(default_factory=list)
    trigger_hint: str = ""  # e.g., "Action Button", "Auto Run", "Parallel", "Item/Skill"


@dataclass
class QuestInfo:
    """Detected quest with its tracking state and related locations."""

    quest_id: str
    title: str
    tracked_states: list[StateKey]
    current_summary: str
    next_actions: list[str]
    related_locations: list[dict[str, Any]]


@dataclass
class EquippedItem:
    """Resolved equipment entry for an actor slot."""

    actor_id: int
    slot_index: int
    kind: str  # "weapon" | "armor" | "item" | "unknown"
    item_id: int
    name: str = ""


@dataclass
class SaveState:
    """Snapshot of relevant state from the most recent save file + global/config files."""

    save_path: str
    timestamp: str
    map_id: int
    player_x: int
    player_y: int
    switches: dict[int, bool]
    variables: dict[int, Any]
    self_switches: dict[str, bool]  # "mapId:eventId:A" -> bool
    party_items: dict[int, int]       # itemId -> count
    actor_skills: dict[int, set[int]] # actorId -> set of skillIds
    global_data: dict[str, Any] = field(default_factory=dict)
    config_data: dict[str, Any] = field(default_factory=dict)
    party_weapons: dict[int, int] = field(default_factory=dict)
    party_armors: dict[int, int] = field(default_factory=dict)
    equipped_count: int = 0
    equipped_items: list[EquippedItem] = field(default_factory=list)
    active_party_ids: list[int] = field(default_factory=list)
    quest_save_data: dict[str, Any] = field(default_factory=dict)
