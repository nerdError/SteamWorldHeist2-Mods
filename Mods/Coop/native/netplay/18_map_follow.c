/* World map follow (docs/MULTIPLAYER_MAP.md P2), netplay on: the host on its map logs its sub every FOLLOW_MS
 * ("mapsnap t= x= y= hx= hy= vx= vy=", in the log stream) and the guest puts the latest one into its own sub BEFORE each
 * WorldMapSimulator::Update; while snapshots come, the guest's sailing input is muted (NetMapFollow, swh2coop.c). The
 * Box2D body owns the position: a write sticks only through the RigidPhysicsComponent dirty byte +0x59 (the physics step
 * inside the update copies PositionComponent -> body, steps, writes back); velocity goes into the b2Body itself. With the
 * probe on, the guest's probe log says once a second how far the update moved the sub from the write (~ |v| * dt). The
 * guest reads the replay file itself (own offset), not via ReadMore. */

#define FOLLOW_MS 100

typedef struct { float x, y, hx, hy, vx, vy; int have, depth, day; ULONGLONG at, t; } MapSnap;   /* at: read here; t: host's clock */
#define DEPTH_NONE (-99999)
#define FOLLOW_READ_MS 30
#define FOLLOW_AHEAD_MAX 0.25f   /* s: extrapolation along the snapshot velocity at most this far */
#define FOLLOW_STALE 1.2f        /* s: an older snapshot (host paused / left the map) holds the sub still; > the
                                    * 0.7-1 s late-line stalls seen in play (2026-12-07), which only slow the sub */
#define FOLLOW_LIVE_MS 2000      /* MapQuiet: a snapshot this fresh keeps the guest's own map simulators off */
#define FOLLOW_DELAY_MS 220      /* least delay: the guest's sub shows the host's at host time - this: two snapshots (~110 ms apart) around it */
#define FOLLOW_DELAY_MAX 1000    /* adaptive delay (followDelay) cap */
#define FOLLOW_DELAY_PAD 80      /* target delay = the latest line's lateness + this */
#define FOLLOW_DELAY_HOLD 180000 /* ms a raised target stays before it falls back to FOLLOW_DELAY_MS (stalls came every 2-3 min) */
#define FOLLOW_DELAY_RATE 0.25f  /* delay change per ms of real time: the shown sub runs at 0.75x..1.25x speed, never backwards */
#define FOLLOW_SNAP_MS 150       /* a line this much faster than the clock offset: the offset jumps to it */
#define FOLLOW_RING 32           /* 3.2 s of snapshots: covers FOLLOW_DELAY_MAX */
static MapSnap followSnap;       /* newest */
static MapSnap followRing[FOLLOW_RING];   /* recent snapshots, oldest first */
static int followRingLen;
static long long followClock;    /* guest tick - host t, smoothed (FollowFromLine); valid while followRingLen */
static long long followOffset = -1;
/* Jitter buffer: late lines (0.7-1 s, every 2-3 min in play) raise the target; the shown delay moves to it smoothly. */
static float followDelay = FOLLOW_DELAY_MS, followDelayTarget = FOLLOW_DELAY_MS;
static ULONGLONG followDelayRaised, followDelayStep;
static ULONGLONG followNextSnap, followNextLog, followNextRead;
static char *followPos, *followBody, *followActor;   /* player components (node + 0x18), found on map entry */
static float followWritten[2];
static int followWrote, followFrames;
static double followDriftSum, followDriftMax, followPreMax;
static void EnemyStart(char *scene, int player);
static void EnemyScan(char *scene, int player, ULONGLONG now);
static void EnemyApply(char *sim, ULONGLONG now);
static int MapDay(char *sim);
static int MapDepthOf(void *depthTable, int id);
static void *MapDepthTableNow(void);
static void SpawnPlayerDepth(char *mapSim, char *scene, int player, int d);
static void SpawnSelfTest(char *mapSim, char *scene, int player, ULONGLONG now);
static void EnemyLine(const char *p);
static void MissionFromLine(const char *p, long long hostByte);
static void MissionTick(char *mapSim);
static void LootFromLine(const char *p);
static void LootTick(char *mapSim);
static void SetupFromLine(const char *p);
static void SetupTick(char *mapSim);
static void SetupCrewFromLine(const char *p);
static void SetupEndFromLine(const char *p);
static void SetupPageFromLine(const char *p);
static void SetupHostTick(void);
static void MissionSelfTest(char *mapSim, ULONGLONG now);
static void EnemyReport(ULONGLONG now);

