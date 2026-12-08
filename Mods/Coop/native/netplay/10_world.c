/* World update hooks: fixed steps and lockstep pace, skeleton poses, camera once per frame, motion/jerk/anim diagnostics. Part of netplay.c (included in order). */
static ULONG_PTR HookSimUpdate(void *sim, void *arg)
{
    {
        ULONGLONG now = GetTickCount64(), gap = worldTick ? now - worldTick : 0;
        if (mode != NET_OFF && sim == mainSim) Diagnostics(now, gap);
    }
    worldTick = GetTickCount64();   /* heartbeat for the input lock: no update = paused, menu, loading */
    inputBlockUntil = 0;   /* the block is for the main menu until Continue: the battle is the player's */
    if (mode != NET_OFF && Origin() != ORIGIN_PREVIEW)
    {
        frame++;
        mainSim = sim;   /* the one tactics world (previews run on copies) */
        if (mapJoin) { mapJoin = 0; NetLog("# the host's mission from the map runs here (%d scene lines of the host taken)", scenePos); }
        mainSimScene = scenesMade;
        if (soloScene)
        {
            SoloTick(sim);
            sceneTick = GetTickCount64();   /* Place() = "base": the ghost / interior lines need it here too */
            /* A bar / shop / submarine entered alone: the host's shop and crew ops still apply (the map frames read
             * them themselves: not both). */
            if (!mapTick || GetTickCount64() - mapTick > 300) GopSceneTick();
            return realSimUpdate(sim, arg);
        }
        ScanActors(sim);
        CrewSigTick(sim);
        static unsigned sceneFrames;
        static int sceneSeen = -1;
        if (sceneSeen != scenesMade) { sceneSeen = scenesMade; sceneFrames = 0; }
        sceneFrames++;
        if (combatScene != 1 && sceneFrames % 15 == 0)
        {
            FILE *cf = _wfopen(combatPath, L"r");
            if (cf)
            {
                /* 2nd line: the source id of the Coop dll the mission Lua was installed with (C.dllSrc). */
                char script[128] = "", src[64] = "";
                if (!fgets(script, sizeof script, cf) || !fgets(src, sizeof src, cf)) src[0] = 0;
                fclose(cf);
                src[strcspn(src, "\r\n")] = 0;
                script[strcspn(script, "\r\n")] = 0;
                strncpy(combatScript, script, sizeof combatScript - 1);
                combatScene = 1;
                NetLog("# a combat mission");
                if (strcmp(SWH2COOP_SRC, "unknown") != 0 && (strncmp(src, "src:", 4) != 0 || strcmp(src + 4, SWH2COOP_SRC) != 0))
                    LuaStale(src[0] ? src : "none");
            }
            else if (combatScene < 0 && sceneFrames >= COMBAT_WAIT && NetLogHasFrom("# mission script", sceneLogAt))
            {
                /* The mission hook ran, but wrote no combat file: an older Coop Lua in the game's pak than this dll
                 * (Mods\Coop updated, Apply to game not clicked — laptop test 10: the host's whole battle counted as a
                 * bar, the guest's rejoins never came back). Still a combat mission. */
                combatScene = 1;
                NetLog("# a combat mission (by its mission script line: no combat file)");
                LuaStale("none");
            }
            else if (combatScene < 0 && sceneFrames >= COMBAT_WAIT)
            {
                combatScene = 0;
                NetLog(me == 1 ? "# not a combat mission (bar, submarine, shop): the guest isn't waited for, and doesn't follow here"
                               : "# not a combat mission (bar, submarine, shop)");
            }
        }
        sceneTick = GetTickCount64();
        if (combatScene == 1) battleTick = sceneTick;
        if (combatScene == 1) gopCampaign = NULL;   /* a battle may reload the campaign (checkpoint): only the map refreshes it */
        else if (combatScene == 0) GopSceneTick();
        /* Again every ~5 s: the host may load the mission after this game did (its new mission resets the wait). */
        static unsigned readyAt;
        /* Not from a battle the host has left: a guest frozen in its old mission said "ready" for the host's next one,
         * which then ran as if the guest were in (2026-11-28, laptop test 5). Only from a combat mission. */
        if (me == 2 && combatScene == 1 && !gaveUp && NetTcpState() == NET_TCP_CONNECTED && !HostMovedOn() && (readySentFor != NetTcpReconnects() + 1 || frame - readyAt >= 300) && NetTcpSend("ready"))
        {
            if (readySentFor != NetTcpReconnects() + 1) NetLog("# to host: ready (this game is in the battle)");
            readySentFor = NetTcpReconnects() + 1;
            readyAt = frame;
        }
        if (me && frame % 30 == 0) { SwapRead(); ReadCrew(); WriteStatus(sim); }
        if (me && namesDirty && frame % 10 == 0) ApplyNames();
        if (me) WatchOther();
        if (hosting) { HostPump(sim); TurnWatch(sim); }
        if (me && sim == mainSim) ApWatch(sim);
        Pump(sim);
        if (me == 2) { CamDeferRun(); if (sim == mainSim) OwnAimWatch(sim); }
        if (otherActing && frame - otherActingAt > 10 && !Busy(sim)) otherActing = 0;   /* its action is over */
        if (me && sim == mainSim) { PathRefresh(sim); RecastWatch(sim); }
        if (sim == mainSim) { AiGuestDone(sim); AiCrewReport(sim); }
        if (me && sim == mainSim) { AimWatch(); AimDraw(sim); MoveWatch(); MoveDraw(sim); SelectWatch(sim); }
        if (me == 2 && live) StuckWatch();

    }
    return realSimUpdate(sim, arg);
}

