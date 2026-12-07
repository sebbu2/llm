# SKILLS.md — Engineering Skills & Workflows for RegexCoachImGui

This file documents reusable agent workflows and domain skills for maintaining and extending `RegexCoachImGui`.

## 1. Adding a Regex Flavor or Modifier
- **Inputs:** Target flavor name, syntax quirks (e.g., BRE escaping, verbose whitespace, null-byte handling), supported modifiers (`g`, `i`, `m`, `s`, `x`, `u`, `U`, `y`, `d`, `a`, `J`, `A`, `D`), and feature flags (lookahead, lookbehind, recursion, backreferences).
- **Steps:**
  1. Add a `RegexFlavor` enum value and `FlavorSpec` entry in `src/RegexEngineCatalog.hpp` with its `ModifierDef` list.
  2. Update `RegexPolicyGuard::evaluate` in `src/RegexPolicyGuard.hpp` to reflect whether the flavor supports or restricts each feature.
  3. Update `normalizeModifiersAndSyntax` and the NFA compiler/runner in `src/InstrumentedNfaTracer.hpp` for flavor-specific modifier and matching semantics.
  4. Verify UI modifier checkboxes and tooltips render dynamically for the new flavor in `src/main.cpp`.

## 2. Extending the Instrumented NFA Tracer
- **Inputs:** New regex construct (e.g., counted `{m,n}` quantifiers, word boundaries `\b`/`\B`, named/numeric backreferences, character class escapes).
- **Steps:**
  1. Add or extend `NfaOpKind` / `NfaInstr` fields in `src/InstrumentedNfaTracer.hpp`, recording accurate `patOffset` and `patLength` spans for step highlighting.
  2. Emit `TraceFrame` entries with clear `actionDesc`, `subjStart`, `subjPos`, `isBacktrack`, and `captures` state.
  3. Ensure both `runBacktracking` and `runLongestLeftmost` respect `maxSteps` and set `res.truncated = true` when aborted.

## 3. Refinements to Regex & Output Colorization
- **Inputs:** Highlighting rules for pattern tokens, policy diagnostics, active match spans, backtrack events, or capture groups.
- **Steps:**
  1. Add or adjust colors in `HighlightPalette` (`src/ColorTheme.hpp`), keeping `colorizeEnabled` respected across all overlays.
  2. Update `renderSpanOverlay` or overlay calls in `src/main.cpp` to handle multi-line text and clamp indices safely.
  3. Test with `colorizeEnabled` toggled both `true` and `false` to ensure readability and zero visual artifacts.

## 4. CMake & Cross-Platform Native Build
- **Inputs:** Target toolchain (MSVC, MinGW/MSYS2, Clang, CMake).
- **Steps:**
  1. Configure with CMake and verify `SDL2::SDL2` and Dear ImGui (`docking`) compile cleanly.
  2. Optionally enable `HAS_LIBPCRE2=1` when linking `libpcre2-8`.
  3. Confirm zero compiler warnings under `/W4` or `-Wall -Wextra -Wpedantic`.
