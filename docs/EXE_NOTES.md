# SteamWorld Heist 2.exe — reverse-engineering notes

Build: `SteamWorld Heist 2.exe`, 15.7 MB, PE x64, MSVC, timestamp 2024-10-04. The game is final, so the RVAs below are
stable. Address in memory = module base (default `0x140000000`, ASLR on) + RVA.

Tools: `tools/re/` (Python + capstone + pefile, no IDA/Ghidra):
- `pe.py` — load exe, find strings, xrefs (RIP-relative, call, pointers), RTTI → vtable.
- `show.py <rva> [n]` — disassembler with string labels.
- `lua_bindings2.py` — extracts the Lua function table → `lua_bindings.tsv` → `docs/LUA_API.md`.

## General
- **No DRM wrapper** (no `.bind` section); only `steam_api64.dll`.
- **RTTI kept**: ~460 `imf::*` classes (Image & Form engine). No symbols (pdb).
- Source paths in strings: `c:\jh\ws\heist_2\heist_2_win_upload\framework\code\...`.
- **Lua 5.4 statically linked.** `lua_pushlstring` = `0x85a6a0`, `lua_newuserdatauv` = `0x85b620`,
  `lua_pushcclosure` = `0x85a7f0`, `lua_settable/rawset` ≈ `0x85ae20`.

## Lua API registration
Three registrar functions (called when a script environment is created):

| RVA | Context | Example functions |
|---|---|---|
| `0x26f2f0` | common | `StartConversation`, `FindEntityWithName`, `GiveItem`, `RemoveItem`, `SetCameraTarget` |
| `0x32a700` | tactics (missions) | `SetActorHealth`, `AddModifier`, `EndMissionInVictory`, `SpawnActorsAtEntrance`, … (167) |
| `0x6735e0` | world map | `SpawnMission`, `GetEnemyShips`, `MoveWorldMapActorTo`, `SetHomeBar` |

Two registration patterns: (1) `pushlstring(name)` → userdata holding the C++ function pointer → `pushcclosure(trampoline)`;
(2) `string_view{name,len}` + `lea r8, impl` + call of a template helper (one per signature).
240 bindings total (226 unique names), full list — `docs/LUA_API.md`. 41 functions are unused by the game's scripts.

Base functions (`0x5e8910`): `print`, `LogInfo/LogWarning/LogError`, `RandomInt`, `RandomFloat`, `Color`,
`proxy`, `sandbox`, `require`.

## Lua environment and sandbox
- Lua state created at `0x274c50`. **ALL standard libs are opened** (inlined `luaL_openlibs`, table `0xb7ae40`):
  `_G, package, coroutine, table, io, os, string, math, utf8, debug`.
- `Lua/System/system.lua` runs in the **global** environment (`io`/`os` available) and exports names into the script
  sandbox via `sandbox("name")`. Mission scripts run in the sandbox.
- Custom `require("X")` (`0x5e8550`) loads `Lua/X.lua` from the bundle (i.e. `Game.pak`). `require_global("X")` — same,
  but in the global environment (system.lua uses `require_global("System/vector")`).
- **Verified in game (LuaProbe mod, `tools/mods/make_lua_probe.py`):** own `Lua/Mod/probe.lua` required from
  `system.lua` via `require_global` loads; it has `io`/`os`/`debug`/`package`/`load`, file writes work, cwd = game
  folder. `sandbox("ModProbe")` makes the table visible to mission scripts. Callback wrappers appended to the end of a
  mission script are called (`OnMissionStart`, `OnUpdate`, `OnFactionTurnBegin/End(faction)`; player faction = `"cowbots"`).
- The Lua state is recreated on game start and on every mission/base entry (`system.lua` reruns); globals do NOT survive
  between missions — keep state in a file.
- Game functions (`SpawnWorldText`, `AddModifier`, …) are **not visible** in the global environment — only in the script
  sandbox. A global module can receive them as arguments from the mission script.
- **Sandbox whitelist** (function `0x7e8e0`): `tostring tonumber pairs ipairs next select type`,
  `table.{insert remove sort move concat pack unpack}`, `math.*` (no `random`/`randomseed`), `string.*` (no `dump`),
  `coroutine.*`; plus engine `print LogInfo LogWarning LogError RandomInt RandomFloat Color` and everything exported via
  `sandbox()`. **No `pcall`, `error`, `setmetatable`, `io`, `os`, `_G`.** An error in a wrapper breaks the mission's own
  callback — run all mod code in a mission through the global module's `pcall` (`ModProbe.safe`), and call the original
  callback unconditionally.
- `io.popen`/`os.execute` open a console window — don't use.

