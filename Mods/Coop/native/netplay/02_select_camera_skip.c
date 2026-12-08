/* Unit selection lock, camera target/pan hooks, cutscene skip and dialogue line sync, cutscene hold of the replay. Part of netplay.c (included in order). */
static void *lastPts;   /* PlayerTurnSimulator, for the selected crewmate (the move target) */
static int EvacInstead(const char *who);
static unsigned char HookCanSelect(void *pts, int id)
{
    lastPts = pts;
    if (soloScene) return realCanSelect(pts, id);
    if (me && id && !Mine(id)) return 0;
    if (HELD()) return 0;
    return realCanSelect(pts, id);
}

/* Camera pans of the mission Lua (coop.lua C.netFocus): CameraPanToEntity builds a CameraPan sequence
 * 0x120990(seq, position *, float hold, bool cinematic, uint16 mode) with cinematic = 1 = flags 0x13 (letterbox bars
 * for a second, skippable); the game's own pans (new enemies) pass 0 = flags 1. Ours are told apart by their hold
 * time COOP_PAN_HOLD and made like the game's (2026-11-28: the user saw the bars flash at every pan). */
typedef void *(*CameraPan_t)(void *seq, void *pos, float hold, unsigned char cinematic, unsigned short mode);
static CameraPan_t realCameraPan;
#define RVA_CameraPan 0x120990
#define COOP_PAN_HOLD 0.3071f

static void CamLog(const char *what, int kind, int id, ULONG_PTR from, int camMode, float time, const char *verdict);
static void *HookCameraPan(void *pan, void *pos, float hold, unsigned char cinematic, unsigned short panMode)
{
    CamLog(fabsf(hold - COOP_PAN_HOLD) < 0.0001f ? "pan(coop)" : "pan", cinematic, -1, (ULONG_PTR)((char *)_ReturnAddress() - base), panMode, hold, "pass");
    if (fabsf(hold - COOP_PAN_HOLD) < 0.0001f) cinematic = 0;
    return realCameraPan(pan, pos, hold, cinematic, panMode);
}

/* The camera target 0x575bc0(camera, kind, entity id, ...) — Lua SetCameraTargetEntity and the game itself: the player
 * turn code (0x45a210 / 0x45b690) points the camera at the actor that acts. In a network game an action of the other
 * player's crewmate pulled this game's camera to it (2026-11-28, laptop test 7: "the camera goes to the other
 * player's bot"). Now the camera only goes to crewmates of this player (and enemies, as before). */
typedef void *(*CameraTarget_t)(void *camera, int kind, int id, void *a4, unsigned char a5, int mode, float time);
static CameraTarget_t realCameraTarget;
#define RVA_CameraTarget 0x575bc0

/* And while a crewmate of the other player acts (its command was given here: the network's), nothing but this player's
 * own crewmates: its shots and swings pointed the camera at the target / the bullet (2026-11-29, laptop test 11: "the
 * camera still moves when the host attacks"). Set by HookRequestAction, cleared once the world is quiet. */
static int otherActing;
static unsigned otherActingAt;
static unsigned pathDirtyAt;   /* a door / switch command of the network ran (PathRefresh) */
/* Guest: its player's command goes to the host and runs here only when it comes back in the host's log (a moment
 * later), but the player turn code points the camera at the crewmate at the click: the camera jumped to the standing
 * crewmate, jumped again when it set off, then followed (2026-11-29, the user). That camera target waits for the
 * command (CamDeferDue at its replay; after 3 s anyway: refused, lost). */
static struct { int want, due, id, kind, mode, noA4; void *camera; unsigned char a4[16], a5; float time; ULONGLONG at; } camDefer;
static int OriginOf(int real);
static unsigned long long WorldStepsNow(void);

/* Camera log (2026-11-29, the user: "the camera jerks at the start of a move", "a grenade: the camera jumps where it
 * flew and stops", "jerks to the enemy I hit"): every camera target / pan of this game with who asked for it (the
 * call's return address, this exe's RVA) and what the hook did, on both PCs — the host's own actions show the game's
 * order, the guest's what came of it. "# cam f=<frame> w=<world step> <what> k=<kind> id=<entity> own=<owner> from=<rva>
 * -> <pass|defer|other|acting|deferred-run>". The same call again within a second is counted, not logged. */
#define CAM_LOG_MAX 4000
static int camLogs;
static struct { int kind, id; const char *what; ULONG_PTR from; unsigned at; int same; } camLast;
static void CamLog(const char *what, int kind, int id, ULONG_PTR from, int camMode, float time, const char *verdict)
{
    if (!me || camLogs >= CAM_LOG_MAX) return;
    if (camLast.what == verdict && camLast.kind == kind && camLast.id == id && camLast.from == from && frame - camLast.at < 60) { camLast.same++; camLast.at = frame; return; }
    if (camLast.same) NetLog("# cam (the call before: %d more times)", camLast.same);
    camLast.kind = kind; camLast.id = id; camLast.what = verdict; camLast.from = from; camLast.at = frame; camLast.same = 0;
    camLogs++;
    NetLog("# cam f=%u w=%llu %s k=%d id=%d own=%d from=%llx mode=%d t=%.2f pend=%d acting=%d -> %s%s", frame, WorldStepsNow(), what, kind, id, OwnerOf(id),
           (unsigned long long)from, camMode, time, pending, otherActing, verdict, camLogs == CAM_LOG_MAX ? " (camera log full for this battle)" : "");
}

