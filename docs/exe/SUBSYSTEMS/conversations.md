Conversation system (bar talk, small talk, Lua story scenes): ConversationSimulator + SequenceConversation + DaySim end-day chain. Steam RVAs.

## How it works
- Defs: XML conversations -> map DAT_140eada40 (id string -> def; node list). Node types (RTTI imf::Conversation*): Speak, Ask, Case, Jump, Personal, Wait, Enter, Leave, Change, Animate, AutoFacing, PlaySound, QuestObjective, EndDay. History per node in persistent (+0x8a0, conversationhistory.cpp).
- ConvStart 0x12a890(convSim, string_view* id): MapFind id (logs "no such conversation" if missing), builds a SequenceConversation (vt 0xb802b0), pushes into SequenceSimulator vector, tail ConvInitSeq 0x12cac0. Returns the seq. All starters go here: Pickup talk 0x444252, Lua_StartConversation 0x26e490 (caller of ConvStart; id from Lua string), quest code (13 callers). (M: same ConvStart for Lua and NPC talk, verified in code)
- Conversation sim is a sub-sim, ctor vt 0x12a800; map: WorldMapSimulator+0x398; tactics/world: TacticsWorld+0x468 (fields.tsv).
- ConversationUpdate 0x12bab0(convSim, dt): ConvPreUpdate 0x12af00; seq = ConvCurrent 0x12ca50 (first sequence in SeqSystem vector whose Flags&0x40000==0 and type == "SequenceConversation"); if current and (UI busy or seq+0x44 skip) ... then ConvLineStateMachine 0x12d000(convSim, seq, dt).
- ConvLineStateMachine: seq+0x80 = def block, nodes vector [blk+0xa0..+0xa8), index seq+0x88 (ConvLine). Seq+0x68 = state (2 = text shown, waiting for UI; 3 = say ended -> ConvSayEnd 0x12da30). Node dispatch via DynCast chain (in 0x12de70 ConvLineTyping region and 0x12d000): Case -> ConvCaseCheck 0x12bc20 (Lua/flag cond like can_end_day) picks branch; Jump -> label lookup (errors "Invalid jump; destination..."); Personal -> picks NPC "personal conversations" (error "has no valid personal conversations"); Speak -> ConvLineTyping (UI text via ConversationUI 0x158f60 / s_EMPTY_LINE). Each Speak writes history (0x103a10/0x103730).
- Input: ConversationUI (ConvUiAcceptCall 0x15a424) calls ConvContinue 0x134d20(convSim, &choice): choice -1 -> seq+0x94=-1, seq+0x98=1 (continue); -2 -> seq+0x90=1 (skip all). For an Ask node the choice index goes to seq+0x94 and is recorded in history. ConvAnswer 0x15cac0 (UI side) maps pressed answer slot to ConvContinue. ConvUiIdle 0x15a100 = UI ready. ConvSayEnd consumes +0x98 and advances.
- End: node list exhausted / Leave -> seq Flags |= 0x40000; sim removes it. Skip all (+0x90) fast-forwards (guest uses this in 33_interior_conv.c).
- Pickup 0x444100: id = ActorTalkData+0x1b0, or +0x1d0 (ConversationCannotEndDayFallback) when set and CanEndDay()==0 (story talk). Conversation XML for bartenders has `<Case If="can_end_day"><EndDay/>`.

## End-day chain (M, code read)
1. EndDay node (ConvLine, in 0x12de70 region line ~10662): d = GetDaySim 0x1333b0(convSim); d[+0x38]=1 (EndDayPending).
2. DayUpdate 0x13a3d0 (each frame): if +0x39==0 and +0x38 and no non-done UI sequence at [owner+0x1cd0..0x1cd8] -> +0x38=0, TryEndDayUi 0x13a6c0.
3. TryEndDayUi: CanEndDay 0x13a520; bounty sim 0x126f60; if 0x127eb0 false -> DayBeginEndSequence 0x13a860(d,1) directly; else pauses and opens confirm UI (lambda bool) which later calls 0x13a860 / sets +0x39.
4. DayBeginEndSequence 0x13a860: GameState+0xf8++, +0xfc/+0xfd=0, +0xfe=param; QuestSimulator(4,..) when param; creates day-end sequence (SeqSystem, 0x13b580 update = fade/transition/respawn).
5. +0x39 set => DayUpdate: +0x39=0, GameState+0x1fc (Day)++, 0x13a860(d,0).
6. DayEndSequenceUpdate 0x13b580 -> BeginDay 0x13bae0 (once, guard GameState+0xfd): player respawn at home bar, EnemyRespawn, quest tick 0x146e60, QueueScriptCall(script sys, "OnDayBegan"), FireSignal(+0x7e8).
7. Post-day story scenes = worldmap.lua OnDayBegan (and quest scripts) -> Wait/sequence Lua + StartConversation("con_*") -> ConvStart (caller 0x26e4c1 return in Lua_StartConversation). Lua scene sequences use SeqSystem (Lua_Wait 0x26e5xx etc.), camera/actor moves are Sequence objects in the same vector (only first non-done processed per frame).

## Coop hooks
- (a) Learn start: hook ConvStart 0x12a890 (done in 33_interior_conv.c, only inside interiors). Extend to any scene: id string_view + returned seq. "Who": the talking actor is not an arg; take from Pickup 0x444252 (ActorTalkData owner) or nearest player.
- (b) Force same conv: call ConvStart on the peer's convSim (WorldMapSimulator+0x398 / TacticsWorld+0x468) with same id. For Lua scenes better to sync the trigger: day count + OnDayBegan runs on both sides if both execute BeginDay; guest scenes then start from own script (guard with the "already running" check, as 33_interior_conv does).
- (c) Lockstep: send ConvContinue 0x134d20 calls (choice -1/index, -2 skip) from the side owning input; apply on the peer by calling ConvContinue with same arg only when peer seq is at same ConvLine (seq+0x88) and state 2. Ask choice = seq+0x94. Also compare ConvLine as a checksum.
- End-day: hook TryEndDayUi 0x13a6c0 / DayBeginEndSequence 0x13a860 (30_end_day.c already uses CanEndDay) to sync; guest should not run own EndDay node: suppress DaySim+0x38 write or let host's day-end command call 0x13a860.

## Open
- Exact EndDay node branch body in 0x12de70 (decomp truncated; step 1 inferred from FUN_1401333b0 + store at +0x38, M).
- Which Case conditions exist (ConvCaseCheck 0x12bc20 internals), speaker identity per Speak node, Ask node layout, label jump table.
- Whether OnDayBegan scenes run on guest after Coop day sync (needs test; row 12).
