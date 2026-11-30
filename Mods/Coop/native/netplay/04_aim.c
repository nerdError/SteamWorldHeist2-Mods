/* The other player's aim: angles, aim pose, sight line (TraceSystem), own aim hold while a command is in flight. Part of netplay.c (included in order). */
static void AimResolve(void)
{
    static const struct { DWORD rva; char **at; } list[] = {
        { RVA_ActorStore, &atActorStore }, { RVA_BodyStore, &atBodyStore }, { RVA_AnimStore, &atAnimStore },
        { RVA_Component, &atComponent }, { RVA_WeaponDef, &atWeaponDef }, { RVA_MapFind, &atMapFind },
        { RVA_TraceMake, &atTraceMake }, { RVA_TraceAim, &atTraceAim }, { RVA_PtrReset, &atPtrReset },
        { RVA_AnimInput, &atAnimInput }, { RVA_ActionMap, &atActionMap }, { RVA_ActionMapEnd, &atActionMapEnd },
        { RVA_ActionMapIdx, &atActionMapIdx }, { RVA_ActionDefs, &atActionDefs }, { RVA_TraceSystem, &atTraceSystem } };
    for (int i = 0; i < (int)(sizeof list / sizeof list[0]); i++)
    {
        DWORD rva = ExeRva(list[i].rva);
        *list[i].at = rva ? base + rva : NULL;
        if (!rva) atTraceMake = NULL;   /* one missing = no remote aim */
    }
}

static void *ComponentOf(void *sim, char *store, int id)
{
    char *world = *(char **)((char *)sim + 0x10);
    void *storage = ((Store_t)store)(world + 0x1c48);
    return storage ? ((Component_t)atComponent)(storage, id) : NULL;
}

/* Definition of the actor's action (by its name, as PlayerTurnSimulator and the aim UI look it up). */
static void *ActionDef(void *actor, int index)
{
    unsigned char *first = *(unsigned char **)((char *)actor + 0x50), *last = *(unsigned char **)((char *)actor + 0x58);
    if (index < 0 || index >= (last - first) / 0x38) return NULL;
    unsigned char *s = first + index * 0x38;
    __declspec(align(16)) View v;
    v.n = *(size_t *)(s + 0x10);
    v.p = *(size_t *)(s + 0x18) >= 16 ? *(const char **)s : (const char *)s;
    ULONG_PTR it = ((MapFind_t)atMapFind)(atActionMap, &v);
    if (it == *(ULONG_PTR *)atActionMapEnd) return NULL;
    int k = *(int *)(*(char **)atActionMapIdx + it * 40 + 0x20);
    return (*(void ***)atActionDefs)[k * 2];
}

static void AnimAim(void *sim, int id, int on)
{
    void *anim = ComponentOf(sim, atAnimStore, id);
    __declspec(align(16)) View v = { "aim", 3 };
    if (anim) ((AnimInput_t)atAnimInput)(NULL, anim, &v, (unsigned char)on);
}

typedef struct { int id, index, show, valid, active, drawn, traced, redo, face, traceBad; float a, b, drawnA, da, db; } RemoteAim;   /* da/db: shown */
static RemoteAim aims[8];
/* A part of the remote aim that faulted is off for the rest of the game, the others go on (2026-11-28, laptop: the
 * first try faulted somewhere and took the whole aim down, the host's own aim was then not sent either). */
static int aimAnimOff, aimTraceOff, aimTraceFaults;

/* Facing (2026-11-29, laptop test 11: "turning isn't synced, so the aim shows wrong"): the angles are the actor's own,
 * its facing — the direction GetEntityDirection reads, (x, y) at + 0x18 of its body component (store 0xd2580) — flips
 * when its player aims to the other side, and that flip stayed in the aiming game. Sent as d=1 / -1, set on the
 * shown actor before the angles. */
static float *FacingOf(void *sim, int id)
{
    if (!atBodyStore || !atComponent) return NULL;
    char *body = (char *)ComponentOf(sim, atBodyStore, id);
    return body ? (float *)(body + 0x18) : NULL;
}

