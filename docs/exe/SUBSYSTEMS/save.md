# Save / load (Steam RVAs; export refs decomp/rXXXX.c:line)
GameState = Persistent object (same as [DaySim+0x10], fields.tsv GameState).

## Files and slots
- 3 slots (0..2). Path per slot: `savegame_{:03d}.dat` (SaveFileName 0x5639c0) + `.dat.backup` (strings 0xbabf40/0xbabf60). Dir builder not found (platform handler `windowsuserdatahandler.cpp` 0x813220, unread).
- Active slot = Settings key `Session.CurrentProfile` (CurrentSlotGetter 0x561e10 clamps 0..2; SetProfile 0x561d70). Menu Continue = MenuContinueSlot 0x5f2820 -> SetProfile + LoadingGame 0x5eebe0.
- Slot table `ProfileStates` 0xea5178, 3 x 0x108 (state +0, name +8, summary copy +0x28.., crew +0xe0). Filled by LoadSlots 0x561ae0 (reads every slot via SaveFileRead 0x561710, falls back to `.backup`). Errors: "Failed to open save file: ", "Corrupt or no profile data found in save file: ", "Corrupt data found in profile " (r000a Catch@acbe6e), menu strings main_menu_profile_corrupt_message*.

## Write path (SaveToSlot 0x562a20, r0056.c)
1. ByteStream (FUN_1400c1040 init); magic tag + int version 1 (ByteStreamWrite 0x98d80 / ByteStreamWriteInt 0x98f60).
2. PersistentSerialize 0x55c8c0 (only caller; r0055.c:8083): SummarySerialize 0x55bf10 first, then tagged chunks.
3. Achievements blob (FUN_140814110 / 0x70d120 tag 'ACHP'), CRC32 (table 0xb79750) over payload.
4. Copies Summary (param_3) into ProfileStates[slot]; SaveWriteTaskSubmit 0x563b20 -> SaveFileWriteTask 0x563110 (async, writes .dat + .backup; "Failed to write save data to "). SaveWaitResult 0x5626f0 = "Last saved logic failed." join.
- Callers of SaveToSlot (= save triggers): IntermissionUpdate 0xc2b60 (after mission, "In intermission..."), SaveInMission 0xccc00, MapCheckpointLoad 0xc7800, MissionDataResetKeepCrew 0xca280, 0xcb780 (ingamesystemstate), main-menu 0x5eea50. GameUpdate 0xc2080 -> SaveSafeCheck 0xcc360 = deferred autosave.

## Chunk format
Chunk = 4-char tag + int version/size + fields. Writers: ByteStreamWrite/Int, WriteDefRef 0xb50c0 (definition by name/id). Readers (names added): ByteStreamExpectTag 0x99070, ByteStreamReadSize 0x99180, ReadI32 0x9d9d0, ReadByte 0xb0a90, ReadBytes 0xb0a10, ReadDefRef 0x111b80; bad version throws std::runtime_error "Invalid version" (0x99110). Corrupt -> catch handlers log + (world map load) LogFatal "save data is likely corrupt, deleting save game" (r000a Catch@a14188; mission start variant returns to home base).
- Tags seen in PersistentSerialize order: imh2 (file header, 0xbaba74), Ship, CrLo/Inve/ItIn (inventory, InventorySerialize 0xdc280), ReDe, LTma/LTde/LoDe/LoDD (loot tables, 0x10aba0), ShlD, Difc/MsnD (mission data 0x10e580), PBar/Pers/PeCo/PeRD/PeSw (persona/board data), Qest/QstS (quest state 0x11d910), MiSt, MsCD, CvHi (conversation history 0x103c90), GaRe, Cuts (cutscenes seen).
- Deserializer: PersistentDeserialize 0x55dbc0 (r0055.c:8774; no direct caller, invoked indirectly from SaveFileRead path/vtable). PersistentLoad 0x55b9b0 is a post-load fixup (inventory fixup, persona collection, QuestStateLoad, prunes unknown crewmates from StartingCrew +0x5a0).

## What the GameState holds (offsets: fields.tsv)
+0xd0.. header ids, +0x260 inventory, +0x3e0 loot tables, +0x4b8 mission data (restore points), +0x5a0 StartingCrew names (vector<string>), +0x7e0 personas, +0x7f0 quest state, +0x8a0 conversation history, +0x950 second mission-data copy. Story flags likely inside quest state/mission data (open).

## Load -> scene
- LoadGame 0xc64e0 (r000c.c, called from 0xc4560 big IngameSystemState function) restores the tactics checkpoint ("Requested restore from checkpoint, but no checkpoint data exists"). LoadSavedWorldMapData 0xc7f30 restores map state; mission start failure -> home base.

## Open questions
- Exact caller of PersistentDeserialize and where SaveFileRead hands the CRC-checked buffer to it (r0056.c 0x561560/0x5623b0 unread).
- Save directory path builder; whether the `.backup` is written every save or rotated.
- Meaning of GameState +0x950 copy; where story/outset progress lives; which chunk stores crew roster (CrLo vs StartingCrew).

## Coop hooks
- Whole campaign state = one GameState byte blob; PersistentSerialize(persistent, stream) is callable standalone: host could serialize via SaveToSlot's stream steps (skip file write) and ship the buffer; guest deserializes with PersistentDeserialize into its GameState then PersistentLoad fixup. Needs the GameState global address (not found here; see SaveToSlot param_3 / caller 0xc2b60).
- Save slot override: set `Session.CurrentProfile` (CurrentSlotGetter) so guest saves to a separate slot; MoreSlots already patches this.
- Guard host-only saving on guest: block SaveToSlot 0x562a20 (6 callers listed above) to avoid guest overwriting its own campaign with mirrored state.
