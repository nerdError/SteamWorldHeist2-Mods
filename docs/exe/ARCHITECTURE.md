# Exe architecture map (thin) — Steam RVAs

How the game is put together, subsystem -> key classes/functions. Names = `symbols.tsv` (grep there for notes);
struct offsets = `fields.tsv`. Static analysis of the Ghidra export (stage 4 of `docs/plans/exe-re.md`); (M) = medium
confidence, (G) = guess. Prose detail per subsystem: `docs/EXE_NOTES.md`, `docs/MULTIPLAYER.md`, `docs/MULTIPLAYER_MAP.md`.
Per-subsystem detail (stage 5): `docs/exe/SUBSYSTEMS/` (conversations, interior, setup, maploot, turns, inventory, tactics, worldmap, save).
Engine namespace `imf::` (framework/code/...), game code `code/...` (source paths: `sources.tsv`).

## 1. Main loop + app states
- `CrtEntry` 0xa065fc -> `AppMain` 0x7f3780 (Steam restart check, `imf::SDLSystem` ctor 0x7f8000; vtable 0xbcae98 :
  `imf::System` 0xbc9508; slot 3 init 0x7f8a30, slot 6 `SdlEventPoll` 0x7f94e0).
- `SystemRun` 0x7e35b0: settings `System.UpdatesPerSecond/MinFramesPerSecond/MaxBackgroundFramesPerSecond/BusyWait`;
  first state = Logos, or MainMenu when byte 0xea52a6 set (QuickStart). Fixed-timestep accumulator: `SystemTick`
  0x7e2f60 per step (TaskGlobal pump, audio 0x80e520, timers 0xea6c28, current state vtable update), then render
  0x7a1a60 with interpolation alpha; render lists double-buffered (System qword 0x18/0x19).
- App state = single pointer `System+0xc8`, no stack. `SystemTransitionToState` 0x7e4f90 swaps it and deletes the old.
  Base `imf::SystemState` 0xbc2888 (+8 System*), `imf::SystemStateWithLoadingScreen` 0xbc29b0.
- Only 3 concrete states: `imf::LogosSystemState` 0xb948a0 -> `MainMenuState` 0xbb5588 (`MenuUpdate` 0x5ee040,
  `LoadingGame` 0x5eebe0) -> `IngameSystemState` 0xb7ea50 (size 0x5b0, ctor `IngameSystemStateCtor` 0xc1390 with mode
  0/2/3; slot 3 `GameInputPass` 0xc1ca0, slot 4 `GameUpdate` 0xc2080, slot 1 draw 0xc3fc0).
- World map, tactics mission and bar/hub are NOT app states: they are sub-levels inside IngameSystemState
  (+0xc0 sub-level (M), +0xa0 shared game data). Mission start/end re-creates IngameSystemState via
  `SystemTransitionToState` (callers 0xc2b60, 0xc73b0, 0xc7410 Checkpoint, 0xc7800, 0xc9380, 0xca280, 0xcb780, 0xcd030).
  GameState: +0xb0 Mode, +0xc0 BattleLevel, +0xe8 MapLevel, +0x110 LevelKind (0-1 battle, 2-3 map).
- Open: sub-level class family + the swap inside Ingame; SystemStateWithLoadingScreen subclasses.

