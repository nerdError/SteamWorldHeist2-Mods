/* Actor turn end / "Wait" command, FinishFaction, move destinations (same-cell refusal), move target preview. Part of netplay.c (included in order). */
/* Same command as the record: actor by ordinal (by id for old records without ao=), action, target, flag. */
static int SameCommand(const Entry *e, int id, int ao, int index, int type, const unsigned char *data, int len, int to, int flag)
{
    if (e->ao >= 0 ? e->ao != ao : e->actor != id) return 0;
    if (e->index != index || e->type != type || e->dataLen != len || e->flag != flag) return 0;
    if (type == 2 && e->to >= 0) return e->to == to;
    return memcmp(e->data, data, len) == 0;
}

/* End of an actor's turn (0x390e20(ActorSimulator *, Actor *): action points to 0): the AI's order executor calls it
 * (0x43cf9c) when an enemy has nothing more to do, bypassing RequestAction; the turn manager ends the faction's turn
 * once no actor has usable points left. Without it the guest's enemy turn never ended by itself (an enemy that only
 * moved kept points). Logged as a command with action index -1:
 *   cmd <seq> o=ai a=<id> ao=<ordinal> i=-1 n=@done t=0: to=-1 fl=0 r=... e=... d=0 f=... pv=...
 * Other callers (the actor simulator, FactionDone for every actor) are consequences: not logged. */
typedef void (*EndActor_t)(void *sim, void *actor);
static EndActor_t realEndActor;
#define RVA_EndActor 0x390e20
#define INDEX_DONE (-1)

static void HookEndActor(void *sim, void *actor)
{
    if (soloScene) { realEndActor(sim, actor); return; }
    int origin = replaying && depth == 0 ? ORIGIN_REPLAY : Origin();
    int skip = me && origin == ORIGIN_AI && AI_TURN(sim) && OwnerOf(ActorId(actor)) && !Mine(ActorId(actor));   /* aicrew: the other game's */
    if (mode != NET_OFF && depth == 0 && !inFactionDone && !skip && (origin == ORIGIN_AI || origin == ORIGIN_REPLAY))
    {
        if (guest && origin == ORIGIN_AI && !(AI_TURN(sim) && OwnerOf(ActorId(actor)) == 2)) NetLog("# DIFF: the guest's AI ended an actor's turn (it should be off)");
        if (sim == mainSim) ScanActors(sim);
        int id = ActorId(actor);
        unsigned *r = Rng();
        NetLog("cmd %u o=%s a=%d ao=%d i=-1 n=@done t=0: to=-1 fl=0 r=%08x:%08x e=%d d=0 f=%u w=%llu pv=%u%s", ++seq, OriginLabel(origin),
               id, OrdinalOf(id), r ? r[0] : 0, r ? r[1] : 0, EntityCount(sim), frame, worldSteps, previews,
               mainSim && sim != mainSim ? "  # not the main actor simulator" : ""); RngMark();
    }
    depth++;
    realEndActor(sim, actor);
    depth--;
}

/* The turn manager (world update -> 0x483b40 -> 0x484c60) ends a faction's turn by itself (the single "end o=other" of
 * a recorded enemy turn) once nothing is going on, the list of actors still to act (turn state = [turn object + 0x18],
 * vector<int> at +0x48, emptied by the enemy turn simulator) is empty and no actor has usable action points (+0x90).
 * The AI's order executor writes those points itself ([actor + 0x90] = 0 after an order, 0x43be40), not through
 * RequestAction, so a guest that only replays the commands keeps enemies with points and the turn never ends — forcing
 * FactionDone instead gives a second, nested turn end the host did not have (it took the next recorded one). So when
 * the record says the enemy turn is over, the guest ends every actor's turn of the faction (0x390e20, as FactionDone
 * does for all of them a frame later anyway) and lets the game end the faction's turn its own way.
 * Returns the number of actors whose turn was ended (-1: turn state unreadable). */
