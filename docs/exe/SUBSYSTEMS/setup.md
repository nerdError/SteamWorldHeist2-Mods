Mission setup window: world map mission info (brief) page -> crew/loadout page -> MissionRequest.

## Flow
- WorldMapUI (0x6eb6a0) owns MissionInfoUi at +0x80 (built by MissionInfoBuild 0x6e6850, layout "mission_info_ui") and LoadoutUI at +0x50.
- WorldMapUI -> StartEncounter 0x69e2d0 queues encounter state machine step `EncounterInfoStep` 0x69f1e0 (this = {byte phase, sim*, ... enc+0x10}).
  - phase 0: MissionInfoShow 0x6e7180 (mi=[[sim+0x20]+0x80], missionDef=enc+0x10, cont) where cont = LoadoutLambdaC 0x6a5c10 (std::function<void(bool)>, 0x180-byte lambda). phase=1. (M)
  - MissionInfoShow sets mi+0x20=1, stores cont at mi+0x28/+0x60, missionDef at mi+0x68.
  - phase 1: polls ([mi+0x20]==0 && [LoadoutUI+0x40]==0) -> step done (returns 1) -> encounter proceeds (mission starts / info closed).
- Brief page button: IndicatorButtonBarPanel "indicator_bar" entry action `ui_mission_info_loadout` (added at 0x6e6850 via IndicatorBarAddEntry 0x185260, lambda 0x6e8b00 = InfoLoadout(mi,1)); other entries: ui_mission_info_change_difficulty (lambda 0x6e8a10 family). (M)
- InfoLoadout 0x6e80c0 (mi, toLoadout): if [mi+0x20]: MissionInfoHide 0x6e7ff0; if cont present: move cont out of mi, call cont(toLoadout); [mi+0x20]=0, [mi+0x68]=0. So it is "close info page, report choice". arg 1 = go to crew page; arg 0 = back/cancel. (verified from pseudo-C)
- cont(1) = LoadoutLambdaC -> LoadoutLambdaB 0x6a5b90 -> LoadoutOpenerLambda 0x6a53e0 -> LoadoutUiOpen 0x1abfe0 (crew page shown; LoadoutFuture 0x6a4d70 builds the future whose confirm lambda is SetupConfirm). (M)
- Loadout page: crew slots/picks SetupAssign 0x1ad940 (persona pick), SetupUnassign 0x1adae0 (slot toggle), SetupPlayerPick 0x1ade70 -> SetupAssignByName 0x1ae360; each ends in SetupCommit 0x1ad6c0 (state refresh + commit). Back: SetupBack 0x1b0fc0 -> LoadoutHide 0x1ad7b0, calls [LoadoutUI+0x88] back callback(false). Confirm: SetupConfirm 0x6a52a0(lambda, bool*): true -> builds MissionRequest, SignalEmit(mapScene+0x488); false -> **([lambda+8]) = 0 i.e. resets EncounterStep phase byte to 0 so the info page is shown again. (M)
- Refresh after programmatic change: SetupCommit(ui) / RefreshCrew; populate fns 0x1a62d0, 0x1a46b0, 0x1a3410 (ARCHITECTURE). Dirty-byte model, not events.

## Button binding (flexui) (M)
- Panels are built from .me; code gets them by name: FindChild(panel+0x68 container, {name,hash}) + DynCast(RTTI desc) (e.g. "start_button" -> flexui::Button).
- Two mechanisms:
  1. Button/any Panel Activated signal at panel+0x228: SignalConnect 0x1b09b0(panel+0x228, outConn, {ctx, fn}) stores a std::function-like {ctx,fn}; Panel vfunc 3 (0x750e40) fires ActionStartedEmit 0x399ad0(panel+0x228) when flags+0x2c0 bit9 set and bit17 clear. LoadoutUiCtor binds LoadoutValidate that way (start_button).
  2. IndicatorButtonBarPanel entries (bottom bar prompts): IndicatorBarAddEntry 0x185260(bar, actionName, hotkey, std::function); input vfunc 0x184980 matches the action and calls the stored std::function. mission_info loadout/difficulty use this.
- Reusable: to "press" any button without input, call the bound lambda target directly (here InfoLoadout) or ActionStartedEmit(panel+0x228,...) if panel is enabled.

## Coop hooks
- Coop 2.29.5 guest "press" InfoLoadout(mi=[WorldMapUI+0x80],1): correct (same function as lambda 0x6e8b00). Preconditions: [mi+0x20]!=0 AND cont at mi+0x60 set; both set only by MissionInfoShow via the encounter step 0x69f1e0, so guest must have started the same encounter (info page shown) first; else no-op. No other flags checked. (verified pseudo-C; behaviour in game M)
- Guest page-1 stuck cause candidate: info page never shown on guest or its cont is a different encounter; check [mi+0x20] on guest at mapsetuppage time.
- Close without loadout: InfoLoadout(mi,0). Mirror back: SetupBack; confirm false resets phase to 0 (info page returns).
- After applying peer crew picks call SetupCommit(ui)/populate, not just crew vector.

## Open
- What FUN_1406e7ff0 hides exactly; what queues 0x69f1e0 each frame; 0x6e8470 role.
- Who else reads [LoadoutUI+0x40]; difficulty change lambda effect on host mission.
- Does LoadoutOpenerLambda (0x6a53e0) call info hide again (opener lambda order B->UiOpen unverified).
