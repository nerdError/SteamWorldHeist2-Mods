# Gameplay mods — state and how to continue

Entry point for mod work. Exe addresses — [EXE_NOTES.md](EXE_NOTES.md), engine Lua functions — [LUA_API.md](LUA_API.md),
game data — [FILE_MAP.md](FILE_MAP.md). The game is final (studio gone), so hard-coded exe addresses are fine.
Goal: Nexus releases — **SWH2 Mod Loader** + mods. Since 2026-11-21 everything is a repo project (README.md,
docs/MAKING_MODS.md); the Python tools below are for research/prototypes only.

## State (as of 2026-11-20…22; newer per-mod state lives in memory notes / mod READMEs)
| What | Status |
|---|---|
| Lua mods via `Game.pak` (own module, mission hooks, state file, own strings) | **verified in game** (LuaProbe v4) |
| Whole battle ×3 (`exe_patch.py apply tactics_speed`) | verified; replaced by `turbo` |
| `turbo` v1 (camera ×6 by show flag) | verified: also sped up cutscenes and own shot — replaced |
| `turbo` v2: enemy turn ×3, enemy/turret/reinforcement intro ×6, cutscenes/dialogue/own turn ×1 | installed, not verified in game |
| **CheatMenu** (`Mods/CheatMenu`: Lua via `ctx.Lua`, window via `IModTool`, `swh2 cheat` via `IModCommand`; output byte-identical to old `make_cheat_menu.py`) | Lua part **works in game** (heartbeat from `east_caribbea_06`, 2026-11-20); cheats themselves — ask the user |
| "No grind" (`Mods/Challenges/NoGrind.cs`) | built, not verified in game |
| "No checkpoints" (`NoCheckpoints.cs`, exe) | built, not verified |
| "Quit = forfeit" (`QuitForfeits.cs`, Lua `OnMissionResume`) | built 2026-11-21, `sim_sandbox.py --resume` ok, not verified in game |
| Challenges 1.1: mutators (`Mutators.cs`: crew 1 HP, enemies 1 HP except bosses, explosive shots, death blast), Permadeath/One life (`Hardcore.cs`, Lua + hidden quests), shared `swh2_generic.lua` for procedural combat missions (`MissionScripts.cs`) | dry-run deterministic (with Randomizer+CheatMenu), sim_sandbox multi-mission ok; not verified in game — see "Hardcore and mutators" |
| Randomizer 1.1: map missions, key item logic (`outsets.xml` timeline), shops, enemy hats, weapon stats (balanced/chaos), job perks, lines/barks, NPC looks | dry-run ok (deterministic, in-place patching, `roundtrip` 0/0); not verified in game — esp. map markers, NPC models/animations, key item logic |
| Randomizer 1.2: crew hats/stats, weapon models, projectiles, music, mission lighting, names (CSV, all languages) | dry-run ok; `personas.xml`/`entities.crew.xml` fully rewritten (elements added); not verified — esp. off-class projectiles, per-persona `BaseStats` (merge with `CREW`), foreign weapon models |
| Randomizer 1.3: utility stats (balanced: price follows power), ability stats (balanced: power step = ±1 cog) | dry-run ok; not verified |
| Loader 1.0 (GUI + CLI + `mod.json`/`IModPlugin` API) + Randomizer/Turbo/Challenges | checked on a game copy: randomizer byte-identical to old, Turbo+NoCheckpoints exe byte-identical to `exe_patch.py`, legacy layout migration, restore |
| **NewMissionTest** (`tools/mods/make_new_mission_test.py`) | **verified in game** (mission, script, strings); moved to Angler's Reef bar — see "New content" |
| **TestCampaign** (`tools/mods/make_test_campaign.py`) — 3 missions + own quests, original story off | v3 verified in game; v4/v5 see below |
| **RebelCampaign** (`tools/mods/make_rebel_campaign.py`, `docs/CAMPAIGN_REBELS.md`) | generated, sim_sandbox + dry-run ok |
| **Coop** level 1 (2026-11-27): single game streamed by the host (Parsec), crew split among 2–4 players, owners shown, other devices blocked (exe patch + SDL filter dll) | dry-run (with all mods incl. exe mods), sim_sandbox, offline dll test; not verified in game — see "Coop" |

