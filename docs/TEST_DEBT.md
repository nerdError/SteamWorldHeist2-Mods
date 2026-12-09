# Test debt — built but never verified in game

Remove a row when the user confirms it in game (note result in the mod's memory note / docs). Before handing a row to
the user, turn it into in-game steps (checklist rule). Batch several rows into one play session.

| Feature | Built | What to check in game |
|---|---|---|
| CheatMenu 1.4 world map cheats (exe tick 0x6d33de) | 12-09 | give item / ship ability / start mission on the map; map doesn't hang |
| In-game mod UI (loader 1.3, Turbo 1.3) | 11-27 | mod list in main menu; Turbo slider in Options -> Game works |
| GOG support (address map, instance dirs) | 11-27 | GOG copy: install mods, start, Turbo + Coop dll load |
| MoreSlots + save banks + Play button | 11-22 | extra slots save/load; switching banks keeps saves |
| Challenges 1.1 (mutators, permadeath, one life) | 11-22 | 1 HP / explosive shots active; dead crew stays dead |
| Randomizer 1.4 mission chaos (Lua mutators/events/golden/edicts) | 11-22 | events fire in a mission, no Lua errors |
| Randomizer 1.1 modules (missions, key items, shops, hats, stats, perks, text, NPCs) | 11-21 | a seed is beatable to the first key item; shops/hats changed |
| Randomizer presets Balanced/Chaos | 11-21 | Chaos seed stays beatable through the first region |
| QuickStart auto-load last save | — | not built yet (user wants, default on) |