static void CamDeferRun(void)
{
    if (!camDefer.want || !(camDefer.due || GetTickCount64() - camDefer.at > 3000)) return;
    CamLog(camDefer.due ? "target(deferred)" : "target(deferred, 3 s)", camDefer.kind, camDefer.id, 0, camDefer.mode, camDefer.time, "deferred-run");
    camDefer.want = camDefer.due = 0;
    __try { realCameraTarget(camDefer.camera, camDefer.kind, camDefer.id, camDefer.noA4 ? NULL : camDefer.a4, camDefer.a5, camDefer.mode, camDefer.time); }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
}

static void *HookCameraTarget(void *camera, int kind, int id, void *a4, unsigned char a5, int camMode, float time)
{
    ULONG_PTR from = (ULONG_PTR)((char *)_ReturnAddress() - base);
    if (me == 2 && live && pending && OwnerOf(id) == 2 && Mine(id) && OriginOf(0) == ORIGIN_PLAYER)
    {
        static int told;
        CamLog("target", kind, id, from, camMode, time, "defer");
        if (!told) { told = 1; NetLog("# camera: the player's crewmate %d: the camera goes there once the command is back from the host (first time)", id); }
        camDefer.want = 1;
        camDefer.due = 0;
        camDefer.camera = camera;
        camDefer.kind = kind;
        camDefer.id = id;
        camDefer.mode = camMode;
        camDefer.time = time;
        camDefer.a5 = a5;
        camDefer.at = GetTickCount64();
        memset(camDefer.a4, 0, sizeof camDefer.a4);
        camDefer.noA4 = !a4;
        __try { if (a4) memcpy(camDefer.a4, a4, sizeof camDefer.a4); } __except (EXCEPTION_EXECUTE_HANDLER) { }
        return NULL;
    }
    if (me && OwnerOf(id) && !Mine(id))
    {
        static int told;
        CamLog("target", kind, id, from, camMode, time, "other");
        if (!told) { told = 1; NetLog("# camera: the other player's crewmate %d not followed (first time)", id); }
        return NULL;
    }
    if (me && otherActing && !Mine(id))
    {
        static int told;
        CamLog("target", kind, id, from, camMode, time, "acting");
        if (!told) { told = 1; NetLog("# camera: an action of the other player's crewmate %d: the camera stays (first time, target %d)", otherActing, id); }
        return NULL;
    }
    CamLog("target", kind, id, from, camMode, time, "pass");
    return realCameraTarget(camera, kind, id, a4, a5, camMode, time);
}

/* The skip button of the tactics HUD (0x1cfc20(ui) picks its mode [ui + 0x28], see HookSkipMode; 3/4 skip actions
 * "ui_tactics_skip_actions" — moves and shots jump to their end). Skipped actions end at once in one game only: in a
 * network game modes 3/4 become 0 (no button); cutscenes and dialogue lines stay skippable. */
typedef void (*SkipMode_t)(void *ui);
static void *skipUi;
static SkipMode_t realSkipMode;
#define RVA_SkipMode 0x1cfc20

/* Guest, the host's AI command: the camera to that actor the way the host's AI does it (order executor 0x43c218:
 * 0x575bc0(camera = 0x134440([pts + 8]), 2, id, &0, 0, 0, -1.0f)) — a camera target, no camera sequence. The Lua pan
 * used before (CameraPanToEntity) is a sequence: the HUD went away for every enemy action on the guest while the host
 * kept it (2026-11-29, laptop test 11: "the host sees the interface during the enemy turn, the guest doesn't"). The pan
 * stays the fallback. */