/* " bt=<return addresses>" of the caller's caller (Steam-build RVAs; x = outside the exe). */
static void BackTrace(char *bt, size_t size)
{
    void *frames[8];
    int n = RtlCaptureStackBackTrace(2, 8, frames, NULL);
    strcpy(bt, " bt=");
    for (int i = 0; i < n; i++)
    {
        ULONG_PTR a = (ULONG_PTR)frames[i];
        char one[16];
        if (a > (ULONG_PTR)base && a < (ULONG_PTR)base + 0x1000000) sprintf(one, "%lx,", SteamRva((DWORD)(a - (ULONG_PTR)base)));
        else strcpy(one, "x,");
        if (strlen(bt) + strlen(one) < size) strcat(bt, one);
    }
}

/* Guest: frame of the last FinishFaction and the turn ends since. An enemy turn in which the host's AI gave no orders
 * (dormant enemies) ended at the guest with a second turn end in the same frame — the crew's turn, which the host's
 * game did not end: the guest then skipped its turn and fell behind (2026-11-27, nettest --late, 8/77). */
static unsigned finishedAt;
static int endsAfterFinish;
#define FINISH_FRAMES 3

static int FinishFaction(void *sim)
{
    finishedAt = frame;
    endsAfterFinish = 0;
    int ids[256], n = 0, cleared = 0;
    __try
    {
        char *turn = (char *)FactionDoneObject(sim), *state = turn ? *(char **)(turn + 0x18) : NULL;
        if (!state) return -1;
        int **first = (int **)(state + 0x48), **last = (int **)(state + 0x50);
        cleared = (int)(*last - *first);
        *last = *first;
        for (int *p = *(int **)(state + 0x28), *end = *(int **)(state + 0x30); p < end && n < 256; p++) ids[n++] = *p;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
    int ended = 0;
    inFactionDone++;   /* not logged as commands */
    for (int i = 0; i < n; i++)
    {
        void *actor = FindActor(sim, ids[i]);
        if (actor) { realEndActor(sim, actor); ended++; }
    }
    inFactionDone--;
    if (cleared) NetLog("# %d actors still to act struck off", cleared);
    return ended;
}

/* Host: turn ends logged when the crew last acted (TurnWatch: only a turn the crew played in can be stuck). */
static int crewActedFor = -1;

/* Host: where its own crewmates were last sent (the path's destination node: the first node of a move target). A guest
 * move to one of these is refused — both players could move at the same moment and end up in one cell: the guest
 * clicked a cell that was free in its game while the host's crewmate was already on its way there (2026-11-28). */
#define MAX_DESTS 16
static int destActor[MAX_DESTS], destNode[MAX_DESTS], destsLen;

static int MoveDestination(int type, const unsigned char *data, int len)
{
    return type == 4 && len >= 8 + 16 ? *(const int *)(data + 8) : -1;   /* 8 bytes, then the nodes: {u32 node, u32, float cost, pad} */
}

static void NoteDestination(int id, int node)
{
    if (node < 0) return;
    int k = 0;
    while (k < destsLen && destActor[k] != id) k++;
    if (k == destsLen)
    {
        if (destsLen == MAX_DESTS) return;
        destsLen++;
    }
    destActor[k] = id;
    destNode[k] = node;
}

/* The host's crewmate (alive here) last sent to this node, 0 = none. */
static int DestinationTaken(void *sim, int node)
{
    for (int k = 0; k < destsLen; k++)
        if (destNode[k] == node && FindActor(sim, destActor[k])) return destActor[k];
    return 0;
}

/* ---- "wait" ----
 * PlayerTurnSimulator "wait" (0x45bb20(pts): the HUD button / key, a signal of the HUD the PTS constructor connects):
 * the selected crewmate gives up the rest of its turn. With an action selected that still has uses ([entry + 0x28] > 0)
 * only that action's (0x390a90(sim, actor, index): its uses to 0, 0x390b10, then 0x390dd0 ends the actor's turn if
 * nothing is left), else every action point (0x390930(sim, actor, -1) -> EndActor 0x390e20). Not a RequestAction: before,
 * a guest's "wait" ended its crewmate's turn only in its own game and the host waited for that crewmate for ever
 * (2026-11-28: both games stuck). Logged as a command with action index -2, target = the selected action's index:
 *   cmd <seq> o=player a=<id> ao=<ordinal> i=-2 n=@wait t=2:<index> to=-1 fl=0 r=... e=... d=0 f=... pv=...
 * The guest sends it to the host instead of doing it; the host and the guest's replay do what the button does (RunWait). */
typedef void (*PtsWait_t)(void *pts);
typedef void *(*PtsSelected_t)(void *pts);
typedef void (*SpendAction_t)(void *sim, void *actor, int index);
static PtsWait_t realPtsWait;
#define RVA_PtsWait 0x45bb20
#define RVA_PtsSelected 0x459c40
#define RVA_SpendAction 0x390a90
#define RVA_SpendPoints 0x390930
#define INDEX_WAIT (-2)

/* Uses left of the actor's action (entry + 0x28), -1 = no such action. */
static int ActionUses(void *actor, int index)
{
    __try
    {
        unsigned char *first = *(unsigned char **)((char *)actor + 0x50), *last = *(unsigned char **)((char *)actor + 0x58);
        if (index < 0 || index >= (last - first) / 0x38) return -1;
        return *(int *)(first + index * 0x38 + 0x28);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

static void LogWait(void *sim, void *actor, int index, int origin)
{
    char hex[16];
    unsigned *r = Rng();
    int id = ActorId(actor);
    Hex(hex, (const unsigned char *)&index, 4);
    if (hosting) crewActedFor = endsLogged;
    NetLog("cmd %u o=%s a=%d ao=%d i=%d n=@wait t=2:%s to=-1 fl=0 r=%08x:%08x e=%d d=0 f=%u w=%llu pv=%u%s", ++seq, OriginLabel(origin), id,
           OrdinalOf(id), INDEX_WAIT, hex, r ? r[0] : 0, r ? r[1] : 0, EntityCount(sim), frame, worldSteps, previews, bySuffix); RngMark();
}

/* What the button does, for a crewmate of the other game (the host: the guest's; the guest: what the host's log says). */
static void RunWait(void *sim, void *actor, int index)
{
    DWORD spendAction = ExeRva(RVA_SpendAction), spendPoints = ExeRva(RVA_SpendPoints);
    if (!spendAction || !spendPoints) { NetLog("# ERROR: wait: game addresses not found"); return; }
    LogWait(sim, actor, index, replaying ? ORIGIN_REPLAY : ORIGIN_PLAYER);
    depth++;   /* the actor's turn end inside is a consequence, not a command */
    __try
    {
        if (index >= 0 && ActionUses(actor, index) > 0) ((SpendAction_t)(base + spendAction))(sim, actor, index);
        else ((SpendAction_t)(base + spendPoints))(sim, actor, -1);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: wait: the game's code failed"); }
    depth--;
}

static int SendCommand(int ao, int index, int type, const unsigned char *data, int len, int to, int flag, const char *name);

static void HookPtsWait(void *pts)
{
    if (soloScene) { realPtsWait(pts); return; }
    void *actor = NULL;
    int index = -1;
    DWORD selected = ExeRva(RVA_PtsSelected);
    if (mode != NET_OFF && me && selected)
    {
        __try { actor = ((PtsSelected_t)(base + selected))(pts); index = *(int *)((char *)pts + 0x30); }
        __except (EXCEPTION_EXECUTE_HANDLER) { actor = NULL; }
    }
    if (!actor || !mainSim) { realPtsWait(pts); return; }
    int id = ActorId(actor);
    if (HELD()) { NetLog("# wait dropped: waiting for the guest to enter the battle"); return; }
    if (live)
    {
        /* The guest's: the host does it (it comes back in the host's log, like a command). */
        if (!Mine(id)) NetLog("# wait for actor %d dropped: the host's", id);
        else if (pending && frame != pendingFrame) NetLog("# wait dropped: the previous command is still on its way to the host");
        else SendCommand(OrdinalOf(id), INDEX_WAIT, 2, (const unsigned char *)&index, 4, -1, 0, "@wait");
        return;
    }
    LogWait(mainSim, actor, index, ORIGIN_PLAYER);
    depth++;
    realPtsWait(pts);
    depth--;
}

/* ---- the other player's move target (2026-11-28, the user's wish after the aim) ----
 * The tactics UI (0x5fe970) shows the tile under the pointer with 0x5f9de0(cursor, node, -, -) every frame while a
 * crewmate is selected ([ui + 0x1b0] = hovered nav node, -1 none): node i is entry i (0x48 bytes) of the vector at
 * [[game + 0x1cc8]] ([cursor] = game; [game + 0x1cc8] points to the vector — 2.6.0 read it as the vector and sent
 * junk 0.0,0.1), its position (2 floats) at + 0x24, plus [[0xea19d0] + 0xc44 / 0xc48] as the game's cursor. The own one goes to the other player as
 * "move ao=<n> x=<x> y=<y>" (host: in its log; guest: "gmove ..." to the host, played at once, not logged) when the
 * tile changes, "move ao=<n> off" 250 ms after the cursor is gone. The other game writes swh2_net_move.txt
 * "<seq> <actor id> <owner> <x> <y>" / "<seq> off" — the mission Lua puts a marker with the owner's nick there
 * (coop.lua C.netMove, entity coop_move_N) — while its world is quiet, and takes it down at any command of that actor. */
typedef void (*CursorNode_t)(void *cursor, long long node, int a, int b);
static CursorNode_t realCursorNode;
#define RVA_CursorNode 0x5f9de0
#define RVA_CursorOffset 0xea19d0   /* pointer to the tuning values; + 0xc44 / 0xc48 = the tile cursor's offset */
#define MOVE_SEND_MS 60
#define MOVE_OFF_MS 1500   /* the marker stays a while after the pointer left the tile (user: it went too fast) */
static int moveSentOrd = -1;
static float moveSentX, moveSentY;
static ULONGLONG moveSeenAt, moveSentAt;
static wchar_t movePath[MAX_PATH];
static struct { int id, shown, want; float x, y; } remoteMove = { -1, 0, 0, 0, 0 };

static int CurrentFactionActors(void *sim, int *ids, int max);
static int CutsceneNow(void);

/* A crewmate whose faction's turn it is, with points left, the world quiet. */
static int MayMove(int id)
{
    if (!mainSim || Busy(mainSim)) return 0;
    void *a = FindActor(mainSim, id);
    if (!a || !HasPoints(a)) return 0;
    int ids[256], n = CurrentFactionActors(mainSim, ids, 256);
    for (int i = 0; i < n; i++) if (ids[i] == id) return 1;
    return 0;
}

static void MoveSend(const char *text)
{
    if (me == 1) { if (hosting) NetLog("move %s", text); }
    else if (me == 2) { char line[128]; sprintf(line, "gmove %s", text); NetTcpSend(line); }
}

static void HookCursorNode(void *cursor, long long node, int a, int b)
{
    realCursorNode(cursor, node, a, b);
    if (!me || !mainSim || !lastPts) return;
    DWORD selected = ExeRva(RVA_PtsSelected);
    int id;
    float x, y;
    __try
    {
        void *actor = selected ? ((PtsSelected_t)(base + selected))(lastPts) : NULL;
        if (!actor) return;
        id = ActorId(actor);
        char *game = *(char **)cursor, *nodes = *(char **)(game + 0x1cc8);   /* a pointer to the vector */
        char *first = *(char **)nodes, *last = *(char **)(nodes + 8);
        if (node < 0 || node >= (last - first) / 0x48) return;
        DWORD tune = ExeRva(RVA_CursorOffset);
        char *t = tune ? *(char **)(base + tune) : NULL;   /* the game adds this to the tile, as its cursor does */
        x = *(float *)(first + node * 0x48 + 0x24) + (t ? *(float *)(t + 0xc44) : 0);
        y = *(float *)(first + node * 0x48 + 0x28) + (t ? *(float *)(t + 0xc48) : 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    int ao = OrdinalOf(id);
    if (ao < 0 || !Mine(id) || !(x == x) || !(y == y)) return;
    /* Only a crewmate that can move now (2026-11-28, laptop test 9: "a phantom pointer in random places, between the
     * turns"): the tile cursor also runs for the selected crewmate during the other turns and with no points left. */
    if (!MayMove(id)) return;
    ULONGLONG now = GetTickCount64();
    moveSeenAt = now;
    if (ao == moveSentOrd && x == moveSentX && y == moveSentY) return;
    if (now - moveSentAt < MOVE_SEND_MS) return;
    static int told;
    if (!told) { told = 1; NetLog("# move target: first tile %lld at %.1f,%.1f (actor %d)", node, x, y, id); }
    char text[96];
    sprintf(text, "ao=%d x=%.1f y=%.1f", ao, x, y);
    MoveSend(text);
    moveSentOrd = ao; moveSentX = x; moveSentY = y; moveSentAt = now;
}

/* Every frame: the tile cursor is gone (moved, cancelled, aiming, another crewmate). */
static void MoveWatch(void)
{
    if (moveSentOrd < 0 || GetTickCount64() - moveSeenAt < MOVE_OFF_MS) return;
    char off[32];
    sprintf(off, "ao=%d off", moveSentOrd);
    MoveSend(off);
    moveSentOrd = -1;
}

static void MoveMarkerFile(int on)
{
    static int markSeq;
    FILE *f = _wfopen(movePath, L"w");
    if (!f) return;
    if (on) fprintf(f, "%d %d %d %.1f %.1f\n", ++markSeq, remoteMove.id, OwnerOf(remoteMove.id), remoteMove.x, remoteMove.y);
    else fprintf(f, "%d off\n", ++markSeq);
    fclose(f);
}

static void MoveFromLine(const char *p)
{
    int ao = -1;
    float x, y;
    if (sscanf(p, "ao=%d", &ao) != 1) return;
    int id = IdOfOrdinal(ao, -1);
    if (id < 0 || OwnerOf(id) == me) return;   /* ours: the other game shouldn't be moving it */
    if (strstr(p, " off")) { if (remoteMove.id == id) remoteMove.want = 0; return; }
    if (sscanf(p, "ao=%d x=%f y=%f", &ao, &x, &y) != 3) return;
    if (remoteMove.shown && (remoteMove.id != id || remoteMove.x != x || remoteMove.y != y)) remoteMove.shown = 0;   /* moved: shown again below */
    remoteMove.id = id; remoteMove.x = x; remoteMove.y = y; remoteMove.want = 1;
}

/* Every frame of the main world: the marker up only while the world is quiet and this game has played what came
 * before (as the aim). */
static void MoveDraw(void *sim)
{
    int quiet = !Busy(sim) && !(live && scriptPos < scriptLen);
    int on = remoteMove.want && quiet && remoteMove.id >= 0 && MayMove(remoteMove.id);
    if (on && !remoteMove.shown) { remoteMove.shown = 1; MoveMarkerFile(1); }
    else if (!on && remoteMove.shown) { remoteMove.shown = 0; MoveMarkerFile(0); }
}

/* A command of this actor starts: its move target is over. */
static void MoveDropFor(int id)
{
    if (remoteMove.id != id) return;
    remoteMove.want = 0;
    if (remoteMove.shown) { remoteMove.shown = 0; MoveMarkerFile(0); }
}
