/* World map follow (docs/MULTIPLAYER_MAP.md P2), netplay on: the host on its map logs its sub every FOLLOW_MS
 * ("mapsnap t= x= y= hx= hy= vx= vy=", in the log stream) and the guest puts the latest one into its own sub BEFORE each
 * WorldMapSimulator::Update; while snapshots come, the guest's sailing input is muted (NetMapFollow, swh2coop.c). The
 * Box2D body owns the position: a write sticks only through the RigidPhysicsComponent dirty byte +0x59 (the physics step
 * inside the update copies PositionComponent -> body, steps, writes back); velocity goes into the b2Body itself. With the
 * probe on, the guest's probe log says once a second how far the update moved the sub from the write (~ |v| * dt). The
 * guest reads the replay file itself (own offset), not via ReadMore. */

#define FOLLOW_MS 100

typedef struct { float x, y, hx, hy, vx, vy; int have, depth, day; ULONGLONG at; } MapSnap;
#define DEPTH_NONE (-99999)
#define FOLLOW_READ_MS 30
#define FOLLOW_AHEAD_MAX 0.25f   /* s: extrapolation along the snapshot velocity at most this far */
#define FOLLOW_STALE 0.5f        /* s: an older snapshot (host paused / left the map) holds the sub still */
#define FOLLOW_LIVE_MS 2000      /* NetMapFollow: a snapshot this fresh mutes the guest's sailing input */
static MapSnap followSnap;
static long long followOffset = -1;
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
    followSnap.have = 0;
    if (scene) EnemyStart(scene, player);
    if (probeLog) fprintf(probeLog, "# follow: player %d pos %p body %p actor %p (me %d)\n", player, followPos, followBody, followActor, me);
}

static void FollowFromLine(const char *p)
{
    MapSnap s;
    s.depth = DEPTH_NONE;
    s.day = -1;
    if (sscanf(p, "x=%f y=%f hx=%f hy=%f vx=%f vy=%f d=%d day=%d", &s.x, &s.y, &s.hx, &s.hy, &s.vx, &s.vy, &s.depth, &s.day) < 6) return;
    s.have = 1;
    s.at = GetTickCount64();
    followSnap = s;
}

/* Guest: new complete "map..." / "op" lines of the replay file since the last call. Off the map (onMap 0: a shop / bar /
 * submarine scene, 10_world.c) only the progression ops are taken - the host shops there too - the rest is passed over
 * as the old jump to the end on map entry did. followOffset -2 = rebased at a "mapmission" line: off the map read on
 * after that line, on the map from the end. */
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
                continue;
            }
            if (strncmp(line, "mapsnap ", 8) == 0) FollowFromLine(strchr(line + 8, 'x'));
            else if (strncmp(line, "mapmission ", 11) == 0) MissionFromLine(line + 11, NetTcpBase() + followOffset - (long long)n);
            else if (strncmp(line, "mapdigest ", 10) == 0) DigestFromLine(line + 10);
            else if (strncmp(line, "op ", 3) == 0) GopFromLine(line + 3);
            else if (strncmp(line, "gopfail ", 8) == 0) GopFailFromLine(line + 8);
            else if (strncmp(line, "map", 3) == 0) EnemyLine(line + 3);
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

/* Snapshot -> state + velocity at now: extrapolated along its velocity (<= FOLLOW_AHEAD_MAX), still once stale. */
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

static void FollowWrite(void)
{
    float state[4], vel[2];
    MapExtrapolate(&followSnap, GetTickCount64(), state, vel);
    if (!MapPlace(followPos, followBody, followActor, state, vel)) { followPos = NULL; return; }
    followWritten[0] = state[0];
    followWritten[1] = state[1];
    followWrote = 1;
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
            NetLog("mapsnap t=%llu x=%.2f y=%.2f hx=%.4f hy=%.4f vx=%.2f vy=%.2f d=%d day=%d", now - probeStart, st[0], st[1], st[2], st[3],
                   v[0], v[1], MapDepthOf(MapDepthTableNow(), player), MapDay(sim));
        }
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
        return;
    }
    if (followWrote)
    {
        float d = FollowDist(followPos, followWritten);
        followDriftSum += d;
        if (d > followDriftMax) followDriftMax = d;
        followFrames++;
    }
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

/* Input lock (swh2coop.c): the guest is on its map and the host's sub is being followed. */
int NetMapFollow(void)
{
    ULONGLONG now = GetTickCount64();
    return me == 2 && followPos && followSnap.have && now - followSnap.at < FOLLOW_LIVE_MS && mapTick && now - mapTick < 300;
}