Pre-loader install state (first Apply/Restore of the new loader migrates `SWH2Randomizer\` → `SWH2ModLoader\`,
`SWH2Randomizer\Mods\*` → `Mods\`, and recognises/replaces an `exe_patch.py` turbo exe): `Game.pak` had CheatMenu
(replaced LuaProbe; both change `system.lua`, never together); exe had turbo v2 (enemy 3, intro 6), section `.swh2`.
Originals: `<game>\SWH2ModLoader\Backup\` (`Game.pak`, `Game2.pak`, exe). Undo everything: `swh2 restore` / GUI
"Restore original files".

## Tools
| File | Purpose |
|---|---|
| `tools/re/pe.py` | static exe analysis: strings, xrefs (rip-relative, call, pointers, brute-force `verify_xrefs`), `.pdata` → function bounds, RTTI → vtable/class |
| `tools/re/show.py <rva> [n]` | disassembler with string labels; `callers(f)` |
| `tools/re/xref.py` | strings, callers, call tree, imports — on the ORIGINAL exe from backup |
| `tools/re/lua_bindings2.py` | Lua API bindings → `lua_bindings.tsv` (→ `docs/LUA_API.md`) |
| `tools/re/exe_patch.py` | exe patches: `status` / `apply <name> [opts]` / `restore`; writes only needed bytes (`r+b`) over the backup original, checks original bytes. Prototyping only |
| `tools/re/build_map.py` | Steam → GOG address map (`SWH2.Core/Maps/gog.map`, `Mods/Coop/native/map_gog.h`) |
| `tools/mods/make_lua_probe.py` | LuaProbe test mod generator (module + mission hooks + localization sample); builds from the ORIGINAL pak |
| `tools/mods/make_cheat_menu.py` | obsolete (replaced by `Mods/CheatMenu`, kept as reference) |
| `tools/mods/sim_sandbox.py MODDIR MISSION [--frames N] [--turns N] [--calls N] [--resume] [--file NAME=TEXT]` | offline Lua mod check on a model of the game sandbox (lupa): loads all `Lua/Mod/*.lua`, runs callbacks and `OnUpdate`, prints engine calls with args and mod files — **run before every install** |

Python deps: `pip install capstone pefile keystone-engine lupa numpy`.

## Lua mod recipe (proven)
1. Own module `Lua/Mod/<name>.lua` in the pak; in `Lua/System/system.lua` after `require_global("System/vector")` add
   `require_global("Mod/<name>")`. Runs in the **global** env: has `io`, `os`, `pcall`, `debug`, but **no** game
   functions (`SpawnWorldText`, `AddModifier`…).
2. End of the module: `sandbox("MyMod")` — table `MyMod` becomes visible to mission scripts.
3. Append a callback wrapper block to every `Lua/Missions/*.lua` (`OnCrewDeployed`, `OnFactionTurnBegin(faction)`, …):
   keep the original callback in a local, define ours, call our code **via `MyMod.safe(...)`** (global-env pcall), then
   **always** the original.
4. Own strings — new file `Language/<lang>_mod.csv` (`key<TAB>text`; non-en languages end lines with TAB).
5. State between missions/sessions — files only (Lua state is recreated on every mission entry).
6. Mod = folder `<game>\Mods\<Name>\` (legacy: whole folder = pak structure; new: `mod.json` + `files\` or a plugin
   using `ctx.Lua.AddGlobalModule` / `AppendToMissionScripts` / `AddStrings` — several mods' edits merge). Install:
   `swh2 enable <Name>` + `swh2 install` (game closed). Helpers: `SWH2.Core/Core/LuaPatcher.cs`.

## Cheat menu (CheatMenu)
Code: `Mods/CheatMenu/` — `Lua/cheats.lua`, `Lua/mission_hook.lua`, `Lua/modifiers.xml.txt` (embedded in the dll),
`CheatMenuMod.cs` (install + `IModTool` + `IModCommand`), `CheatForm.cs`, `CheatClient.cs` (protocol below).

The native menu is stripped (EXE_NOTES → "Debug menu"), and Lua can't read the keyboard or draw UI, so the menu lives in
our app and talks to the mod through files in `%APPDATA%\Thunderful\SteamWorld Heist II\`:
- `swh2_cheats_cmd.txt` — commands (`<id> <unixtime> <cmd> [arg]`, appended). Every 15 frames the mod renames it to
  `.work`, reads, deletes. One-shot commands older than 10 s are dropped (`expired`) so a click outside a mission doesn't
  fire in the next one.
- `swh2_cheats_state.txt` — toggles (`god/freeze/spinup`), survive missions and restarts.
- `swh2_cheats_status.txt` — heartbeat every ~2 s: mission script, time, toggles.
- `swh2_cheats.log` — results (`ok/error/unknown/expired`) and Lua errors.

Commands: `win` (`EndMissionInVictory`), `heal`, `kill` (`KillObject` on all enemies; may break scripted bosses),
`weaken` (enemies 1 HP), `alarm_off`, `give <item>` (`GiveItem(item, true)`). Toggles = own modifiers in `modifiers.xml`
on built-in `StatusFlags`: `cheat_god` = `invulnerable, buddha`, `cheat_spinup` = `spin_up` (attack doesn't end turn),
`cheat_freeze` = `ai_disabled`. Re-synced every second, on deploy and each turn start (catches reinforcements).
World map (1.3, NOT verified in game): `Lua/map_hook.lua` is appended to `worldmap.lua`; it has no `OnUpdate`, so the
hooked `OnEnterMap` runs a `Wait(0.3)` polling loop (`Cheats.Poll`). There `give` works, `mission <id>` spawns the mission
icon beside the ship (`SpawnMission`; map-side entity guessed as `wm_mission_<id>`), `teleport <id>` moves the ship next
to that icon. Ship-ability buttons just `give` key items (`ship_upgrades.xml`: ship_booster, steel_plates_west_caribbea_c =
dive, atomic_engine = deep dive, keyitem_ship_shield, keyitem_ship_ram). Coop's `map_hook.lua` now does its own work BEFORE
calling the original `OnEnterMap` so this loop can't starve it. Limits: no direct money/xp.

### Pitfalls already hit
- Mission sandbox has **no `pcall`/`error`/`setmetatable`/`io`/`os`/`_G`** (whitelist — EXE_NOTES). A `pcall` in the
  wrapper crashed → original `OnCrewDeployed` never ran → mission start events broke.
- A mod generator must read the **original** pak (backup), not the installed one — otherwise hooks double.
- `io.popen`/`os.execute` flash a console window.
- Raw text in `SpawnWorldText` isn't shown (`!missing line`) — needs a localization key.
- A key appended at the very end of `en.csv` wasn't picked up — use `<lang>_mod.csv`.
- 60 of 151 missions (procedural) have **no Lua script** — hooks don't run there; add `<Script>` to the mission
  definition (`missions*.de`) — done by Challenges/Randomizer (`swh2_generic.lua`, `swh2_rnd_*.lua`).
- Rewriting the exe whole (`open(..., "wb")`) fails here with `Invalid argument` — write in place.
- Python file edits through a heredoc break escaping (`\t`, `\r\n`, `\\`) — use Edit or a separate file; after
  generating Lua — syntax check + `sim_sandbox.py`.

## Battle speed mod (`turbo`)
Mechanism (details — EXE_NOTES, "Battle speed"): every frame the tactics world computes the time scale and writes it to
`game+0x1b70`; all simulation dt is multiplied by it. The patch hooks that write and picks a multiplier by the current
sequence (cutscene/dialogue → ×1, enemy/turret/reinforcement intro → `×intro`) and faction (non-`"cowbots"` → `×enemy`).
Code in its own section `.swh2` (4 KB).
```
python tools/re/exe_patch.py apply turbo --enemy 3 --intro 6
python tools/re/exe_patch.py apply turbo no_checkpoints --enemy 3 --intro 6   # several patches in one command
```
Each `apply` rebuilds from the original, so list ALL wanted patches at once. For players this is the **Turbo** mod
(`Mods/Turbo/Turbo.cs`: same bytes + rel32 relocation table, section can go anywhere; sliders in Options → Game).
Known limit: the shared time scale also speeds "cosmetics" (hat animations, idle) during enemy turns — one clock for
everything; separating needs per-system patches. Possible: lower `IntroCameraLingerTime*` in `game_constants.xml`.

## "No grind" challenge
Infinite reward sources and what's done (XML only):
- Flagships/artifacts (`ReputationSpawns`) respawn daily and give "ghost" loot (`worldmap_ghost`) after the item is taken →
  `RespawnIfAchievedReputation="false"` + emptied `worldmap_ghost`.
- Floating loot `wm_loot` (`*_loot` spawns in `worldmap_spawns.xml`) → `Count 0`.
- Map ships (`WM_ENEMY_SHIP`, `WM_ENEMY_SHIP_BIG`) → empty `LootEntity` (like a mine). Flagship master loot is spawned by
  code separately (`wm_enemy_ship_master_loot`) — should remain, verify in game.
- Mission replays: no rep for replays, master loot one-time, but crates and xp every time. Fix: per map combat mission
  quest `nogrind_won_X` (`mission_static` X, active from start) → `nogrind_lock_X` (`UnlockedBy` = won + all quests with
  a `mission` X condition, objective `none`, `LockMissions` X). `mission` conditions count only if active at victory, so
  the game expects replays (Fabio `east_caribbea_boss_01`: `fabio_glow_rod`, `east_caribbea_navy_npc_bar`) — so the lock
  comes after them. If such a quest never unlocks (other branch), the mission stays open — listed in the spoiler.
- `quests.xml` is fully rewritten (XmlWriter): only whitespace in tags changes.
Verify in game: lock after victory; Fabio open until the rematch; flagship doesn't return after loot; ships lootless,
flagship item drops. Unknown: xp/loot on retreat/defeat (crate farming by quitting?); bars/shops/roaming missions untouched.

## "No checkpoints" challenge
Disables "Load Checkpoint" in missions (pause menu and objective fail popup). Setting `noCheckpoints` of **Challenges**
(`NoCheckpoints.cs`, exe patch). Not doable in XML: `SaveRestorePoints=0` crashes, `1` still allows turn-start rollback
(EXE_NOTES, "Load Checkpoint restore points").
Verify: button grey; on a mandatory objective fail — only "return to map"; quitting mid-mission + "Continue" rolls back to
the last mission save. Every save (`0xccc00`) also pushes a restore point (`0xccf64` → `0xc6c50`), and the game calls
points "N turns ago" → saves ≈ once per turn, quitting = turn-start rollback. Closed by the separate toggle
`quitForfeits` (`QuitForfeits.cs`): combat mission scripts with `Abortable≠false` (65; not tutorial/prisonbreak, not
ship/bars/shops) get an `OnMissionResume` hook → after 10 frames `ExitMissionToWorldMap()` from `OnUpdate`.
`OnMissionResume` = native callback on loading a mission from a save (used in `prisonbreak.lua`).
Verify: (1) quit menu says "last save N seconds ago" — how much after several actions (if the game saves after every
action the option is moot); (2) quit → Continue → map, no crash; (3) normal mission start doesn't kick out. Lua
`SaveCheckpoint()` is useless for ironman: those are tutorial/prisonbreak "script checkpoints" the game loads itself on
objective fail (`0x3ac69d`).

## Save slots: MoreSlots mod and save banks (2026-11-22)
- `Mods/MoreSlots` — 4–10 slots instead of 3: 7 exe patches (profile vector + 3 loops + current slot clamp, addresses in
  EXE_NOTES "Save slots"); at 7+ slots template `main_menu_profile_slot` in `UI/ui.me` is smaller (attributes only,
  lossless). 1.0.0 in game: slots visible, new game in slot 4+ starts but saved to slot 3 (getter clamp) — fixed in 1.0.1
  (9 exe bytes), not re-verified in game.
- Save banks (`SWH2.Core/Core/SaveBanks.cs`, "Save banks…" window, `swh2 saves`) — copy of one slot (`savegame_NNN.dat` +
  `.backup`) in `%APPDATA%\SWH2ModLoader\SaveBanks\<steam id>\<name>\`; loading into an occupied slot first banks it as
  "auto …". Test on a copy: `SWH2_APPDATA=<dir>` overrides %APPDATA%. **Not verified in game** that a save from slot 2
  put into slot 3 loads (no slot number visible in the file header).

## New content (missions, regions)
Goal: own missions/areas and eventually shareable visual tools.
- **A mission level is not a file but a room layout** in `missions*.de`: `<Rooms><Room Type=<room from Patchsets/*.le>
  Position="x, y" Id=GUID/>`, door links `<OpenPortals><Portal RoomA RoomB PortalA PortalB/>` (PortalA/B = bit masks),
  `<Entrances>`, `<SpawnMarkers>` (names for `FixedSpawns`/`MasterLoot`). Rooms (`.le`) needn't be drawn — a mission
  editor = "place ready rooms on a grid". Missions without `<Rooms>` get a generated layout.
- **The world map is read from `WorldMap/Maps/WorldMap.tmx` at startup** (`game_constants.xml` → `<WorldMap>`, the exe
  has its own Tiled parser) — editable in Tiled. Map mission = object `gid="5"` with property `Mission` in layer
  `Entities`; region = polygon in `Regions` with property `WorldMapRegion`. Groups `0..9` = depth layers (siblings, not
  nested; surface = `0`/`1` `Main`). Object tile = `x // 216`, `y // 216` (isometric 432×216). In `Main` a non-zero tile
  = rock, 0 = water. Bump `nextobjectid` in `<map>`. `Game2.pak/WorldMap/WorldMap.xml` is only the Tiled project file.
- Strings: the loader reads all `Language/<lang>_*.csv` → each mod its own suffix (`_newmission`), no clash with
  CheatMenu (`_mod`).
- `swh2 enable A B` (or one-off `install --only A,B`).

**NewMissionTest**: mission `mod_test_01` — copy of `west_caribbea_02` layout (new GUIDs), own rules, script (line
"This ship wasn't here yesterday..." on deploy), trophy `crossbow_03_rare`. **Verified in game 2026-11-22** (icon at
`west_caribbea_02`): appears, starts, script and strings work. Then the icon moved to the Angler's Reef bar
(`ANCHOR`/`REGION`/`SHIFT` in the generator; checks region polygon and distance to other icons) — **put test content
there**: the user skips the tutorial and starts at Angler's Reef. Unverified: victory/trophy, save, region rep/percent.

### Own campaign — research (2026-11-22) and TestCampaign
- **The exe contains no quest or mission names** (except `base`/`home`) — the story is all data and Lua. Quests by name
  appear in: `worldmap.lua` (~35 quests), `Lua/Intermissions/*`, bar `west_caribbea_a_bar.lua`, `home.lua` (finale:
  `PlayMovie("Movies/outro")` + `EndCredits()`), `conversations.xml` (`Case If="quest_active:…"`, `QuestObjective`),
  `personas.xml`, `intermission_cutscenes.xml`, `missions*.de`, `outsets.xml`, `game_constants.xml`
  (`TutorialPopup*QuestRequirement`). So quests are **not deleted but "parked"**: `UnlockedBy` = an eternal hidden quest
  (`Condition none`) — all references stay valid, the story never starts.
- **Pitfall (v1 and v2 broke the same way in game):** all 222 quests started at once (quest avalanche, every cutscene on
  leaving the bar, bar and missions locked by foreign `LockMissions`/`LockAllMissionsExcept`). Cause (seen in the save):
  **completing a quest also completes its `UnlockedBy` prerequisites** — the outset's `CompletedQuests` completed the
  shared eternal quest everything depended on. (A normal no-tutorial start likewise completes
  `tutorial_build_ship_equipment_station` etc., not in the list.) Fix v3: **each quest gets its own eternal quest**
  `mod_park_<name>`. False lead in v2: the parser (`0x233190`) on a forward reference only logs a WARNING ("Quest {} is
  unlocked by non-existent quest {} (or the latter is further down in the file)") and keeps the name; but a dependency
  without a definition is skipped by checks (`0x11ca50` skippable check, `+0x110` = IsSkippable) → phantom in
  `UnlockedBy` = quest open. The generator keeps definitions above uses (`check_unlock_order`). Commented-out quests
  exist in the file — leave them.
- **Save** (`%APPDATA%\Thunderful\SteamWorld Heist II\<steamid>\Save000\savegame_00N.dat`, `SWH2`+chunks, uncompressed):
  quests = `Qest` records + header + name; 9-byte header = completed, 17-byte = active (by diffing saves). Best quest
  debugging: inspect the save after a test.
- Full quest docs — comment at the top of `quests.xml` (conditions `mission`/`mission_static`/`quest`/`conversation`/…,
  `UnlockedBy` comma list, `LockMissions`, `LockAllMissionsExcept`, cordons, map layers, `ItemRewards`,
  `OnUnlocked/OnCompleted` with `MapConversation`/`MapScript`/`TacticsScript`/`TacticsConversation`).
  **Quest/objective order must match the save** → own campaign = new game.
- Start: `outsets.xml` (`new_game` / `new_game_skip_tutorial` — Angler's Reef bar, `CompletedQuests`, fog, crew
  daisy+wesley); which one — `game_constants.xml` `NewGameOutset*`.
- Map mission icon supports `Hide If Locked By Quest` (bool) — hidden while locked by `LockMissions`.
- Dialogue = `<Conversation Name><Speak Speaker="captain" Text="<string key>" Id="<6 chars>"/>` in `conversations.xml`.
- Missions via `ReputationSpawns`: only `arctica_boss_01`; `worldmap_spawns.xml` spawns no missions.

**TestCampaign** (`tools/mods/make_test_campaign.py`, whole campaign = dict `CAMPAIGN` at the top): 221 original quests
parked, 60 mission icons removed (bars/shops stay), 3 own missions at Angler's Reef (layouts `west_caribbea_02/23/09`;
objectives loot_master / kill_all_enemies / kill_named_enemy), chain `mod_camp_q1→q2→q3→end` + hidden locks, captain
dialogue each step, finale `TacticsScript`, reward 500, any new game starts at Angler's Reef. Conflicts with
NewMissionTest (same files). Compatible with CheatMenu (the loader's "discarding changes" warning is false here — edits
merge). **v3 verified in game (2026-11-22): beatable end to end.** v3 issues when starting in original bar B: "end the
day" hint (source unknown) and after day end cutscene `trophy_scuttles` (its filter — `QuestCompleted
hub_a_exhastion_popup1_hidden` from the outset).

**v4 — own opening** (`CAMPAIGN["start"]`):
- Bar = mission with `IsBar` (template `west_caribbea_bar`) + `.le` level. Copy `Patchsets/west_caribbea_a_bar.le` →
  `Patchsets/mod_camp_bar.le` (new `Name`/`FileName`/`GuidIdentifier`); barkeeper `bartender_wc_a` and NPC
  `old_man_npc` replaced by own entities (in a level an NPC = `CustomEntity` with `<Name>` and `<Definition>`; sometimes
  slot `NPCDefinition`). On the map: `wm_hub` (`gid 3`, `BarMission`) + start point `wm_start` (`gid 10`, name → outset
  `ShipStartPosition`). Bar map image — `WorldMapEntity` (`WM_BAR`; all Caribbean bars share a texture).
- NPC = entity in `entities.npc.xml` (`NPC_BASE`/`BARTENDER_BASE`, model `SkinnedCharacter`), its talk —
  `Actor/Conversation`; speaker name = string `speaker_<entity name>`; `Speaker=` in dialogue = entity name in the level.
  Barkeeper: `ConversationCannotEndDayFallback`; day end in dialogue — `<Case If="can_end_day">` + `<EndDay/>`.
- Dialogues support `Ask`/`Options/Item` (+`IfQuestLocked`/`IfQuestComplete`), `Case If="answer:N|first_time|
  quest_complete:X|can_end_day"`, `Jump TargetLabel`, `SpeakTo`, `IsAdvertised`, `QuestObjective`, `EndDay`.
- Intro: cutscene in `intermission_cutscenes.xml` (`Mission` = our bar, `Trigger EnterRoamingMission`, `Filter
  QuestActive mod_camp_intro`, `StartingBannerTextId`) + Lua `Run()`; fallback — same talk from the bar script's
  `OnMissionStart`. Hidden quest `mod_camp_intro` → `mod_camp_q1` (its `OnUnlocked MapScript="ModCampSetHome"` →
  `SetHomeBar` in `worldmap.lua`).
- Outset: `Mission`/`ShipStartPosition` → our bar; the generator marks as seen all original cutscenes whose filters pass
  at start (`cutscenes_playable_at_start`: currently only `trophy_scuttles`).
v4 verified in game: bar, NPCs, intro work, but the captain stood at the entrance (new game in a bar puts the player at the
entrance). v5: before the talk `SetEntityPosition(captain, NPC pos + (480,0), true)` + `SnapActorToGround` +
`SetEntityDirection` (in the cutscene — in `Init()`, before the picture shows) = level point `cutscene_captain`. The
"time to sleep" hint remains — source unknown.
Next: own spawn/dialogue; new region (polygon + `worldmap_regions.xml` + unlock condition); visual room layout editor
(needs rendering rooms from `.le` — previews/portal outlines).

## Hardcore and mutators (Challenges 1.1)
- The engine has no defeat callback (callback name table `0xb785d8…0xb787c8`: `OnMissionVictory`, `OnMissionResume`, no
  `OnMissionEnd`/defeat). So One life: a fresh combat mission start (not resume) marks the run `in_mission`,
  `OnMissionVictory` — `won`; still `in_mission` at the next start = loss. State in
  `%APPDATA%\Thunderful\SteamWorld Heist II\swh2_hardcore_runs.txt` by run id; the id is stored in the save as completed
  hidden quests `swh2_run_bit_0..19` (quests can't be un-completed, so they can't hold state themselves). Game over: quest
  `swh2_hardcore_lost` → `swh2_hardcore_game_over` (visible objective + `LockMissions` on all combat missions). Not tracked:
  scripts leaving a mission without victory (`EndMissionInstant`/`ExitMissionTo*`/`ChangeMission`: Kraken finale, `old_heist`).
- Permadeath: crew `OnEntityKilled` → quest `swh2_scrapped_<persona>`; on deploy such a bot gets `KillObject`. Persona =
  `GetEntityName` (units are named by persona), fallback `TacticsEntity`.
- Procedural combat missions without a script (15) get `<Script>Lua\Missions\swh2_generic.lua</Script>` — only when any
  Lua challenge is on and only those the randomizer didn't already script. Hooks into mod-added scripts go through
  `LuaPatcher.AppendToMissionScripts` (since loader 1.1 it sees mod-added files — `GameContent.FindAdded`).
- Mutators — pure XML: `ExplosiveDamage` with `DamageRadius` on every weapon (like `sniper_01_rare`), projectiles'
  `EffectOnEnd`; modifier `swh2_death_blast` (`On="Death" Handler="Explode"`) in `InnateModifiers`.
Verify in game: (1) quests completed in a mission persist after defeat (else the first id may be lost); (2)
`OnMissionVictory` fires on any victory incl. evacuation; (3) procedural mission `<Script>` loads; (4) `KillObject` on
deploy doesn't break the mission; (5) `LockMissions` closes missions and "Game over" quest visible; (6) bullet explosion
visible and hits the radius; (7) `Explode` on `Death` fires; (8) HP: crew 1, regular enemies 1, bosses keep phases.

## Challenge ideas
- Turn limit: `OnFactionTurnBegin` + counter → `EndMissionInDefeat`.
- Per-mission debuff/mutator: `AddModifier(actor, "<modifier>")` over `GetFriendlyActors()`, seed-picked; edicts (`edicts.xml`).
- Economy/loot limits — pure XML (like the randomizer).
- Above veryhard — new preset in `difficulty_presets.xml`.
- Lua functions unused by the game (41, LUA_API.md "Uses" = 0) — test in game first.

## Randomizer 1.4: mission chaos (Lua) etc.
- `Mods/Randomizer/MissionChaos.cs`: mutator roulette, chaos events, golden enemy, region edicts. What each mission gets
  is decided at build time from the seed (spoiler log); at runtime only chaos event targets are random (`math.random` of
  global module `Lua/Mod/swh2_randomizer.lua`, table `SWH2Rnd`).
- Procedural combat missions get their OWN script `Lua/Missions/swh2_rnd_<mission>.lua` (not shared) so each has its own
  mutators. Settings key = script name; missions sharing a script share settings. A script shared with a non-combat
  mission is untouched; `old_heist.lua` isn't in the paks — skipped.
- Hook: `OnCrewDeployed` → after 15 frames mutators (`AddModifier` crew/enemies), golden enemy, the "commander" (enemy
  with highest `GetActorMaxHealth`) gets `swh2_issue_<edict>_<faction>` (`On="Alerted" Handler="IssueEdict"`, like
  `issue_edict_passive_*`). `OnFactionTurnBegin` — mutators for reinforcements (`HasModifier`), chaos event on player turns
  from the 2nd. Golden `OnEntityKilled` → `GiveItem(prize, true)`. `OnMissionResume` — mutators again, golden found via
  `HasModifier`. Texts — `SpawnWorldText` every 150 frames.
- Edicts — copies `swh2_<edict>_<faction>` (`Template` + `Faction`), since originals have `Faction` = navy (buff only
  navy). Mission region = `Region` polygon (`WorldMapRegion`) in `WorldMap.tmx` containing its marker (after mission shuffle).
- Enemy weapons change BEFORE the enemy shuffle so Balanced stats scale the new guns' damage.
Verify in game: (1) procedural `<Script>` loads; (2) modifiers with `LocalizedNameId` + `HealthBarIcon` show on the health
bar; (3) `Salvos` with `ActionTags primary_weapon` works on enemies; (4) `IssueEdict` fires for non-navy enemies and the
edict copy shows name/description; (5) `SetActorFaction` (mutiny), `SetEntityPosition` (swap) don't break combat; (6)
`GiveItem` in a mission adds to inventory; (7) event `RoundsActive` 1/2 last as expected; (8) changing `DefaultWeapon`
changes the hire's job; (9) `Items Inherit="true"` in `new_game` keeps communicators.

World map (`MapShuffle.cs`): only TMX attribute values change (file not rewritten). Verify: (10) changing `gid` of
`wm_enemyspawn` changes the ship (the tile carries `EnemyDefinition`), mine-for-rock and vice versa works; (11) a whirlpool
with new `Destination` goes there; (12) a chest with new `x`/`y` appears and the save remembers it's taken (same id);
(13) no traps: a whirlpool into a "pocket" whose exit leads into another pocket (possible within one sea; few whirlpools:
5 of 13 take part).

## Coop (Coop mod) and multiplayer
Level 1 — no network (now RemoteCoop shares this Lua/dll): `Mods/Coop` (`CoopMod.cs`, `Lua/coop.lua` — global module,
`Lua/mission_hook.lua`).
- Bot persona = `GetEntityName`, fallback `TacticsEntity` from `personas.xml`; all Captain variants (`LoadoutUsage
  captain`, `crew_captain*`) = `captain`.
- Owner: manual list from settings, the rest by `personas.xml` order to the player with fewest bots. Once assigned, fixed
  for the mission; stored in `%APPDATA%\Thunderful\SteamWorld Heist II\swh2_coop_owners.txt` (script + `persona=N`),
  `OnMissionResume` reads it back.
- Display: `SpawnWorldText(actor, "worldtext_speak_important", "coop_owner_N")` (string = player name in all languages)
  30/20 frames after deploy / player turn start when `IsCameraSequenceActive`/`IsActionsOngoing` = false; on
  `GetSelectedActor()` change in the player turn. Modifier `coop_owner_N` (only `LocalizedNameId`, `RemoveFromPlayerOnMissionEnd`).
- Hooks only in combat scripts (`MissionScripts` from Challenges, linked file); procedural missions — shared
  `swh2_generic.lua` (reused if Challenges created it; "discarding changes" warning is false).
- **Per-device input lock** (setting `inputLock`): player = device (keyboard+mouse or gamepad N). The game polls ALL
  gamepads in one loop each frame and sums them (`0x7f4d18`, controller list, SDL handle at `+0x48`, last active —
  `0xe669f4`); keyboard/mouse — `SDL_PollEvent` (`0x7f9520`), `SDL_GetKeyboardState`, `SDL_GetMouseState`. Binds —
  `Controls/default_controls.cfg`.
  - Exe patch: the only `call [SDL_Init]` (`0x7f8a7a`) → stub in section `.coop`: `LoadLibraryA("Mods\Coop\swh2coop.dll")`
    (IAT `0xb47180`, relative path — cwd = game folder), then `jmp [SDL_Init]` (IAT `0xb47870`).
  - DLL (`Mods/Coop/native/swh2coop.c`, cl /MT, built by a Coop.csproj target via `native/build.cmd`) in DllMain swaps
    IAT slots `GetButton 0xb478b8`, `GetAxis 0xb47830`, `PollEvent 0xb47860`, `GetKeyboardState 0xb47930`,
    `GetMouseState 0xb47800` (checking they are those SDL2 functions). Gamepad number = rank of instance id among those
    polled within 1.5 s (connection order). Everyone has: Start, right stick (camera and click), LB/RB; Q/E/Tab/M/1–6/
    arrows; the rest only for the allowed device (mouse "frozen" while locked).
  - Lua (`Coop.input`) writes `swh2_coop_input.txt` (`all`/`kbm`/`padN`) every 30 frames and on selected bot owner change;
    file older than 2 s = `all` (map, menus, pause?). The DLL writes `swh2_coop_blocked.txt` on a muted press → Lua shows
    the owner's name over the selected bot. DLL log — `swh2_coop_input.log`.
  - Offline filter test: `Mods/Coop/native/test.cmd` (fake SDL functions).
  - Remote Play Together isn't available for the game (user checked) — main path is Parsec (each guest own gamepad).
Verify in game: (1) label over the bot visible, not covered by lines; (2) `GetSelectedActor` changes on click and on
auto-select; (3) unit `GetEntityName` = persona; (4) owner name in bot modifiers, modifier gone after the mission;
(5) DLL loaded (`swh2_coop_input.log`: "5/5 hooks"), gamepad numbers match connection order; (6) another's gamepad
doesn't move/shoot, LB/RB work; (7) pause/dialogue mid-turn menu reachable; (8) mouse cursor while locked doesn't
disturb the gamepad owner's aim.

Level 2 (own netcode) — [MULTIPLAYER.md](MULTIPLAYER.md).

## Forge (cut mechanic) — what's left
- Data: `forge_recipes.xml` (6 recipes: part `weaponpart_<class>` → one of `<class>_01..03`), `weapon_parts.xml` (only
  abstract `WEAPONPART_BASE`, `itemclass_weaponparts`, `LootCost` 20 — no actual parts), field `ForgeTier` in
  `ship_upgrades.xml` docs (no upgrade uses it). Strings `ui_forge_*` marked `UNUSED, DON'T TRANSLATE`;
  `ui_interact_forge` exists but unused; `UI/ui.me` has only a `forge` animation.
- Exe: `ForgeRecipeDefinition` / `WeaponPartDefinition` parsers alive (files load), `ForgeTier` read. `ForgeSimulator` =
  0x18-byte object with just a virtual dtor, created at `0x47e720` next to other simulators (`AlarmSimulator`), slot
  `+0x498`; forge logic and screen are stripped.
- Only a re-implementation can bring it back: parts as items (`special_items`/`utilities` with `LootTables`), "forging"
  via a quest with an `item` condition and `ItemRewards`, or Lua (`RemoveItem` + `GiveItem`) from a map/sub switch. Lua has
  no item count check (`HasItem` missing).
