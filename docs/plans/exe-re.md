# Plan: exe knowledge base (Ghidra) — stop poking the exe blind

Workflow/tools: `docs/exe/README.md`. Each stage = one session.

1. [opus] Infra — DONE 2026-12-09 (87055 functions decompiled, 1671 RTTI classes, 894 symbols, 177 fields; analysis 6.5 min, export ~15 min). Was: Ghidra project analyzed, `tools/re/gh.py` works (decomp/xrefs/name/apply/export),
   `docs/exe/symbols.tsv` + `fields.tsv` seeded from all known addresses (Coop dll, mods, docs, Lua bindings),
   applied, export generated, `swh2-re` agent switched to gh.py + export.
2. [opus] Architecture map — from RTTI classes (`vtables.tsv`), strings and the Lua binding layer: engine main loop,
   scene/state machine, entity/component storage, systems list, Lua <-> C++ bridge, save/load, resources/paks.
   Output: `docs/exe/ARCHITECTURE.md` (subsystem -> key classes/functions by name) + names in symbols.tsv.
   Fan out: one `swh2-re` subagent per subsystem, each returns names+notes rows.
3. [opus] Gameplay subsystems used by mods: battle (turns, actions, damage, AI), units/crew/stats, items/equipment,
   world map/submarine, missions/rewards, UI screens. Same output format; prose into EXE_NOTES.md sections.
4. [opus] Types — Ghidra structures from `fields.tsv` (Unit, Mission, World, Scene...), apply to `this` params
   (`gh.py types` subcommand), re-export: pseudo-C shows `unit->hp` instead of `*(int*)(p+0x7e8)`.
5. [sonnet] Dynamic tracing — Frida (`pip install frida`) `tools/re/trace.py <rva>...`: attach to running game,
   log args/return/callstack per hit with a hard timeout; Claude runs it like stands.
6. [sonnet] GOG — import GOG exe into the same project, Ghidra Version Tracking or `build_map.py` cross-check.

Rule from now on (all sessions): every RE finding -> `gh.py name` (or row in fields.tsv) before moving on.
