# Decisions (choice — alternatives — why — revisit when)

- net48 for loader + mods — net8 self-contained — ships with Windows, players install nothing — never.
- Exe RE via Ghidra headless export + `gh.py` + `symbols.tsv` — raw byte tools, IDA — free, scriptable, greppable
  text for Claude — if Ghidra MCP/bridge would cut lookups further.
- Runtime insight via Frida tracing (planned, exe-re stage 2) — x64dbg, ad-hoc log probes in the Coop dll — attach
  without rebuilding, scriptable by Claude with timeouts — if Frida can't attach (anti-debug) -> x64dbg scripts.
- Coop = host-authoritative command forwarding + per-instance dirs — lockstep replay — see docs/MULTIPLAYER.md.
- Weekly retro + method rules: `~/.claude/WORKFLOW.md`; retro notes in `docs/retro/`.
