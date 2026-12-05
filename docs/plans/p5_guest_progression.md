# P5 guest progression — stage plan (details: docs/MULTIPLAYER_MAP.md "P5")
Each stage: one session, stand gate, then commit + push + version bump.
1. [opus] RE: where the loadout commits the crew selection (writer of [state+0xa0]+0x5a0 vector, not found yet), which
   UIs (loadout equip, shop, job/perk, ship upgrade) mutate campaign state and through which functions (hook probe like
   15_probe.c: log fn + args + owner). Output: table in MULTIPLAYER_MAP.md. Use swh2-re agent for xref lookups.
2. [sonnet] Ownership: side file per campaign (persona -> host|guest), guest picks own crew in loadout, battle split uses
   it instead of alternation (F7 stays for 1-unit missions). Gate: stand --map-missions 2, units split per ownership, 0 DIFF.
3. [sonnet] Guest UI whitelist + `gop` ops (equip, shop) executed by host, logged op applied on both. Gate: digests equal.
4. [sonnet] Job/perks/upgrades + conflicting purchase resolution; host UI limited for guest crew.
Tags for /controller: stage 2 = code `[auto]` (hooks, side file, split logic, build, tests) then gate `[human]` (stand
--map-missions 2). Stage 3 = code `[auto]`, gate `[human]`. Stage 4 = code `[auto]`; purchase probe needs a save with
unspent upgrades `[human]`. Stage 1 done.
Open before stage 3: item inventory digest (not in digest v1).
