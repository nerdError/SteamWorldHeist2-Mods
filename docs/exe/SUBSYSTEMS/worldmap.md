# World map + quests + day (static; export only, no live)
"GameState" = object at QuestSim+0x10 = DaySim+0x10 (same big save-backed struct; fields.tsv calls it GameState).

## Flow
- Save load / map entry: `LoadSavedWorldMapData` 0xc7f30 -> `MapEnterRefresh` 0x6d3120 (UnlockDependentQuests 0x14cc20, QuestRewards 0x149320, QuestUpdate 0x1475b0, cordon refresh 0x696d00/0x698e80). Also 0x6d63c0 MapDataLoad, 0x6ce470 script state load, MapUi ctor 0x6eb6a0.
- Per frame `MapUpdate` 0x6d3350: ... DayUpdate 0x13a3d0, QuestUpdate, MapScriptUpdate 0x6cdc00, MapMoveUpdate 0x6bdc10, MapRegionCheck 0x6c5ab0, MapEnemyUpdate.
- Ship/sailing: player sim 0x6c8240 -> PlayerDepthInput 0x6c5f40; MapSailingStep 0x6c5630 (skipped by input pass when map menu open; calls PlayerDepthInput, 0x6cabc0, 0x6cb0b0); "map_next_depth" string is used by UI fn 0x6e9b10. Lua MoveWorldMapActorTo 0x6712d0 for scripted moves. MapPlayerEncounterTrack 0x6cabc0 mirrors current encounter/region into GameState +0x468/+0x488/+0x4a8.
- Launch: MapUi 0x6ef4b0 -> StartEncounter 0x69e2d0 (see maploot.md); mission start = MissionStart 0xc97f0 (MissionRequest, setup.md). Missing active mission -> "Active mission ({}) not found, returning to home base" (LoadActiveMission 0xc4560). Intermission cutscenes: ContinueOrStartMission 0xc2b60 (MissionData+0x510 set -> FindNextMissionAfterIntermission 0xcae10; defs from Definitions/intermission_cutscenes.xml via 0x75ba0).
- Result back: ExitMissionToMapListener 0xca680 -> MissionExitCleanup 0xcb980 (QuestUpdate, QuestDayRefresh 0x146e60, BeginDay 0x13bae0, cordon 0x698e80, map UI refresh 0x6ef720) ; tactics-side 0x4804f0 (from 0xc42d0) also runs QuestUpdate/QuestRewards/UnlockDependentQuests/DayBeginTrigger. SaveWorldMapData 0xc7b80 on every leave.
- Quests (questsimulator.cpp): defs in MapFind table DAT_140eaedb0 (-> array DAT_140eaed98, 0x10-byte entries); parse QuestParser 0x233190 (UnlockedBy, Objectives, LockMissions, LockAllMissionsExcept, Cordon, ItemRewards, OnUnlocked/OnCompleted, ActivateCompletedNormal, IsSkippable...).
  State: ActiveQuests hash map GameState+0x7f0, CompletedQuests set +0x820, activation list +0x850. Lua: Activate 0x26d5f0 -> ActivateQuest 0x149e20 then QuestRewards; Advance 0x26d560 -> 0x14b400; Complete 0x26d5c0 -> 0x14a770 (QuestSkippableCheck 0x11ca50, UnlockDependentQuests, QuestRewards); IsQuestLocked/Active/Completed 0x26d460/4e0/520 only look up via 0x11e240.
  Event-driven progress: `QuestSimulator` 0x1465d0 (sim, kind, name): kind 1 = mission finished (listener 0x147420), 2 = intermission cutscene (0x147490), 4 = day end (from DayBeginEndSequence 0x13a860). 0x14c310 evaluates objective type (log "objective #n of type...").
  Reward path: QuestRewards 0x149320 -> GiveQuestRewards 0x14b220 (LootUI; warns if already open).
- Day: DaySim+0x39 AdvanceDay / +0x38 EndDayPending; DayUpdate 0x13a3d0 -> TryEndDayUi 0x13a6c0 -> DayBeginEndSequence 0x13a860 (GameState+0xf8++ (not Day +0x1fc), hash-set insert +0xc18, QuestSimulator kind 4) -> BeginDay 0x13bae0 (EnemyRespawn 0x6a8240, QuestDayRefresh (string "OnDayBegan" 0xb81150 exists, no xref)). CanEndDay 0x13a520 blocks if quest flag 0x100 active.
- Outset (`outset: {}` 0x98120, Definitions/outsets.xml): OutsetDefinitionParse 0x2285a0 = initial save state template (GameDay, Resources, Items/Hats/Crew/Ship, CompletedQuests/Missions/Cutscenes/Tutorials, ExploredWorldMapPolygons, VisitedBars/Regions, CampaignState, BountyRegion). Applied by OutsetJobSet 0x55a4f0 / PersistentLoad 0x55b9b0.

## Open questions
- Who emits MissionSignal (MapScene+0x488) on arriving at a POI; where CompletedMissions list is appended (not found; look from QuestOnMissionFinished 0x147420 callers via vtables.tsv).
- Quest hash-map entry layout (stride 0x58 at +0x818) and objective counter location.
- 0xc2fb0, 0xc42d0, 0x4804f0 roles only inferred from call lists.

## Coop hooks
- One shared campaign = one GameState. Sync points: ActivateQuest/AdvanceQuestObjective/CompleteQuest (0x149e20/0x14b400/0x14a770) are the only mutators of quest maps from Lua; hook these to mirror quest state.
- Counter GameState+0xf8 (not Day +0x1fc; meaning open) via DayBeginEndSequence 0x13a860 (single choke point); guest can be forced to follow host by calling it / mirroring the day-end sequence.
- Guest map entry: reuse LoadSavedWorldMapData 0xc7f30 post-hook (maploot.md); it already triggers MapEnterRefresh, so quests/cordons resync there if the blob (+0x7f0/+0x820) was overwritten first.
- OutsetDefinition lists (CompletedMissions/Quests, VisitedBars) give a ready schema for a guest "join progress" snapshot.
