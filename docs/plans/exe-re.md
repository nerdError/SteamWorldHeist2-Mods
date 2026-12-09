# Plan: exe knowledge base (Ghidra) — stop poking the exe blind

Workflow/tools: `docs/exe/README.md`. Each stage = one session.

1. [opus] Infra — DONE 2026-12-09 (87055 functions decompiled, 1671 RTTI classes, 894 symbols, 177 fields; analysis 6.5 min, export ~15 min). Was: Ghidra project analyzed, `tools/re/gh.py` works (decomp/xrefs/name/apply/export),
   `docs/exe/symbols.tsv` + `fields.tsv` seeded from all known addresses (Coop dll, mods, docs, Lua bindings),
   applied, export generated, `swh2-re` agent switched to gh.py + export.
2. [sonnet] DONE 2026-12-09 (frida 17.31.1, `tools/re/trace.py`, verified: --spawn + hook LuaSandboxWhitelist hit). Dynamic tracing — Frida (`pip install frida`) `tools/re/trace.py <rva>...`: attach to running game,
   log args/return/callstack per hit with a hard timeout; Claude runs it like stands. Moved up by retro 2026-W50:
   Coop churn (87 versions) comes from not seeing runtime state; tracing gives evidence without a human test.
Goal (user 2026-12-09): understand the game so we rarely guess. Full manual understanding of 87k functions is not feasible
(most is engine: render/physics/audio/STL); target = full coverage of the gameplay-relevant layer, measured. Order below.

3. [sonnet] PART DONE 2026-12-09: `tools/re/classify.py [--area] [--unknown]` buckets all 1670 RTTI classes -> `docs/exe/classes.tsv`
   (engine 1301 / gameplay ~369 / unknown 0) + coverage table (named vs total vtable methods; only 3753 of 87702 functions are
   vtable methods). `--reach` = functions reachable from gameplay classes + Lua_* bindings (not through engine classes): 8611 of 87702, only ~600 named = progress bar.
   REMAINING: auto-name Class::vslotN + string leaf functions (`s_<text>`), per-function bucket for non-vtable
   functions (via callers from gameplay classes / Lua_* bindings), then coverage over all functions.
   Original text: Auto-naming + coverage metric — script over export: name library/CRT/STL/engine
   noise (RTTI class methods -> `Class::vslotN`, string-referencing leaf functions -> `s_<text>`), mark each function
   `engine|gameplay|unknown` in `docs/exe/classes.tsv`; `gh.py coverage` prints % named by class/area. Output = the
   shrinking "unknown gameplay" list is the progress bar. Done when RTTI classes (1671) are all bucketed.
4. [opus] Architecture map, thin: main loop, scene/state machine, Lua <-> C++ bridge (script queue, sequences),
   save/load, UI widget tree, network-relevant state. Output `docs/exe/ARCHITECTURE.md` (subsystem -> key classes/functions
   by name) + names in symbols.tsv. Seed from classes.tsv `gameplay` + Lua bindings (~600 `Lua_*` entry points = the
   game's own API surface, best anchor).
5. [opus + parallel swh2-re] Subsystems, demand-driven first (open `docs/COOP_STATUS.md` rows: world map/bar presence, UI
   refresh, dialogues, setup pages), then the rest of `gameplay` by Lua-binding groups (Tactics, World map, Bar/Roaming,
   Inventory/Crew, Dialog, Save). One subagent per subsystem; prose into `docs/exe/SUBSYSTEMS/<name>.md` (not one big
   file); every finding -> symbols/fields.
6. [opus] Types — Ghidra structures from `fields.tsv` (Unit, Mission, World, Scene...), apply to `this` params
   (`gh.py types`), re-export: pseudo-C shows `unit->hp` instead of `*(int*)(p+0x7e8)`.
7. [sonnet] GOG — import GOG exe into the same project, Version Tracking or `build_map.py` cross-check.
8. [any, ongoing] Frida for every "what happens when I do X" question before reading code (stage 2 tool).

Rule from now on (all sessions): every RE finding -> `gh.py name` (or row in fields.tsv) before moving on. Coop/mod work
pulls RE tasks first (stage 5 demand-driven); stages 3-4 are scheduled when no Coop fix is blocked on evidence.