/* index-th EntityComponentTable of the scene (from 0) whose class name contains cls, or NULL. */
static char *MapTableOf(char *scene, const char *cls, int index)
{
    ULONG_PTR tables;
    if (!MapRead(scene + 0xc90, &tables, 8)) return NULL;
    for (int i = 0; i < 400; i++)
    {
        ULONG_PTR t;
        if (!MapRead((char *)tables + 8 * i, &t, 8)) break;
        const char *name = t ? MapClassOf((void *)t) : NULL;
        if (name && strstr(name, "EntityComponentTable") && strstr(name, cls) && index-- == 0) return (char *)t;
    }
    return NULL;
}

/* Entity ids of a component table in order: node list at +0xd0 (head sentinel), count +0xd8, node + 0x10 id,
 * node + 0x18 component. Calls fn(ctx, id, component) for each; stops early when fn returns 0. */
static void MapEachIn(char *table, int (*fn)(void *ctx, int id, char *comp), void *ctx)
{
    ULONG_PTR head, node;
    size_t size = 0;
    if (!table) return;
    MapRead(table + 0xd8, &size, 8);
    if (!MapRead(table + 0xd0, &head, 8) || !MapRead((void *)head, &node, 8)) return;
    for (size_t n = 0; n < size && n < 20000 && node && node != head; n++)
    {
        int e = 0;
        MapRead((char *)node + 0x10, &e, 4);
        if (!fn(ctx, e, (char *)node + 0x18)) return;
        if (!MapRead((void *)node, &node, 8)) break;
    }
}

typedef struct { int id; char *found; } MapFindCtx;
static int MapFindFn(void *ctx, int id, char *comp)
{
    MapFindCtx *c = (MapFindCtx *)ctx;
    if (id != c->id) return 1;
    c->found = comp;
    return 0;
}

/* Component of entity id in the first table whose class name contains cls and has it (node + 0x18), or NULL. */
static char *MapComponentOf(char *scene, int id, const char *cls)
{
    MapFindCtx c = { id, NULL };
    char *t;
    for (int i = 0; !c.found && (t = MapTableOf(scene, cls, i)) != NULL; i++) MapEachIn(t, MapFindFn, &c);
    return c.found;
}

static char *FollowScene(char *sim, int *player)
{
    ULONG_PTR sub, scene;
    if (!MapRead(sim + 0x3e0, &sub, 8) || !MapRead((char *)sub + 0x10, &scene, 8) || !scene) return NULL;
    if (!MapRead((char *)scene + 0xe18, player, 4)) return NULL;
    return (char *)scene;
}

/* Map entry (HookMapUpdate saw a new map): find the player's components again. */
static void FollowStart(char *sim)
{
    int player = 0;
    char *scene = FollowScene(sim, &player);
    followPos = scene ? MapComponentOf(scene, player, "PositionComponent") : NULL;
    followBody = scene ? MapComponentOf(scene, player, "RigidPhysicsComponent") : NULL;
    followActor = scene ? MapComponentOf(scene, player, "WorldMapActorComponent") : NULL;
    followWrote = 0;
    if (scene) EnemyStart(scene, player);
    if (probeLog) fprintf(probeLog, "# follow: player %d pos %p body %p actor %p (me %d)\n", player, followPos, followBody, followActor, me);
}

/* The snapshot is kept across the guest's own scenes (bar, shop): back on the map before the host, the guest's sub waits
 * at the host's last place, sailing muted (it went off alone before). The main menu forgets it (a new campaign). */
static void FollowForget(void)
{
    followSnap.have = 0;
    followRingLen = 0;
}

