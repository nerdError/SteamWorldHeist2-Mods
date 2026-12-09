Bars / subs / roaming hub scenes (interiors) and the scene swap inside IngameSystemState; from export decomp (no live Ghidra), rva = Steam.

## Scene model
- No separate "interior" class. An interior (bar, shop, sub, `_roaming_NN`) is a TACTICS level: a TacticsWorld (ctor `TacticsWorldCtor` 0x47e720) at IngameSystemState+0xc0 (GameState BattleLevel) started with a MissionData of a "roaming/bar" mission. The world map is the other level (+0xe8 MapLevel, WorldMapSimulator). (M)
- IngameSystemState +0x110 LevelKind: 0-1 = tactics level active (0 normal, 1 = pending-exit timer), 2-3 = world map (3 = bar entry requested, waiting fade timer). Timer triple +0x160 start, +0x164 length, +0x168 elapsed (GameUpdate 0xc2080 adds dt to +0x168; fires when elapsed >= start+len). (M)
- Interior-only sim: `imf::FreeRoamSimulator` (vtable 0xba4300, member of TacticsWorld, ~+0x340; ExitToMap path calls its 0x43f940). Game constants: RoamingEntity / RoamingEntityName / RoamingDoorOpenDistance / ShowQuestPointersInRoaming (GameConstants 0x5b3620). Roaming player entity = TacticsWorld+0x1ed4 (the SelectedActor id). (M)
- Lua mission API: Get/Replace/StopRoamingEntity (0x329a50/0x329a80/0x329da0), SpawnEntity 0x31f540, ExitMissionToWorldMap, ExitMissionToHomeBase; "EnterRoamingMission/LeaveRoamingMission" are barks/trigger names (list 0x73930). Normal pickups in roaming: loot every entry (string at 0x444100).

## Map -> bar (world-map hub with BarMission)
1. Map hub entity (`wm_hub`, def property `BarMission`; error string "World map hub with invalid or missing bar mission definition") -> `EncounterSpawnA` 0x69f3b0 reads it. Clicking the hub: `MapUiBarEntry` 0x6ef58f -> `FireSignal(MapScene+0x548)` (never StartEncounter: it errors "Tried to start a bar/roaming encounter directly").
2. Listener `BarEntryListenerThunk` 0xd7d30 (vt 0xb7e6c8) -> `BarEntryEnter(state, 0)` 0xcbdf0: LevelKind 2 -> 3, sets fade timer (+0x160/0x164/0x168, length CursorOffset+0x8c4). Also bails if map sim has a fade >0.
3. GameUpdate: when LevelKind==3 and timer elapsed -> `BarEntryEnter(state, 1)`: map-sim reset (0x6d3310 on +0xf0), `c7b80`, clears MissionData+0x6f0; if MissionData names (+0x468/+0x488) equal state's (+0x178/+0x198) -> just returns to LevelKind 0 (same level); else MissionData from `cb850` + `MissionDataResetKeepCrew` 0xca280 + `c34c0` (release) -> new IngameSystemState (`IngameSystemStateCtor` 0xc1390 + `SystemTransitionToState`) with the bar mission. (M: the equal-name branch is (G))
## Bar -> map
`ExitMissionToMapListener` 0xca680 (lambda for the ExitToMap signal, MapScene/TacticsScene+0xd88; Lua ExitMissionToWorldMap = `SignalEmitBool(scene+0xd88,1)` 0x151760): ignored if already exiting (+0x528) or `FUN_14048b0b0` (cutscene/blocked); builds a MissionData for the map return from state+0x300 data, sets +0x528=1 (exiting), +0x530 = bool arg, timer +0x580 start/+0x584 len(CursorOffset+0x8c8)/+0x588 elapsed. GameUpdate: while +0x528 set it advances +0x588; when elapsed -> `MissionDataResetKeepCrew(state, req, +0x530)` -> state re-created on the map. A mission with MissionData+0x510 != 0 goes via `cb6b0` instead. (M)
=> to make a peer leave: call `SignalEmitBool(scene+0xd88, 1)` on its tactics scene (what 29_interior.c InteriorExit does) - V.