unsigned long long NetWorldTick(void) { return worldTick; }
/* nettcp.c WatchSave: a host save from a battle (the guest joins it). Not once this scene is won: the reward screens /
 * the base after the win still tick the won battle, its save was taken for the next battle and the guest left its map
 * for the menu (stand 2026-11-30). Not once the next scene began either (combatScene back to -1): the game's save right
 * after a lost battle, < 3 s after its last frame, holds the submarine / map and went out as "battle" - the guest
 * Continued it as the host's battle and sat in the submarine (2026-12-08 02:28). */
static int NetLogHasFrom(const char *text, long long from);
unsigned long long NetBattleTick(void)
{
    if (combatScene != 1 || soloScene) return 0;
    return me == 1 && battleTick && NetLogHasFrom("\nwon\r\n", sceneLogAt) ? 0 : battleTick;
}

/* Fixed time step for the tactics world (netplay test on): the world update 0x480a10(world, game, WorldDt *dt) normally
 * gets the frame time, and projectiles / movement integrate with it — run 8: the same enemy shot at the same RNG state
 * missed in the record and hit in the replay. Real time is accumulated and the world gets whole steps of 1/60 s (up to
 * 4 per frame, a frame without a due step updates with dt 0 like a paused game). The time scale (slow motion, Turbo) is
 * applied inside, after this. The outcome preview runs this function on its copy with its own fixed step: untouched.
 * WorldDt is { float dt; double time; } (the preview passes its copy's game time + 0x26a8 as time; the world hands it on
 * to its simulators): until 2026-11-28 the hook passed a lone float, the time was whatever lay next to it on the stack.
 * Now it is the steps' own time. */
typedef struct { float dt; float pad; double time; } WorldDt;
typedef ULONG_PTR (*WorldUpdate_t)(void *world, void *game, WorldDt *dt);
static WorldUpdate_t realWorldUpdate;
static float stepAcc;
#define RVA_WorldUpdate 0x480a10
#define FIXED_STEP (1.0f / 60.0f)
#define CATCH_UP 3
#define CATCH_UP_ENTRIES 3

/* Poses on the world steps (2026-11-28). Hits are decided per body part (bodyparts.xml: head = crits, shield = no
 * damage; a hat comes off), and the parts' polygons are where the skeleton's animation has them. The game advances the
 * skeletons once per FRAME with the frame time, outside the world update (0xc3ad0: 0x37c100(world + 0x3f8, dt, x) and
 * the skinned character simulator 0x57c4d0(world + 0x388, dt, x)); the outcome preview runs the same two after each of
 * its fixed world steps (0x4551e0 / 0x4551f7). So the same shot of the guest's at the same RNG state, angle, position
 * and facing took 1 HP on the guest and 0 on the host (hat): the target stood in another pose. Netplay: both run after
 * every fixed world step with its dt (x the time scale, as the frame does), the frame's own calls get dt 0. And
 * 0x57c4d0 skips characters outside the camera's view (world + 0x1c34: x, y, w, h — each PC's own camera) until they
 * are back in it: during our calls the view is everything. The frame's x (third argument) is passed on as it was. */