static void FollowFromLine(const char *p)
{
    MapSnap s;
    s.depth = DEPTH_NONE;
    s.day = -1;
    if (sscanf(p, "t=%llu x=%f y=%f hx=%f hy=%f vx=%f vy=%f d=%d day=%d", &s.t, &s.x, &s.y, &s.hx, &s.hy, &s.vx, &s.vy, &s.depth, &s.day) < 7) return;
    s.have = 1;
    s.at = GetTickCount64();
    if (followRingLen && s.t <= followRing[followRingLen - 1].t) followRingLen = 0;   /* the host's clock restarted */
    {
        /* Follows the least delayed line but moves at most a few ms per snapshot: a jump of the clock offset (the
         * fastest line leaving a window) moved the interpolated sub by |v| * jump - a visible jerk. */
        /* A first line read late (the join's / map entry's hitch) set the offset seconds too high, and 3 ms per snapshot
         * took a minute to come down: the guest's sub ran ~2 s behind the host's (2026-12-06). Far off = jump to it. */
        long long d = (long long)s.at - (long long)s.t;
        if (!followRingLen || d < followClock - FOLLOW_SNAP_MS)
        {
            if (followRingLen) NetLog("# map follow: host clock offset %lld -> %lld ms (a faster line)", followClock, d);
            followClock = d;
        }
        else if (d < followClock) followClock -= d < followClock - 3 ? 3 : followClock - d;
        else followClock += 1;
        /* Every 30 s: how late the lines came over the offset (network + file batches), for lag reports. */
        static ULONGLONG nextTell;
        static long long lateMax;
        static int lines;
        if (d - followClock > lateMax) lateMax = d - followClock;
        if (d - followClock + FOLLOW_DELAY_PAD > followDelayTarget)
        {
            followDelayTarget = (float)(d - followClock + FOLLOW_DELAY_PAD > FOLLOW_DELAY_MAX ? FOLLOW_DELAY_MAX : d - followClock + FOLLOW_DELAY_PAD);
            NetLog("# map follow: a line %lld ms late, delay target %.0f ms", d - followClock, followDelayTarget);
        }
        if (d - followClock + FOLLOW_DELAY_PAD >= followDelayTarget - 1) followDelayRaised = s.at;
        else if (followDelayTarget > FOLLOW_DELAY_MS && s.at - followDelayRaised > FOLLOW_DELAY_HOLD)
        {
            followDelayTarget = FOLLOW_DELAY_MS;
            NetLog("# map follow: no late lines for %d s, delay target back to %d ms", FOLLOW_DELAY_HOLD / 1000, FOLLOW_DELAY_MS);
        }
        lines++;
        if (s.at >= nextTell)
        {
            if (nextTell) NetLog("# map follow: %d snapshots, offset %lld ms, latest line up to %lld ms over it, shown %.0f ms behind", lines, followClock, lateMax, followDelay);
            nextTell = s.at + 30000;
            lateMax = 0;
            lines = 0;
        }
    }
    if (followRingLen == FOLLOW_RING) memmove(followRing, followRing + 1, sizeof followRing - sizeof *followRing), followRingLen--;
    followRing[followRingLen++] = s;
    followSnap = s;
}

/* Guest: new complete "map..." / "op" lines of the replay file since the last call. Off the map (onMap 0: a shop / bar /
 * submarine scene, 10_world.c) only the progression ops are taken - the host shops there too - the rest is passed over
 * as the old jump to the end on map entry did. followOffset -2 = rebased at a "mapmission" line: off the map read on
 * after that line, on the map from the end. */
/* The host quit to its main menu off a battle ("hostmenu"): this game goes there too and waits for the host's next
 * save (its Continue: the host saves for a guest joining on the map), as a map rejoin does. */
static void FollowHostMenu(void)
{
    if (me != 2 || !live || rejoinAskedAt) return;
    NetLog("# the host quit to the main menu: this game too, the host's next save joins it");
    rejoinAskedAt = joinStartedAt = GetTickCount64();
    hostMenuWait = 1;
    needFrom = NetTcpBase() + followOffset;
    NetQuitToMenu();
}