## Player movement + animation
- `FreeRoamInput` 0x43fb20 (was s_move_right): per frame reads input actions move_up(0xba4230)/move_down(0xba4220)/move_left(0xba4248)/move_right(0xba4238) -> dir vec2, player = TacticsWorld+0x1ed4 component; or click-to-walk target (param_2+0x90). `FreeRoamMove` 0x440ec0 (sim, entity, dir): camera-follow target, picks next nav-graph node (0x441300) of TacticsWorld+0x1cc8 graph and queues a path in TacticsNavigationSimulator (0x46bb80/0x46a5a0/0x46dba0/0x46b030). So position is driven by the nav/path simulator, not directly by the input. (M)
- Animation: Lua `AnimationInput(entity, inputName, bool)` 0x320cb0 = `AnimInput` 0x565890(animStore = `AnimStore` 0x27ee00 = world+0x1c48, component, 16-byte name key, bool); silently returns if the entity id is in world+0x1ca8..0x1cb0 list. This IS the C++ API (Component lookup in the animator store). Input name set not found in exe strings ("moving" at 0xb8a250 belongs to bark-trigger list 0x73930, not the animator) -> Coop's `AnimationInput(g,"moving",bool)` is unverified (G); real names live in animations.xml/entity defs.
- Facing: Lua SetEntityDirection; PositionComponent +0x18/+0x1c heading (map) - tactics likely same (G).

## Spawning extra actor
- Lua `SpawnEntity(def,pos,dir,name)` 0x31f540: `BaseEntitySimulator` spawn 0x571330(sim,&id,pos,dir,scale) then `MapSpawnActivate` 0x5715d0, name via 0x5717c0. Same path in tactics and map, so the Lua ghost (crew_captain) is the proper route; native route = 0x571330 + 0x5715d0 (map has 0x6bcec0 wrapper). NPC anims come from the entity definition's AnimationComponent (animator state machine), no extra setup. (M)
- Label / bark: Lua `SpawnWorldText(entity, textDefName, textKey)` 0x32a230 -> `CreateWorldText` 0x586570 (WorldTextSimulator, tactics sim; WorldTextUpdate 0x5868a0; log string "CreateWorldText specified at entity"). Uses WorldTextDefinition (e.g. worldtext_speak_important, fades ~2.8 s) and stacks lines on a per-entity list (+0x84 offset by def height 200). Persistent label = respawn periodically (as C.ghost does) or a def with no Fade (WorldTextComponent errors on Fade<0). (M)
- World-map partner label: NOT found; Coop native/Lua spawn nothing labelled on the map (18_map_follow/20_map_spawn handle position/spawn only). The map's own labels are the flexui widgets (coop_owner_label_N is the battle portrait, 01_state.c). Open.

## Coop hooks
- Enter: guest follows `mapmission`; interior starts via MissionTick (29_interior.c). Exit: SignalEmitBool(scene+0xd88,1) - correct per ExitMissionToMapListener (guards: +0x528, FUN_14048b0b0 cutscene -> retry as InteriorExit does).
- Hook point for peer-forced entry: `BarEntryEnter` 0xcbdf0 (state,0) rather than MissionTick, to get the same fade/save path (G).
- Ghost: keep Lua SpawnEntity; check animator input names from the crew_captain animation def; for a persistent label use SpawnWorldText with a custom WorldTextDefinition (no fade) instead of re-spawning.

## Open
- Animator input names for walking; how nav path follow drives them. FreeRoamSimulator offset in TacticsWorld. +0x160/164/168 vs +0x580/584/588 timers exact semantics. Map label drawing. Meaning of equal-name branch in BarEntryEnter(1). Scene-kind values beyond LevelKind 0-3.
