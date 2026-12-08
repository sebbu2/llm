# RegexCoachImGui

An offline, multi-engine regular expression debugger and step-by-step NFA execution visualizer built with C++20, SDL2, Dear ImGui, and optional native `libpcre2-8` callout support.

## Key Features

* **Step-by-Step Execution \& Backtracking Trace**: Inspect individual execution frames, active program counters, subject offsets, capture groups (`$0` and numbered/named groups), and backtrack steps.



* **Full-Data Scan Mode (`Step through all data`)**: Trace across all subject offsets and attempts rather than stopping early or jumping directly to matches.



* **Native PCRE2 Callout Tracing + Custom NFA Engine**: Uses `libpcre2-8` callouts (`PCRE2\\\_AUTO\\\_CALLOUT`, `PCRE2\\\_NO\\\_START\\\_OPTIMIZE`, compile/match contexts, and callout flags) when built with `HAS\\\_LIBPCRE2`, alongside an instrumented NFA compiler/backtracker supporting lookaround, atomic groups, possessive quantifiers, backreferences, subroutines/recursion, conditional branches, branch-reset groups `(?|...)`, control verbs, Unicode/POSIX classes, and `\\\\Q...\\\\E` blocks.



* **Live Syntax \& Match Highlighting**: Colorizes the active pattern token, current step span, backtrack spans, full matches, and capture groups over the pattern and subject editors.



* **Feature Policy Guard**: Configure `Allow`, `Warn`, or `Disable` policies for lookahead, lookbehind, recursion, backreferences, and nested quantifiers, plus a configurable maximum trace step limit.



* **Responsive Layout**: Defaults to a `1280x720` resizable window with auto-wrapping modifier/control rows, minimum editor dimensions, and horizontal/vertical scrollbars on smaller viewports.



## Project Structure

* `src/main.cpp` — SDL2 + Dear ImGui application entry point, step transport controls, overlays, and tables.
* `src/InstrumentedNfaTracer.hpp` — Native PCRE2 callout tracer and custom NFA compiler/backtracking engine.
* `src/RegexEngineCatalog.hpp` — Flavor definitions and modifier flags.
* `src/RegexPolicyGuard.hpp` — Feature policy evaluation and trace step guardrails.
* `src/ColorTheme.hpp` — Highlight colors and colorization toggle state.



## Building \& Running

### Prerequisites

* C++20-capable compiler (such as MinGW/UCRT64 `g++` or MSVC) and CMake
* SDL2 and Dear ImGui (including `imgui\\\_impl\\\_sdl2` and `imgui\\\_impl\\\_sdlrenderer2`)



* Optional: `pcre2-8` (`HAS\\\_LIBPCRE2`) for native PCRE2 callout tracing



### Build Commands

```bash
cmake -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

*(Note: On MinGW/UCRT64 with SDL2, ensure `SDL2::SDL2main` is linked or `SDL\\\_MAIN\\\_HANDLED` is defined so `WinMain` is not left undefined.)*



## Usage

1. Select a regex engine flavor and toggle modifier flags (`i`, `m`, `s`, `x`, global/sticky/anchored options, etc.) from the top bar.
2. Enable **Step through all data** if you want to step through every attempt/offset across the target text rather than only match/search steps.
3. Enter your regular expression in **Regular Expression Pattern** and sample text in **Target Text \& Output Matches**.
4. Use **|< Reset**, **< Step Back**, **Step Forward >**, **Next Backtrack >>**, **>| End**, or the **Step** slider to scrub through execution frames and inspect **Matches** and **Policy Guard Findings**.