static void HostPlaceFromLine(const char *p)
{
    char w[16] = "";
    if (sscanf(p, "%15s", w) == 1)
    {
        if (strcmp(hostPlace, w)) NetLog("# host place: %s -> %s (guest place %s)", hostPlace, w, Place());
        strcpy(hostPlace, w);
    }
}

static void MapSeqFromLine(const char *text);
static void FollowRead(int onMap)
{
    static char line[2 * (MAX_VEC_BYTES + 8) + 512];
    FILE *f = _wfopen(replayPath, L"rb");
    if (!f) return;
    if (_fseeki64(f, 0, SEEK_END) == 0)
    {
        long long size = _ftelli64(f);
        if (followOffset == -2 && !onMap && _fseeki64(f, 0, SEEK_SET) == 0 && fgets(line, sizeof line, f) && line[0] && line[strlen(line) - 1] == '\n')
        {
            followOffset = (long long)strlen(line);
            gopLastApplied = 0;
            gopHeldLen = 0;
        }
        else if (followOffset < 0 || followOffset > size) { followOffset = size; gopLastApplied = 0; gopHeldLen = 0; }   /* first call / rebased: from the end */
    }
    if (_fseeki64(f, followOffset, SEEK_SET) == 0)
        while (fgets(line, sizeof line, f))
        {
            size_t n = strlen(line);
            if (n == 0 || line[n - 1] != '\n') break;
            followOffset += (long long)n;
            if (!onMap)
            {
                if (strncmp(line, "op ", 3) == 0) GopFromLine(line + 3);
                else if (strncmp(line, "gopfail ", 8) == 0) GopFailFromLine(line + 8);
                else if (strncmp(line, "hostmenu", 8) == 0) FollowHostMenu();   /* the guest in a bar / the submarine too */
                else if (strncmp(line, "hplace ", 7) == 0) HostPlaceFromLine(line + 7);
                else if (strncmp(line, "ghost ", 6) == 0) GhostFromLine(line + 6);
                else if (strncmp(line, "iconv ", 6) == 0) IconvFromLine(line + 6);
                else if (strncmp(line, "ipick ", 6) == 0) IpickFromLine(line + 6);
                else if (strncmp(line, "maploot ", 8) == 0) LootFromLine(line + 8);   /* kept until this game is back on the map: its saved world still has the loot */
                continue;
            }
            if (strncmp(line, "mapsnap ", 8) == 0) FollowFromLine(line + 8);
            else if (strncmp(line, "mapmission ", 11) == 0) MissionFromLine(line + 11, NetTcpBase() + followOffset - (long long)n);
            else if (strncmp(line, "maploot ", 8) == 0) LootFromLine(line + 8);
            else if (strncmp(line, "mapsetup ", 9) == 0) SetupFromLine(line + 9);
            else if (strncmp(line, "mapsetupcrew ", 13) == 0) SetupCrewFromLine(line + 13);
            else if (strncmp(line, "mapsetupend ", 12) == 0) SetupEndFromLine(line + 12);
            else if (strncmp(line, "mapsetuppage ", 13) == 0) SetupPageFromLine(line + 13);
            else if (strncmp(line, "mapdigest ", 10) == 0) DigestFromLine(line + 10);
            else if (strncmp(line, "op ", 3) == 0) GopFromLine(line + 3);
            else if (strncmp(line, "gopfail ", 8) == 0) GopFailFromLine(line + 8);
            else if (strncmp(line, "mapseq ", 7) == 0) MapSeqFromLine(line + 7);
            else if (strncmp(line, "iconv ", 6) == 0) IconvFromLine(line + 6);   /* the host's bar dialogue while this game still loads it */
            else if (strncmp(line, "ipick ", 6) == 0) IpickFromLine(line + 6);
            else if (strncmp(line, "map", 3) == 0) EnemyLine(line + 3);
            else if (strncmp(line, "hostmenu", 8) == 0) FollowHostMenu();
            else if (strncmp(line, "hplace ", 7) == 0) HostPlaceFromLine(line + 7);
        }
    fclose(f);
}

