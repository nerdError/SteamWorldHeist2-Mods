# Coop recurring problems — status board (update EVERY session that touches Coop; show user the table at session start)
Rule (user, 2026-12-09): a problem seen in >=2 tests gets a row here: what we think the cause is, what was done (version), why stalled, next concrete step, and whether a retest is NEEDED (only when new logs/fix exist). Never ask for a retest of a row with "retest: no". When user describes a problem, restate it in one sentence and ask if understood right.
Cols: seen in tests | cause (checked/guess) | done | stall reason | next | retest?

| # | Problem | Seen | Cause | Done | Why stalled | Next | Retest |
|---|---|---|---|---|---|---|---|
| 1 | F9 mark: no sound | 12-08, 12-09 | guess: cue hook (0x750b70) installs only after a widget played a cue; heard once on 12-09 | 2.29.0 hook+beep fallback | fixed blind, no log checked | read '# cue hook in' in log; make hook independent of first cue | no |
| 1b | F9 marks hard to tie to a moment | 12-09 | user can't tell which mark is which | nothing | new request | F9 -> note (input box or captions file) | after build |
| 2 | Rejoin lands in sub, not on map | 12-08 x2, 12-09 | exit signal ignored while scene loading (checked G:379-410) | 2.28.0 exit re-sent 4x/3 s | still fails (12-09 #3); logs of that run not yet read | read guest log of 12-09 rejoin | no, need log first |
| 3 | Guest black bars after mission | 12-08, 12-09 | letterbox sequence stuck | 2.20.33 | improved (bars gone after 5 s) | maybe shorten; low prio | no |
| 4 | Partner label only on world map, not bar/sub | 12-08, 12-09 | label drawn by map code | ghost 2.21 covers bars partly | ghost itself flaky (row 6) | after row 6 | no |
| 5 | Hat/UI refresh after sync | 12-08 | RE needed | 2.26.2 logs only | waiting for '# ui:' lines | read '# ui:' lines in 12-08 logs (gone from disk?) | maybe |
| 6 | Ghost in bar: late (3 s), nick flashes, no anim, jerky | 12-08 (absent), 12-09 | guess: position-only sync, no anim state | 2.21, 2.28 | none | add anim/dir sync + keep nick | after build |
| 7 | Bar dialogues not shared; story vs small | 12-08, 12-09 | 2.28 follows host presses | 2.28.0 | user Q open | find story flag (RE/data) | no |
| 8 | Loot taken while guest in sub/elsewhere stays on guest map | 12-08, 12-09 | no replay on return | 2.29.1 retry lookup 4 s only | partial design | replay host loot list on guest map entry | no |
| 9 | Mission desync / guest kicked / softlock after loot anim | 12-09 (H3,H4,H11,G11,G12) | unknown; no logs read | nothing | new, logs not read | read logs of those marks | no |
| 10 | Setup window: guest brief doesn't advance to crew page | 12-08, 12-09 | page change not mirrored (crew picks are) | 2.27.0 crew mirror | page not mirrored | mirror page change | after build |