typedef void (*PoseSim_t)(void *sim, float dt, float x);
static PoseSim_t realActorPose, realSkinned;
static char *atActorPoseFrameRet, *atSkinnedFrameRet;
static float frameX = 1.0f;
static int poseSteps;   /* both hooks in: the poses go with the world steps */
#define RVA_ActorPose 0x37c100
#define RVA_Skinned 0x57c4d0
#define RVA_ActorPoseFrameRet 0xc3dec   /* return addresses of the frame's calls in 0xc3ad0 */
#define RVA_SkinnedFrameRet 0xc3e02

/* The world goes by fixed steps (HookWorldUpdate): the poses with it, the frame's own pose call does nothing. Not in a
 * scene the world goes by the frame (solo scene, a guest's bar / submarine): poses froze there (2026-12-06). */
static int LockstepWorld(void) { return mode != NET_OFF && !soloScene && !(guest && combatScene == 0); }

static void HookActorPose(void *sim, float dt, float x)
{
    if (poseSteps && LockstepWorld() && (char *)_ReturnAddress() == atActorPoseFrameRet) dt = 0;
    realActorPose(sim, dt, x);
}

static void HookSkinned(void *sim, float dt, float x)
{
    if (poseSteps && LockstepWorld() && (char *)_ReturnAddress() == atSkinnedFrameRet) { frameX = x; dt = 0; }
    realSkinned(sim, dt, x);
}