/* "ao=<n> i=... a=... b=... s=... v=..." / "ao=<n> off" from the other player. */
static void AimFromLine(const char *p)
{
    if (!atTraceMake) return;
    int ao = -1, index = -1, show = 0, valid = 1;
    float a = 0, b = 0;
    if (sscanf(p, "ao=%d", &ao) != 1) return;
    int id = IdOfOrdinal(ao, -1), off = strstr(p, " off") != NULL;
    if (id < 0 || OwnerOf(id) == me) return;   /* ours: the other game shouldn't be aiming it */
    if (!off && sscanf(p, "ao=%d i=%d a=%f b=%f s=%d v=%d", &ao, &index, &a, &b, &show, &valid) != 6) return;
    RemoteAim *r = NULL;
    for (int k = 0; k < 8 && !r; k++) if (aims[k].id == id && (aims[k].active || aims[k].drawn)) r = &aims[k];
    for (int k = 0; k < 8 && !r && !off; k++) if (!aims[k].active && !aims[k].drawn) { r = &aims[k]; memset(r, 0, sizeof *r); r->id = id; }
    if (!r) return;
    if (off) { r->active = 0; return; }
    if (r->drawn && index != r->index) r->redo = 1;   /* another action (weapon): a new sight line */
    if (!r->active) r->traceBad = 0;   /* a new aim: its sight line is tried again */
    const char *d = strstr(p, " d=");
    r->face = d ? atoi(d + 3) : 0;
    r->index = index; r->a = a; r->b = b; r->show = show; r->valid = valid; r->active = 1;
}

static void AimUndraw(void *sim, RemoteAim *r)
{
    if (!r->drawn) return;
    void *actor = FindActor(sim, r->id);
    __try { if (actor && r->traced) ((PtrReset_t)atPtrReset)((char *)actor + 0xf8); }
    __except (EXCEPTION_EXECUTE_HANDLER) { aimTraceOff = 1; NetLog("# ERROR: the other player's sight line (%d) could not be taken down: sight lines off", r->id); }
    __try { if (actor && !aimAnimOff) AnimAim(sim, r->id, 0); }
    __except (EXCEPTION_EXECUTE_HANDLER) { aimAnimOff = 1; NetLog("# ERROR: the other player's aim pose (%d) could not be taken down: poses off", r->id); }
    r->drawn = r->traced = 0;
}

/* Where a fault inside the game's code was (Steam RVA) and its address, for the log. */
static DWORD faultRva, faultCode;
static ULONG_PTR faultAddr;
static int FaultWhere(EXCEPTION_POINTERS *e)
{
    faultCode = e->ExceptionRecord->ExceptionCode;
    ULONG_PTR at = (ULONG_PTR)e->ExceptionRecord->ExceptionAddress;
    faultRva = at >= (ULONG_PTR)base && at < (ULONG_PTR)base + 0x2000000 ? SteamRva((DWORD)(at - (ULONG_PTR)base)) : 0;
    faultAddr = e->ExceptionRecord->NumberParameters >= 2 ? e->ExceptionRecord->ExceptionInformation[1] : 0;
    return EXCEPTION_EXECUTE_HANDLER;
}

/* The trace code's first argument: the aim UI passes 0x27ec60([ui + 0x18]) — a system out of a container the UI
 * holds next to its world ([ui + 0x10]); that system's [+ 0x10] is the world again (0x3795d0 reads the entity manager
 * from there). Not known from the actor simulator: candidates (the UI object when this game aimed itself, pointer
 * fields of the simulator and the world) are tried and the first whose system leads back to the world is kept. */
