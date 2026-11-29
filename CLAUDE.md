# SWH2 Mod Loader — notes for AI assistants

Mod loader/manager for SteamWorld Heist 2 (C#, .NET Framework 4.8 — ships with Windows, players install nothing) plus
mods published separately on Nexus: Randomizer, Turbo (exe), Challenges, CheatMenu (Lua + tool window + CLI command), MoreSlots (exe), Coop (network play: Lua + exe patch loading a native C dll — building it needs the VS C++ tools),
RemoteCoop (Parsec co-op on one game; shares Coop's Lua, dll and `Mods/Coop/CoopShared.cs`; can't be on with Coop), QuickStart. See README.md for features, docs/MAKING_MODS.md for the mod API.

## Where to look first
- `docs/FILE_MAP.md` — what every game data file does and where content is defined. Read before touching game data.
- `docs/MODDING.md` — START HERE for gameplay mods / exe patches: current state, tools, proven recipes, pitfalls, next steps.
- `docs/MULTIPLAYER.md` — START HERE for network multiplayer (level 2): plan, found exe internals (action queue, RNG, outcome sim), next steps.
- `docs/EXE_NOTES.md` / `docs/LUA_API.md` — reverse-engineering notes on the exe and the full engine Lua API (tools in `tools/re/`).
- `docs/FILE_INDEX.md` — generated list of every file in the game (regenerate: `python tools/gen_file_index.py`).
- Game install: `C:\Program Files (x86)\Steam\steamapps\common\SteamWorld Heist 2`. Data is in `Bundle/Core/Game.pak` (ZIP).
  GOG copy: `C:\GOG Games\SteamWorld Heist 2` — same paks (Game.pak byte-identical), but a separate exe build (`GameBuild`).
  To read game files without touching the install: `swh2 extract <dir>` or read the paks with any zip library.

## Architecture
- `SWH2.Core/Core` — game I/O. `GameContent` is a virtual file system over the ORIGINAL paks with an in-memory
  overlay; mods edit `content.Xml("Definitions/x.xml")` (an `XmlDoc` wrapping XDocument) and the changes
  are collected and written by `GameFiles.InstallPak` (via `ZipRewriter`, raw-copying untouched entries).
  `GameFiles` also owns the exe (backup, `InstallExe`, restore); `ExeImage` = in-memory exe that mods patch.
- `XmlDoc.Serialize` patches the original text in place (only changed attribute/text values) — keep edits to
  attribute values, simple text values and new attributes so this stays lossless; adding/removing elements
  falls back to a full XmlWriter rewrite.
- `SWH2.Core/Modding` — mod API: `mod.json` (`ModManifest`, settings schema → GUI form), `IModPlugin.Apply(ModContext)`,
  `ModCatalog` (discover `<game>\Mods\*`, load plugin dlls into own ALC, install from zip), `ModProfile` (profile.json).
- `Pipeline.Install` — runs enabled mods in `order` (loose `files\` then plugin) on one `GameContent`/`ExeImage`,
  then writes paks + exe. Shared by the WinForms GUI (`SWH2.ModLoader`) and the `swh2` CLI.
- `Mods/<Id>/` — one project per mod (props in `Mods/Directory.Build.props`; output folder = ready `Mods\<Id>\`).
  Randomizer modules: `Apply(RandomizerContext)`, use `ctx.RngFor("<module>")` so modules don't affect each other's
  output for the same seed; spoiler lines go to `ctx.Spoiler` (= the mod's report).
- `build.cmd` / `tools/package.ps1` → `dist/SWH2-ModPack-<ver>/` (+ .zip; loader + all mods + `docs/GUIDE_EN.md` + `docs/GUIDE_RU.md` as
  README.txt) and `dist/nexus/*.zip` (archives rooted at the game folder). `build.cmd deploy` (or double-click `deploy.cmd`) copies into the game folder; `build.local.cmd` (git-ignored, from `build.local.example.cmd`) with `AUTO_DEPLOY=1` makes every `build.cmd` run deploy (`build.cmd nodeploy` to skip); `GAME_DIRS` = several game folders (`;`), `RESTART_LOADER=1` = an open loader is closed, updated and restarted with `--apply` (`SWH2ModLoader.exe [--game DIR] [--apply]`). Folders whose game runs are skipped.
  When adding a mod, add it to `$mods` in package.ps1 and to GUIDE_EN.md + GUIDE_RU.md (all READMEs: English first, then Russian). Unchanged loader/mods are reused from
  `obj/package/<name>/` (source hash: project folder + SWH2.Core + Directory.Build.props); `build.cmd rebuild` ignores it.
  If a mod gets inputs outside its folder, add them to its sources list in package.ps1.
- Releases: every push to main → `.github/workflows/release.yml` → rolling GitHub release `latest-build` with
  `dist/release/*`: `SWH2-Setup-{Loader,Coop,AllMods}.exe` (`SWH2.Setup`: finds the game, installs, enables the variant's
  mods, starts the loader with `--apply`; payload = zip + setup.json appended to the exe, variants in package.ps1) and
  `updates.json` + archives read by `SWH2.Core/Modding/Updates.cs` (loader "⬆ Update" button / `swh2 update`; compares
  versions only, so players get a change only when the loader/mod version is bumped; loader self-update renames its
  running files to *.old). Test the updater against a local index with `SWH2_UPDATE_URL=<path to updates.json>`.
- Everything is `net48` + `LangVersion latest` + PolySharp (root `Directory.Build.props`). Missing BCL APIs: use
  `SWH2.Compat` (`SWH2.Core/Compat.cs`: `Hex`, `PathEx`, dictionary/string helpers) instead of .NET 5+ APIs.
  Plugins load via `Assembly.Load(bytes)` + `AssemblyResolve` (ModCatalog); optional `IModTool` (GUI button) / `IModCommand` (`swh2 <cmd>`).
- Exe builds: Steam and GOG (`GameBuild`, by SHA-256). Exe mods use Steam RVAs and wrap every address in `ctx.Exe.Map(rva)`
  (GOG: `SWH2.Core/Maps/gog.map`, generated by `tools/re/build_map.py <steam exe> <gog exe> gog`, which also writes
  `Mods/Coop/native/map_gog.h` for the Coop dll's `ExeRva`). Expected bytes with rel32 fields must be built from mapped addresses.
- Several game copies on one PC: the Coop dll claims instance N (named mutex) and points SWH2_INSTANCE_DIR at
  `%APPDATA%\Thunderful\SteamWorld Heist II\instanceN\` for N >= 2; Lua mods build file paths through `file(name)` (reads it on every use).

## Rules
- Never modify the game folder in tests; use `swh2 install --dry-run <dir>` or copy the paks into a fake game folder.
- After changing XML handling run `swh2 roundtrip` (must report 0 different / 0 failed).
- Never move progression items (key items, items referenced by quest `<Parameter>`s or Lua strings) — except key items
  through the Randomizer's opt-in key item logic (`ItemShuffle.PlaceKeyItems`: only to places the `outsets.xml` story
  timeline reaches earlier). Never move missions the story needs (`Story.ProgressionMissions`).
- Lua mods: build from the ORIGINAL pak (backup), run `tools/mods/sim_sandbox.py` before installing; mission sandbox has no pcall.
- Exe patches for players go in mods via `ctx.Exe.Patch(ctx.Exe.Map(rva), originalBytes, newBytes)` / `AddSection` (see Mods/Turbo); check a new patch on the GOG exe too (`swh2 install --dry-run` on a copy of the GOG folder).
  `tools/re/exe_patch.py` is only for prototyping; verify a port byte-for-byte against its output. Game must be closed for any install.
- After changing a mod, check determinism: same seed + settings must give byte-identical `--dry-run` output.
