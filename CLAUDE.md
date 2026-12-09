# SWH2 Mod Loader — notes for AI assistants

Mod loader/manager for SteamWorld Heist 2 (C#, .NET Framework 4.8 — ships with Windows, players install nothing) plus
mods published separately on Nexus: Randomizer, Turbo (exe), Challenges, CheatMenu (Lua + tool window + CLI command),
MoreSlots (exe), Coop (network play: Lua + exe patch loading a native C dll — building it needs the VS C++ tools),
RemoteCoop (Parsec co-op on one game; shares Coop's Lua, dll and `Mods/Coop/CoopShared.cs`; can't be on with Coop),
QuickStart, MapCoop (experimental). The user talks in Russian, but docs/memory for Claude are English (cheaper).

## Finding things cheaply (general rules: ~/.claude/TOKENS.md)
- Code maps: `INDEX.md` in `SWH2.Core/`, `SWH2.Core/Core/`, `SWH2.Core/Modding/`, `SWH2.ModLoader/`, `SWH2.Cli/`,
  `SWH2.Setup/`, `Mods/<Id>/` (+ `Lua/`, `native/`), `tools/`, `tools/mods/`, `tools/re/`. After adding/moving/renaming
  code run `python tools/gen_code_index.py` (build does it too).
- Never read whole (grep / Read a range only): `docs/FILE_INDEX.md`,
  `docs/history/*`, `tools/mods/make_rebel_campaign.py`, `SWH2.Core/Maps/gog.map`, `Mods/Coop/native/map_gog.h`,
  `Mods/Randomizer/mod.json`, `SWH2.ModLoader/MainForm.cs`.
- Player-facing texts (`README.md`, `Mods/*/README.md`, `docs/GUIDE_*.md`, `docs/NEXUS_LOADER.md`, `docs/nexus/*`) stay
  English + Russian; everything else for Claude in terse English. History → `docs/history/`.

## Where to look
| Topic | Doc |
|---|---|
| Game data files, where content is defined (read before touching game data) | `docs/FILE_MAP.md` |
| Gameplay mods / exe patches: state, tools, recipes, pitfalls | `docs/MODDING.md` |
| Network multiplayer: design, exe internals, addresses, next steps | `docs/MULTIPLAYER.md` (log of play tests / Coop versions: `docs/history/MULTIPLAYER_LOG.md`, newest last) |
| Co-op outside missions: world map, shared campaign, guest progression — plan + map internals | `docs/MULTIPLAYER_MAP.md` |
| Exe knowledge base: Ghidra pseudo-C export, symbol registry (`symbols.tsv`), struct offsets, `tools/re/gh.py` | `docs/exe/README.md`, subsystem map `docs/exe/ARCHITECTURE.md` (plan: `docs/plans/exe-re.md`) |
| Exe subsystem notes (prose) / engine Lua API | `docs/EXE_NOTES.md` / `docs/LUA_API.md` (byte-level tools in `tools/re/`) |
| Mod API (`mod.json`, `IModPlugin`) | `docs/MAKING_MODS.md` |
| Build, deploy, packaging, setup exes, updater, releases | `docs/BUILD.md` |
| Every file of the game (generated: `python tools/gen_file_index.py`) | `docs/FILE_INDEX.md` (grep only) |
| Rebel campaign | `docs/CAMPAIGN_REBELS.md` |
| Coop recurring problems: status board (show to user at session start, update every Coop session) | `docs/COOP_STATUS.md` |
| Features built but never verified in game (batch into user play sessions) | `docs/TEST_DEBT.md` |
| Tool/approach decisions; weekly retros (method: `~/.claude/WORKFLOW.md`) | `docs/DECISIONS.md`, `docs/retro/` |

Game install: `C:\Program Files (x86)\Steam\steamapps\common\SteamWorld Heist 2`, data in `Bundle/Core/Game.pak` (ZIP).
GOG copy: `C:\GOG Games\SteamWorld Heist 2` — same paks (Game.pak byte-identical), separate exe build (`GameBuild`).
Read game files without touching the install: `swh2 extract <dir>` or any zip library on the paks.

## Architecture
- `SWH2.Core/Core` — game I/O. `GameContent` = virtual file system over the ORIGINAL paks with an in-memory overlay;
  mods edit `content.Xml("Definitions/x.xml")` (`XmlDoc` over XDocument); changes are written by
  `GameFiles.InstallPak` (via `ZipRewriter`, raw-copying untouched entries). `GameFiles` also owns the exe (backup,
  `InstallExe`, restore); `ExeImage` = in-memory exe that mods patch.
- `XmlDoc.Serialize` patches the original text in place (only changed attribute/text values) — keep edits to attribute
  values, simple text values and new attributes so it stays lossless; adding/removing elements falls back to a full
  XmlWriter rewrite.
- `SWH2.Core/Modding` — mod API: `mod.json` (`ModManifest`, settings schema → GUI form), `IModPlugin.Apply(ModContext)`,
  `ModCatalog` (discover `<game>\Mods\*`, load plugin dlls via `Assembly.Load(bytes)` + `AssemblyResolve`),
  `ModProfile` (profile.json); optional `IModTool` (GUI button) / `IModCommand` (`swh2 <cmd>`).
- `Pipeline.Install` — runs enabled mods in `order` (loose `files\` then plugin) on one `GameContent`/`ExeImage`, then
  writes paks + exe. Shared by the WinForms GUI (`SWH2.ModLoader`) and the `swh2` CLI.
- `Mods/<Id>/` — one project per mod (props in `Mods/Directory.Build.props`; output folder = ready `Mods\<Id>\`).
  Randomizer modules: `Apply(RandomizerContext)`, use `ctx.RngFor("<module>")` so modules don't affect each other's
  output for the same seed; spoiler lines go to `ctx.Spoiler` (= the mod's report).
- Everything is `net48` + `LangVersion latest` + PolySharp (root `Directory.Build.props`). Missing BCL APIs: use
  `SWH2.Compat` (`SWH2.Core/Compat.cs`: `Hex`, `PathEx`, dictionary/string helpers), not .NET 5+ APIs.
- Exe builds: Steam and GOG (`GameBuild`, by SHA-256). Exe mods use Steam RVAs and wrap every address in
  `ctx.Exe.Map(rva)` (GOG: `SWH2.Core/Maps/gog.map`, generated by `tools/re/build_map.py <steam exe> <gog exe> gog`,
  which also writes `Mods/Coop/native/map_gog.h` for the Coop dll's `ExeRva`). Expected bytes with rel32 fields must be
  built from mapped addresses.
- Several game copies on one PC: the Coop dll claims instance N (named mutex) and points SWH2_INSTANCE_DIR at
  `%APPDATA%\Thunderful\SteamWorld Heist II\instanceN\` for N >= 2; Lua mods build file paths through `file(name)`.
- Build: `build.cmd` (details, releases, updater: `docs/BUILD.md`). Adding a mod: `$mods` in `tools/package.ps1` +
  GUIDE_EN.md + GUIDE_RU.md (READMEs: English first, then Russian).

## Rules
- Coop/exe fixes need evidence (log line, Frida trace, Ghidra pseudo-C, stand failure). Cause unknown -> ship
  instrumentation, not a guess fix. Batch fixes into one user test with a checklist. New built-but-untested work -> a
  row in `docs/TEST_DEBT.md`.
- Stands (`nettest ... --stand/--gop/--map-missions`, `tools/coop_regress.sh`): Claude runs them itself after relevant
  changes (existing ones, simple new ones OK; hard timeouts, kill stray game processes after each run; delegate to
  `swh2-verify`). Never hand stand commands to the user: their checklist has in-game play steps only.
- Standing permission (user, repeated 2026-12-06): when a piece of work is done, `git add` + commit + `git push` to main
  WITHOUT asking. Never leave finished work staged/uncommitted. Don't commit the user's untracked launcher `клодик.cmd`.
- Never modify the game folder in tests; use `swh2 install --dry-run <dir>` or copy the paks into a fake game folder.
- After changing XML handling run `swh2 roundtrip` (must report 0 different / 0 failed).
- Never move progression items (key items, items referenced by quest `<Parameter>`s or Lua strings) — except key items
  through the Randomizer's opt-in key item logic (`ItemShuffle.PlaceKeyItems`: only to places the `outsets.xml` story
  timeline reaches earlier). Never move missions the story needs (`Story.ProgressionMissions`).
- Lua mods: build from the ORIGINAL pak (backup), run `tools/mods/sim_sandbox.py` before installing; mission sandbox has no pcall.
- Exe RE: read Ghidra pseudo-C (`docs/exe/README.md`), not raw asm. Every finding (function/global meaning, struct
  offset) goes into `docs/exe/symbols.tsv` / `fields.tsv` (`gh.py name`) at once — never re-derive a known fact.
- Exe patches for players go in mods via `ctx.Exe.Patch(ctx.Exe.Map(rva), originalBytes, newBytes)` / `AddSection` (see
  Mods/Turbo); check a new patch on the GOG exe too (`swh2 install --dry-run` on a copy of the GOG folder).
  `tools/re/exe_patch.py` is only for prototyping; verify a port byte-for-byte against its output. Game must be closed for any install.
- After changing a mod, check determinism: same seed + settings must give byte-identical `--dry-run` output.
