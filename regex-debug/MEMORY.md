# MEMORY.md — Project Context & Decisions

## Architectural Decisions
- **UI Stack:** Chosen **Dear ImGui (`docking`) + SDL2 (`SDL_Renderer`) + CMake** for a lightweight, offline desktop binary with immediate-mode step inspection and custom span overlays.
- **Unified Instrumented NFA Tracer:** Built `InstrumentedNfaTracer` around explicit `NfaInstr` nodes carrying source pattern offsets (`patOffset`, `patLength`) so stepping forward, stepping backward, scrubbing steps, and jumping to backtracks work uniformly across flavors.
- **Dual Evaluation Modes in NFA Tracer:**
  - Backtracking NFA (`runBacktracking`) for PCRE2, PCRE (Legacy), JavaScript, Python, Java, .NET, and Rust-style backtracking traces.
  - Longest-leftmost frontier tracer (`runLongestLeftmost`) for POSIX ERE (`grep -E`), POSIX BRE (`grep`), and PHP `ereg` semantics.
- **PHP `ereg` Semantics:** Configured with `posixEreLongestLeftmost = true` and `nullTerminatesSubject = true` to model legacy POSIX ERE matching and C-string `\0` truncation.
- **Policy Guard (`RegexPolicyGuard`):** Evaluates patterns prior to tracing with `Allow`, `Warn`, and `Disable` actions for lookahead, lookbehind, recursion, backreferences, and nested quantifiers, plus a step cap (`maxTraceSteps`) to prevent runaway backtracking.
- **Colorization Option:** Added `HighlightPalette::colorizeEnabled` and a UI checkbox (`Colorize Regex & Output`) to toggle pattern token, match span, backtrack, and capture group highlights.

## Known Limitations & Future Extensions
- `InstrumentedNfaTracer` currently covers core atoms, character classes (`\d`, `\w`, `\s`, negated/range classes), anchors (`^`, `$`), capturing/non-capturing/named groups, lookarounds, and `*`/`+`/`?` (greedy and lazy/`U`-inverted) quantifiers; counted `{m,n}` quantifiers, `\b`/`\B` word boundaries, and full backreference resolution are natural next additions.
- Optional native `libpcre2-8` linkage is wired in `CMakeLists.txt` via `HAS_LIBPCRE2` for cross-checking NFA traces against native PCRE2 execution.
