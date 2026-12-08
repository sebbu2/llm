# AGENTS.md — RegexCoachImGui

## Project Overview
`RegexCoachImGui` is an offline, native C++20 desktop regex step debugger inspired by *The Regex Coach* and multi-flavor inspection tools like regex101. It uses **Dear ImGui** (docking branch) with **SDL2** (`SDL_Renderer` backend) and **CMake**, combining a static feature-policy analyzer with an instrumented NFA step tracer across PCRE2, PCRE (Legacy), JavaScript (ECMAScript), Python, Go (RE2), Java, .NET, Rust, POSIX ERE, POSIX BRE, and PHP `ereg`.

## Repository Layout
- `CMakeLists.txt` — C++20 build definition fetching Dear ImGui (`docking`) and linking `SDL2::SDL2` (plus optional `libpcre2-8` when `HAS_LIBPCRE2=1` is enabled).
- `src/main.cpp` — SDL2 + ImGui application loop, UI controls, step scrubber, match/policy tables, and span overlay renderer.
- `src/RegexEngineCatalog.hpp` — Engine/flavor definitions (`RegexFlavor`, `FlavorSpec`) and per-flavor modifier bitmasks (`ModifierBit`).
- `src/RegexPolicyGuard.hpp` — Static pattern scanner enforcing `Allow`, `Warn`, and `Disable` policies on lookahead, lookbehind, recursion, backreferences, and nested quantifiers.
- `src/InstrumentedNfaTracer.hpp` — NFA compiler and step-by-step execution tracer (`TraceFrame`, `TraceResult`) supporting backtracking and POSIX leftmost-longest evaluation.
- `src/ColorTheme.hpp` — Configurable color palette (`HighlightPalette`) for pattern tokens, match spans, backtrack highlights, and capture groups.

## Build & Verification Rules
- **Offline & Desktop-Only:** Never introduce browser/PWA dependencies, network calls, or runtime web fetches in application code. Keep third-party dependencies buildable from local/cached sources or `FetchContent`.
- **Warning-Free C++20:** Target C++20 (`-std=c++20` / `/std:c++20`) with strict warnings enabled (`/W4 /permissive-` on MSVC; `-Wall -Wextra -Wpedantic` on GCC/Clang). Fix compiler warnings and deprecations rather than suppressing them.
- **Step Limits & Safety:** Every trace execution must honor `maxTraceSteps` / `maxMatchSteps` so ReDoS or deep backtracking never hangs the UI thread.
- **Flavor & Modifier Fidelity:** When adding or modifying regex flavors or modifiers, update both `RegexEngineCatalog.hpp` and `InstrumentedNfaTracer.hpp` (and `RegexPolicyGuard.hpp` if syntax or feature support changes).

## Working Conventions for Agents
- Keep changes modular and scoped to the relevant header or `main.cpp`.
- Preserve UTF-8 handling and explicit byte/character span bounds (`start <= end <= text.size()`) when drawing overlays or slicing matched substrings.
- Do not add unrequested external GUI frameworks (such as Qt or Electron) when extending the ImGui + SDL2 frontend.
