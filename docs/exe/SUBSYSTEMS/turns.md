Tactics turn flow: turn manager (TurnSimulator), player/AI faction handoff, round counter, turn-over conditions. Steam RVAs.

## Objects
- World (WorldUpdate 0x480a10) holds: +0x350 TurnSim ("tm"), +0x358 EnemyTurn sim, +0x348 sequence system, +0x308 mission.
- tm: +8 world, +0x10 mission data, +0x18 TurnState (see fields: Active +0, Round +4, Factions vec +8, CurFaction +0x20, DoneFlag +0x24, FactionActors +0x28, ActorsToAct +0x48), +0x1c seq prio.
- Factions in order built by RoundStart (0x483c00) from living actors' factions; player faction name = tuning(CursorOffset 0xea19d0)+0x88 string.

## Chain (every world step: WorldUpdate)
1. WorldUpdate sequence section (r0048.c:425-472): `SequenceUpdate(+0x348, dt)`, then the FIRST live sequence in mission+0x1cd0 (flag bit 0x40000 clear) is looked at; if it is a SequenceFactionTurn: start camera once, `+0x6c -= dt`; when <=0 and +0x3c>0 -> set bit 0x40000, `BeginFaction(tm, +0x70)`. (M)
2. Then if no live sequence exists and TurnState.Active: `if (CurFaction<0 || TurnManagerDoneCheck(tm)) TurnManagerSwitch(tm,0)`.
3. TurnManagerDoneCheck 0x483b40 = `TurnOver(tm)` && (CurFaction is player faction ? TurnState+0x24 : 1). So AI factions switch as soon as TurnOver is true; the PLAYER faction needs an explicit FactionDone flag. (M)
4. TurnOver 0x484c60 (true = faction has nothing left): `!IsActionsOngoing(ActorSim)` && ActorsToAct empty && for every actor in FactionActors (skipping mission excluded-id list +0x1ca8): no remaining usable ability (checks AP>0 / recast, ability mask vs actor's usable-ability mask) and no pending move path (Component +0x80!=+0x88 or +0x38!=+0x20). Any live actor with usable action/pending path -> false. (M)
5. Player side: PtsUpdate 0x456580 calls `TurnOver(tm)` every update; true -> PlayerTurnOver 0x45bee0 (evac "Evacuate now?" modal check; sets pts+0x34=1; calls FactionDone). PtsUpdate only runs while the world steps.
6. TurnManagerSwitch 0x4840a0: if CurFaction>=0: fire event @mission+0x608 (faction turn end), DoneCheck again, return if a live sequence exists, `FactionDone(tm)` (0x484f60: EndActor on all FactionActors, DoneFlag=1), fire event @mission+0x5a8. Then queue lambda sequence (QueueFactionTurnLambda 0x4851c0 -> 0x4842b0). (M)
7. Lambda 0x4842b0 when it runs (head of seq queue): flag=1 (mission start/RoundStart) -> `BeginFaction(cur+1)` at once; flag=0 -> queue SequenceFactionTurn (0x4850e0) with NextFaction=cur+1, Countdown = tuning+0x918 (seconds; 0 if cur+1==count or very first), camera target = LastActorId, then CurFaction=-1. (M)
8. BeginFaction 0x4845d0(tm,idx): idx>=count -> RoundStart 0x483c00 (Round++, CurFaction=-1, DoneFlag=0, Lua OnRoundBegin, rebuilds faction list, calls Switch(1)); gathers faction actors, skips empty faction ("No actors in player faction." error if player empty), fires OnFactionTurnBegin (ScriptOnFactionTurnBegin 0x475340; End = 0x475510).
9. Turn counter = TurnState+4 (RoundStart only).

## Delays while not stepping / what waits
- Every transition is step-driven: Countdown uses step dt (FIXED_STEP in Coop), sequences advance in SequenceUpdate. No world steps -> nothing moves. The only fixed delay is the tuning float at +0x918 between factions (value not read; G ~1 s).
- Blockers: any live sequence (cutscenes, camera, enemy intro, walk-to-interact, falling, turret intro ... anything flagged non-0x40000 ahead in the list) blocks Switch and the BeginFaction countdown; ongoing actions (IsActionsOngoing 0x38e1e0); actor with path/move pending; Evacuate-now modal; mission-script waits.
- Player faction never switches without DoneFlag (FactionDone), set by PlayerTurnOver/Lua SetCurrentFactionDone.

## Ending a turn programmatically
- `FactionDone(tm)` 0x484f60 = Lua SetCurrentFactionDone (0x3171f0): EndActor each FactionActors, DoneFlag=1. It does NOT switch; the switch happens in WorldUpdate when TurnOver true. Calling it extra is mostly idempotent (flag set again, EndActor on done actors); the real double-end risk is Coop logging both FactionDone calls (Switch calls it too) as separate 'turn end' entries. After Switch CurFaction=-1 and a live sequence exists, so Switch cannot run twice. (M)
- Safer than FactionDone-from-Coop: set DoneFlag=1 + ActorsToAct cleared and let WorldUpdate switch. (G)

## Coop hooks
- HookTurnOver (09_watch.c:486) on guest returns 0 even when game's TurnOver is true unless script[scriptPos] is an 'e' entry or hostEndedFa matches (me==2 && live). Row 9 stall: that gate + world held at cap -> no TurnOver/PtsUpdate progress -> 600-frame TURN_OVER_WAIT forces end; then gate opens and game's own TurnOver fires = extra end. Fix: arm refusal when forcing (done 2.29.4) or drop forced end when gate holds. (M, from code reading)
- FinishFaction (05_wait_move.c:74) mimics FactionDone but clears ActorsToAct (+0x48) only.
- Hold cap (10_world.c ~533): holds only if !Busy && !CutsceneNow; Countdown/sequences freeze while held.

## Open
- Value of tuning+0x918 and what +0x3c Duration is set from.
- Exact bit meaning of sequence flag 0x40000 vs 0x10000.
- EndActor repeat-call safety; event ids at mission+0x5a8/0x608.
- Who calls EnemyTurn state +0x24=1 (r0048.c:222) and how AI turn-over differs.
