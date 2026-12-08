# Coop stabilization plan (replaces "fix per human test" loop; P5 stage 4 paused until S3)

## Why (facts, 2026-12-05..06)
- 2.20.0 -> 2.20.18 in 2 days: 18 versions, 16 never verified by a human; each human test brought 3-6 new symptoms.
- Stand covers map follow, map missions, gop equip/buy/sell. Human bugs come from paths the stand never drives: join from
  a sub/bar save, bars/shops interiors, crew/cog menus (UI refresh, real input), host quit/pause, dialogue skips.
- ~40% of reports had no log evidence ("nothing logged") -> fix guessed or one more test round.
- Progression drift (crew action lists) surfaced only later as battle desync (turn-end faction mismatch).
- Each subsystem (loot, turrets, shop, cogs, hats, bar doors) = own RE + hook: unbounded tail without a scope line.

## User decisions (2026-12-06)
- Scope outside missions: **guest stays with the host**. Guest alone may only use crew/loadout/cog menus (+ shop UI while
  the host is in that shop). Guest never enters bars/shops/interiors on its own: it follows the host in or waits on the
  map. Drop work on "guest alone in a scene". This narrows the 2026-11-30 decision in MULTIPLAYER_MAP.md.
- Human tests in batches with the S4 checklist; between them only the stand suite.
- 2026-12-06 later: user prefers testing by hand over building complex stands. Priority = fast, productive log analysis
  and fixes from it. S1 frozen at 7 scenarios (run before a version only); new stand scenarios only when a bug is cheap to
  repro there. Default loop: human test (docs/COOP_TESTPLAN.md) -> `python tools/coop_triage.py` -> fix batch -> version.

## Rules from now
1. A human bug is fixed only with evidence: log lines, a mark (S0) or a stand repro. Otherwise status `needs-evidence`.
2. Every fix: stand repro only if cheap -> fix -> regression suite (S1) green -> then version.
3. Batch: one version per batch of fixes, one human test per batch with the fixed checklist (S4). No version per micro-fix.
4. Raw logs never in the main context: `tools/coop_triage.py` output or `swh2-coop-logs` agent only.
5. Bug backlog lives in one table (below); each item: status evidence / repro / fixed / verified-human.
6. Every log dig is saved to `docs/history/coop_logs/<date>_<host start hhmm>.md` (session, versions, log paths,
   timeline with exact lines, facts verified/guess, questions answered). Before a new dig of the same session read that
   file first and send the agent only the questions it doesn't answer; append new findings there.

## Stages
- **S0 [sonnet] Evidence. DONE 2026-12-06 (F9 = netplay/26_marks.c, `# MARK n` / `# hb:` lines go to history log; tools/coop_triage.py; `nettest_keys.ps1 -Do mark`; stand-verified on host, guest same code, build not versioned).** (a) Mark key (F9, both games): writes `# MARK n` + state snapshot (place, scene, follow/mute,
  map menu open, frame dt, last op n, replay offset, digest) into both logs; user reports "mark 3 = guest can't walk".
  (b) 5 s heartbeat line with the same snapshot (catches silent freezes). (c) `tools/coop_triage.py host.log guest.log`
  -> merged timeline by clock offset, marks with +-10 s context, counts of ERROR/DIFF/refused/faulted. Gate: stand run
  with a scripted mark shows it in both logs; triage script on 2026-12-06 logs gives the known timeline.
- **S1 [sonnet] Regression suite. PARTIAL 2026-12-06: `tools/coop_regress.sh` (~12 min, 7 scenarios PASS: battle_win, map_follow_quit, map_dive, late_join, guest_rejoin, guest_drop, menu_join; late_join/guest_rejoin compare 0 checkpoints = weak). Missing scenarios need start files/options: map mission x2, join from map/sub save, bar/mission join, bar/shop buys, gop (needs persona/item ids of a start save), map loot, opening dialogue skip, host quit while guest in menu, host leaves battle unwon.** `tools/coop_regress.sh`: named stand scenarios, each checked by log greps, prints a
  PASS/FAIL table (run by `runner`). Scenarios: map follow+dive; map mission x2; join from map save; join from sub save
  (host on map); join while host in bar; join while host in mission; host bar/shop buys reach guest; guest gop
  equipu/equipw/cog/buy/sell; map loot; opening dialogue skip; host quits while guest in menu; host leaves battle unwon.
  New nettest options only where a scenario needs one. Gate: suite runs unattended; current failures listed as backlog.
