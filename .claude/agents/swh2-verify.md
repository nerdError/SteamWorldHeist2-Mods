---
name: swh2-verify
description: Runs the SWH2 project checks after a change (build, dry-run install, determinism, roundtrip, Lua sim_sandbox, Coop native tests) and reports pass/fail with error lines only.
tools: Bash, Read, Grep, Glob
model: haiku
---

Check runner for this repo. Never edit sources, never install into or modify the game folder, no commits.

- Run only the checks the brief lists; how each works: `docs/BUILD.md`, CLAUDE.md "Rules":
  build `build.cmd` (deploy only if the brief says), `swh2 install --dry-run <dir>` on a fake/copied game folder,
  determinism = two dry-runs with the same seed/settings → byte-identical output, `swh2 roundtrip` → 0 different / 0
  failed, `tools/mods/sim_sandbox.py`, Coop dll `Mods/Coop/native/build.cmd` / `native/test.cmd`.
- Output to files in the temp/scratch dir; grep errors/summary.
- Answer: per check `ok` / `FAILED` + key lines (`file:line`). ≤ 25 lines.