## Localization
- Loader (`0x729bc0`) reads `Language/<lang>.csv`, then all `Language/<lang>_*.csv`. String table — global `0xe9fbe8`,
  key lookup `0x729970`. Game language — `settings.xml` → `Language.Custom`.
- **Verified in game:** a new file `Language/<lang>_mod.csv` is picked up — best way to add own strings without touching
  game files. A key inserted at the start of `<lang>.csv` also works; a key appended at the VERY END of `en.csv` was not
  found (cause unknown).
- `SpawnWorldText(entity, "worldtext_speak_important", key)` — speech line over a character; `key` = localization key,
  missing → `!missing line` (raw text is never shown).

## Debug menu / cheats
- `Controls/default_controls.cfg` has binds `cheat_menu = Key.Tilde`, `cheat_log = F11`, `cheat_hud = F10`,
  `cheat_noclip = F9`, `cheat_reload_assets = F8`, `cheat_speed_up = Z`, …
- In the exe the `cheat_*` strings are used **only** by static initializers of global strings (`0x90640…0x907c0`) and
  their destructors — the handling code is **stripped from release**. No cheat strings (god mode, win mission, money…).
- Leftover infrastructure: debug object (ctor `0x717fb0`, loads `UI/debug.me`, font `debug_mono`) always created
  (`0x7e1d1c`, stored at framework `+0x68`); base `imf::DebugMenu` (vtable `0xbc19d8`) is used only by
  `imf::DLCDebugMenu` (vtable `0xbc13b8`).
- Conclusion: there is no hidden cheat menu to enable. Built our own instead: CheatMenu mod + GUI window
  (MODDING.md → "Cheat menu").

## Mod/DLC system
- `imf::ModHandler` → `imf::DesktopModHandler` (created at `0x7f84a0` when `Bundle/Core` is mounted).
- Mods are created from `Definitions/dlc.xml` (`0x719d00`: "Created mod(s) from {} DLC definitions"). Format
  (commented example in the file): `<DLC Name=…><ModId>GUID</ModId><NativeDLCId>…</NativeDLCId>
  <StrictSaveCompatibility>true</StrictSaveCompatibility></DLC>`.
