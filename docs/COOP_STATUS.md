# Coop recurring problems — status board (update EVERY session that touches Coop; show user the table at session start)
Rule (user, 2026-12-09): a problem seen in >=2 tests gets a row here: what we think the cause is, what was done (version), why stalled, next concrete step, and whether a retest is NEEDED (only when new logs/fix exist). Never ask for a retest of a row with "retest: no". When user describes a problem, restate it in one sentence and ask if understood right.
Cols: seen in tests | cause (checked/guess) | done | stall reason | next | retest?

| # | Problem | Seen | Cause | Done | Why stalled | Next | Retest |
|---|---|---|---|---|---|---|---|
| 1 | F9 mark: no sound | 12-08, 12-09 | game cue silent/stale widget; MessageBeep depends on Windows scheme | 2.29.2: Beep() on own thread always + log "# mark N: game cue played/not available" | - | user hears beep? | with 1b |
| 1b | F9 marks hard to tie to a moment | 12-09 | - | 2.29.2: each mark appends "MARK n  time  host/guest  place  =" to swh2_marks.txt (user writes caption after "=") | - | - | with 1 |
| 2 | Guest stays in bar / lands in sub after host left to map | 12-08 x2, 12-09 | 12-09 retest on 2.29.3: guest left bar with host at once; exit signal needed a retry once ("sent again (try 2)", 2.28.0 retry works). Earlier 7-9 min stays unexplained (maybe host path bar->map while guest scene was a different kind) | 2.28.0 retry, 2.29.3 diagnostics | works now; not reproduced | keep logs; reopen if it recurs (read "# host place" / "# interior" lines) | no |
| 3 | Guest black bars after mission | 12-08, 12-09 | letterbox sequence stuck | 2.20.33 | improved (bars gone after 5 s) | maybe shorten; low prio | no |
| 4 | Partner label only on world map, not bar/sub | 12-08, 12-09 | label drawn by map code | ghost 2.21 covers bars partly | ghost itself flaky (row 6) | after row 6 | no |
| 5 | Hat/UI refresh after sync | 12-08 | RE needed | 2.26.2 logs only | waiting for '# ui:' lines | read '# ui:' lines in 12-08 logs (gone from disk?) | maybe |
| 6 | Ghost in bar: late (3 s), nick flashes, no anim, jerky | 12-08 (absent), 12-09 | guess: position-only sync, no anim state | 2.21, 2.28 | none | add anim/dir sync + keep nick | after build |
| 7 | Bar dialogues not shared; story vs small | 12-08, 12-09 | 2.28 follows host presses | 2.28.0 | user Q open | find story flag (RE/data) | no |
| 8 | Loot taken while guest in sub/elsewhere stays on guest map | 12-08, 12-09 | no replay on return | 2.29.1 retry lookup 4 s only | partial design | replay host loot list on guest map entry | no |
| 9 | Mission desync / guest kicked / softlock | 12-09 | checked: guest turn counter lags host 1-2 turns -> host log "guest's action points for turn 22 ignored (this is turn 24)" (00:17-00:19); then DIFF "1 actors gone" -> rejoin; after rejoin guest script stuck 13/13, world lag 93 steps = has AP but cannot act. Host ERROR 00:17:32 sight line faulted c0000005. Guest log has marks 1-10 only (no 11/12) | nothing | first digs 12-09 | find why guest turn counter lags (gend/turn handling in netplay/) | no |
| 10 | Setup window: guest brief doesn't advance to crew page | 12-08, 12-09 | page change not mirrored (crew picks are) | 2.27.0 crew mirror | page not mirrored | mirror page change | after build |