static float FollowDist(const char *pos, const float *xy)
{
    float cur[2];
    if (!MapRead(pos + 0x10, cur, 8)) return -1;
    return sqrtf((cur[0] - xy[0]) * (cur[0] - xy[0]) + (cur[1] - xy[1]) * (cur[1] - xy[1]));
}

/* Box2D units: 1 m = 240 map units. b2Body: +0x04 uint16 flags (2 = awake), +0x40/+0x44 linear velocity m/s, +0xac
 * sleep time. RigidPhysicsComponent: +0x38 b2Body*, +0x59 dirty (step copies PositionComponent into the body).
 * state = x, y, heading x, y; vel in map units/s. body / actor may be NULL. 0 = the write faulted. */
static int MapPlace(char *pos, char *rigid, char *actor, const float *state, const float *vel)
{
    float old[2];
    __try
    {
        memcpy(old, pos + 0x10, 8);
        memcpy(pos + 0x10, state, 16);
        memcpy(pos + 0x48, state, 16);
        memcpy(pos + 0x6c, state, 16);
        *(float *)(pos + 0x58) += state[0] - old[0];
        *(float *)(pos + 0x5c) += state[1] - old[1];
        if (rigid)
        {
            char *body = *(char **)(rigid + 0x38);
            rigid[0x59] = 1;
            memcpy(rigid + 0x40, vel, 8);
            if (body)
            {
                *(float *)(body + 0x40) = vel[0] / 240.0f;
                *(float *)(body + 0x44) = vel[1] / 240.0f;
                *(unsigned short *)(body + 4) |= 2;
                *(float *)(body + 0xac) = 0;
            }
        }
        if (actor) memcpy(actor + 0x44, state, 8);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return 1;
}

/* Snapshot -> state + velocity at now: extrapolated along its velocity (<= FOLLOW_AHEAD_MAX), still once stale. Map
 * enemies; the host's sub: FollowSample. */
static void MapExtrapolate(const MapSnap *s, ULONGLONG now, float *state, float *vel)
{
    float age = (now - s->at) / 1000.0f;
    int stale = age > FOLLOW_STALE;
    if (age > FOLLOW_AHEAD_MAX) age = FOLLOW_AHEAD_MAX;
    vel[0] = stale ? 0 : s->vx;
    vel[1] = stale ? 0 : s->vy;
    state[0] = s->x + vel[0] * age;
    state[1] = s->y + vel[1] * age;
    state[2] = s->hx;
    state[3] = s->hy;
}

/* The host's sub at now, interpolated between the snapshots around host time - followDelay. Host time = guest time -
 * followClock (~ the least delayed line), so the read jitter (FOLLOW_READ_MS, TCP/file batches) doesn't move the sub. */
static void FollowSample(ULONGLONG now, float *state, float *vel)
{
    const MapSnap *a, *b;
    if (followDelayStep && now > followDelayStep)
    {
        float step = (now - followDelayStep) * FOLLOW_DELAY_RATE;
        if (followDelay < followDelayTarget) followDelay = followDelay + step < followDelayTarget ? followDelay + step : followDelayTarget;
        else if (followDelay > followDelayTarget) followDelay = followDelay - step > followDelayTarget ? followDelay - step : followDelayTarget;
    }
    followDelayStep = now;
    long long rt = (long long)now - followClock - (long long)followDelay;
    int i = followRingLen - 1;
    if (now - followSnap.at > FOLLOW_STALE * 1000) { MapExtrapolate(&followSnap, now, state, vel); return; }   /* held still */
    if (followRingLen < 2 || rt >= (long long)followRing[i].t)
    {
        /* past the newest: along its velocity (MapExtrapolate's age = rt - its t) */
        MapExtrapolate(&followSnap, followSnap.at + (rt > (long long)followSnap.t ? rt - (long long)followSnap.t : 0), state, vel);
        return;
    }
    while (i > 0 && (long long)followRing[i - 1].t > rt) i--;
    if (i == 0) { MapExtrapolate(&followRing[0], followRing[0].at, state, vel); return; }
    a = &followRing[i - 1];
    b = &followRing[i];
    float f = (float)(rt - (long long)a->t) / (float)(b->t - a->t);
    state[0] = a->x + (b->x - a->x) * f;
    state[1] = a->y + (b->y - a->y) * f;
    state[2] = a->hx + (b->hx - a->hx) * f;
    state[3] = a->hy + (b->hy - a->hy) * f;
    float len = sqrtf(state[2] * state[2] + state[3] * state[3]);
    if (len > 1e-4f) state[2] /= len, state[3] /= len;
    vel[0] = a->vx + (b->vx - a->vx) * f;
    vel[1] = a->vy + (b->vy - a->vy) * f;
}

/* GetTickCount64 ticks in 15.6 ms steps: at 60 fps the frame deltas alternate 16/31 ms, so the sampled sub moved
 * 1x/2x per frame (log "# jerk follow": step max = 2x avg). Same epoch as GetTickCount64 with 1 ms resolution; the offset
 * only grows so the result is never behind a GetTickCount64 value (the snapshots' `at`): unsigned "now - at" would wrap
 * and FollowSample's stale test would hold the newest position (one frame 200 ms ahead). */
static ULONGLONG PreciseTickMs(void)
{
    static LONGLONG freq, offset = -1;
    LARGE_INTEGER c;
    LONGLONG q, tick = (LONGLONG)GetTickCount64();
    if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
    QueryPerformanceCounter(&c);
    q = c.QuadPart * 1000 / freq;
    if (offset == -1 || tick - q > offset) offset = tick - q;
    return (ULONGLONG)(q + offset);
}

static void FollowWrite(void)
{
    float state[4], vel[2];
    FollowSample(PreciseTickMs(), state, vel);
    if (!MapPlace(followPos, followBody, followActor, state, vel)) { followPos = NULL; return; }
    followWritten[0] = state[0];
    followWritten[1] = state[1];
    followWrote = 1;
}

/* Diagnostic, once a second while the guest's followed sub moves: per-frame step of the sub as drawn (after the game's
 * update) - zero steps (a frame that repeated the position) and steps over 2x the average are the visible jerks - plus
 * the longest frame and the longest gap between snapshots read. Line "# jerk follow ...". */
static ULONGLONG followSnapAtSeen;
static void FollowMotionTrace(ULONGLONG now)
{
    static float last[2];
    static int have, frames, zero, steps;
    static double sum, max;
    static ULONGLONG lastFrame, maxDt, nextLog, maxGap;
    float cur[2];
    if (!followPos || !MapRead(followPos + 0x10, cur, 8)) { have = 0; return; }
    if (followSnap.at != followSnapAtSeen)
    {
        if (followSnapAtSeen && followSnap.at - followSnapAtSeen > maxGap) maxGap = followSnap.at - followSnapAtSeen;
        followSnapAtSeen = followSnap.at;
    }
    if (have)
    {
        double st = sqrt((double)(cur[0] - last[0]) * (cur[0] - last[0]) + (double)(cur[1] - last[1]) * (cur[1] - last[1]));
        frames++;
        if (st < 0.01) zero++;
        else { steps++; sum += st; if (st > max) max = st; }
        if (lastFrame && now - lastFrame > maxDt) maxDt = now - lastFrame;
    }
    last[0] = cur[0]; last[1] = cur[1]; have = 1; lastFrame = now;
    if (now < nextLog) return;
    nextLog = now + 1000;
    if (steps > 5)
    {
        double avg = sum / steps;
        NetLog("# jerk follow: %d frames, %d still, step avg %.2f max %.2f, longest frame %llu ms, longest snapshot gap %llu ms, delay %.0f", frames, zero, avg, max, maxDt, maxGap, followDelay);
    }
    frames = zero = steps = 0; sum = max = 0; maxDt = maxGap = 0;
}

/* Every map frame, before the game's update (pre) and after it (post). */
static void FollowTick(char *sim, int post)
{
    ULONGLONG now = GetTickCount64();
    if (me == 1 && hosting && !post && now >= followNextSnap)
    {
        int player = 0;
        char *scene = FollowScene(sim, &player);
        char *pos = scene ? MapComponentOf(scene, player, "PositionComponent") : NULL;
        char *body = scene ? MapComponentOf(scene, player, "RigidPhysicsComponent") : NULL;
        float st[4], v[2] = { 0, 0 };
        followNextSnap = now + FOLLOW_MS;
        if (pos && MapRead(pos + 0x10, st, 16))
        {
            if (body) MapRead(body + 0x40, v, 8);
            /* t from the 1 ms clock: GetTickCount64's 15.6 ms steps put up to 15% error on each 100 ms segment's speed */
            NetLog("mapsnap t=%llu x=%.2f y=%.2f hx=%.4f hy=%.4f vx=%.2f vy=%.2f d=%d day=%d", PreciseTickMs() - probeStart, st[0], st[1], st[2], st[3],
                   v[0], v[1], MapDepthOf(MapDepthTableNow(), player), MapDay(sim));
        }
        SetupHostTick();
        if (scene) EnemyScan(scene, player, now);
        if (scene && probeLog) SpawnSelfTest(sim, scene, player, now);
        if (probeLog) MissionSelfTest(sim, now);
        return;
    }
    if (post && probeLog) EnemyReport(now);
    if (me != 2 || !followPos) return;
    if (!post)
    {
        if (now >= followNextRead) { followNextRead = now + FOLLOW_READ_MS; FollowRead(1); }
        if (followWrote) { float d = FollowDist(followPos, followWritten); if (d > followPreMax) followPreMax = d; }
        if (followSnap.have)
        {
            int player = 0;
            char *scene = FollowScene(sim, &player);
            FollowWrite();
            if (scene) SpawnPlayerDepth(sim, scene, player, followSnap.depth);
        }
        EnemyApply(sim, now);
        MissionTick(sim);
        LootTick(sim);
        SetupTick(sim);
        return;
    }
    if (followWrote)
    {
        float d = FollowDist(followPos, followWritten);
        followDriftSum += d;
        if (d > followDriftMax) followDriftMax = d;
        followFrames++;
    }
    FollowMotionTrace(now);
    if (probeLog && now >= followNextLog)
    {
        float cur[2] = { 0, 0 };
        MapRead(followPos + 0x10, cur, 8);
        fprintf(probeLog, "%llu follow pos (%.1f, %.1f) snap %s(%.1f, %.1f) v (%.1f, %.1f) update moved avg %.2f max %.2f, next frame off last snap max %.2f, %d frames, mute %d\n",
                now - probeStart, cur[0], cur[1], followSnap.have ? "" : "none ", followSnap.x, followSnap.y, followSnap.vx, followSnap.vy,
                followFrames ? followDriftSum / followFrames : 0.0, followDriftMax, followPreMax, followFrames, NetMapFollow());
        fflush(probeLog);
        followNextLog = now + 1000;
        followDriftSum = followDriftMax = followPreMax = 0;
        followFrames = 0;
    }
}

/* Input lock (swh2coop.c): the guest is on its map, connected, and has the host's sub (fresh, or its last place while the
 * host is in a bar / shop / mission: the guest waits there instead of sailing off alone). Not while the map stands (dt
 * 0): the crew / cog menus over the map scroll with the same keys and buttons, and the Esc/Start toggle lost track of them
 * (B / Esc going back one level "closed" it: no scrolling the lists until the menu was opened again). The crew / cog
 * menus keep the map running (dt > 0): the game's own map-menu query (mapUiOpen) frees the input then. */
int NetMapFollow(void)
{
    ULONGLONG now = GetTickCount64();
    return me == 2 && followPos && followSnap.have && NetTcpState() == NET_TCP_CONNECTED && mapTick && now - mapTick < 300 && now - mapRunTick < 300 && !mapUiOpen;
}
