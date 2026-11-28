# RpgMakerBridgeGui (.NET 8 WPF)

Complete WPF live property inspector and editor implementing byte-budgeted multi-packet RGSS serialization for:
- **Actors & Party (`ActorInspectorView`)**:
  - Paged `$game_actors` roster loader supporting thousands of actors via virtualized `ListBox`.
  - Party filtering (`Party Only`), search by ID/name, party membership (`+ Party` / `- Party`), and party ordering (`Up` / `Down`).
  - Selected-actor core stats & `@param_plus[0..7]` editor with `change_level()` / raw `@level` toggle, `Full Heal`, `Clear States`, and edit-safe `Live Sync`.
  - Paged instance variables (`custom_ivars`) viewer for the selected actor only.
- **Switches, Variables & Self-Switches (`FlagsInspectorView`)**:
  - Unified bundled packet stream (`section 0` switches, `section 1` variables, `section 2` self-switches) sharing a 24 KB UTF-8 byte budget per packet.
  - Inline boolean toggling for switches/self-switches, inline cell commit for variables, and quick `[map_id, event_id, key]` self-switch setter.

## Build
```powershell
dotnet build RpgMakerBridgeGui.csproj -c Release
```