static void *traceSystem, *aimUi;
static const char *traceFrom = "";
static void *TraceSystem(void *sim)
{
    if (traceSystem || !atTraceSystem) return traceSystem;
    char *world = *(char **)((char *)sim + 0x10);
    static char what[64];
    void *found = NULL;
    for (int k = 0; k < 2 + 64 + 64 && !found; k++)
    {
        void *cand = NULL;
        __try
        {
            if (k == 0) { cand = aimUi ? *(void **)((char *)aimUi + 0x18) : NULL; sprintf(what, "aim UI + 0x18"); }
            else if (k == 1) continue;
            else if (k < 66) { cand = *(void **)((char *)sim + (k - 2) * 8); sprintf(what, "simulator + %#x", (k - 2) * 8); }
            else { cand = *(void **)(world + (k - 66) * 8); sprintf(what, "world + %#x", (k - 66) * 8); }
            if (!cand || (ULONG_PTR)cand < 0x10000 || ((ULONG_PTR)cand & 7)) continue;
            char *sys = (char *)((Store_t)atTraceSystem)(cand);
            if (sys && (ULONG_PTR)sys >= 0x10000 && !((ULONG_PTR)sys & 7) && *(char **)(sys + 0x10) == world) found = sys;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { }
    }
    traceSystem = found;
    traceFrom = found ? what : "";
    NetLog(found ? "# the other player's sight line: trace system found (%s)" : "# the other player's sight line: no trace system found%s", traceFrom);
    if (!found) aimTraceOff = 1;
    return found;
}

/* Every frame of the main world. */
static void AimDraw(void *sim)
{
    if (!atTraceMake) return;
    int quiet = !Busy(sim) && !(live && scriptPos < scriptLen);
    for (int k = 0; k < 8; k++)
    {
        RemoteAim *r = &aims[k];
        if (!r->active && !r->drawn) continue;
        void *actor = FindActor(sim, r->id);
        if (!actor) { memset(r, 0, sizeof *r); continue; }
        if (r->redo) { r->redo = 0; AimUndraw(sim, r); }
        if (!r->active || !quiet || (r->traced && !r->show)) { AimUndraw(sim, r); continue; }
        /* The angles come 25 times a second: shown as they are, the aim moved in steps (2026-11-28, laptop test 5). */
        if (!r->drawn) { r->da = r->a; r->db = r->b; }
        else
        {
            r->da += (r->a - r->da) * AIM_GLIDE;
            r->db += (r->b - r->db) * AIM_GLIDE;
            if (fabsf(r->a - r->da) < 0.0005f) r->da = r->a;
            if (fabsf(r->b - r->db) < 0.0005f) r->db = r->b;
        }
        char *ac = (char *)actor;
        int stage = 0;
        __try
        {
            float *dir = r->face ? FacingOf(sim, r->id) : NULL;
            if (dir && dir[0] != 0 && (dir[0] < 0) != (r->face < 0)) { dir[0] = -dir[0]; r->drawnA = r->da + 1.0f; }   /* turned: drawn again */
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { r->face = 0; }
        if (r->drawn && r->da == r->drawnA) continue;
        __try
        {
            *(float *)(ac + 0xe0) = r->da;
            *(float *)(ac + 0xe4) = r->db;
            stage = 1;
            if (!r->drawn && !aimAnimOff) AnimAim(sim, r->id, 1);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            if (stage == 0) { NetLog("# ERROR: the other player's aim angles (%d) could not be set: remote aim off", r->id); atTraceMake = NULL; return; }
            aimAnimOff = 1;
            NetLog("# ERROR: the other player's aim pose (%d) could not be shown: poses off", r->id);
        }
        r->drawn = 1;
        r->drawnA = r->da;
        if (!r->show || aimTraceOff || r->traceBad) continue;
        stage = 0;
        __try
        {
            /* First argument as the modifier ShowActorProjectileTrace gives it for a crewmate that isn't selected
             * (0x3ba8e4: 0x27ec60(world)); the aim UI's own (a component of the selected one, 0x609784) faulted in the
             * trace code (2026-11-28, nettest --menu-join). */
            char *world = *(char **)((char *)sim + 0x10);
            (void)world;
            void *body = TraceSystem(sim), *action = ActionDef(actor, r->index);
            if (!body) continue;
            stage = 1;
            void *weapon = ((WeaponDef_t)atWeaponDef)(NULL, ac + (*(size_t *)(ac + 0x298) ? 0x288 : 0x268));
            stage = 2;
            if (body && action && weapon)
            {
                void *trace = ((TraceMake_t)atTraceMake)(body, actor, weapon, action, 0.0f);
                stage = 3;
                if (trace) ((TraceAim_t)atTraceAim)(body, actor, trace, 0.0f, (unsigned char)(r->valid != 0));
                r->traced = trace != NULL;
            }
            else if (!r->traced) NetLog("# the other player's sight line (%d): body %p action %p weapon %p", r->id, body, action, weapon);
        }
        __except (FaultWhere(GetExceptionInformation()))
        {
            static const char *what[] = { "body/action lookup", "weapon lookup", "making the trace", "pointing the trace" };
            /* Off for this aim only (laptop test 11: one fault took the sight lines away for the rest of the game,
             * "sometimes the aim line isn't shown though the weapon turns"); off for good after many. */
            r->traceBad = 1;
            if (++aimTraceFaults >= 12) aimTraceOff = 1;
            NetLog("# ERROR: the other player's sight line (%d) faulted in %s (code %08lx at %06lx, address %llx): %s",
                   r->id, what[stage], faultCode, faultRva, (unsigned long long)faultAddr,
                   aimTraceOff ? "sight lines off (12 faults), the raised weapon stays" : "no sight line for this aim, the next one tries again");
        }
    }
}

/* A command of this actor starts: its aim is over. */
static void AimDropFor(void *sim, int id)
{
    for (int k = 0; k < 8; k++)
        if (aims[k].id == id && (aims[k].active || aims[k].drawn)) { aims[k].active = 0; AimUndraw(sim, &aims[k]); }
}

/* Guest: the own crewmate stays in aim mode while its shot is on the way to the host ("after pressing attack the
 * crewmate puts the weapon away for a moment, then shoots"). The PlayerTurnSimulator leaves the aim mode right after
 * RequestAction (0x458e20(pts, -1, 0) in 0x4595c0 / 0x4597c0 / 0x459a10) — on a single PC the action starts in the same
 * frame; here it starts once the host's log has it. That call is put off until the returned command has started
 * (OwnAimRelease from the replay), as on one PC. Only the PTS (UI) state waits: the world is not touched, unlike a
 * held aim pose / angles, which only the guest's world had (suspected of a different bullet path, laptop test 13). */
#define RVA_PtsPickAction 0x458e20
typedef void (*PtsPickAction_t)(void *pts, int index, unsigned char keep);
static PtsPickAction_t realPtsPick;
/* Between RequestAction and that call the same functions also reset 0x30 bytes at + 0x104 of the system
 * 0x134440([pts + 8]) (+ 0x104 two floats, + 0x10c, + 0x110 qword, + 0x124 16 bytes zeroed): with the aim mode kept,
 * the crewmate still went to its idle pose for a frame (laptop test 17: anim 103dc8 -> 102948 -> 103dc8 right after the
 * send). Those bytes are taken from before the send while the shot is on its way; the reset ones come back with the
 * release. */
#define RVA_PtsInputSystem 0x134440
#define AIM_INPUT_AT 0x104
#define AIM_INPUT_LEN 0x30
typedef char *(*PtsInputSystem_t)(void *ctx);
static struct { int id; unsigned armed, at; void *pts; unsigned char keep; char *sys; unsigned char before[AIM_INPUT_LEN], reset[AIM_INPUT_LEN]; } ownAim;   /* armed = frame + 1 of the send */

static char *PtsInputSystem(void *pts)
{
    DWORD rva = ExeRva(RVA_PtsInputSystem);
    return rva && pts ? ((PtsInputSystem_t)(base + rva))(*(void **)((char *)pts + 8)) : NULL;
}

static void OwnAimHold(int id)
{
    if (me != 2 || !realPtsPick || id < 0) return;
    ownAim.id = id; ownAim.armed = frame + 1; ownAim.pts = NULL; ownAim.sys = NULL;
    __try { ownAim.sys = PtsInputSystem(lastPts); if (ownAim.sys) memcpy(ownAim.before, ownAim.sys + AIM_INPUT_AT, AIM_INPUT_LEN); }
    __except (EXCEPTION_EXECUTE_HANDLER) { ownAim.sys = NULL; }
}

static void HookPtsPick(void *pts, int index, unsigned char keep)
{
    if (me == 2 && index == -1 && ownAim.armed == frame + 1 && !ownAim.pts && pending)
    {
        ownAim.pts = pts; ownAim.keep = keep; ownAim.at = frame; ownAim.armed = 0;
        int differed = -1;
        __try
        {
            if (ownAim.sys && ownAim.sys == PtsInputSystem(pts))
            {
                memcpy(ownAim.reset, ownAim.sys + AIM_INPUT_AT, AIM_INPUT_LEN);
                differed = memcmp(ownAim.reset, ownAim.before, AIM_INPUT_LEN) != 0;
                memcpy(ownAim.sys + AIM_INPUT_AT, ownAim.before, AIM_INPUT_LEN);
            }
            else ownAim.sys = NULL;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { ownAim.sys = NULL; }
        static int told;
        if (told++ < 20) NetLog("# own aim: aim mode kept until the shot comes back (input %s)", differed < 0 ? "system not found" : differed ? "reset undone" : "unchanged");
        return;
    }
    realPtsPick(pts, index, keep);
}

static void OwnAimRelease(void *sim)
{
    (void)sim;
    void *pts = ownAim.pts;
    unsigned char keep = ownAim.keep;
    char *sys = ownAim.sys;
    ownAim.id = 0; ownAim.armed = 0; ownAim.pts = NULL; ownAim.sys = NULL;
    if (!pts) return;
    __try
    {
        if (sys && sys == PtsInputSystem(pts)) memcpy(sys + AIM_INPUT_AT, ownAim.reset, AIM_INPUT_LEN);
        realPtsPick(pts, -1, keep);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: the own aim mode could not be left after the shot"); }
}

/* Every frame of the guest's battle: the command was refused / lost. */
static void OwnAimWatch(void *sim)
{
    if (ownAim.armed && ownAim.armed + 1 < frame) ownAim.armed = 0;
    if (ownAim.pts && (!pending || frame - ownAim.at > 600)) OwnAimRelease(sim);
}

/* The own aim, sent to the other player. */
static int aimSentOrd = -1;
static ULONGLONG aimSeenAt, aimSentAt;

static void AimSend(const char *text)
{
    if (me == 1) { if (hosting) NetLog("aim %s", text); }
    else if (me == 2) { char line[128]; sprintf(line, "gaim %s", text); NetTcpSend(line); }
}

static void HookAimUpdate(void *ui, float *dt, void *state)
{
    realAimUpdate(ui, dt, state);
    aimUi = ui;
    if (!me || !mainSim) return;   /* the own aim is sent even when showing the other's failed */
    static int lastIndex, lastShow, lastValid, lastFace;
    static float lastA;
    int id, index, show, valid, face = 0;
    float a, b;
    __try
    {
        id = *(int *)((char *)ui + 0xfc);
        index = *(int *)((char *)ui + 0x100);
        show = state ? *((unsigned char *)state + 0xc8) != 0 : 0;
        valid = state ? *((unsigned char *)state + 0x6d) != 0 : 1;
        void *actor = id ? FindActor(mainSim, id) : NULL;
        if (!actor) return;
        a = *(float *)((char *)actor + 0xe0);
        b = *(float *)((char *)actor + 0xe4);
        float *dir = FacingOf(mainSim, id);
        face = dir && dir[0] != 0 ? (dir[0] < 0 ? -1 : 1) : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    int ao = OrdinalOf(id);
    if (ao < 0 || !Mine(id) || ownAim.pts) return;
    ULONGLONG now = GetTickCount64();
    if (aimSentOrd >= 0 && aimSentOrd != ao)
    {
        char off[32];
        sprintf(off, "ao=%d off", aimSentOrd);
        AimSend(off);
        aimSentOrd = -1;
    }
    aimSeenAt = now;
    int changed = aimSentOrd < 0 || index != lastIndex || show != lastShow || valid != lastValid || face != lastFace || fabsf(a - lastA) > 0.002f;
    if (!changed || now - aimSentAt < AIM_SEND_MS) return;
    char text[128];
    sprintf(text, "ao=%d i=%d a=%.5f b=%.5f s=%d v=%d d=%d", ao, index, a, b, show, valid, face);
    AimSend(text);
    aimSentOrd = ao;
    aimSentAt = now;
    lastIndex = index; lastShow = show; lastValid = valid; lastA = a; lastFace = face;
}

/* Tests (autopilot "aim <ordinal> <seconds>", host): aim lines for that crewmate as if its player aimed — the autopilot
 * gives commands without the aim UI, so the guest's showing of it is otherwise never seen in a test run. */
static int testAimOrd = -1;
static ULONGLONG testAimUntil;
void NetTestAim(int ordinal, int seconds)
{
    testAimOrd = ordinal;
    testAimUntil = GetTickCount64() + (ULONGLONG)seconds * 1000;
    NetLog("# test: aiming with ordinal %d for %d s", ordinal, seconds);
}
static void TestAim(void)
{
    if (testAimOrd < 0 || me != 1) return;
    ULONGLONG now = GetTickCount64();
    static ULONGLONG last;
    char text[128];
    if (now >= testAimUntil)
    {
        sprintf(text, "ao=%d off", testAimOrd);
        AimSend(text);
        testAimOrd = -1;
        return;
    }
    if (now - last < AIM_SEND_MS) return;
    last = now;
    float a = 0.35f * sinf((float)(now % 6283) / 1000.0f);   /* sweeps up and down */
    sprintf(text, "ao=%d i=4 a=%.5f b=%.5f s=1 v=1", testAimOrd, a, a);
    AimSend(text);
}

/* Every frame: the aim mode is gone (shot, cancelled, another crewmate). */
static void AimWatch(void)
{
    TestAim();
    if (aimSentOrd < 0 || GetTickCount64() - aimSeenAt < AIM_OFF_MS) return;
    char off[32];
    sprintf(off, "ao=%d off", aimSentOrd);
    AimSend(off);
    aimSentOrd = -1;
}