#define RVA_CameraOf 0x134440
typedef void *(*CameraOf_t)(void *ctx);
static void FocusOn(int id);
static void CameraToActor(int id)
{
    DWORD cam = ExeRva(RVA_CameraOf);
    static int told;
    if (realCameraTarget && cam && lastPts)
    {
        __try
        {
            void *camera = ((CameraOf_t)(base + cam))(*(void **)((char *)lastPts + 8));
            unsigned char none[16] = { 0 };
            if (camera)
            {
                CamLog("target(host AI)", 2, id, 0, 0, -1.0f, "pass");
                realCameraTarget(camera, 2, id, none, 0, 0, -1.0f);
                if (!told) { told = 1; NetLog("# camera: the host's AI actions followed with the game's camera target (first: %d)", id); }
                return;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { if (!told) { told = 1; NetLog("# ERROR: camera target for the host's AI faulted: the Lua pan instead"); } }
    }
    FocusOn(id);
}

/* Skip button mode [ui + 0x28] (0x1cfc20): 1 = hold skips a CutsceneSkippable cutscene (flags bit 1), 2 = a press is
 * RequestSkip 0x57bf60 on the first not-done sequence when it has flags bit 3 — a dialogue's "next line" (0x1cf520);
 * 3/4 = skip actions (one game only: off). Mode 2 must stay on for a dialogue (else no line can be clicked on; ConvWatch
 * tells the other game), off for other sequences (camera pans). */
static unsigned char *SkipState(void *ui);
static char *FirstSequence(unsigned char *st);
static int IsConversation(char *sequence);
static void HookSkipMode(void *ui)
{
    realSkipMode(ui);
    skipUi = ui;
    __try
    {
        int *m = (int *)((char *)ui + 0x28);
        if (me && *m >= 2 && !(*m == 2 && IsConversation(FirstSequence(SkipState(ui))))) *m = 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
}

/* ---- cutscene skip, both games (2026-11-29) ----
 * The skip button holds to skip a cutscene / dialogue: the HUD's skip update for the cutscene mode (0x1cfdb0(ui, dt),
 * called by 0x1cf780 while [ui + 0x28] = 1) sets "skip requested" = byte +0x18 of the sequence simulator's state
 * ([0xd4090(world = [ui + 8]) + 0x10]; +0x19 = unskippable, SetCutsceneUnskippable 0x327c40) once its hold animation
 * is done and the first sequence not done (flags +0xc bit 18) is CutsceneSkippable (bit 1). Each game skipped only its
 * own: the one that skipped ran ahead, the other's replay waited for its dialogue. Now a skip here is told to the other
 * game (host: "skipcut" in its log, guest: "gskipcut" to the host), which sets the same byte while a skippable cutscene
 * runs there within SKIP_WINDOW_MS (its cutscene may start a moment later). */
typedef void (*SkipUpdate_t)(void *ui, void *dt);
typedef void *(*SeqSystem_t)(void *world);
static SkipUpdate_t realSkipUpdate;
#define RVA_SkipUpdate 0x1cfdb0
#define RVA_SeqSystem 0xd4090
#define SKIP_WINDOW_MS 10000
static ULONGLONG skipWantedUntil;   /* the other player skipped: skip ours until then */
/* Guest: the host's "skipcut" goes with the replay (2026-11-29, laptop test 11: "the cutscene sync didn't work" — the
 * guest's dialogue came more than the 10 s after the host's skip, a rejoin's catch-up even later): it skips the
 * cutscene running here once the replay has played up to that line (dialogues hold the replay, so it is that one). */
static int skipPending, skipPendingAt;
static ULONGLONG skipReachedAt;
/* skipUi (the tactics HUD the skip button belongs to, HookSkipMode: this scene's) is declared with the skip mode hook. */

/* The sequence simulator's state of this scene. The HUD's world ([ui + 8]) is the simulators' container the turn code
 * uses too ([sim + 8]: 0xd4090 and FactionDoneObject index the same table): without the HUD (2026-11-30, laptop test
 * 12: a guest joined straight into the mission's opening dialogue — no "skipped" line at all, its conversation sync
 * silent too: both wait for skipUi, set only once the HUD's skip button has been updated) the battle's own is used. */
static int mainSimScene = -1;   /* scenesMade when mainSim was last set: it is this scene's */
static unsigned char *SkipState(void *ui)
{
    DWORD sys = ExeRva(RVA_SeqSystem);
    if (!sys || (!ui && (!mainSim || mainSimScene != scenesMade))) return NULL;
    __try
    {
        void *world = ui ? *(void **)((char *)ui + 8) : *(void **)((char *)mainSim + 8);
        static int told;
        if (!told && ui && mainSim) { told = 1; NetLog("# cutscenes: the HUD's world %s the battle's", world == *(void **)((char *)mainSim + 8) ? "is" : "is NOT"); }
        char *seqSim = world ? (char *)((SeqSystem_t)(base + sys))(world) : NULL;
        return seqSim ? *(unsigned char **)(seqSim + 0x10) : NULL;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return NULL; }
}
static int SkipGateOpen(void);   /* below the replay script */

/* The first sequence not done is skippable (the game's own test before it sets the byte). */
static int SkippableNow(unsigned char *st)
{
    __try
    {
        if (st[0x19]) return 0;
        for (char **p = *(char ***)st, **end = *(char ***)(st + 8); p < end; p++)
        {
            unsigned flags = *(unsigned *)(*p + 0xc);
            if (flags & 0x40000) continue;
            return (flags & 2) != 0;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
    return 0;
}

/* The first sequence not done (NULL = none); faults go to the caller's __try. */
static char *FirstSequence(unsigned char *st)
{
    if (!st) return NULL;
    for (char **p = *(char ***)st, **end = *(char ***)(st + 8); p < end; p++)
        if (!(*(unsigned *)(*p + 0xc) & 0x40000)) return *p;
    return NULL;
}

/* vtable[1] = GetName (the game's own test 0x12ca50). */
static int IsConversation(char *sequence)
{
    typedef const char *(*Name_t)(void *seq);
    const char *name = sequence ? (*(Name_t **)sequence)[1](sequence) : NULL;
    return name && strcmp(name, "SequenceConversation") == 0;
}

/* The other player's skip, here: 1 = the byte was set now. */
static int SkipApply(unsigned char *st)
{
    int before = 0;
    __try { before = st ? st[0x18] : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    if (!st || before) return 0;
    ULONGLONG now = GetTickCount64();
    int want = 0;
    if (skipWantedUntil) { if (now > skipWantedUntil) skipWantedUntil = 0; else want = 1; }
    if (skipPending && SkipGateOpen())
    {
        if (!skipReachedAt) skipReachedAt = now;
        if (now - skipReachedAt > 15000) { skipPending = 0; skipReachedAt = 0; NetLog("# the host's cutscene skip: no skippable cutscene here within 15 s, dropped"); }
        else want = 1;
    }
    if (skipPending)
    {
        /* Why it isn't skipped yet, once per skip (2026-11-30: a whole session of skips without a word on the guest). */
        static int toldFor = -1;
        static ULONGLONG since;
        if (toldFor != skipPendingAt) { toldFor = skipPendingAt; since = now; }
        else if (since && now - since > 2500)
        {
            since = 0;
            unsigned flags = 0;
            __try { for (char **p = *(char ***)st, **end = *(char ***)(st + 8); p < end; p++) { flags = *(unsigned *)(*p + 0xc); if (!(flags & 0x40000)) break; } }
            __except (EXCEPTION_EXECUTE_HANDLER) { }
            NetLog("# the host's cutscene skip waits: replay %d/%d (skip after %d, gate %s), skippable %d, unskippable %d, sequence flags %x, HUD %s",
                   scriptPos, scriptLen, skipPendingAt, SkipGateOpen() ? "open" : "shut", SkippableNow(st), st[0x19], flags, skipUi ? "yes" : "no");
        }
    }
    if (!want || !SkippableNow(st)) return 0;
    skipWantedUntil = 0;
    skipPending = 0;
    skipReachedAt = 0;
    __try { st[0x18] = 1; } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    NetLog("# cutscene skipped: the other player skipped it");
    return 1;
}

/* Every frame of the game (HookGameUpdate): the skip button's own update runs only while it is shown. */
static void SkipWatch(void)
{
    if (!me || soloScene || (!skipWantedUntil && !skipPending)) return;
    unsigned char *st = SkipState(skipUi);
    if (st) SkipApply(st);
}

static void HookSkipUpdate(void *ui, void *dt)
{
    skipUi = ui;
    unsigned char *st = me ? SkipState(ui) : NULL;
    int before = 0;
    __try { before = st ? st[0x18] : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { st = NULL; }
    if (st && !before && SkipApply(st)) before = 1;
    realSkipUpdate(ui, dt);
    int after = 0;
    __try { after = st ? st[0x18] : 0; } __except (EXCEPTION_EXECUTE_HANDLER) { }
    if (st && !before && after)
    {
        NetLog(me == 1 ? "skipcut" : "# cutscene skipped here: told the host");
        if (me == 2 && live) NetTcpSend("gskipcut");
    }
}

/* ---- conversation lines, both games ----
 * The players click through a dialogue line by line, each game at its own player's pace unless told. The
 * SequenceSimulator's first not-done sequence named "SequenceConversation" (vtable[1] GetName, the game's own test
 * 0x12ca50(sim)) is run by ConversationSimulator 0x12d000: [+0x80] = the conversation (nodes: vector [+0xa0, +0xa8); a
 * Jump node switches it), [+0x88] = node index, [+0x68] state (1 next node, 2 the line is being shown, 3 shown and
 * waiting: 0x12da30 ends a ConversationSpeak once [+0x98] is set and the UI is idle, a Wait by its timer, 4 done, 5 over).
 * A press in the dialogue box is the UI's "continue" 0x134d20(cb, &choice) (cb + 8 = the simulator): choice -1 ->
 * [+0x94] = -1, [+0x98] = 1 (0x12de70 clears it when the next line waits, a Jump too — so a press can't be read off the
 * state after the fact). [+0x90] is NOT a press: it skips the whole conversation (0x12bab0, for the skip button).
 * Each game counts its player's presses on a waiting Speak line (hook on 0x134d20) and tells the other ("conv <n>
 * <presses>": host's log / guest's "gconv"; n = the scene's n-th conversation, 9999 = it ended here); the other presses
 * its waiting Speak lines until it has as many — through the UI's own answer 0x15cac0(ui, -1) (what a press in the box
 * calls; it takes the box's one-shot callback at ui + 0xb8 (none: [ui + 0xf0] = 0) and calls it = 0x134d20). Setting
 * [+0x98] directly left that callback in the UI: the next speaker's box (the captain's radio) never showed on the guest.
 * The UI: [conversation simulator + 0x20]; the simulator: [world + 0x468] (0x480a10 updates it). */
#define CONV_SLOTS 16
#define CONV_ENDED 9999
#define RVA_ConvContinue 0x134d20
#define RVA_ConvCurrent 0x12ca50
#define RVA_ConvAnswer 0x15cac0
typedef void (*ConvContinue_t)(void *cb, int *choice);
typedef void (*ConvAnswer_t)(void *ui, int choice);
static void *convWorld;   /* the battle's world (HookWorldUpdate) */
typedef char *(*ConvCurrent_t)(void *sim);
static ConvContinue_t realConvContinue;
static struct { int n, presses; } convWant[CONV_SLOTS];
static int convCount, convPresses, convOff;
static char *convSeq;

static void ConvFromLine(const char *text)
{
    int n, presses;
    if (sscanf(text, "%d %d", &n, &presses) != 2 || n <= 0) return;
    int k = n % CONV_SLOTS;
    if (convWant[k].n != n) { convWant[k].n = n; convWant[k].presses = presses; }
    else if (presses > convWant[k].presses) convWant[k].presses = presses;
}

static void ConvTell(int n, int presses)
{
    char text[64];
    sprintf(text, "%d %d", n, presses);
    if (me == 1) NetLog("conv %s", text);
    else if (me == 2 && live) { char g[80]; sprintf(g, "gconv %s", text); NetTcpSend(g); }
}

static void ConvReset(void)
{
    memset(convWant, 0, sizeof convWant);
    convCount = convPresses = 0;
    convSeq = NULL;
    convOff = 0;
    convWorld = NULL;
}

/* Conversations are numbered from the scene start; a guest that joined inside the host's battle from its save had not
 * seen the ones before (laptop test 17: the host's opening dialogue was 1, its next one 2 — the guest called that 1
 * and never followed). The host tells how many it had finished when a guest connects ("convbase <done>"). */
static int ConvDone(void) { return convCount - (convSeq ? 1 : 0); }
static void ConvBase(int done)
{
    int want = done + (convSeq ? 1 : 0);
    if (me != 2 || want <= convCount) return;
    NetLog("# conversations: %d of the host's were before this game joined: counted from there", done);
    convCount = want;
}

static int ConvWanted(void)
{
    int k = convCount % CONV_SLOTS;
    return convWant[k].n == convCount ? convWant[k].presses : 0;
}

/* A conversation straight after another one ends the previous here: told like the end ConvWatch sees with no
 * conversation in front (else a guest joined inside the first one waits at it until its own skip). */
static void ConvEnter(char *seq)
{
    if (seq == convSeq) return;
    if (convSeq && ConvWanted() < CONV_ENDED) ConvTell(convCount, CONV_ENDED);
    convSeq = seq; convCount++; convPresses = 0;
}

/* The node the conversation stands at, and whether it is a ConversationSpeak (MSVC RTTI: vtable[-1] = complete object
 * locator, +0xc = type descriptor RVA, its name at +0x10). Faults go to the caller's __try. */
static char *ConvNode(char *seq, int *lines)
{
    char *conv = *(char **)(seq + 0x80);
    int line = *(int *)(seq + 0x88);
    *lines = conv ? (int)((*(char **)(conv + 0xa8) - *(char **)(conv + 0xa0)) / 8) : 0;
    return conv && line >= 0 && line < *lines ? (*(char ***)(conv + 0xa0))[line] : NULL;
}
static int IsSpeak(char *node)
{
    if (!node) return 0;
    char *col = *(char **)(*(char **)node - 8);
    return strcmp(base + *(unsigned *)(col + 0xc) + 0x10, ".?AVConversationSpeak@imf@@") == 0;
}

/* The UI's "continue": this player's press. */
static void HookConvContinue(void *cb, int *choice)
{
    char *seq = NULL;
    int speak = 0;
    if (me && !convOff && choice && *choice == -1)
        __try
        {
            DWORD cur = ExeRva(RVA_ConvCurrent);
            seq = cur ? ((ConvCurrent_t)(base + cur))(*(void **)((char *)cb + 8)) : NULL;
            int lines;
            speak = seq && *(int *)(seq + 0x68) == 3 && !seq[0x98] && IsSpeak(ConvNode(seq, &lines));
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { speak = 0; }
    /* Bar / shop (33_interior_conv.c): the guest's own press in a host's dialogue waits for the host's. */
    if (speak && soloScene && IconvGuestBlocks(seq)) return;
    realConvContinue(cb, choice);
    if (!speak) return;
    IconvHostPressed(seq);
    if (soloScene) return;
    ConvEnter(seq);
    convPresses++;
    if (convPresses > ConvWanted()) ConvTell(convCount, convPresses);
}

/* Every frame of the game (HookGameUpdate), in a battle. */
static void ConvWatch(void)
{
    if (!me || convOff || soloScene) return;
    if (me == 1)
    {
        static int seen;
        char g[64];
        int seq = NetTcpGuestConv(g, sizeof g);
        if (seq != seen) { seen = seq; ConvFromLine(g); }
    }
    unsigned char *st = SkipState(skipUi);
    if (!st) return;
    __try
    {
        char *cur = FirstSequence(st);
        if (!IsConversation(cur))
        {
            /* Another sequence in front (a camera pan of the dialogue) is not its end: only once it is done or gone
             * (the host counted one dialogue as three and told the guest "ended" at its first line, stand 2026-11-29). */
            int alive = 0;
            for (char **p = *(char ***)st, **end = *(char ***)(st + 8); p < end && convSeq; p++)
                if (*p == convSeq) alive = !(*(unsigned *)(convSeq + 0xc) & 0x40000);
            if (convSeq && !alive) { if (ConvWanted() < CONV_ENDED) ConvTell(convCount, CONV_ENDED); convSeq = NULL; }
            return;
        }
        ConvEnter(cur);
        int lines, line = *(int *)(cur + 0x88), state = *(int *)(cur + 0x68);
        char *node = ConvNode(cur, &lines);
        {
            /* Diagnostics: every change of line / state / press. */
            static int lastLine = -2, lastState = -2, lastPress = -2;
            if (line != lastLine || state != lastState || cur[0x98] != lastPress)
            {
                lastLine = line; lastState = state; lastPress = cur[0x98];
                NetLog("# conv state f=%u w=%llu: conversation %d line %d/%d state %d pressed %d presses %d/%d speak %d", frame,
                       WorldStepsNow(), convCount, line, lines, state, cur[0x98], convPresses, ConvWanted(), IsSpeak(node));
            }
        }
        static int waitFrom = -1;
        /* The other game is past this conversation (it skipped it, or clicked to its end): skip it here as the skip
         * button does ([+0x90], 0x12bab0) instead of pressing through every line one by one (2026-12-08: the host's
         * dialogue skip sends no "skipcut", only "conv n 9999"; the guest had to watch / skip each dialogue itself). */
        if (ConvWanted() == CONV_ENDED && !cur[0x90])
        {
            cur[0x90] = 1;
            NetLog("# conversation %d: the other player is past it: skipped here", convCount);
            return;
        }
        if (state == 3 && !cur[0x98] && ConvWanted() > convPresses && IsSpeak(node))
        {
            static int toldFor = -1;
            char *sim = convWorld ? *(char **)((char *)convWorld + 0x468) : NULL;
            char *ui = sim ? *(char **)(sim + 0x20) : NULL;
            DWORD answer = ExeRva(RVA_ConvAnswer);
            if (waitFrom < 0) waitFrom = (int)frame;
            if (ui && answer && *(void **)(ui + 0xf0))
            {
                ((ConvAnswer_t)(base + answer))(ui, -1);   /* HookConvContinue counts it */
                waitFrom = -1;
            }
            else if ((int)frame - waitFrom > 120)
            {
                /* no answer the box would take: on without the UI (its box may stay) */
                *(int *)(cur + 0x94) = -1;
                cur[0x98] = 1;
                convPresses++;
                waitFrom = -1;
                NetLog("# conversation %d: the dialogue box takes no answer: line %d passed without it", convCount, line);
            }
            if (toldFor != convCount) { toldFor = convCount; NetLog("# conversation %d: the other player went on, this one too", convCount); }
        }
        else waitFrom = -1;
    }
    __except (NetFault("conversation sync", GetExceptionInformation()))
    {
        static int told;
        if (!told) { told = 1; NetLog("# ERROR: conversation sync faulted: off for this scene"); }
        convOff = 1;
    }
}

/* ---- replay script ---- */
typedef struct
{
    int kind;            /* 'c' command, 'e' turn end */
    int origin;          /* ORIGIN_* of the recorded line */
    int actor, index, type, flag, endsBefore, luaBefore, depth;
    unsigned z, w;
    int ent;             /* entity id counter, -1 = not in the line */
    unsigned frame;      /* recorded tactics frame */
    long long step;      /* w=: the host's world step (see worldSteps), -1 = not in the line (older records) */
    int ao, to;          /* actor / type-2 target as actor ordinal (-1 = none or not an actor) */
    int statesBefore;    /* "state" lines in the record before it: the state to correct to before it is issued */
    int byGuest;         /* live guest: the host played it for this guest (" by=guest"): its own command back */
    unsigned char data[MAX_VEC_BYTES + 8];
    int dataLen;
    char name[64];
} Entry;
static Entry *script;
static int scriptLen, scriptPos;

/* The host's skip is for the cutscene running here once the replay has played what came before it — or once all that
 * is left before it is the games' own (the mission Lua's commands, the turn manager's: each game gives them itself,
 * and the cutscene holds the replay meanwhile) and a cutscene runs here. Until 2.12.0 only the first: the opening
 * dialogue of a mission the guest had joined from the host's save never got the host's skip. */
static int CutsceneNow(void);
static int SkipGateOpen(void)
{
    if (scriptPos >= skipPendingAt) return 1;
    if (!CutsceneNow()) return 0;
    for (int k = scriptPos; k < skipPendingAt && k < scriptLen; k++)
        if (script[k].origin == ORIGIN_PLAYER || script[k].origin == ORIGIN_AI) return 0;
    return 1;
}
static int endsSeen, luaSeen, idle, gateWait;
static int luaRecordedLen, endsRecordedLen;
static ULONGLONG worldTick;
/* World steps (2026-11-28): fixed steps of 1/60 s the tactics world ran since its scene was made (HookWorldUpdate). Logged
 * as w= on commands and turn ends, and the host's as "k <steps>" lines ~10 times a second: the guest's world runs exactly
 * as many steps between two commands as the host's did (lockstep, see HookWorldUpdate). */
static unsigned long long worldSteps;
static long long hostSteps = -1;   /* guest: the host's latest world step known (k lines, w= fields); -1 = none yet */
static long long hostStepsFirst = -1;   /* guest: the first one read since the replay (re)started: its save's step */
static int stepsAligned;           /* guest: worldSteps counts like the host's (0 after joining from a save) */

/* State correction (replay = network guest): before a recorded player command (or turn end) is issued, the world is
 * set to the state the record had just before it (positions, health, who is alive), so a divergence is repaired
 * instead of growing (what a host would send after every action). Lua does the setting (SetEntityPosition,
 * SetActorHealth, KillObject: coop.lua C.netFix); the dll asks with swh2_net_sync.txt
 *   "<state line number> <local ids by actor ordinal...>"
 * and waits until Lua writes that number to swh2_net_synced.txt (or SYNC_TIMEOUT frames). */
static wchar_t syncPath[MAX_PATH], syncedPath[MAX_PATH];
static int statesSynced, syncWanted, syncWait;
static int gatePassed;   /* scriptPos + 1 whose gate is passed (or timed out): not waited for again */
static int clearedFor;   /* scriptPos + 1 of the turn end whose faction was finished (FinishFaction) */

/* Dialogue / camera sequence on (the mission Lua writes swh2_net_cutscene.txt, coop.lua C.netCutscene): no replayed
 * command goes in then (run 7: commands during the intro dialogue left the game on an empty dialogue box), nor for
 * CUTSCENE_QUIET frames after. Read every 10 frames. */
static wchar_t cutscenePath[MAX_PATH];
static int cutsceneOn, quietFrames;
#define CUTSCENE_QUIET 90
/* Live guest: the waits of a file replay (made for a test run that matches a record to the frame) are far too long for
 * someone playing: each command of the other player came 2-5 s late (45 idle frames, a state correction, 45 again; 150
 * before an automatic one; 90 after every camera move — at 30 fps twice that). The order is all that matters live. */
#define LIVE_IDLE 2
#define LIVE_END_WAIT 40
/* Guest: frames the game's own turn-over end may take after the crew's turn end (one came 8 s late, test 2026-12-07). */
#define TURN_OVER_WAIT 600
#define LIVE_CUTSCENE_QUIET 20
static int live;

/* A live guest held by a camera sequence (not a dialogue: commands in one leave an empty dialogue box) for longer than
 * this goes on: a camera that never ended (our own follow, SetCameraTargetEntity, read as one) held the replay for good
 * while the host played on (2026-11-28, laptop test 4). */
#define LIVE_CAMERA_MAX 480
/* 2026-11-28 (laptop test 9): a live guest is not held by camera sequences at all. Lockstep gives every command at the
 * host's world step, where the host's camera was in the same state; the hold only made the guest late: a camera of the
 * turn change that never ended without the host's next turn end held the replay for LIVE_CAMERA_MAX frames (8 s, four
 * times in one battle: "a long pause before I see the result of a shot"), and every camera cost LIVE_CUTSCENE_QUIET
 * frames more. A dialogue still holds (commands in one leave an empty dialogue box), at most LIVE_TALK_MAX frames. */
#define LIVE_TALK_MAX 1800
static int CutsceneHold(void)
{
    static int cameraOn, cameraFrames, cameraToldAt = -1, talkFrames, talkToldAt = -1, afterTalk;
    if (frame % 10 == 0)
    {
        FILE *f = _wfopen(cutscenePath, L"r");
        char s[16] = "";
        if (f) { if (!fgets(s, sizeof s, f)) s[0] = 0; fclose(f); }
        cutsceneOn = s[0] == '1';
        cameraOn = cutsceneOn && strncmp(s + 1, " camera", 7) == 0;
    }
    if (live && guest)
    {
        if (cutsceneOn && !cameraOn)
        {
            if (++talkFrames > LIVE_TALK_MAX && scriptPos < scriptLen)
            {
                if (talkToldAt != scriptPos) { talkToldAt = scriptPos; NetLog("# DIFF: a dialogue held replay %d for %d frames: going on", scriptPos + 1, LIVE_TALK_MAX); }
                return 0;
            }
            quietFrames = 0;
            afterTalk = 1;
            return 1;
        }
        if (talkFrames > 120 && scriptPos < scriptLen)
            NetLog("# timing: a dialogue held the replay %d frames with %d of the host's entries waiting", talkFrames, scriptLen - scriptPos);
        talkFrames = 0;
        if (afterTalk && ++quietFrames < LIVE_CUTSCENE_QUIET) return 1;
        afterTalk = 0;
        return 0;
    }
    if (cameraOn && live && guest && scriptPos < scriptLen && ++cameraFrames > LIVE_CAMERA_MAX)
    {
        if (cameraToldAt != scriptPos) { cameraToldAt = scriptPos; NetLog("# DIFF: a camera sequence held replay %d for %d frames: going on", scriptPos + 1, LIVE_CAMERA_MAX); }
        return 0;
    }
    if (!cameraOn) cameraFrames = 0;
    if (cutsceneOn) { quietFrames = 0; return 1; }
    return ++quietFrames < (live ? LIVE_CUTSCENE_QUIET : CUTSCENE_QUIET);
}
#define SYNC_TIMEOUT 600


typedef ULONG_PTR (*AiStep_t)(void *ai, void *a2, void *a3, void *a4);
static AiStep_t realAiStep;
#define RVA_AiStep 0x4487b0

/* Enemy turn simulator update (enemyturnsimulator.cpp, every world frame from 0x480a10): starts the AI calculation for
 * the next actor (RequestOrders 0x449a30), executes finished orders (0x43be40 -> RequestAction) and ends the turn
 * (FactionDone) when every actor is done. The guest does not run it at all. */
typedef void (*EnemyTurn_t)(void *ets, void *dt);
static EnemyTurn_t realEnemyTurn;
#define RVA_EnemyTurn 0x43ac30

/* Tutorial popups (tutorialpopupsimulator.cpp): Show(sim, string_view *name, bool flag, float) 0x1520a0 — the
 * mission-start tutorials and Lua TutorialPopup. The input lock lets everyone close them (NetPopupTick). */
typedef ULONG_PTR (*PopupShow_t)(void *sim, void *name, ULONG_PTR flag, float f);
static PopupShow_t realPopupShow;
static ULONGLONG popupTick;
#define RVA_PopupShow 0x1520a0

/* TacticsScene constructor (0x488bb0, called with the new 0x2198-byte scene when a mission is entered or loaded): it
 * shuffles the reinforcement decks (missionspawntabledecks.cpp) with the shared RNG, which is seeded from the clock at
 * game start — so the same save spawned different reinforcements (run 5). The record logs "scene r=<z>:<w>"; the
 * replay sets that RNG state before the scene is built (a network host would send it with the mission). */
typedef void *(*SceneCreate_t)(void *scene, void *a2, void *a3, void *a4);
static SceneCreate_t realSceneCreate;
static unsigned sceneZ[16], sceneW[16];
static int scenesLen, scenePos;
#define RVA_SceneCreate 0x488bb0
/* Guest: the host's "won" line came (script length then, -1 = not), when, and whether the mission Lua was told
 * (swh2_net_won.txt "1": it ends the mission in victory, coop.lua C.netWon). Reset with every scene. */
static int hostWon = -1, wonTold;
static ULONGLONG hostWonAt;
static wchar_t wonPath[MAX_PATH];

/* Actor ordinals: entity ids drift between runs (special effects take numbers from the same counter), so actors are
 * named by the order they first appear in the actor list — the same on every PC that plays the same battle.
 * Logged as "actor <id> o=<ordinal>" when assigned; commands carry ao= (actor) and to= (actor target). */
#define MAX_ACTORS 4096
static int ordIds[MAX_ACTORS], ordLen;
static int ordSeed[MAX_ACTORS], ordSeedLen = -1;   /* guest: the host's actor ordinals ("ords" line), for joinedMid */
static void *ordSim;

/* Guest: its log's comment lines ("# ...", the mission Lua's too) and scene lines go to the host as well ("glog <time>
 * <line>", the host's swh2_net_guest.log): the guest's player rarely sends a log (2026-11-29, a friend's game: the
 * guest dropped twice, nothing to read). Read from this game's log file a few times a second, so what was written
 * while there was no connection goes out when it is back (glogAt = the bytes sent). */
static int glogOn;
static long long glogAt;
