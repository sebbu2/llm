# QSP File Formats Reference

## 1. Modern Compiled Game (`.qsp` — `QSPGAME`)

* **Header (Line 0):** `QSPGAME` (unshifted).
* **Line 1:** Generator / engine version string (shifted by `-5`; decoded by `+5`).
* **Line 2:** Password string (shifted by `-5`; `"No"` when unprotected).
* **Line 3:** Location count `N` as decimal text (shifted by `-5`).
* **Per Location (`N` entries):**
  1. Location name (`+5`)
  2. Base description (`+5`)
  3. On-visit code (`+5`)
  4. Action count `A` (`+5`)
  5. Per Action (`A` entries): image path (`+5`), action name (`+5`), action code (`+5`).

## 2. Legacy Compiled Game (`.gam`)

* **Line 0:** Decimal location count `N` (unshifted).
* **Lines 1–29:** Legacy header metadata lines.
* **From Line 30:** Each location has `name`, `desc`, and `code` (CP1251 with `+5` shift), followed by `20` fixed action slots (`name` and `code` pairs; no per-action image field).

## 3. Text Script Format (`.qsps` / `txt2gam`)

* **Location start:** `# <location_name>`
* **Base block (optional):** Enclosed between `! BASE` and `! END BASE` (typically `*P '...'` with `''` escaping and `ACT ... END` blocks).
* **Location end:** Line starting with `--` (optionally followed by trailing text/comments).

## 4. Savegame Format (`.sav` — `QSPSAVEDGAME`)

* **Header (Line 0):** `QSPSAVEDGAME` (unshifted).
* **Body:** Shifted by `-5` per line (decoded via `+5`), storing engine state, game CRC, current location, windows/timers, inventory objects, and variable/array state.
