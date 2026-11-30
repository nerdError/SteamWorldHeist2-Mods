# SteamWorld Heist 2 — game file map

What lives where and what it controls. Full machine-made list of all ~3800 files — [FILE_INDEX.md](FILE_INDEX.md)
(regenerate: `python tools/gen_file_index.py`; grep it, don't read it).
Game version: Steam build of 2025-08-25 (`Game.pak` file date).

## 1. Game folder

```
SteamWorld Heist 2/
├─ SteamWorld Heist 2.exe        Image & Form / Thunderful engine (C++, SDL2, OpenAL)
├─ SDL2.dll, OpenAL32.dll, steam_api64.dll
├─ Bundle/Core/                  ALL game content
│  ├─ Game.pak       (9.7 MB)    ZIP: data — XML definitions, Lua, levels, localization, UI
│  ├─ Game2.pak      (45 MB)     ZIP: some assets — atlases, sounds, shaders, fonts, textures
│  ├─ Atlases/ Audio/ Characters/ Effects/ Fonts/ Movies/ Textures/ WorldMap/
│  │                             loose files: heavy assets (music .ogg, .ktx, .isc2, .webm)
│  └─ GamePaks/                  NOT a game folder — the user's manual pak extractions
├─ Mods/                         mods (Mods/<Id>/mod.json …)
└─ SWH2ModLoader/                loader: backups, state/profile.json, reports (formerly SWH2Randomizer/)
```

Saves and settings: `%APPDATA%\Thunderful\SteamWorld Heist II\<SteamID>\`.

### How the engine loads files
- At startup **all `*.pak` in `Bundle/Core`** are mounted (exe strings `*.pak`, `Loaded {} zip entries from {}`).
  `.pak` = plain ZIP (deflate, no encryption), paths like `Definitions/weapons.xml`.
- Loose folders in `Bundle/Core` **don't overlap** pak contents (checked: 0 shared paths of 1502) — separate assets.
- So a mod = **rebuild `Game.pak`** with changed files (our tool does that, original kept in `SWH2ModLoader/Backup`).
- The exe has a mod/DLC system (`DLC/Mods`, `Mounting mod {} at location {} as bundle {}`, `Definitions/dlc.xml`,
  "Override definitions…"), tied to Steam DLC definitions (`dlc.xml` empty) — unusable for user mods.
- Paths in code: `Core:Lua/System/system.lua` — prefix `Core:` = bundle `Bundle/Core`.

## 2. File formats

| Ext | What | Tool |
|---|---|---|
| `.xml` | Game entity definitions (main modding target) | text |
| `.de` | XML too, edited in the internal "Definition Editor" (`missions*.de`, `rooms*.de`, `spawn_*.de`, `mission_rules.de`) | text |
| `.le` | Level Editor level XML (`Patchsets/**`): rooms, objects, markers | text |
| `.me` | Menu Editor UI XML (`UI/ui.me` — whole UI) | text |
| `.pe` | Particle/effect XML (`Effects/*.pe`) | text |
| `.tmx` / `.tsx` / `.tx` | World map in **Tiled** format (`WorldMap/Maps/WorldMap.tmx`, 8.6 MB) + tilesets/templates | Tiled |
| `.lua` | Mission, intermission, world map scripts | text |
| `.csv` | Localization: `key<TAB>text` | text |
| `.cfg` | Default controls (`Controls/`) | text |
| `.isc2` | Binary skeletal model of character/weapon/hat (signature `ISC`) | — |
| `.ktx` | Textures (atlases `_d` diffuse, `_n` normal, `_s` specular) | KTX tools |
| `Atlases/*.txt` | Atlas layout | text |
| `.wav` / `.ogg` | Sounds (`Audio/Sounds`) / music (`Audio/Music`, loose only) | audio |
| `.webm` + `.srt` | Movies and subtitles (`Movies/`) | player |
| `.dxbc` / `.spv` | Compiled DX11 / Vulkan shaders | — |
| `.fgen` | Font generation descriptions (`Fonts/`) | — |

## 3. XML definition rules

```xml
<WeaponDefinitions>                       <!-- root = definition table -->
  <Weapon Name="SNIPER" Template="PLAYER_WEAPON_BASE" Abstract="1"> … </Weapon>
  <Weapon Name="sniper_01" Template="SNIPER"> … </Weapon>
</WeaponDefinitions>
```
- **`Name`** — definition id, referenced by other files and Lua.
- **`Template="X"`** — inheritance: all fields of X, overridden by own.
- **`Abstract="1"`** — template, never appears in game (usually CAPS_NAMES or `BASE`).
- **`Inherit="false"`** on a list (`<MasterLoot Inherit="false">`) — replace the template's list instead of extending.
- **Formulas with `x`**: `0.04*x`, `1.15 + 0.05*x + 0.012*x^2` — `x` = threat level/tier/day (by context).
- **Per-level lists**: `<HitPoints>2,3,3,3,3,4</HitPoints>` — value per threat step.
- **Header docs**: many files start with a big `<!-- … -->` describing all fields (`weapons.xml`, `outsets.xml`,
  `worldmap_regions.xml`, `spawn_tables.de`, `key_items.xml`, `personas.xml`, `special_items.xml`, `loot_tables.xml` …).
  **Read the header first.**
- **Localization**: item name = key in `Language/<lang>.csv`. Defaults: weapon `weapon_<Name>`, others `<Name>`, mission
  `mission_<Name>`, region `region_<Name>`, character `persona_<Name>`. Explicit: `<LocalizedNameId>`.

## 4. `Definitions/` by topic

### Items and loot
| File | Contents | Key fields |
|---|---|---|
| `weapons.xml` | 103 player weapons (sniper, smg/crossbow, shotgun, handgun, hammer, rpg/launcher…). Header documents shot mechanics | `Job`, `ShootDamage/Amount`, `CritAmount`, `ShotCount`, `RapidFire`, `Spread`, `Rarity Tier/Type`, `LootCost`, `LootTables` |
| `weapons.navy.xml` / `.pirates.xml` / `.atomics.xml` | enemy weapons | same |
| `utilities.xml` | 68 utilities (repair kits, grenades, sidearm, amulets, scarf…) | `Action`, `Rarity`, `LootCost`, `LootTables` |
| `hats.xml` | 102 hats (cosmetic) | |
| `ship_equipment.xml` | 49 sub modules (torpedoes, guns, lasers, armor, boosters) | `WeaponMounts`, `Rarity`, `LootTables` |
| `ship_weapons.xml` / `ship_weapons.enemies.xml` | sub weapons (player / enemy) on the world map | |
| `ship_upgrades.xml` | 62 sub upgrades (upgrade tree), some need a `KeyItem` | `KeyItem`, cost |
| `key_items.xml` | 30 story key items (ram, shield, booster, glow rods, cogs, heist keys) | not sold, no space |
| `special_items.xml` | virtual items: `loot_money` (gallons), `loot_fragments`, `loot_random_weapon[_tierN]`, containers | `SpecialItemType` |
| `loot_tables.xml` | random loot "decks" (`LootGroup` → `Deck` → `Entry`): combat, map, rewards. **Changing it resets decks in saves** | |
| `forge_recipes.xml` | forge recipes (cut mechanic) | |
| `treasure.xml` | empty (old example) | |

Item ↔ table: the item lists `<LootTables><Table Name="combat_utility" TierMin="2"/>`; tables are used by groups in
`loot_tables.xml`; shops pull stock from the same tables (respecting `RequiredReputation`).

### Missions and levels
| File | Contents |
|---|---|
| `missions.de`, `missions.{west_caribbea,east_caribbea,arctica,atomics,industrial}.de` | ~150 missions: template (`base`), level (`Patchset` → `Patchsets/*.le`), Lua script (`Script`), environment, **fixed reward `MasterLoot/Item@Definition`**, loot/xp multipliers, enemy spawns, music, quest layers (`ToggleLayers`) |
| `mission_rules.de` | per-mission rules/objectives (`MissionObjective`) |
| `mission_objectives.xml` | objective types (kill_all_enemies, evacuate, destroy_generators …) |
| `rooms.*.de` | procedural "rooms" per style (atomic/industrial/navy/pirate): door portals, roofs, fillers |
| `spawn_tables.de` | **which enemies spawn** (initial + reinforcements by tier): `Entry Name ThreatMin/Max Deck DeckCount RequireSlot` |
| `spawn_groups.de` | enemy groups (`Entries` all spawn, one from `Deck`) |
| `environments.xml` | lighting/background/sky of mission environments |
| `tutorials.xml`, `tutorials_popup.xml` | tutorial |

Levels themselves — `Patchsets/<Style>/*.le`, referenced by the mission's `<Patchset>`.

### Enemies, crew, AI, combat
| File | Contents |
|---|---|
| `entities.enemies.xml` | abstract enemy bases (`ENEMY_BASE`, `ENEMY_RANGED`, `ENEMY_BASE_FLYING`, `ENEMY_TURRET`) |
| `entities.enemies.navy.xml` / `.pirates.xml` / `.atomics.xml` | 170+ enemies per faction incl. bosses (`*_boss`, mechs) |
| `entities.crew.xml` | crew member combat entities |
| `personas.xml` | **crew characters**: hiring (`Recruit Cost`), base stats, personal upgrades, personal dialogue |
| `jobs.xml` | 6 jobs (tank, boomer, engineer, sniper, hunter, flanker) and xp per level |
| `job_upgrades.xml`, `job_upgrades.personal.xml` | job perks / personal perks |
| `actions.xml` | 183 actions (move, shoot, abilities, utility use) |
| `modifiers.xml` | 339 buffs/debuffs/statuses |
| `ai.xml`, `behaviors.xml` | enemy combat AI / ship behaviour on the map |
| `edicts.xml` | "edicts" (global enemy modifiers) |
| `difficulty_presets.xml` | casual … veryhard |
| `entities.projectiles.xml`, `materials.xml` | projectiles; material hit reactions |
| `entities.pickups.xml` | pickups (`pickup_master_loot`, `pickup_timed_loot` …) |
| `entities.xml`, `entities.rigids.xml`, `entities.editor.xml` | cover, doors, physics objects, editor helpers |
| `factions.xml` | factions (cowbots = player, navy, pirates, atomics …) |

### World map, regions, progression
| File | Contents |
|---|---|
| `worldmap_regions.xml` | 17 regions: threat, **reputation reward table (`Bounties/Bounty Cost Item Count`)**, daily spawns with items (`ReputationSpawns/Spawn/Item`, artifacts and flagships), music |
| `worldmap_spawns.xml` | random map encounters |
| `entities.worldmap.xml` | 195 map objects: player sub, enemies, shops (`wm_*_shop`), bars, loot |
| `pointsofinterest.xml` | map markers |
| `worldmap_water.xml`, `worldmap_shipwakes.xml` | water, wakes |
| `WorldMap/Maps/WorldMap.tmx` | the map (Tiled): tiles, objects with properties `Mission`, `Item`, `DialogTrigger`, `ScriptTrigger` … |
| `outsets.xml` | **start states**: `new_game`, `new_game_skip_tutorial` and ~30 debug story points — money, items, crew, completed missions |
| `game_constants.xml` | global constants (camera, combat, economy, `NewGameOutset`) |

### Story, quests, dialogue
| File | Contents |
|---|---|
| `quests.xml` | 223 quests: conditions (`Condition` + `Parameter`), chains (`UnlockedBy`), **rewards `ItemRewards/Item`** |
| `conversations.xml` | 699 dialogues (1 MB) — lines reference keys in `Language/*_conversations.csv` |
| `speakers.xml` | speakers (portraits, voices) |
| `barks.xml` | short combat/map lines |
| `intermission_cutscenes.xml` | intermissions between missions (+ script in `Lua/Intermissions/`) |
| `counters.xml`, `banners.xml` | counters (alarm, loot timer) and UI banners |

### Sound, visuals, UI, engine
`sounds.xml` (all audio events), `music_lists.xml`, `specialeffects.xml` (410 effects → `Effects/*.pe`), `screenshakes.xml`,
`rumbles.xml`, `animations.xml`, `assetsets.xml` (what loads at start/per environment), `hulldecals.xml`, `fringesets.xml`,
`wedges*.xml`, `platforms.xml`, `ladders.xml`, `brushes.xml`, `windobjects.xml` (level geometry/decor), `textsettings.xml`,
`textstyles.xml`, `textitems.xml`, `indicators.xml` (button icons), `mousecursors.xml`, `languages.xml`, `settings*.xml`
(menu options), `framework_constants*.xml`, `achievements.dat` (Game2.pak).

## 5. Other pak contents
| Path | Pak | What |
|---|---|---|
| `Lua/System/` | Game | base library: `system.lua` (classes), `tactics_common.lua`, `worldmap_common.lua`, `vector.lua` |
| `Lua/Missions/` | Game | 115 mission scripts (mission `<Script>`) |
| `Lua/Intermissions/` | Game | 62 intermission scripts — story items given here (`GiveItem("keyitem_ship_ram")`) |
| `Lua/WorldMap/worldmap.lua` | Game | world map logic |
| `Language/` | Game | 12 languages × 3 files: `<lang>.csv` (UI/items), `<lang>_conversations.csv`, `<lang>_speakers.csv`; `credits.en.xml` |
| `Patchsets/` | Game | Level Editor `.le` levels by style: Atomic, Industrial, Navy, Pirate, Skybox, Trash |
| `Tilesets/` | Game | level tilesets |
| `UI/ui.me` | Game | whole UI; `debug*.me` — debug menus |
| `Effects/*.pe` | Game | particles |
| `Controls/*.cfg` | Game | control layouts |
| `Movies/*.srt` | Game | movie subtitles (`.webm` movies are loose) |
| `WorldMap/` | both | map (Game.pak) + tileset geometry `*.Geometry.xml` (Game2.pak) |
| `Atlases/`, `Characters/`, `Audio/Sounds/`, `Fonts/`, `Shaders/`, `Textures/`, `MouseCursors/`, `DecalSprites/` | Game2 | assets |

### Lua: what scripts get
Callbacks: `Init`, `Run`, `OnMissionStart`, `OnCrewDeployed`, `OnFactionTurnBegin/End(faction)`,
`OnEntityKilled(entity, context)`, `OnActorAlerted(actor)`, `OnDoorOpened`, `OnEntityPickedUp`, `OnZoneGathered`,
`OnCounterChanged/Removed`, `OnObjectiveComplete`, `OnActionFinished`, `OnMissionVictory`.

Common API: `StartConversation`, `TutorialPopup`, `GiveItem`, `RemoveItem`, `CompleteQuest`, `SpawnEntity`,
`DestroyEntity`, `FindEntityWithName`, `EntityIsNamed`, `IsActorHostile`, `TriggerReinforcements`,
`EnableEntranceReinforcements`, `SetAlarmActive`, `OpenNamedDoor`/`LockNamedDoor`/`UnlockNamedDoor`, `NewObjective`,
`CompleteNamedObjective`, `ProgressNamedObjective`, `AddModifier`/`RemoveModifier`, `CameraPanToNamed`, `HoldCamera`,
`PlayMusic`, `Wait`, `MoveActorToNamed`, `RelocateTeam`, `MoveWorldMapActorTo`. Full list: `LUA_API.md`.

## 6. "Where do I change X?"
| Change | File → place |
|---|---|
| weapon damage | `weapons.xml` → `<Weapon>` → `ShootDamage/Amount` (+ `ExplosiveDamage`, `CritAmount`) |
| item price | `LootCost` in weapons/utilities/ship_equipment/hats.xml; selling — `SellValueFactor` |
| mission main prize | `missions*.de` → `<Mission>` → `<MasterLoot><Item Definition=…>` |
| region reputation rewards | `worldmap_regions.xml` → `<Region>` → `<Bounties><Bounty Cost Item Count>` |
| map artifacts/flagships | `worldmap_regions.xml` → `<ReputationSpawns><Spawn><Item Definition>` |
| quest reward | `quests.xml` → `<Quest>` → `<ItemRewards><Item Name Count>` |
| random loot / shop stock | `loot_tables.xml` + items' `LootTables` |
| mission enemies | `spawn_tables.de` / `spawn_groups.de`; the mission picks a table; hand-placed ones in `Patchsets/*.le` |
| enemy HP/stats | `entities.enemies.<faction>.xml` → `Health/HitPoints`, `Actor/Weapon`, `SpawnCost` |
| starting money/crew/items | `outsets.xml` → `new_game` (`NewGameOutset` in `game_constants.xml`) |
| hire cost and character stats | `personas.xml` |
| job perks | `job_upgrades.xml` |
| sub upgrades | `ship_upgrades.xml` |
| texts/names | `Language/<lang>.csv` |
| story item grants | `Lua/Intermissions/*.lua` (`GiveItem`) and `quests.xml` |

## 7. What the randomizer touches
| Module | Files |
|---|---|
| Map missions | `WorldMap/Maps/WorldMap.tmx` — `Mission` property of marker objects (markers, their name and layer untouched) |
| Fixed reward shuffle (+ key item logic) | `missions*.de` (MasterLoot), `worldmap_regions.xml` (Bounties, ReputationSpawns), `quests.xml` (ItemRewards); story timeline from `outsets.xml` |
| Shops | `Patchsets/*.le` — `CustomEntity` with `<Definition>itemshop</Definition>`, properties `Item`/`OneTime` (bar podiums, shop boats, Atomic City) |
| Enemies | `spawn_tables.de` |
| Enemy hats | `entities.enemies.*.xml` → `Actor/Hat`, `Actor/RareHat` |
| Weapon stats | `weapons.xml` (`ShootDamage`/`ExplosiveDamage`: `Amount`, `CritAmount`, `AmountRandom`, `DamageRadius`) |
| Job perks | `jobs.xml` → `Job/Upgrades/Upgrade` (level 0 untouched) |
| Lines / barks | `conversations.xml` (`Speak@Text`), `barks.xml` (`String`) — string keys swapped, `Language/*.csv` untouched |
| NPC looks | `entities.npc.xml` → `SkinnedCharacter/File` |
| Utility stats | `utilities.xml` → `Stats/*` (passive) and their `Action` in `actions.xml` (`ExplosiveDamage/Amount`, `DamageRadius`, `Property@HealAmount`, `StartingCharges`, `Cooldown`); balanced also changes `LootCost` |
| Ability stats | `job_upgrades.xml`, `job_upgrades.personal.xml` → `CogCost` and their `Action` in `actions.xml` (`Cooldown`, `StartingCharges`, damage, `NavRange`, `Property@HealAmount/Points`); actions enemies also have are untouched |
| Crew hats | `entities.crew.xml` → `crew_*/Actor/Hat`, in sync with `outsets.xml` → `Crew/Hat` |
| Crew stats | `personas.xml` → `BaseStats` (`HitPoints`, `CogCapacity`; all inherit from `CREW`), `entities.crew.xml` → `Actor/MoveDistance` (base 6 in entity `CREW`) |
| Weapon models / projectiles | `weapons.xml` → `Character` + `Portrait` / `Projectile` (speed, range, arc from `entities.projectiles.xml`) |
| Music | `missions*.de` → `Music`, `worldmap_regions.xml` → `Region/Music`, `music_lists.xml` → `Entry@MusicCue` (bar band songs) |
| Mission lighting | `missions*.de` → `Environment` (see `environments.xml`) |
| Names | `Language/<lang>.csv` — texts of name keys swapped (`weapon_<name>` / `LocalizedNameId` / item name, enemies' `NameStringId`) |
| Prices | `weapons.xml`, `utilities.xml`, `ship_equipment.xml`, `hats.xml`, `special_items.xml`, `key_items.xml` |
| Enemy weapons / AI | `entities.enemies*.xml` → `Actor/Weapon` / `Actor/AI` (bosses and "machines" untouched) |
| Explosive cover | `missions*.de` → `Placeholders/Placeholder@ReplaceWith` (`ph_explosive_cover*`, `ph_hanging_explosive`, `ph_cover_weak_low`, `ph_hanging_cover`) |
| Sounds / effects / voices | `weapons*.xml` (`ShootSound`, `AimSound`, `CancelAimSound`, `ReloadSound`, `ShootEffects/Effect@Name`), enemy/crew `HurtSound` / `DeathEffect`, `entities.projectiles.xml` (`ProjectileEffect`, `MuzzleEffect`, `EffectOnEnd`), `speakers.xml` (`Voice@Cue/Speed`, `Portrait`, `RadioPortrait`) |
| Jobs / personal abilities | `personas.xml` → `DefaultWeapon` (+ `outsets.xml` `Crew/Jobs/Job/JobName`), `PersonalUpgrade1/2`, `ReplacePersonalUpgrade` |
| Random start | `outsets.xml` → `new_game`, `new_game_skip_tutorial` (`Resources`, `Items`) |
| Sub / loot decks | `ship_equipment.xml` → `WeaponMounts/Mount@Weapon`, `entities.worldmap.xml` → `wm_enemy_*` `WeaponMounts`, `ship_upgrades.xml` → `CostFragments`; `loot_tables.xml` → `Entry@Count` |
| World map | `WorldMap.tmx` (`Entities` layers only): whirlpools — `Destination` property; loot (`wm_loot`, `wm_loot_big`, `wm_loot_fragments`) — `x`/`y`; enemies and mines (`wm_enemyspawn`, kind = tile `gid` → `Entities.tsx` `EnemyDefinition`) and rocks (`wm_spike_rocks`) — `gid` + `width`/`height` (scale kept). Layers = groups `0`..`9` (0 surface, 6–9 Atomic City); region = `Region` polygon of the same layer; region order from `outsets.xml` (`VisitedRegions`/`MissionRegion`). Roaming spawns — `worldmap_spawns.xml` → `SpawnEntry@Name` |
| Mystery items | `Language/<lang>.csv` — weapon/utility name, `_description`, `_flavor` → `???` |
| Mission chaos (Lua) | `Lua/Mod/swh2_randomizer.lua` + hook at the end of `Lua/Missions/*.lua`; procedural combat missions get `<Script>` `Lua/Missions/swh2_rnd_<mission>.lua`; own `modifiers.xml` (`swh2_mut_*`, `swh2_evt_*`, `swh2_golden`, `swh2_issue_*`), `edicts.xml` (`swh2_<edict>_<faction>`), strings in `Language/<lang>_mod.csv`; mission region = `Region` polygon in `WorldMap.tmx` containing its marker |
| "No grind" challenge | `quests.xml` (+2 hidden quests per mission: `nogrind_won_*` → `nogrind_lock_*` with `LockMissions`), `worldmap_regions.xml` (`RespawnIfAchievedReputation`, loot `worldmap_ghost`), `worldmap_spawns.xml` (`wm_loot` spawns), `entities.worldmap.xml` (ships' `LootEntity`) |

Never moved: key items (`key_items.xml`), items in quest conditions (`quests.xml` `<Parameter>`) and Lua strings — the
story depends on them. Test and unreferenced missions are excluded.

"Key items" option: a key item moves only to a place the story (per `outsets.xml` — debug start points, chained via
`Template`, with lists of completed quests/missions and items) reaches EARLIER than the item first appears. Items given
by Lua (`GiveItem`) or also placed elsewhere (`.le`, `.tmx`, `entities.worldmap.xml`), and places with unknown timing
(bounties, map spawns, moved missions, anything done in the "skip tutorial" start) don't take part.

Missions: a quest's `mission` condition counts only if the quest is active at the moment of victory (`mission_static` —
any time). So missions the story needs are never moved (`Story.ProgressionMissions`).
