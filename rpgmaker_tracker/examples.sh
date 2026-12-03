# 1. Check latest save position and detected quest switches/variables
python3 -m rpgmaker_tracker.cli status

# 2. List quests with map coordinates, NPC/event triggers, and write locations
python3 -m rpgmaker_tracker.cli quests

# 3. Recursively trace a switch, variable, or self-switch (mapId:eventId:letter)
python3 -m rpgmaker_tracker.cli trace switch 24
python3 -m rpgmaker_tracker.cli trace variable 10
python3 -m rpgmaker_tracker.cli trace self_switch 3:7:A

# 4. Inspect a common event or a map event at (x, y) on page <index>
python3 -m rpgmaker_tracker.cli inspect common:15
python3 -m rpgmaker_tracker.cli inspect map:3:14:8:0
