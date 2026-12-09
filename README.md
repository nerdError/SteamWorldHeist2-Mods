# SteamWorld Heist 2 Randomizer, Mod Loader and Mods

[![build](https://github.com/nerdError/SteamWorldHeist2-Mods/actions/workflows/build.yml/badge.svg)](https://github.com/nerdError/SteamWorldHeist2-Mods/actions/workflows/build.yml)

> Unofficial fan project, not affiliated with Thunderful / Image & Form. No game files are included —
> you need your own copy of the game.

**Download** (always the latest build) — run, click Install; the setup finds the game itself:
[**Mod loader + Co-op**](https://github.com/nerdError/SteamWorldHeist2-Mods/releases/download/latest-build/SWH2-Setup-Coop.exe) ·
[**Mod loader + all mods**](https://github.com/nerdError/SteamWorldHeist2-Mods/releases/download/latest-build/SWH2-Setup-AllMods.exe) ·
[Mod loader only](https://github.com/nerdError/SteamWorldHeist2-Mods/releases/download/latest-build/SWH2-Setup-Loader.exe) ·
[all files](https://github.com/nerdError/SteamWorldHeist2-Mods/releases/tag/latest-build)

## English

**SteamWorld Heist 2 Randomizer** (SWH2 randomizer) — a seeded randomizer mod that shuffles missions, item rewards,
shops, enemies, weapon stats, class perks, prices and dialogue, plus a mod loader / mod manager and other mods for SteamWorld Heist 2 (PC, Steam and GOG):
turbo battles, challenges and a cheat menu.

### SteamWorld Heist 2 Randomizer
- **Mission randomizer** — world map markers start other missions (inside each sea or across the whole map); story missions stay.
- **Item randomizer** — fixed rewards (loot, quest rewards) are shuffled; story key items stay, or move with logic (only to places the story reaches earlier), so progression is never blocked.
- **Shop randomizer** — shop stock swapped between shops (same kind and tier) or drawn from the whole game.
- **Enemy randomizer** — enemies are replaced with enemies from the whole game (optionally with their own faction, so they fight each other).
- **Enemy hats** — enemies wear and drop each other's hats.
- **Weapon stats, perks and prices** — weapon stats (balanced trade-off or each stat on its own), class perks moved between classes, prices within a chosen range.
- **Crew, utilities, abilities, projectiles** — crew health/cogs/move, utility and ability numbers (balanced: price or cog cost follows), what weapons shoot.
- **Just for fun** — dialogue lines, battle barks, names of items and enemies, music, mission lighting, weapon models, crew hats and NPC looks.
- **Seeds** — the same seed and settings give the same game on any PC: race or share seeds; a spoiler log is written for every seed.
- **Presets** — *Balanced* (plays like the normal game) and *Chaos* (wild but beatable).

Details: [Mods/Randomizer/README.md](Mods/Randomizer/README.md).

### Mod loader

A mod manager / modding framework for **SteamWorld Heist 2** and the mods built on it. Everything targets
**.NET Framework 4.8**, which ships with Windows 10 (1903+) and 11 — players don't need to install anything.

| What | Folder | Nexus archive |
|---|---|---|
| **NE Mod Loader & Manager** — the base: mod manager (GUI + `swh2` CLI) and the mod API | `SWH2.Core`, `SWH2.ModLoader`, `SWH2.Cli` | `SWH2-ModPack-<ver>.zip` (main file: loader + all mods), `SWH2ModLoader-<ver>.zip` (loader only) |
| **NE Randomizer** — shuffles missions, rewards, shops, enemies, stats, perks, text (seeded) | `Mods/Randomizer` | `Randomizer-<ver>.zip` |
| **NE Turbo Battles** — speeds up enemy turns and enemy/reinforcement reveals | `Mods/Turbo` | `Turbo-<ver>.zip` |
| **NE Challenge Manager** — challenges: "no grind", "no checkpoints" | `Mods/Challenges` | `Challenges-<ver>.zip` |
| **NE Cheat Menu** — in-mission cheats: a loader window + hotkeys, `swh2 cheat` | `Mods/CheatMenu` | `CheatMenu-<ver>.zip` |
| **NE More Save Slots** — 4–10 save slots in the main menu instead of 3 (exe patch) | `Mods/MoreSlots` | `MoreSlots-<ver>.zip` |
| **NE Co-op Missions** — missions with 2–4 friends over Parsec: the crew is split, each player's gamepad / keyboard+mouse controls only their bots (exe patch + native dll) | `Mods/Coop` | `Coop-<ver>.zip` |

Nexus page texts: [docs/nexus/](docs/nexus/) (summary + BBCode description per mod).
How to make mods: [docs/MAKING_MODS.md](docs/MAKING_MODS.md).

### How it works

All game content lives in `Bundle/Core/Game.pak` and `Game2.pak` — plain ZIP archives with XML, Lua and assets.
The loader keeps the originals in `SWH2ModLoader\Backup`, and on every **Apply** it rebuilds the game files
**from the originals**, running the enabled mods in order — changes never stack on top of previous installs.

A mod is a folder `<game>\Mods\<Id>\` with a `mod.json` and:
- `files\` — ready-made game files in the pak layout (a code-free mod), and/or
- a plugin (DLL, `IModPlugin`) — edits XML in place, generates content, patches the exe, adds Lua hooks
  (`ctx.Lua`; edits from several mods are merged). A plugin can also add a **window** (a button in the loader,
  `IModTool`) and a **CLI command** (`IModCommand`) — that's how the cheat menu works.

`mod.json` declares the mod's settings (bool / int / float / choice / string / seed / header) — the GUI builds a
form from them, the CLI accepts `swh2 set <mod> key=value`. Enabled mods and their settings are stored in
`SWH2ModLoader\profile.json` (shared by GUI and CLI).

**Safety**
- Untouched files inside a pak are copied byte-for-byte; changed XML is patched in place.
- Several mods can edit the same XML — the edits are merged; if a mod replaces a whole file over other mods'
  edits, a warning is logged. Nothing is written to the game until every mod has run without errors.
- Exe patches apply only to a known build (SHA-256) and verify the original bytes; two mods patching the same
  spot is a conflict error, not a game crash. An exe patched by the old `tools/re/exe_patch.py` is detected and
  replaced (it never overwrites the backup).
- If Steam updates the paks, the backup is refreshed. If all else fails — Steam → *Verify integrity of game files*.
- The old layout (`SWH2Randomizer\`, `SWH2Randomizer\Mods\`) is migrated automatically on the first Apply/Restore.

### Usage

#### GUI (`SWH2ModLoader.exe`)
Mod list (checkbox = enabled, version, author, `exe` marker), the selected mod's settings on the right.
**Install .zip…** or drag a mod archive onto the list to install/update; **Remove** deletes a mod.
**Apply to game** builds and installs; **▶ Play** starts the game; **More ▾** has Restore original files (brings back the originals), Extract game files, Open loader folder and the update check.
**Save banks…** stores a save slot as a named copy outside the game and puts any copy back into any slot
(more runs than the game has slots; banks are in `%APPDATA%\SWH2ModLoader\SaveBanks\<steam id>\`).
Next to the buttons are the enabled mods' windows (e.g. **Cheats…** for Cheat Menu).

#### CLI (`swh2.exe`)
```bash
swh2 status
swh2 mods                                   # mods, enabled or not, settings
swh2 add Randomizer-1.0.0.zip               # install/update a mod from an archive
swh2 enable Randomizer Challenges           # disable ...
swh2 set Randomizer seed=12345 damage=on damagePct=20
swh2 install                                # install the profile (the game must be closed)
swh2 install --only Randomizer --set Randomizer.seed=1 --dry-run out   # one-off, not saved; installs nothing
swh2 restore
swh2 remove Turbo
swh2 extract C:\SWH2_extracted [--assets]
swh2 saves                                  # save slots + save banks; saves store 2 "seed 123" | saves load "seed 123" 1
swh2 roundtrip                              # self-test: XML survives a lossless round trip
swh2 cheat win|heal|...                     # Cheat Menu command (swh2 help lists all mod commands)
```
Game path: the folder the loader sits in (`<game>\SWH2ModLoader\`), else Steam libraries, else GOG, else `--game DIR`.

### Building and releasing

Requires the .NET SDK (8+; tested on 10) — it also builds the `net48` projects (reference assemblies come from NuGet).
**To build everything, double-click `build.cmd`**; **to build and copy into the game folder, double-click `deploy.cmd`** (to make `build.cmd` always copy too, copy `build.local.example.cmd` to `build.local.cmd` and set `AUTO_DEPLOY=1`; same as `build.cmd deploy`; there `GAME_DIRS` lists several game folders, e.g. Steam + GOG, and `RESTART_LOADER=1` restarts an open loader with `--apply` so the new mods go straight into the game;
`build.cmd deploy "D:\...\SteamWorld Heist 2"` for another folder). Output goes to `dist\`:

| What | Why |
|---|---|
| `dist\SWH2-ModPack-<ver>\` | **ready build**: `SWH2ModLoader\` + `Mods\` (all mods) + `README.txt` (guide: [docs/GUIDE_EN.md](docs/GUIDE_EN.md), then [docs/GUIDE_RU.md](docs/GUIDE_RU.md)). Copy its contents into the game folder |
| `dist\SWH2-ModPack-<ver>.zip` | the same as one archive |
| `dist\nexus\*.zip` | archives for Nexus: the pack (main file of the loader page), the loader alone and each mod |
| `dist\release\` | GitHub release: `SWH2-Setup-Loader/Coop/AllMods.exe` (installers: `SWH2.Setup` + an appended zip payload) and `updates.json` + archives for the loader's updater |

**Releases:** every push to `main` runs `.github/workflows/release.yml`: it builds everything and replaces the files of
the rolling [`latest-build`](https://github.com/nerdError/SteamWorldHeist2-Mods/releases/tag/latest-build) release (stable links above). The loader checks its `updates.json` at start
(**⬆ Update** button, `swh2 update`) and installs newer versions of itself and of the installed mods — so bump the
version (`SWH2.Core.csproj` / `mod.json`) for players to get a change.

Only `SWH2ModLoader\SWH2ModLoader.exe` is meant to be run; `deploy` doesn't touch `Backup\`/`profile.json` or the game
files (those change only on **Apply**). Exes in the projects' `bin\` folders are intermediate — ignore them.
```bash
dotnet build SWH2ModLoader.slnx -c Release                    # build only (for development)
powershell -ExecutionPolicy Bypass -File tools/package.ps1    # same as build.cmd
```
All projects are `net48` with `LangVersion=latest` (root `Directory.Build.props`): modern C# works via PolySharp
(compile-time polyfills), missing BCL methods are in `SWH2.Core/Compat.cs` (global `using SWH2.Compat`).
System.Text.Json and its dependencies ship next to the loader (+ binding redirects in `*.exe.config`).
Each mod builds into `Mods/<Id>/bin/Release/<Id>/` — a ready `Mods\<Id>\` folder. Every archive is rooted at the
game folder (`SWH2ModLoader\...`, `Mods\<Id>\...`) — fine for manual extraction and Vortex.
Versions: loader — `<Version>` in `SWH2.Core.csproj`; mod — `version` in its `mod.json`.

### Project layout

| Path | What |
|---|---|
| `SWH2.Core/Core/` | game I/O: `GameInstall` (paths, migration), `GameFiles` (backup/install/restore of paks and exe), `ZipRewriter`, `GameContent` (virtual FS over the paks + tracking which mod changed what), `XmlDoc`, `ExeImage` (exe patches), `LuaPatcher`, `ItemCatalog`, `Localization` |
| `SWH2.Core/Compat.cs` | stand-ins for APIs missing in .NET Framework (`Hex`, `PathEx`, `TryAdd`, `GetValueOrDefault`…) |
| `SWH2.Core/Modding/` | mod API: `ModManifest` (mod.json), `ModSettings`, `IModPlugin`/`ModContext`, `IModTool`/`IModCommand`/`ModToolContext`, `ModCatalog` (discovery, plugin loading, install from zip), `ModProfile` |
| `SWH2.Core/Pipeline.cs` | install / restore / extract / roundtrip — shared by GUI and CLI |
| `SWH2.ModLoader/` | WinForms GUI (mod manager) |
| `SWH2.Cli/` | the `swh2` console tool |
| `Mods/Randomizer/` | `MissionShuffle`, `ItemShuffle` (+ key item logic), `ShopShuffle`, `EnemyShuffle`, `StatRandomizer`, `PerkShuffle`, `AbilityStats`, `TextShuffle`, `LookShuffle`, `FunShuffle`; `Story` (progression, story timeline) |
| `Mods/Turbo/` | battle time-scale patch (code from `exe_patch.py`, ported as bytes + a relocation table) |
| `Mods/Challenges/` | `NoGrind` (XML), `NoCheckpoints` (exe) |
| `Mods/MoreSlots/` | save slot count patch (exe, 7 hard-coded limits) + shorter slot buttons in `UI/ui.me` |
| `Mods/Coop/` | Lua backend (owner assignment) and mission hook (owner labels), `coop_owner_N` modifiers/strings, input lock (`native/swh2coop.c`: SDL input filter dll loaded by an exe patch before `SDL_Init`, built with VS C++ tools; offline test `native/test.cmd`); shares `Challenges/MissionScripts.cs` |
| `Mods/CheatMenu/` | Lua backend and mission hook (`Lua/*.lua`, embedded in the dll), modifiers, `CheatForm` window, `CheatClient` (file-based protocol) |
| `tools/package.ps1` | builds the Nexus archives |
| `tools/re/`, `tools/mods/` | developer tools (exe RE, Lua mod generators, sandbox simulator) |
| `docs/` | `MODDING.md` (work status), `FILE_MAP.md`, `EXE_NOTES.md`, `LUA_API.md`, `MAKING_MODS.md`, `NEXUS_LOADER.md` (loader README), `nexus/` (Nexus page texts) |

### Ideas for the future

- Starting weapons, ship equipment stats, buff (modifier) values, hiring prices, upgrade costs, `loot_tables.xml`, edicts as per-mission mutators, weapon sounds, enemy hurt voices, speaker portraits.
- Challenges: turn limit, permadeath, per-mission mutators (see MODDING.md).
- Key item logic with map knowledge (which areas need diving, boost, ram…) so more key items can move.

### License

[MIT](LICENSE). SteamWorld Heist 2 and all its assets belong to their respective owners; this repository contains no game files.