- `0x7e8710` — mod activation ("Can't activate non-existent mod {}!"), `0x71a670` — mounting ("Mounting mod {} at
  location {} as bundle {}..."). DLC ownership check / location source not researched — not needed, we rebuild `Game.pak`.

## Battle speed (`turbo` patch, `tools/re/exe_patch.py`)
- `0x480a10` — per-frame tactics world update (`rcx`→`rsi` = world, `rdx` = game state, `r8` = &dt). Computes the time
  scale (1.0; in slow-mo interpolates to `Multiplier`), writes it to `game+0x1b70` (`0x480b77`), 0 when paused; then
  `dt * game[0x1b70]` drives the whole simulation (animations, movement, projectiles).
  Also read `+0x1b70`: `0xc26c8` (main loop), `0xc3b0f`, `0xc8c7f`.
- `imf::TimeSimulator` (0x20 bytes): `+8` world, `+0x10` slow-mo multiplier, `+0x14` duration, `+0x18` elapsed.
  Cached in world: `world+0x4b0`. Start slow-mo: `0x151ed0(sim, mult, duration)` (death — `0x430600`, hat — `0x4647a0`).
- World: systems at `world+8+idx*8`; camera index — static `0xea18e0` (set in world ctor `0x47e720`).
  `IsCameraSequenceActive` = `camera+0xac || camera+0xdc`.
- Game state: current faction `game+0x1ef8` (int index), faction names `game+0x1ee0..0x1ee8` (32-byte `std::string`s);
  player — `"cowbots"`. `IsCutsceneSkipRequested` = `game+0x1ce8`.
- Sequences (`imf::Sequence*`, 34 classes): `SequenceSimulator` (0x38 bytes, system index — static `0xe9fbbc`, update
  `0x57bb10`) holds at `+0x10` a pointer to vector<unique_ptr<Sequence>>; only the FIRST (current) is processed per frame.
  `Sequence`: `+8` Segment, `+0xc` Flags (`DisallowGameActions=1`, `CutsceneSkippable=2`, `SingleSkippable=8`,
  `Letterbox=0x10`, `CameraTargetPanCentered=0x20`, `CameraTargetPanOnScreen=0x40`, …, `Done=0x40000`);
  vtable[1] = GetName. `SequenceWait`: timer `+0x68`.
  vtables: EnemyIntro `0xb9edc8`, TurretIntro `0xba3388`, Reinforcements `0xb9e870`, Conversation `0xb802b0`,
  IntermissionCutscene `0xb9e640`, PlayMovie `0xb803b8`, Victory `0xb9e8e0`, Defeat `0xb9e558`,
  Projectile `0xb9e7e0`, CameraPan `0xb80218`, ScriptedCameraPan `0xb80378`, Generic `0xb802f8`, Wait `0xb943a8`.
- The "camera show" flag (`camera+0xac/+0xdc`) is set both in cutscenes and while showing your own shot's result —
  useless for choosing speed (patch v1 sped those up ×6).
- Timings in data (`game_constants.xml`): `IntroCameraLingerTime` 0.4 / `IntroCameraLingerTimeFinal` 0.5 (camera linger
  on new enemies), `ProjectileCameraLingerTime` 1.0, `ProjectileCameraPanTime` 0.3.
- `turbo` patch (v2): new section `.swh2` (RX, 4 KB, VA `0xf2a000`, appended to the file; NumberOfSections and
  SizeOfImage updated), the write at `0x480b77` → `jmp` there. Logic: current sequence is a cutscene (flags `0x12`) /
  Conversation / IntermissionCutscene / PlayMovie / Victory / Defeat → ×1; EnemyIntro / TurretIntro / Reinforcements →
  `×intro`; else a non-`"cowbots"` turn → `×enemy`; else ×1.

## Quick start (QuickStart mod)
- Logo movie: `LogosSystemState` (vtable `0xb948a0`), Update `0x279840` (slot 4) plays movies from a 1-entry table
  (`0xb77420` → `Movies/logo_thunderful`, file is loose `Bundle/Core/Movies/*.webm`); when index `[this+0x18]` reaches the
  count — `0x2799c3`: `new MainMenuState` (0x1d8 bytes, ctor `0x5ecab0`, 4th arg r9b → `[this+0xa1]`, here 0) and state
  switch. Patch: `cmp rax, 1` (`0x279894`) → `cmp rax, 0`. **Works.**
- Auto-load (NOT done): `MainMenuState` (vtable `0xbb5588`), method 8 = `0x5eddd0`; at its end:
  `if ([this+0xa0] || (byte [0xea52a7] && ![this+0xa1])) [this+0xa0] = LoadingGame(this)` (`0x5eebe0`, log "Loading game":
  profile `Session.CurrentProfile` (settings.xml) = last slot, profile state check `[0xea5178 + idx*0x108] == 1`, queues a
  task via global `[0xea1ba8]`->vt[1] and `[this+0xa2] = 1`). Flag `0xea52a7` is never written in release (only reader is
  this check). Verified in game: method 8 runs ONCE on menu entry; calling the load there → black screen forever; an
  "on the N-th call" counter never fires. Needs a point called every frame of the main menu (its Update), or a later load call.

## Load Checkpoint restore points (`no_checkpoints` patch)
- `GameConstants.SaveRestorePoints` (`game_constants.xml`, default 2) parsed at `0x5b3808` → field `+0x84` of global
  constants (`[0xea19d0]`). Saving a point (`0xc6c50`) first does `while (deque.size() >= SaveRestorePoints) pop_front()`
  for several queues (`state+0x580/0x5d8/…`) — **0 would pop an empty queue**; minimum via XML is 1 (turn-start rollback stays).
- `bool HasRestorePoint(state+0x4b8)` = `0xc0f80`. Callers: the load itself (`0xc64e0`, mode 3 = restore point), pause
  menu `system_load_restore_point` (`0x1bd2d7`: `button.SetEnabled(HasRestorePoint())`, button `menu+0xe8`), objective
  fail popup (`0x3ac704`: false → text `popup_objective_fail_cannot_load_restore_point`, map only).
- Patch: `0xc0f80` → `xor al, al; ret` (3 bytes). Button greyed, popup without rollback, load impossible.
- Saving in a mission: `0xccc00` (virtual method of game state; "Not safe to save right now, postponing…") calls
  `0xc6c50` — i.e. **every save = a new restore point**; save request — `0xcc640` ("saving is disabled… disableSave
  cheat"). Lua `SaveCheckpoint()` (tactics, `0x3273f0`) is different: request at `state+0xf08` → `0xcfb10`; the fail
  popup loads those checkpoints itself (`0x3ac69d`, `+0xf68`).

## Options menu (mods in Options → Game, 2026-11-27)
- Item texts are string ids (`ui_option_*`, `Language/*.csv`), values are keys of `Definitions/settings.xml`; the game
  saves them itself to `%APPDATA%\Thunderful\SteamWorld Heist II\settings.xml` (incl. new keys from the pak's settings.xml).
- `OptionsMenu::BuildCategory(menu, category)` `0x58fae0`: switch on category @ `0x58fb69` (`test edi, edi; je 0x5904a4`):
  0 = Game (`0x5904a4`), 1 = Audio (`0x5901a9`), 2 = Graphics (`0x58fd53`), 3 = Controls (`0x58fbce`), 4 = Language.
  Common exit `0x590e63` (`lea rcx,[rbp-0x30]; call 0x97af0`); "Game" has early exits there too (mouse @ `0x590960..996`).
  rsi = menu throughout; `[rsp+0x20..0x80)` free scratch.
- Items (string_view = {ptr, len}): `AddSlider(menu, group, &key, &label, &hint, optional<float> step)` `0x592720`
  (template `options_menu_slider_item`, value 0..1, clamped; step by value: float + "has" byte, e.g. 0.05),
  `AddCheckbox(…no step)` `0x5913f0`, choice list `0x591c10` (cursor), language headers `0x594390`.
  group (edx) — 0 for Game, 1 audio, 2 graphics.
- `Settings::GetFloat(settings, &key) → xmm0` `0xefaa0`, settings = `[0xe9fbf0]` (mutex + hash; the game calls it too).
- Implemented in the loader: `SWH2.Core/Modding/GameOptions.cs` (`ctx.Options`), code in the shared `.mods` section
  (`ExeImage.Alloc`: exe header has room for only 2 new sections); codegen — `SWH2.Core/Core/X64.cs`. Turbo reads its 3
  sliders every frame in a prologue before its hook.

## Save slots (3, hard-coded)
- Files: `%APPDATA%\Thunderful\SteamWorld Heist II\<steamid>\Save000\savegame_{:03d}.dat` (+ `.backup`) — name formatted
  from the index, the format itself is not tied to the slot count.
- Global pointer to the slot profile array `0xea5178`, element `0x108` bytes; allocated at `0x563760` (`new 0x318` =
  3×0x108, `mov edx, 3` — element ctor).
- Literal 3 in loops: slot loading `0x561ae0` (`cmp r14d, 3` @ `0x561d20`), menu build `0x5f0370` (`cmp ebx, 3` @
  `0x5f0d4e`, per slot `0x5f12d0(this, &slots[i], i)` — finds widget `main_menu_profile_slot`), `0x5ed2e0` ("any save
  exists", `cmp rcx, 3` @ `0x5ed3cc`). Other `cmp [..], 3` / `mov edx, 3` in `0x5626f0`/`0x562a20`/`0x5eebe0` are log level
  checks (`gs:[0x58]`) and logger args, not slot count. Other code takes the slot by index (`Session.CurrentProfile`,
  getter `0x561e10`, setter `0x561d70`). **But the getter clamps the index to 0..2** (`mov eax, 2; cmp edi, eax; cmovl` @
  `0x561f23`): without patching it slots 4+ are created but every save goes to slot 3 (found in game).
- Menu: `UI/ui.me`, panel `save_slots_list` (flow-vertical); the three `Instance`s in the markup are editor preview only —
  code clears the panel (`0x74d400`) and creates a button per slot from template `main_menu_profile_slot`
  (button 140 + gap 50, screen 2160 rows).
- Implemented in `Mods/MoreSlots` (7 patches; at 7+ slots buttons 100 + 20).

## Multiplayer: tactics internals (2026-11-27)
Details and plan — [MULTIPLAYER.md](MULTIPLAYER.md). Short:
- `ActorSimulator` (`actorsimulator.cpp`): `RequestAction(sim, actor, actionIndex, Target*, flag)` `0x38b9b0` (20 call
  sites: player, AI, Lua; `Target` = `std::variant` of 6 simple types — MULTIPLAYER.md, "Command"), execution `0x391e30`
  (ActionStarted event + "Pre-simulating outcome"), queue update `0x3896d0` from `0x480a10`.
- `PlayerTurnSimulator` (`playerturnsimulator.cpp`, `0x455eb0`…): bot/action selection, confirm by target type `0x458780`.
- Aim: `TacticsTargetUI` mode `0x608da0` (every frame), angle `actor+0xe0/+0xe4`, sight line `actor+0xf8`
  (`0x376e30`/`0x377290`) — history/MULTIPLAYER_LOG.md, "The other player's aim".
- AI: order executor `0x43be40`. `OutcomeSimulator` (`outcomesimulator.cpp`): `0x455060` runs `0x480a10` with fixed step
  `System.UpdatesPerSecond` (1/60) on a copy of the state.
- RNG — Marsaglia MWC, one per game: `[0xea1b98]` → `{z, w}`, seeded from time at startup (`0x7e11a0`).
- Lua callbacks: name table `0xb785d8`, world event subscription — `0x470ec0`.
- Input: all gamepads polled in one loop `0x7f4d18`, SDL events — `0x7f9520` (Coop mod, `native/swh2coop.c`).
