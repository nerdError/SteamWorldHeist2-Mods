# Plan: exe knowledge base (Ghidra) — stop poking the exe blind

Workflow/tools: `docs/exe/README.md`. Each stage = one session.

1. [opus] Infra — DONE 2026-12-09 (87055 functions decompiled, 1671 RTTI classes, 894 symbols, 177 fields; analysis 6.5 min, export ~15 min). Was: Ghidra project analyzed, `tools/re/gh.py` works (decomp/xrefs/name/apply/export),
   `docs/exe/symbols.tsv` + `fields.tsv` seeded from all known addresses (Coop dll, mods, docs, Lua bindings),
   applied, export generated, `swh2-re` agent switched to gh.py + export.
2. [sonnet] DONE 2026-12-09 (frida 17.31.1, `tools/re/trace.py`, verified: --spawn + hook LuaSandboxWhitelist hit). Dynamic tracing — Frida (`pip install frida`) `tools/re/trace.py <rva>...`: attach to running game,
   log args/return/callstack per hit with a hard timeout; Claude runs it like stands. Moved up by retro 2026-W50:
   Coop churn (87 versions) comes from not seeing runtime state; tracing gives evidence without a human test.
3. [opus] Architecture map, thin — only the skeleton: main loop, scene/state machine, Lua <-> C++ bridge, save/load.
   Output: `docs/exe/ARCHITECTURE.md` (subsystem -> key classes/functions by name) + names in symbols.tsv.
4. [opus] Demand-driven subsystems — map a subsystem only when an open problem or a planned mod needs it, first the
   ones behind open `docs/COOP_STATUS.md` rows (world map/bar presence, UI refresh, dialogues, setup pages).
   Fan out: one `swh2-re` subagent per subsystem. Prose into EXE_NOTES.md sections. No "map everything" pass.
5. [opus] Types — Ghidra structures from `fields.tsv` (Unit, Mission, World, Scene...), apply to `this` params
   (`gh.py types` subcommand), re-export: pseudo-C shows `unit->hp` instead of `*(int*)(p+0x7e8)`.
6. [sonnet] GOG — import GOG exe into the same project, Ghidra Version Tracking or `build_map.py` cross-check.

Rule from now on (all sessions): every RE finding -> `gh.py name` (or row in fields.tsv) before moving on.
