---
description: "Controller: run up to N plan stages via subagents, verify, commit, stop only when a human action is needed. Usage: /controller 10"
---
You are the CONTROLLER session. Iteration budget: $ARGUMENTS (default 10). One iteration = one stage/step of the plan.

Start: read memory `current-work`, the plan it points to (now `docs/plans/p5_guest_progression.md`), the relevant INDEX.md.
Keep this context small: never read code you delegate; only subagent reports and `git diff --stat`.

Loop per iteration:
1. Pick the next unfinished step. Stage tags in the plan: `[sonnet]`/`[opus]` = model; `[auto]` = checkable by code (build,
   dry-run, determinism, roundtrip, sim_sandbox, native tests); `[human]` = needs the user in game (stand with UI input,
   play-test, visual check). If the step is mixed: do the `[auto]` part, then stop for the `[human]` gate.
2. Delegate with a self-contained brief (goal, files/lines, constraints from project CLAUDE.md, what to skip, ask for compact
   report: facts + file:line, verified vs guess). Agents: `worker` (sonnet) implement; `thinker` (opus) bounded hard problem
   or after 2 failed attempts; `swh2-re`/`scout` lookups; independent parts in parallel.
3. Verify yourself via `swh2-verify` (build via PowerShell `& .\build.cmd`, dry-run, determinism, roundtrip, tests) and
   `reviewer` on the diff for risky changes. Failure -> one fix round via worker/thinker; second failure -> STOP and report.
4. Pass -> bump version, deploy to game folder (auto-deploy memory rule), update docs + `current-work`, commit + push to main
   (commit-push memory rule; commit message ends with the Co-Authored-By line from the session attribution reminder).
5. Next iteration.

STOP (and say exactly what the user must do, in Russian, a few lines) when:
- next step is `[human]` (state the exact stand command / what to click / what log to look at, and what result means pass);
- a verification fails twice, or a design decision is the user's (material public/data/hard-to-reverse choice);
- iteration budget is spent, or the plan is finished;
- context nears ~150k: update `current-work`, commit, tell the user to `/clear` and rerun `/controller N`, naming the model.
Never test against the real game install (project rules). Never touch mod.json with PowerShell Get/Set-Content.
Final message: iterations done, what changed (commit hashes), what the user must do next. No recap of steps.

Unattended-run rules: every subagent brief says "hard timeouts on every command, no leftover background processes". A subagent running >15 min or
reporting 'waiting on background work' = hung: check `git status`, kill stray processes (PowerShell Get-Process), use the diff already in the tree, don't wait.
If the next step is a `[human]` gate but a following `[auto]` stage doesn't need its result, continue with that stage instead of stopping idle (stop at the end with all pending gates listed).
