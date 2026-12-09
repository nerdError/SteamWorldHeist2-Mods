World-map loot/encounter entities and how they persist across leaving the map (bar/mission/sub) and returning.

## Model
- Loot pickup = "encounter" entity (type 2, mission = type 0) on the map; enc = {Entity* (+0 int id), Definition* (+8 byte type)}. Map entities live in BaseEntitySimulator (mapSim+0x330) with component tables; `MapScene+0xce8` = EntityIdCounter (ids are plain ints, per-process allocated). (M)
- Encounter sim = mapSim+0x340 (`WorldMapEncounterSimulator`, vtable 0xbbc3e8): sim+0x10 = MapScene. Update `MapEncounterUpdate` 0x69c3e0 -> `EncounterSpawnA/B/C` 0x69f3b0/0x69fc90/0x6a1290 (EncounterSpawnC first destroys every id in MapScene+0x1080 via MapDestroy, then respawns from the map-def placements MapScene+0xd60..0xd68). (M)
- No explicit "taken" flag. Taken == entity no longer exists in the world; persistence is the whole-world blob.

## Persistence (the important part)
- Leaving the map (BarEntryEnter 0xcbdf0, MissionDataResetKeepCrew 0xca280 = mission start, SaveInMission 0xccc00, 0xc2b60, 0xcb780) calls `SaveWorldMapData` 0xc7b80: writes MapDataSave 0x6d60a0 (FOW, +0x1080 id vector, def refs) + BaseEntitySimulatorSave 0x570960 (all entities) + Lua state, into blob [[IngameSystemState+0xa0]+0x6e0 .. +0x6e8]. (M, from calls + tail of 0xc7b80)
- Returning: `LoadSavedWorldMapData` 0xc7f30: builds WorldMapUI (MapUiCtor 0x6eb6a0), then if blob exists: MapDataLoad 0x6d63c0 -> BaseEntitySimulatorLoad 0x570b30 -> script load 0x6ce470 -> `MapLoadSpawner(sim,1)` 0x6bc4c0; no blob: `MapLoadSpawner(sim,0)` builds from definitions. Then ReputationSpawn init (0x69b6f0 path). (M)
- => guest bug (COOP_STATUS 8): guest's blob was saved when it LEFT; it restores loot the host took meanwhile. Entities exist for sure once 0xc7f30 returns (all loaded synchronously inside it).

## Pickup chain
1. WorldMapUI 0x6ef4b0 -> `StartEncounter` 0x69e2d0(encSim, enc). Type 2: looks up def table (MapFind DAT_140eaf860 by comp name enc+0x118), entry = [def+0xd0] + idx(enc+0x138)*0x178 + 0xc0.
2. `MapLootPickup` 0x6a2870(encSim, entry, name, lambda): GiveLoot 0x13f410 (contents via `MapLootRoll` 0x6a2500, RNG draw), floating text "Textures/TextItems/money|bounty", fires script "wm_picked_up_loot".
3. Completion lambda `MapLootDestroyLambda` 0x6a54d0: `LootEntityDestroyStep` 0x2a0660 (component cleanup on [[sim+8]+0x10]+0xa88) then `MapDestroy` 0x5716b0(entitySim, id) (deferred, flushed at the next map update). Entitysim = FUN_1400d4d80([encSim+8]).
- Guest "remove without giving": call MapDestroy(entitySim, id) only (what 20_map_spawn.c already does for mapgone). Not 0x69e2d0 (would roll+give). Persisted automatically at the next SaveWorldMapData.
- Roaming/mission loot is a different path (mission Lua), not in this blob.

## Coop hooks
- Run the replay as a post-hook of `LoadSavedWorldMapData` 0xc7f30 (return), not a timer: entities, hash set +0xdd8 and spawned ids are complete there. Also fire it for the no-blob path (same function).
- Replay input: host loot list (place xy+depth, as `maploot` lines, or ids). Lookup by place: `EncounterAt` 0x69cf30(encSim,xy,depth); then MapDestroy its entity. If found none -> already gone, fine.
- Host keeps a "taken since guest left" list: append at HookStartEncounter (type 2), clear when guest map-entry replay done.
- Entity id equality across PCs is NOT proven: ids come from the per-process counter MapScene+0xce8, but the blob restores saved ids and fresh-built maps spawn in definition order, so equal if both load the same synced save (G). Place-based lookup is safe; log host id vs guest EncounterAt id to verify.

## Current mission after StartEncounter (ARCH open Q)
- StartEncounter type 0 -> LoadoutStatePush 0xef460 -> SetupConfirm 0x6a52a0 -> MissionRequest signal -> MissionStart 0xc97f0(state, req): builds a mission descriptor (FUN_14010e270(out, name, [state+0xa0]+0x18)), queues it into state+0x300 (+0x528=1), then `MissionDataResetKeepCrew` 0xca280 saves the world blob first (0xc7b80), stores descriptor into MissionData (`c2fb0([state+0xa0]+0x4b8, desc)`, `[[state+0xa0]+0x510]` tested as "mission active") and switches state (`IngameSystemStateCtor` + `SystemTransitionToState`). So: current mission = MissionData ([IngameSystemState+0xa0]) +0x4b8 (G), sub-level object at state+0xc0. (M for flow, G for +0x4b8)

## Open
- Verify entity id equality host/guest (log).
- Does loot respawn on map re-entry when no blob exists (MapLoadSpawner(sim,0) rebuilds all placements; loot flagged "looted" in def?); the SpawnIfLooted flag lives on MasterLoot (mission side).
- Meaning of 0xd10 sequence list and MapScene+0xdd8 set exactly.
