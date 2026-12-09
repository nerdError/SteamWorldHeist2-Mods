# Test debt — built but never verified in game

Remove a row when the user confirms it in game (note result in the mod's memory note / docs). Before handing a row to
the user, turn it into in-game steps (checklist rule). Batch several rows into one play session.
Focus now (user 2026-12-09): Coop only; non-Coop rows wait. CheatMenu 1.4: user checks later.

| Feature | Built | What to check in game |
|---|---|---|
| CheatMenu 1.4 world map cheats (exe tick 0x6d33de) — user-verified 12-09: works (item, boost); flicker fixed in 1.4.3 | 12-09 | 1.4.4 map mission buttons: Start (ship onto icon -> does the game start it?), Teleport (ship next to icon), Spawn here |
| Challenges 1.1 (mutators, permadeath, one life) | 11-22 | 1 HP / explosive shots active; dead crew stays dead |
| Randomizer 1.4 mission chaos (Lua mutators/events/golden/edicts) | 11-22 | events fire in a mission, no Lua errors |
| Randomizer 1.1 modules (missions, key items, shops, hats, stats, perks, text, NPCs) | 11-21 | a seed is beatable to the first key item; shops/hats changed |
| Randomizer presets Balanced/Chaos | 11-21 | Chaos seed stays beatable through the first region |
| QuickStart auto-load last save | — | not built yet (user wants, default on) |
| Coop 2.30.1: map loot taken while guest in bar/sub; setup page follow waits for continuation; turn-over gate log | 12-09 | guest in bar, host picks loot, guest returns: loot gone + item in guest inventory; guest setup window goes brief->crew with host |
