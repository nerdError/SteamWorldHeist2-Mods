Inventory / crew roster / equipment / hats: data model, equip path, and which calls refresh actors and UIs (Steam RVAs).

## Data
- Inventory = CrewState+0x260 (M). Items vector +0x28 (stride 0x30); owned-hat set +0xa0 (InvHasHat 0xdcd20);
  roster vector +0x108..+0x110, stride 0x58 per crewmate (name string +0x00, weapon id +0x20, utility ids +0x24..+0x30
  (fields.tsv), HAT string +0x30). Hat is just a string on the roster entry; not an item in the items vector (hats
  are separate: AddItem on a hat logs "Hat used with AddItem instead of AddHat"). Source: inventory.cpp 0xd9e80..0xde450.
- Hat defs: Definitions/hats.xml (loader 0x75900, HatDefinition). Captain hat is stored separately (EquipCaptainHat 0xdaff0).
- Equip data funcs: EquipHat 0xdac10 (inv, &persona, &hat): pure data write, needs owned hat or logs error and returns;
  no-op if equal. EquipU 0x142f30 (campaign, persona, slot, item); EquipW 0x197b70 (loadout weapon pick);
  UnequipAll 0x142c10 (item off every crewmate); EquipShipSlot 0x1432f0 = ship, not crew. Lua SetHat 0x3287c0 ->
  EquipCaptainHat or EquipHat: data only, no visual.
- Inventory add/remove: AddItem 0x13f410 (campaign,&item,&out) -> InvAddItem 0xd9e80 (money items -> GiveMoney 0x141d00);
  callers QuestRewardsInner, MasterLoot 0x3ad900, VendorBuyEntry 0x425510, Lua add 0x328320. RemoveItem 0x13fca0
  (callers LuaRemoveItemImpl 0x13ffa0, ShopSell 0x194f20, ShopSellAlt 0x1b3940). No event/observer fires; item
  panels pick up changes only through their own rebuild (below).

## Visual on actors (answer to Q2)
- Hat on an actor = string in the actor's hat component (+0x220). Spawn path: CrewSpawnOne 0x3ff740 / tactics spawn
  0x40ae60 -> ActorApplyPersonaLook 0x388080 reads roster entry +0x30 -> ActorSetHatComponent 0x387cd0 (M).
- ActorSetHatComponent(simCtx, hatComp, &stdstring-view): if differs, writes comp+0x220 and calls ActorHatRefresh 0x37c6a0
  (rebuilds sprite). simCtx = FUN_140294270([x+8]) as in 0x43f940. THIS is the call for a remote hat to show on an
  existing actor; EquipHat alone changes only the roster (read at next spawn / next bar entry).
- Captain/player actor: RefreshCaptainHatActor 0x43f940 copies [this+0x10]+0x348 into the player actor's hat comp.
  Callers: BarEntryEnter 0xcbdf0 (on entering bar), PauseUiUpdate 0x1bd430 (while pause open), 0x4804f0 (roaming tick).
  So hat changes on the player actor apply on pause update / room entry already (M, Coop hat set on guest likely
  shows after pause toggle). Needs [this+0x10]+0x348 to hold the new hat: unverified which struct that is (G: scene
  player record, filled from EquipCaptainHat/inventory).
- Other crew actors in bar/sub (vendor sim 0x428570/0x428ab0, CrewSpawnAlt 0x400240): hat set only at spawn; to update live,
  find actor component and call 0x387cd0 (G on lookup; ActorStore()+Component(store, actorId) pattern, see 0x43f940).

## UI refresh (answer to Q3/Q4); no events, all explicit
- Loadout UI (map, WorldMapUI+0x50, open 0x1abfe0): after hat pick LoadoutHatPick 0x181b20 runs EquipHat, then
  LoadoutHatA 0x17f990, EquipUtilityHandlerStep 0x181040, EquipmentUiB 0x1803d0, LoadoutHatB 0x180150 (equipment_ui
  rebuild). After utility equip: EquipSlotsRefresh 0x1ae830(loadoutUi) = CrewSlotPanelRefresh 0x168750 per panel
  ([ui+0xd8..] vector at param[0x1b..0x1c]) + LoadoutUiRefreshAll 0x1ae970. Best single entry: EquipSlotsRefresh (M).
  Per-panel: 0x168750(panel, ctx) (slot record [panel+0x7e8]).
- Crew screen/job UI: JobUiSelectPersona 0x1a3410 / CrewUiRepopulate 0x1a62d0(ui) -> CrewUiPopulate 0x1a46b0 (known).
- Pause item tab (ItemInventorySubUi 0x190190): ItemPanelSetItems 0x1910d0 sets dirty +0x78, ItemPanelRefreshIfDirty 0x191990
  -> ItemInventoryUiRebuild 0x191c30 (reads hat via InvGetHat 0xdaf00). Called each PauseUiUpdate 0x1bd430, so
  inventory changes show while pause open once dirty is set (set byte [panel+0x78]=1 yourself, S 0x191185). Hat equip
  button: 0x193ad0; equipped flag 0x18a340.
- Shop/sell: ShopUiRefreshCaller 0x194570, SellUiRefreshCaller 0x1953a0 (both call refresh-if-dirty + 0x18a340);
  ShopSell 0x194f20 = SellPrice + RemoveItem; buy = VendorBuyEntry 0x425510.
- Crew inventory sub-UI 0x162f70 (pause crew tab): not traced.

## Coop hooks
- Existing: HookEquipHat 0xdac10 (netplay/24_gop.c), EquipU/EquipW/AddItem/RemoveItem hooks, 22_map_digest DigestCrew reads +0x30.
- Remote apply order for hat: EquipHat (data) -> set dirty +0x78 on item panel if open -> EquipSlotsRefresh on
  loadout UI if open -> for live actor call 0x387cd0 (player actor: toggle via 0x43f940 or wait for pause/bar entry).
- Guard against gopApplying re-broadcast when calling these.

## Open
- Exact type of [this+0x10] in 0x43f940 and who writes +0x348 (EquipCaptainHat does NOT take that struct; captain hat storage not found, G).
- How to enumerate live crew actors by persona in bar/sub to call 0x387cd0 (G).
- InvAddItem param_1: Inventory vs wrapper (offsets +0x18 back-pointer suggests Inventory) (M).
- Crew inventory sub-UI 0x162f70 refresh entry; cosmetic hat vs "hat item": hats are separate owned-hat set, items are not hats (M).