static void PoseStep(void *world, void *game, float step)
{
    if (!poseSteps) return;
    void *pose = NULL, *skin = NULL;
    float *view = NULL, scale = 1;
    __try
    {
        pose = *(void **)((char *)world + 0x3f8);
        skin = *(void **)((char *)world + 0x388);
        scale = *(float *)((char *)game + 0x1b70);
        if (skin) view = (float *)(*(char **)((char *)skin + 0x10) + 0x1c34);
        if (view) { volatile float probe = view[3]; (void)probe; }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    float d = step * scale;
    if (pose) realActorPose(pose, d, frameX);
    if (skin)
    {
        float keep[4];
        memcpy(keep, view, sizeof keep);
        view[0] = view[1] = -1e8f;
        view[2] = view[3] = 2e8f;
        realSkinned(skin, d, frameX);
        memcpy(view, keep, sizeof keep);
    }
}

/* Lockstep (2026-11-28). The fixed steps alone are not enough: between two commands the host's and the guest's worlds
 * ran a different number of steps (waiting for each other, the network, loading) — and with them the idle animations
 * (each starts at a random point of its loop, 0x56529d) and anything else on a timer. So the guest's world runs exactly
 * as many: the host logs its step count (w= on commands and turn ends, "k <steps>" lines every K_EVERY steps); the
 * guest's world is held (updates with dt 0, like a paused game) once it reaches the host's step of the next command
 * — or the host's latest step, if none has come — and Pump gives the command at that step. Behind the host by more
 * than CATCH_UP_STEPS it runs CATCH_UP times as fast, by more than JUMP_STEPS (the host waited for this game to load)
 * it just counts from the host's step. Not held while actions run or a dialogue / camera is on (they need the world,
 * and the host's took as long as it took there), or after HOLD_MAX frames held: a world gone past the host's step
 * counts on from the next command (Pump). Joined from the host's save: counts from the first host step after it. */
#define K_EVERY 3   /* was 6: the guest knows the host's step sooner, stands still less */
#define CATCH_UP_STEPS 20
#define JUMP_STEPS 600
#define HOLD_MAX 1200
static unsigned long long kLogged;
static unsigned holdFrames;
static long long releasedCap = -1;   /* held HOLD_MAX frames at this step: not held there again */
/* The world's own time in steps (WorldDt.time): worldSteps, but never back — Pump sets the lockstep count back when the
 * guest's world ran past the host's step during an action (until 2.11.2 the world's time went back with it, by up to
 * 3 s: "# world steps: ... counted from here"). */
static unsigned long long worldClock;
static unsigned long long WorldStepsNow(void) { return worldSteps; }

/* The camera once per frame (2026-11-30, laptop test 12: "the camera still jerks at the start and the end of a move").
 * The camera simulator (camerasimulator.cpp, update 0x5731b0(camera = [world + 0x330], WorldDt *) — targets at
 * camera + 0xa4, its scripted pans) is stepped inside the world update with the step's unscaled dt, so it moved as
 * many times in a frame as the world stepped there: the guest's world runs 0, 2 or 3 steps in a frame to keep up with
 * the host (x3 before its own returned command, x1.5 once an action is over — "# jerk ... 2:3,0 1:8,0 2:4,0"), and the
 * camera's motion jumped with it. Now in a battle of a network game the netplay's world steps leave the camera out
 * and it is updated once per frame with the frame's time, after the steps: it eases on as on a single PC whatever the
 * steps do. The actors it follows still move by steps; the camera's own smoothing takes those up. */
typedef void (*CamUpdate_t)(void *camera, WorldDt *dt);
static CamUpdate_t realCamUpdate;
static void *camObj;
static int camInSteps, camFrameOn;
#define RVA_CamUpdate 0x5731b0

static void HookCamUpdate(void *camera, WorldDt *dt)
{
    if (camInSteps) { camObj = camera; return; }   /* run once after the frame's steps (HookWorldUpdate) */
    realCamUpdate(camera, dt);
}

/* A guest world standing at the host's step for seconds = frozen animations, no moves (2026-12-06, the user: "often after
 * a join the guest's animations are frozen or it can't move; leaving and joining again helps" - not in any log). One
 * line when it has stood HELD_TELL_MS, one when it runs again. */
#define HELD_TELL_MS 3000
static void HeldWatch(int held, long long cap)
{
    static ULONGLONG since;
    static int told;
    ULONGLONG now = GetTickCount64();
    if (!held)
    {
        if (told) NetLog("# world steps: ran again after %.1f s held (step %llu)", (now - since) / 1000.0, worldSteps);
        since = 0; told = 0;
        return;
    }
    if (!since) since = now;
    if (!told && now - since >= HELD_TELL_MS)
    {
        told = 1;
        NetLog("# world steps: held %.1f s at the host's step %lld (here %llu, host's latest %lld, script %d/%d, connected %d, host heard %llu ms ago)",
               (now - since) / 1000.0, cap, worldSteps, hostSteps, scriptPos, scriptLen, NetTcpState() == NET_TCP_CONNECTED,
               NetTcpHostHeard() ? now - NetTcpHostHeard() : 0ULL);
    }
}

/* The live guest's cushion behind the host's latest step (steps): the network's jitter. Raised by 2 (up to 18) each
 * time the world had to stand at the host's step, lowered by 1 (down to 6) after a minute without that. */
static int lagWant = 6;
static unsigned lagWantAt, lagHeldAt;
static void LagWantHeld(void)
{
    if (!(live && guest)) return;
    if (frame - lagHeldAt > 1 && lagWant < 18)
    {
        lagWant += 2;
        NetLog("# pace: the world stood at the host's step: the cushion is now %d steps", lagWant);
    }
    lagHeldAt = lagWantAt = frame;
}

/* Motion trace (2026-11-29, the user: jerks of the camera and of walking actors on the guest). Every frame of a battle:
 * world steps run this frame (n: 1 is smooth, 0 = everything stood, 2+ = jumped), held at the host's step, the pace,
 * the lag behind the host, an action running, and the camera's view (world + 0x1c34: x, y, w, h — what 0x57c4d0 culls
 * with). Kept in swh2_net_motion.log (frames where something moves or the steps weren't 1; Collect logs takes it), and
 * in the main log (which the guest's sends to the host): one "# motion" line per action — how many of its frames had 0
 * or 2+ steps, were held, ran off x1, and the camera's jerks (change of its per-frame motion > MOTION_JERK of the view
 * width) — and a "# jerk" line with the last frames ("<steps>:<dx>,<dy>" in 1/1000 of the view width). */
#define MOTION_JERK 0.012f
#define MOTION_RING 12
static wchar_t motionPath[MAX_PATH];
static FILE *motionFile;
static int animSeenLen, animLogs;   /* the animation log below (HookAnimComp) */
static long motionBytes;
static struct
{
    int have, busy, jerkLogs;
    float cx, cy, vx, vy;
    unsigned jerkAt;
    struct { int n; short dx, dy; } ring[MOTION_RING];
    int ringAt;
    /* the action running now */
    unsigned start, frames, zero, multi, held, off, jerks;
    float jerkMax;
    long long lagMin, lagMax;
} mo;

static void MotionReset(void)
{
    mo.have = mo.busy = mo.jerkLogs = 0;
    mo.ringAt = 0;
    memset(mo.ring, 0, sizeof mo.ring);
    if (motionFile) fflush(motionFile);
    animSeenLen = animLogs = camLogs = 0;   /* a new scene: new entities */
    camLast.what = NULL;
}

static void MotionTrace(void *world, int n, int held, float rate, long long lag, int busy)
{
    if (!me || combatScene != 1) return;
    float view[4] = { 0, 0, 0, 0 };
    __try
    {
        char *skin = *(char **)((char *)world + 0x388);
        if (skin) memcpy(view, *(char **)(skin + 0x10) + 0x1c34, sizeof view);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
    float w = view[2] > 1 ? view[2] : 1, cx = view[0] + view[2] / 2, cy = view[1] + view[3] / 2;
    float vx = mo.have ? cx - mo.cx : 0, vy = mo.have ? cy - mo.cy : 0;
    float jx = (vx - mo.vx) / w, jy = (vy - mo.vy) / w, j = sqrtf(jx * jx + jy * jy);
    int moving = fabsf(vx) / w > 0.0005f || fabsf(vy) / w > 0.0005f;
    if (!mo.have) j = 0;
    mo.ring[mo.ringAt].n = n;
    mo.ring[mo.ringAt].dx = (short)(vx / w * 1000);
    mo.ring[mo.ringAt].dy = (short)(vy / w * 1000);
    mo.ringAt = (mo.ringAt + 1) % MOTION_RING;
    int rateOff = fabsf(rate - 1) > 0.01f;
    if (busy && !mo.busy)
    {
        mo.start = frame; mo.frames = mo.zero = mo.multi = mo.held = mo.off = mo.jerks = 0;
        mo.jerkMax = 0; mo.lagMin = LLONG_MAX; mo.lagMax = -1;
    }
    if (busy)
    {
        mo.frames++;
        if (n == 0) mo.zero++;
        if (n >= 2) mo.multi++;
        if (held) mo.held++;
        if (rateOff) mo.off++;
        if (j > MOTION_JERK) mo.jerks++;
        if (j > mo.jerkMax) mo.jerkMax = j;
        if (lag >= 0 && lag < mo.lagMin) mo.lagMin = lag;
        if (lag > mo.lagMax) mo.lagMax = lag;
    }
    if (!busy && mo.busy && mo.frames > 2)
        NetLog("# motion f=%u-%u w=%llu: an action, %u frames: %u of 0 steps, %u of 2+, %u held, %u off x1; camera jerks %u (max %.3f of the view); lag %lld..%lld, cushion %d",
               mo.start, frame, worldSteps, mo.frames, mo.zero, mo.multi, mo.held, mo.off, mo.jerks, mo.jerkMax,
               mo.lagMin == LLONG_MAX ? -1 : mo.lagMin, mo.lagMax, lagWant);
    mo.busy = busy;
    if (j > MOTION_JERK && frame - mo.jerkAt > 20 && mo.jerkLogs < 300)
    {
        char ctx[MOTION_RING * 20];
        int k = 0;
        for (int i = 0; i < MOTION_RING; i++)
        {
            int at = (mo.ringAt + i) % MOTION_RING;
            k += sprintf(ctx + k, " %d:%d,%d", mo.ring[at].n, mo.ring[at].dx, mo.ring[at].dy);
        }
        mo.jerkAt = frame;
        mo.jerkLogs++;
        NetLog("# jerk f=%u w=%llu: camera %.3f of the view (n=%d held=%d pace %.2f lag %lld %s, replay %d/%d, pending %d, other acting %d); frames:%s",
               frame, worldSteps, j, n, held, rate, lag, busy ? "action" : "idle", scriptPos, scriptLen, pending, otherActing, ctx);
    }
    if (live && guest && frame - lagWantAt > 3600 && lagWant > 6) { lagWant--; lagWantAt = frame; }
    if ((busy || moving || n != 1 || held) && motionPath[0] && motionBytes < 40L * 1024 * 1024)
    {
        if (!motionFile)
        {
            motionFile = _wfopen(motionPath, L"w");
            if (motionFile) fputs("# frame world-step steps held pace lag action camera-x camera-y view-w dx dy (1/1000 view) cushion replay/len pending\n", motionFile);
        }
        if (motionFile)
            motionBytes += fprintf(motionFile, "%u %llu %d %d %.2f %lld %d %.1f %.1f %.0f %d %d %d %d/%d %d\n", frame, worldSteps, n, held, rate, lag, busy,
                                   cx, cy, view[2], (int)(vx / w * 1000), (int)(vy / w * 1000), lagWant, scriptPos, scriptLen, pending);
        if (motionFile && frame % 60 == 0) fflush(motionFile);
    }
    mo.cx = cx; mo.cy = cy; mo.vx = vx; mo.vy = vy; mo.have = 1;
}

/* Animation states of the crewmates (2026-11-29, the user: the guest's own crewmate's animation breaks now and then,
 * e.g. after an attack). The animation simulator (animationsimulator.cpp, 0x564530) updates each animation component
 * with 0x564bc0(sim, component): [component] -> { int entity id; ... }, layers vector [component + 0x98, + 0xa0)
 * of 0x18 bytes, each { state machine *m; ... }; [m + 8] = its current state, whose name is the std::string at
 * + 0x48. On both PCs each change of a crewmate's state goes to the log —
 * "# anim f=<frame> w=<world step> id=<actor> L<layer> <from> -> <to>": the host's and the guest's lines for the same
 * actor should match; where the guest's stop or differ is where it broke. */
typedef void (*AnimComp_t)(void *sim, void *comp);
static AnimComp_t realAnimComp;
#define RVA_AnimComp 0x564bc0
#define ANIM_LOG_MAX 8000
#define ANIM_LAYERS 4
static struct { int id; const void *state[ANIM_LAYERS]; char name[ANIM_LAYERS][80]; } animSeen[16];

static void StdString(const char *s, char *out, int cap)
{
    size_t len = *(const size_t *)(s + 0x10), room = *(const size_t *)(s + 0x18);
    const char *p = room >= 16 ? *(const char *const *)s : s;
    if (len > (size_t)cap - 1) len = (size_t)cap - 1;
    int k = 0;
    for (size_t i = 0; i < len; i++) out[k++] = p[i] > ' ' && p[i] < 127 ? p[i] : '_';
    out[k] = 0;
    if (!k) strcpy(out, "''");
}

static void HookAnimComp(void *sim, void *comp)
{
    realAnimComp(sim, comp);
    if (!me || soloScene || animLogs >= ANIM_LOG_MAX || Origin() == ORIGIN_PREVIEW) return;
    __try
    {
        int id = **(int **)comp;
        if (!OwnerOf(id)) return;
        int s = 0;
        while (s < animSeenLen && animSeen[s].id != id) s++;
        if (s == animSeenLen)
        {
            if (animSeenLen == (int)(sizeof animSeen / sizeof animSeen[0])) return;
            memset(&animSeen[s], 0, sizeof animSeen[s]);
            animSeen[s].id = id;
            for (int L = 0; L < ANIM_LAYERS; L++) strcpy(animSeen[s].name[L], "-");
            animSeenLen++;
        }
        char *b = *(char **)((char *)comp + 0x98), *e = *(char **)((char *)comp + 0xa0);
        for (int L = 0; L < ANIM_LAYERS && b + L * 0x18 < e; L++)
        {
            char *m = *(char **)(b + L * 0x18);
            const void *st = m ? *(void **)(m + 8) : NULL;
            if (st == animSeen[s].state[L]) continue;
            char to[80] = "-", s88[26], sa8[26];
            if (st)
            {
                /* three strings of the state (+0x48 is a name only for some: "Idle"; +0x88, +0xa8 read by 0x564bc0 too) */
                StdString((const char *)st + 0x48, s88, 24);
                strcpy(to, s88);
                StdString((const char *)st + 0x88, s88, 24);
                StdString((const char *)st + 0xa8, sa8, 24);
                /* unnamed states apart: the state's place from the machine's definition [m] */
                sprintf(to + strlen(to), "|%s|%s@%llx", s88, sa8, (unsigned long long)((const char *)st - *(char **)m) & 0xffffff);
            }
            animLogs++;
            NetLog("# anim f=%u w=%llu id=%d own=%d L%d %s -> %s%s", frame, worldSteps, id, OwnerOf(id), L, animSeen[s].name[L], to,
                   animLogs == ANIM_LOG_MAX ? " (animation log full for this battle)" : "");
            animSeen[s].state[L] = st;
            strcpy(animSeen[s].name[L], to);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
}

static long long StepCap(int stopped)
{
    if (!guest || stopped) return -1;
    if (scriptPos < scriptLen) return script[scriptPos].step;   /* -1 in older records: not held */
    return live ? hostSteps : -1;
}

static ULONG_PTR HookWorldUpdate(void *world, void *game, WorldDt *dt)
{
    if (mode != NET_OFF && dt && Origin() != ORIGIN_PREVIEW) { IconvTick(world); IpickTick((char *)world); }
    if (mode == NET_OFF || soloScene || !dt || Origin() == ORIGIN_PREVIEW) return realWorldUpdate(world, game, dt);
    convWorld = world;
    /* Guest in a bar / submarine / shop: nothing there is the host's (it neither waits for nor follows this game), so
     * the world goes by the frame. Held at the host's steps it stood still once the host had left that scene (first
     * join from a submarine save, the host on the map: the guest could not walk, 2026-12-06). */
    if (!LockstepWorld()) return realWorldUpdate(world, game, dt);
    float d = dt->dt;
    if (!(d > 0)) d = 0;
    if (d > 0.1f) d = 0.1f;
    /* A live guest well behind the host (joined from the host's save: everything the host did since is replayed; or
     * after a slow spell) runs its world CATCH_UP times as fast until it is back: before, a rejoin replayed the host's
     * turn at normal speed, crewmates walking back from where the save had them (2026-11-28). Same fixed steps, more
     * of them per frame: the battle is the same. */
    int stopped = scenePos >= 0 && scenePos < scenesLen && sceneAt[scenePos] <= scriptPos;   /* the host is in another scene */
    int behind = live && guest && !stopped && scriptLen - scriptPos >= CATCH_UP_ENTRIES;
    long long cap = StepCap(stopped);
    if (cap >= 0 && !stepsAligned && hostStepsFirst >= 0)
    {
        worldSteps = (unsigned long long)hostStepsFirst;
        if (worldClock < worldSteps) worldClock = worldSteps;
        stepsAligned = 1;
        NetLog("# world steps: joined at the host's step %lld", hostStepsFirst);
    }
    if (!stepsAligned) cap = -1;
    if (cap >= 0 && cap - (long long)worldSteps > JUMP_STEPS && !Busy(mainSim))
    {
        NetLog("# world steps: %lld behind the host, counted from its step %lld", cap - (long long)worldSteps, cap);
        worldSteps = (unsigned long long)cap;
        if (worldClock < worldSteps) worldClock = worldSteps;
    }
    /* Live: the pace follows the distance to the host's latest step (2026-11-28, laptop test 9: "jerks", "it
     * stutters"): the world ran up to the latest step known, stood still until the next "k" line came (a few times a
     * second, as the network delivered them), and ran 3 times as fast whenever 3 entries waited (an enemy's aim and
     * shot and the next one's move) or it was a third of a second behind. Now it is fast only when far behind (a rejoin:
     * the host's turn replayed from its save), else slows down a little near that step and speeds up a little when it
     * falls behind, so it rarely has to stand still. */
    long long lag = cap >= 0 && live && hostSteps >= 0 ? hostSteps - (long long)worldSteps : -1;
    if (lag >= 0) { stats.lagSum += lag; stats.lagN++; if (lag > stats.lagMax) stats.lagMax = lag; }
    if (behind && lag >= 0 && lag < CATCH_UP_STEPS * 3) behind = 0;
    if (lag >= CATCH_UP_STEPS * 6) behind = 1;
    /* A frame of about one step's time is one step: the frame times jitter around 1/60 s at 60 Hz, and whole steps of
     * an accumulated time gave a frame of 0 steps here and 2 there now and then — a stop and a jump of everything that
     * moves (2026-11-29, the user: jerks on both PCs). Faster or slower screens accumulate as before. */
    if (d > FIXED_STEP * 0.85f && d < FIXED_STEP * 1.15f) d = FIXED_STEP;
    float raw = d;
    int busy = live && guest ? Busy(mainSim) : 0;
    /* This player's own command came back from the host: the steps up to it at full catch-up speed — it waited for the
     * world here to reach the host's step at ~10 steps behind, part of the "I click, half a second later it walks"
     * (2026-11-29, laptop test 11). The same steps are run, only sooner: the battle stays the same. Only while nothing
     * moves (an idle world: a few idle frames sooner); not while an action plays. */
    if (live && guest && !stopped && !busy && cap >= 0 && scriptPos < scriptLen && script[scriptPos].byGuest && cap > (long long)worldSteps) behind = 1;
    /* The pace (2026-11-29, the user: "a jerk when the move starts and another right after", "the enemy jumps onto its
     * end tile", "the camera jerks"): until 2.11.2 it changed with the distance to the host's latest step at any time —
     * x0.8 near it, x1.15 / x1.5 behind, x3 when entries queued — and a pace off x1 means frames of 0 or 2 steps while
     * actors walk. Now: while an action plays the world goes at x1 (x1.25 only when far behind); the distance to the
     * host is made up while the world is idle (x1.5 when behind the wanted distance, x0.5 when too close: a cushion of
     * lagWant steps for the network's jitter, so the guest rarely stands at the host's step waiting for the next). */
    if (behind) d *= CATCH_UP;
    else if (lag >= 0)
    {
        if (busy) { if (lag > lagWant + 40) d *= 1.25f; }
        else if (lag > lagWant + 3) d *= 1.5f;
        else if (lag < lagWant - 3 && lag >= 0) d *= 0.5f;
    }
    stepAcc += d;
    ULONG_PTR r = 0;
    int n = 0, held = 0;
    int camOnce = realCamUpdate && camFrameOn && me && combatScene == 1;
    if (camOnce) { camObj = NULL; camInSteps = 1; }
    for (; stepAcc >= FIXED_STEP && n < (behind ? 4 * CATCH_UP : 4); n++)
    {
        if (cap >= 0 && (long long)worldSteps >= cap && cap != releasedCap)
        {
            if (holdFrames < HOLD_MAX && !Busy(mainSim) && !CutsceneNow()) { held = 1; break; }
            if (holdFrames >= HOLD_MAX)
            {
                releasedCap = cap;
                NetLog("# world steps: held %d frames at the host's step %lld, going on", HOLD_MAX, cap);
            }
        }
        WorldDt step = *dt;
        step.dt = FIXED_STEP;
        step.time = (double)worldClock * FIXED_STEP;
        unsigned *g = Rng(), cosmetic[2] = { 0, 0 };
        int swapped = g && worldRngSet;
        if (swapped) { cosmetic[0] = g[0]; cosmetic[1] = g[1]; g[0] = worldRng[0]; g[1] = worldRng[1]; }
        r = realWorldUpdate(world, game, &step);
        if (g)
        {
            worldRng[0] = g[0]; worldRng[1] = g[1]; worldRngSet = 1;
            if (swapped) { g[0] = cosmetic[0]; g[1] = cosmetic[1]; }
        }
        worldSteps++;
        worldClock++;
        PoseStep(world, game, FIXED_STEP);
        stepAcc -= FIXED_STEP;
    }
    if (held) { stepAcc = 0; holdFrames++; }
    else if (n > 0) holdFrames = 0;
    HeldWatch(held, cap);
    if (n == 0)
    {
        WorldDt none = *dt;
        none.dt = 0;
        none.time = (double)worldClock * FIXED_STEP;
        r = realWorldUpdate(world, game, &none);
    }
    if (camOnce)
    {
        camInSteps = 0;
        if (camObj)
        {
            WorldDt cam = *dt;
            cam.dt = raw;
            cam.time = (double)worldClock * FIXED_STEP;
            __try { realCamUpdate(camObj, &cam); }
            __except (EXCEPTION_EXECUTE_HANDLER) { camFrameOn = 0; NetLog("# ERROR: the camera's own update faulted: back with the world steps"); }
        }
    }
    if (stepAcc > FIXED_STEP) stepAcc = 0;   /* too slow to keep up: the game slows down instead */
    if (held) LagWantHeld();
    MotionTrace(world, n, held, raw > 0 ? d / raw : 1.0f, lag, live && guest ? busy : Busy(mainSim));
    if (hosting && worldSteps - kLogged >= K_EVERY) { kLogged = worldSteps; NetLog("k %llu", worldSteps); }
    return r;
}

int NetActive(void) { return mode != NET_OFF; }
