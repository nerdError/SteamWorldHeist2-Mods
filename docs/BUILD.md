# Build, deploy, packaging, releases (moved out of CLAUDE.md — read when touching build/release)

- `build.cmd` / `tools/package.ps1` → `dist/SWH2-ModPack-<ver>/` (+ .zip; loader + all mods + `docs/GUIDE_EN.md` +
  `docs/GUIDE_RU.md` as README.txt) and `dist/nexus/*.zip` (archives rooted at the game folder).
- `build.cmd deploy` (or double-click `deploy.cmd`) copies into the game folder. `build.local.cmd` (git-ignored, from
  `build.local.example.cmd`): `AUTO_DEPLOY=1` makes every `build.cmd` run deploy (`build.cmd nodeploy` to skip);
  `GAME_DIRS` = several game folders (`;`); `RESTART_LOADER=1` = an open loader is closed, updated and restarted with
  `--apply` (`SWH2ModLoader.exe [--game DIR] [--apply]`). Folders whose game runs are skipped.
- Adding a mod: add it to `$mods` in package.ps1 and to GUIDE_EN.md + GUIDE_RU.md (all READMEs: English first, then
  Russian). If a mod gets inputs outside its folder, add them to `$modSources` in package.ps1.
- Cache: unchanged loader/mods are reused from `obj/package/<name>/` (source hash: project folder + SWH2.Core +
  Directory.Build.props; INDEX.md excluded); `build.cmd rebuild` ignores it.
- package.ps1 also regenerates the per-folder `INDEX.md` code maps (`tools/gen_code_index.py`, if Python is present).
- Releases: every push to main → `.github/workflows/release.yml` → rolling GitHub release `latest-build` with
  `dist/release/*`: `SWH2-Setup-{Loader,Coop,AllMods}.exe` (`SWH2.Setup`: finds the game, installs, enables the
  variant's mods, starts the loader with `--apply`; payload = zip + setup.json appended to the exe, variants in
  package.ps1) and `updates.json` + archives read by `SWH2.Core/Modding/Updates.cs` (loader "⬆ Update" button /
  `swh2 update`; compares versions only, so players get a change only when the loader/mod version is bumped; loader
  self-update renames its running files to *.old). Test the updater against a local index with
  `SWH2_UPDATE_URL=<path to updates.json>`.
- Coop native dll: `Mods/Coop/native/build.cmd` (needs VS C++ tools); offline tests `native/test.cmd`.