- **S2 [opus] Battle-entry invariant. DONE 2026-12-06 (Coop 2.20.19, `netplay/27_battle_entry.c`), differently from the
  plan below: compared in the battle, not on the map — covers every entry path (map mission, next mission, menu join).
  First crew-turn frame: host logs `crewsig <script> <persona>:<n>:<hash>...` + `# crew actions` lists; guest compares
  its own; DIFF -> `Rejoin` (host's save of this battle) before any command. joinedMid guests skip (host's own save).
  Stand: equal on battle_win; probe `crewsig bad` (guest `swh2_probe.txt`) -> DIFF, rejoin 14 s, victory, 3 checkpoints
  identical. Map digest already has eq/cog hashes (P4/P5).** Original plan: Digest gains per-persona ability list + job + cogs. At each mapmission both
  compare a full crew/progression digest; mismatch -> guest takes a fresh host save BEFORE the battle (wantsave path),
  not a replay that breaks later. Gate: stand with probe-induced drift (guest cog changed locally) -> resync before
  battle, 0 DIFF in battle.
- **S3 [opus/sonnet per item] Backlog burn-down** in batches by area (join/scene, map follow, shop/bar, crew UI), each
  batch: evidence -> stand repro -> fix -> suite -> version. Then one human test (S4).
- **S4 Human test protocol. DONE 2026-12-06: `docs/COOP_TESTPLAN.md` (13 steps, F9 marks). Guest log streams to the host
  (swh2_net_guest.log), so `python tools/coop_triage.py` with no args = last host session + guest in host clock.**
- After S4 passes twice in a row: resume P5 stage 4 (docs/plans/p5_guest_progression.md).

## Backlog (open, 2026-12-06; status)
| Item | Status |
|---|---|
| Guest joins with frozen poses / can't walk (2.20.18 LockstepWorld) | fixed?, verify |
| Guest sub ~2 s behind / jerk, 0.8 s stalls | 2.20.25 adaptive delay + stale 1.2 s (late lines 0.7-1 s seen), verify |
| Host crew change not redrawn in guest UI until reopen | RE done (MULTIPLAYER_MAP "Crew UI refresh"), needs probe run |
| Map menu arrows dead (2.20.18 MapUiWatch) | fixed?, verify |
| Guest enters bars/shops alone -> block; follow host into bar/shop (2.20.10 'kick' on host leaving interior) | S3 [opus] design; RE entry/exit signals in MULTIPLAYER_LOG 2.20.25 |
| Hat change not synced | 2.20.25 gop `hat` (UI callers G), verify |
| Day-change / missed map actors on guest | 2.20.25 mapsync on guest map entry, verify |
| Map partner status (user wish) | 2.20.25 label bottom-left, verify |
| Turrets/crates on guest map | needs-evidence |
| Dash / word master abilities not replayed | needs-evidence |
| `conversation sync faulted` on bar mission entry | fixed 2.20.19 (stale skipUi on scene change; 21:14 log = older build), verify |
| gop buy sent 3x (applied 1x or 3x?) | checked: applied once (2.20.24 log) |
| Floating "partner did X" text | 2.20.27 map label notice 6 s, verify |
| Guest 'cutscene mode' on the map after a won battle (12-08 MARK 2) | symptom: black bars + HUD off on the map after the mission (user, V); logs clean; guess: post-mission dialogue state left hanging; digest docs/history/coop_logs/2026-12-08_0157.md |