## 2. Entities, simulators, definitions (engine object model)
- Entity = id in `EntityStore` (entitysystem.cpp 0x742d10..0x743990): +0 ComponentStore* per component type id,
  +0x18 id map (record: component bitset, alive), +0x58 next id (never reused). `EntityStoreCreateByName` 0x742ea0
  (entity definition by name, MapDefMap 0xeb3560) -> `EntityStoreCreate` 0x742db0 (adds the definition's components).
  `EntityStoreFind` 0x743140, `EntityExists` 0x7433e0, per-frame `BaseEntityUpdate` 0x743480 (deferred destroy).
- Simulator = system object (`imf::Simulator` 0xb80788, `SimulatorCtor` 0x121410, {vtbl, +8 world}). A world holds its
  simulators by type id (function-static ids from `SystemTypeIdCounter` 0xe9fbb0) at world[idx+1], plus cached slots.
  Tactics: `TacticsWorldCtor` 0x47e720 builds all (slots world[0x61..0x7b]: 0x65 Sequence, 0x66 Camera, 0x6a Turn,
  0x6b EnemyTurn, 0x6c PlayerTurn, 0x79 WorldText). World map: `WorldMapSimulator` ctor 0x6d1c50, subs at +0x308...
  Families: common/simulators (BaseEntity, Position, Day, Bark, Sequence...), tactics/simulators, worldmap/simulators.
- Definitions: each `Definitions/*.xml` has a static initializer building a global `imf::DefinitionTable<T>` via
  `DefinitionTableBaseCtor` 0x7c9580 (root/item element, key attr `@Name`, path, phase) into `DefinitionRegistry`
  0x7c9500. `LoadDefinitionsPhase` 0x7cc530 -> `DefinitionTableLoad` 0x7c9760 per table (entities.xml last);
  DLC overlays `DlcDefsLoad` 0x719d00. Per-type parser = vtable slot 1 (`vt_imf_<X>Definition_1`). Name lookup
  `MapFind` 0xbad10 (FNV-1a).
- Open: DefinitionTable<T>::Get; component type id registration.

## 3. Lua <-> C++ bridge
- Lua 5.4 statically linked (0x85xxxx-0x87xxxx). One `LuaState` wrapper (0x78 bytes) per scene, made by
  `LuaStateCreate` 0x274c50 (+ `RegisterBaseLua` 0x5e8910 -> `Core:Lua/System/system.lua`):
  tactics = `TacticsScriptSimulatorCtor` 0x470ec0 (RegisterCommonLua 0x26f2f0 + RegisterTacticsLua 0x32a700 +
  tactics_common.lua + mission script; wrapper at sim+0x20); world map = `MapLuaLoad` 0x6cd4e0 (RegisterWorldMapLua
  0x6735e0, worldmap_common.lua, worldmap.lua). Binding list: `docs/LUA_API.md`.
- `LuaRunFile` 0x276f60 -> `LuaLoadScript` 0x276a50: each script gets its own env table (`__index` -> globals) = the
  sandbox (`docs/EXE_NOTES.md` "Lua environment and sandbox").
- Every C++ -> Lua call runs as a coroutine, resumed by `LuaResumeThread` 0x2752c0 (15 callers): tactics OnXxx event
  dispatchers 0x479ca0..0x47d680 (+ `TacticsEventStartCoroutine` 0x477400), map dispatcher 0x6cf0d0, script queue
  `QueueScriptCall` 0x13c0b0 -> `ScriptQueueProcessEntry` 0x13c790 -> `ScriptStartCoroutine` 0x13cad0 ->
  `ScriptResumeSequence` 0x13cea0.
- Waits: `Lua_Wait` 0x26e4f0 registers the thread in the scene sequence list (SeqSystem 0xd4090) and yields; the
  SequenceSimulator (`SequenceUpdate` 0x57bb10) resumes it via 0x13cea0 (M).
- Open: lua_yield call site; 0x5e8550/0x5e8730.

## 4. Tactics (mission) frame — what Coop syncs
- `WorldUpdate` 0x480a10 = per-frame driver, fixed order: `DoneCheck` 0x483b40, `BeginFaction` 0x4845d0, ActorSimulator
  update 0x3896d0, `PtsUpdate` 0x456580, `TurnManagerSwitch` 0x4840a0, `EnemyTurn` 0x43ac30, `AiStep` 0x4487b0,
  0x4545f0 (?), 0x435eb0 (?).
- Turns: `RoundStart` 0x483c00 -> `BeginFaction` -> DoneCheck / TurnOver 0x484c60 / FactionDone 0x484f60 -> switch.
  Enemy turn -> AI order executor 0x43be40; player turn = PlayerTurnSimulator 0x455eb0/0x456580/0x458780.
  TurnManager+0x18 = TurnState (round, faction list).
- Actions: `RequestAction` 0x38b9b0 -> queue Actor+0x1b8 -> ActorSimulator update -> `ActionExecute` 0x391e30 ->
  ActionStarted signal (events+0x1688). AP 0x390930, SpendAction 0x390a90, EndActor 0x390e20. `imf::Action` vtable
  0xb94930, 36 subclasses 0xb94b08..0xb95200 (Move 0xb95058, FireWeapon 0xb95238, Melee 0xb95190, Jetpack 0xb95090,
  Wait 0xb94fe8); slot 1 execute (M, `MoveAction_Execute`), slot 4 bool done.
- Simulator vtables: Turn 0xba63a0, PlayerTurn 0xba5100, EnemyTurn 0xba41d0, AI 0xba4a00, Actor 0xb9f658, Mission
  0xba0728, Outcome 0xba4bf8, Projectile 0xba5410, Nav 0xba5470, Spawn 0xba2330, Damage 0xba3d20, FreeRoam 0xba4300.
- Mission state blob (restore points) = `TacticsSceneSerialize` 0x48cbb0.

## 5. World map
- `WorldMapSimulator::Update` 0x6d3350; sub-sims (fields.tsv): Player +0x338, Encounter +0x340, Day +0x358, Fow +0x360,
  Quest +0x378, Enemy +0x3b8; others: Entity, Script, Behavior, Cordon, Music, ShipAudio, Tutorial.
- Player entity id MapScene+0xe18, position PositionComponent+0x10/0x14. Sailing `MapSailingStep` 0x6c5630.
- Mission start: `EncounterAt` 0x69cf30 -> `StartEncounter` 0x69e2d0 -> loadout 0x6a4d70 -> `SetupConfirm` 0x6a52a0 ->
  MissionRequest signal MapScene+0x488; bar/roaming signal MapScene+0x548.
- Map state blob = 0x6d63c0 (`MapDataLoad`, save+load), `LoadSavedWorldMapData` 0xc7f30.
- Open: where the current mission lives after start.

## 6. Save / load
- Slots `ProfileStates` 0xea5178 (3 x 0x108: state, file name, summary, crew). `LoadSlots` 0x561ae0 -> `SaveFileRead`
  0x561710 (`.dat.backup` fallback); `DeleteProfile` 0x561f70. Code in gamesessionhandler.cpp 0x561xxx-0x564xxx.
- `SaveToSlot` 0x562a20: bytestream = magic (0xbac004) + version 1 + CRC32 + `PersistentSerialize` 0x55c8c0 +
  achievements 0x70d120; `SaveFileName` 0x5639c0 (`savegame_{:03d}.dat`); `SaveWriteTaskSubmit` 0x563b20 (inline on
  main thread, else TaskGlobal) -> `SaveFileWriteTask` 0x563110; `SaveWaitResult` 0x5626f0.
  Callers: SaveInMission 0xccc00, map checkpoint 0xc7800, 0xc2b60, 0xca280, 0xcb780, menu 0x5eea50.
- Persistent (persistent.cpp 0x557500-0x55c8c0): +0x260 inventory (`InventorySerialize` 0xdc280), +0x4b8 restore
  points (M). `PersistentLoad` 0x55b9b0, outset setup 0x557500, ship 0x11f920, quests 0x11cd50. Primitives
  `ByteStreamWrite` 0x98d80, `ByteStreamWriteInt` 0x98f60, `WriteDefRef` 0xb50c0.
- Checkpoints: tactics restore points 0xc6c50/0xc0f80/0xc7410, map save 0xc75b0 / load 0xc7800; Lua SaveCheckpoint
  0x3273f0; autosave `GameUpdate` -> `SaveSafeCheck` 0xcc360.
- Open: save dir path builder (`%APPDATA%\Thunderful\SteamWorld Heist II\...`), meaning of 0x10aba0/0x10e580.

## 7. UI
- Data: Menu Editor XML `UI/ui.me` (+ debug.me). `imf::flexui` Panel vtable 0xbc38c8 (`FxPanel_Deserialize` 0x74e7d0
  reads .me props); Button 0xbc3210, Label, ProgressBar, ScrollPanel, ScrollBar, Slider derive. Panel: +0x290 parent,
  +0x2c0 flags (bit 2 hidden, 0x20000000 layout dirty), +0x3c8 children.
- Screen (fxscreen.cpp): `FxScreen_SetSizeSafeArea` 0x75dcc0, `FxScreen_UpdateScale` 0x75dba0, layout pass 0x75dfb0,
  `FxScreen_CollectPanels` 0x75e270, `FxScreen_HitTest` 0x75d9e0, input routing 0x75e330/0x75e900/0x75e670 (focus G).
  UiContext fxuicontext.cpp 0x762300..0x763410; input inputcontext.cpp 0x7bd3a0.., sdlinput.cpp 0x7f5540...
- Game UIs are plain structs (no vtable) that look up named panels and copy data in once on build (PauseUI 0x1bd600,
  LoadoutUI 0x1ab070, WorldMapUI 0x6eb6a0, shop 0x19fd50). No screen stack: per-UI shown flag; new screen = scene
  change 0xef460.
- Refresh is NOT event-driven: per-UI dirty bytes (item panel +0x78 set by SetItems 0x1910d0) or explicit
  populate calls (0x1a62d0, 0x1a46b0, 0x1a3410). `LayoutDirty` 0x7535b0 is geometry only. Coop: after a remote state
  change call the owning UI's populate/dirty.
- Open: global Screen/UiContext instance; button callback binding; gamepad focus.
