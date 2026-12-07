/* World map spawns / despawns / depth on the guest (docs/MULTIPLAYER_MAP.md P2 step 3), netplay on. Host ids are not the
 * guest's for actors made after map entry (scene counter scene+0xce8 runs on both, guest-only entities shift it), so the
 * guest keeps host id -> own id: identity for actors it had at map entry, else set when it handles "mapnew" - it adopts
 * its own new actor of the same definition near the host's spot (deterministic spawns: day respawn, encounters) or spawns
 * one; "mapgone" destroys the mapped actor. Its own new actors nobody adopted within SPAWN_ORPHAN_MS are destroyed while
 * following (the host's map is the truth). Depth: host sends the sub's (mapsnap d=) and each actor's (mapen, mapnew);
 * the guest sets it through the game's SetEntityDepth (moves the body to that depth's Box2D world). */

typedef void *(*MapSpawn_t)(void *entSim, unsigned *outId, void *def, const float *pos, int depth, const float *dir);
typedef void (*MapDestroy_t)(void *entSim, unsigned id);
typedef char (*MapExists_t)(void *store, unsigned id);
typedef void (*MapSetDepth_t)(void *entSim, unsigned id, int depth);
typedef size_t (*MapDefFind_t)(void *map, const void *name);   /* slot index; == capacity (map + 0x18) = not found */
#define RVA_MapSpawn 0x6bcec0      /* WorldMapEntitySimulator: create + activate (Lua SpawnEntity uses 0x6bcdc0 + 0x5715d0) */
#define RVA_MapDestroy 0x5716b0    /* BaseEntitySimulator::DestroyEntity: deferred, flushed at the start of the map update */
#define RVA_MapExists 0x7433e0     /* EntityStore (store, id) -> bool */
#define RVA_MapSetDepth 0x6bcf10   /* WorldMapEntitySimulator::SetEntityDepth */
#define RVA_MapDepthTable 0xd51f0  /* WorldMapDepthComponent table; component + 0x10 = int depth */
#define RVA_MapDefFind 0xbad10     /* (definition name map, string_view*) */
#define RVA_MapDefMap 0xeb3560     /* name (FNV-1a) -> slot hash map (data): +0x18 capacity, +0x28 entries of 0x28 bytes, +0x20 int index */
#define RVA_MapDefArray 0xeb3548   /* -> EntityDefinition* array, 16 bytes per entry */
#define SCENE_PLAYER_DEPTH 0x1078  /* int; the player sim writes it with SetEntityDepth on Q/E */
#define SPAWN_OPS 4096   /* a mapsync burst is one line per map actor (~700) */
#define SYNC_LOCAL 4096
#define SPAWN_OWN 512
#define SPAWN_ADOPT_DIST 600.0f    /* units: own new actor of the same definition this near the host's spot = the same one */
#define SPAWN_ORPHAN_MS 3000
#define SPAWN_SCAN_MS 200

typedef struct { int gone, id, depth; char def[96]; float x, y, hx, hy; } SpawnOp;   /* gone: 0 new, 1 gone, 2 sync begin, 3 sync end */
/* Guest, between "mapsync begin" / "end": its own actors, claimed by the host's mapnew lines; unclaimed ones are destroyed at the end. */
typedef struct { int id, claimed; char def[96]; float x, y; } SyncLocal;
static SyncLocal syncLocal[SYNC_LOCAL];
static int syncLocalCount, spawnSyncing;
typedef struct { int id, adopted; char def[96]; float x, y; ULONGLONG seen; } SpawnOwn;
static SpawnOp spawnOps[SPAWN_OPS];
static int spawnOpHead, spawnOpTail;
static SpawnOwn spawnOwn[SPAWN_OWN];
static int spawnOwnCount;
static int spawnKnown[ENEMY_SLOTS];   /* guest's own actor ids seen (key = id + 1), open addressing */
static ULONGLONG spawnNextScan;
static char *spawnMapSim;
static MapSpawn_t mapSpawn;
static MapDestroy_t mapDestroy;
static MapExists_t mapExists;
static MapSetDepth_t mapSetDepth;
static MapTableOf_t mapDepthTable;
static MapDefFind_t mapDefFind;
static long spawnMade, spawnAdopted, spawnDestroyed, spawnOrphans, spawnNoDef, spawnFailed, spawnDepths;

static int SpawnKnow(int id)   /* 1 = was new */
{
    unsigned h = (unsigned)id * 2654435761u;
    for (int i = 0; i < ENEMY_SLOTS; i++)
    {
        int *k = &spawnKnown[(h + i) & (ENEMY_SLOTS - 1)];
        if (*k == id + 1) return 0;
        if (*k == 0) { *k = id + 1; return 1; }
    }
    return 0;
}

static char *SpawnEntSim(char *mapSim)
{
    char *p = NULL;
    MapRead(mapSim + 0x330, &p, 8);
    return p;
}

/* int depth of entity id, or DEPTH_NONE. */
static int MapDepthOf(void *depthTable, int id)
{
    char *c = MapFindIn(depthTable, id);
    int d;
    return c && MapRead(c + 0x10, &d, 4) ? d : DEPTH_NONE;
}

static void *SpawnDefinition(const char *name)
{
    struct { const char *p; size_t n; } sv = { name, strlen(name) };
    char *b = (char *)base;
    if (!mapDefFind || !ExeRva(RVA_MapDefMap) || !ExeRva(RVA_MapDefArray)) return NULL;
    __try
    {
        char *map = b + ExeRva(RVA_MapDefMap);
        size_t slot = mapDefFind(map, &sv);
        if (slot >= *(size_t *)(map + 0x18)) return NULL;
        int index = *(int *)(*(char **)(map + 0x28) + slot * 0x28 + 0x20);
        char *array = *(char **)(b + ExeRva(RVA_MapDefArray));
        return *(void **)(array + (size_t)index * 16);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return NULL; }
}

/* Guest map entry (EnemyStart): every actor it has now maps to the same host id. */
static void SpawnStart(void)
{
    memset(spawnKnown, 0, sizeof spawnKnown);
    spawnOwnCount = 0;
    spawnOpHead = spawnOpTail = 0;
    spawnSyncing = 0;
}

static int SpawnBaselineFn(void *ctx, int id, char *actor)
{
    (void)ctx; (void)actor;
    SpawnKnow(id);
    EnemySlot *e = EnemySlotOf(id, 1);
    if (e) e->local = id + 1;
    return 1;
}

/* Guest, from EnemyLine ("mapnew ..." / "mapgone ..."). */
static void SpawnQueue(int gone, const char *p)
{
    SpawnOp *o = &spawnOps[spawnOpTail % SPAWN_OPS];
    memset(o, 0, sizeof *o);
    o->gone = gone;
    o->depth = DEPTH_NONE;
    o->hx = 1;
    if (gone >= 2) ;
    else if (gone ? sscanf(p, "%d", &o->id) != 1
             : sscanf(p, "%d %95s %f %f %d %f %f", &o->id, o->def, &o->x, &o->y, &o->depth, &o->hx, &o->hy) < 4) { enemyBad++; return; }
    if (spawnOpTail - spawnOpHead >= SPAWN_OPS) spawnOpHead++;   /* overflow: oldest lost */
    spawnOpTail++;
}

static void SpawnDestroy(char *entSim, int id)
{
    __try { if (mapExists(enemyStore, (unsigned)id)) { mapDestroy(entSim, (unsigned)id); spawnDestroyed++; } }
    __except (EXCEPTION_EXECUTE_HANDLER) { spawnFailed++; }
}

static int SyncLocalFn(void *ctx, int id, char *actor)
{
    (void)ctx; (void)actor;
    if (id == enemyPlayer || syncLocalCount >= SYNC_LOCAL) return 1;
    float xy[2] = { 0, 0 };
    if (!MapPos(enemyStore, id, xy)) return 1;   /* the host lists only actors with a position (EnemyScanFn) */
    SyncLocal *l = &syncLocal[syncLocalCount++];
    memset(l, 0, sizeof *l);
    l->id = id;
    MapDefName(enemyStore, id, l->def, sizeof l->def);
    l->x = xy[0];
    l->y = xy[1];
    return 1;
}

static SyncLocal *SyncLocalOf(int id)
{
    for (int i = 0; i < syncLocalCount; i++) if (syncLocal[i].id == id) return &syncLocal[i];
    return NULL;
}

static void SyncBegin(void)
{
    syncLocalCount = 0;
    MapEachIn(enemyActorTable, SyncLocalFn, NULL);
    spawnSyncing = 1;
    NetLog("# mapsync: the host lists its map actors (%d here)", syncLocalCount);
}

static void SyncEnd(char *entSim)
{
    int destroyed = 0;
    for (int i = 0; i < syncLocalCount && spawnSyncing; i++)
    {
        SyncLocal *l = &syncLocal[i];
        if (l->claimed) continue;
        SpawnDestroy(entSim, l->id);
        for (int k = 0; k < spawnOwnCount; k++) if (spawnOwn[k].id == l->id) spawnOwn[k].adopted = 1;
        if (destroyed++ < 20) NetLog("# mapsync: own actor %d %s (%.0f, %.0f) not on the host, destroyed", l->id, l->def, l->x, l->y);
    }
    NetLog("# mapsync done: %d of %d actors here kept, %d destroyed", syncLocalCount - destroyed, syncLocalCount, destroyed);
    spawnSyncing = 0;
}

/* Inside a mapsync: the host's actor o is mapped here already with the same definition (claims it), else it is unmapped
 * and an unclaimed own actor of that definition near its spot is taken. 1 = done. */
static int SyncClaim(EnemySlot *e, SpawnOp *o)
{
    if (e->local)
    {
        SyncLocal *l = SyncLocalOf(e->local - 1);
        if (l && !l->claimed && (!strcmp(o->def, "?") || !strcmp(l->def, o->def))) { l->claimed = 1; return 1; }
        e->local = 0;
    }
    SyncLocal *best = NULL;
    float bestD = SPAWN_ADOPT_DIST * SPAWN_ADOPT_DIST;
    for (int i = 0; i < syncLocalCount; i++)
    {
        SyncLocal *l = &syncLocal[i];
        float dx = l->x - o->x, dy = l->y - o->y;
        if (l->claimed || strcmp(l->def, o->def) || dx * dx + dy * dy > bestD) continue;
        best = l;
        bestD = dx * dx + dy * dy;
    }
    if (!best && !strcmp(o->def, "?") && (best = SyncLocalOf(o->id)) && best->claimed) best = NULL;   /* no def name: same id */
    if (!best) return 0;
    best->claimed = 1;
    e->local = best->id + 1;
    for (int k = 0; k < spawnOwnCount; k++) if (spawnOwn[k].id == best->id) spawnOwn[k].adopted = 1;
    if (best->id != o->id) NetLog("# mapsync: host %d %s -> here %d (adopted)", o->id, o->def, best->id);
    return 1;
}

static void SpawnDo(char *entSim, SpawnOp *o)
{
    if (o->gone == 2) { SyncBegin(); return; }
    if (o->gone == 3) { SyncEnd(entSim); return; }
    EnemySlot *e = EnemySlotOf(o->id, 1);
    if (!e) return;
    if (!o->gone && spawnSyncing && SyncClaim(e, o)) return;
    if (o->gone)
    {
        /* in the net log: map pickups / enemies that stayed on the guest had no guest-side trace (2026-12-06) */
        if (e->local) { SpawnDestroy(entSim, e->local - 1); NetLog("# map gone: host %d -> here %d destroyed", o->id, e->local - 1); }
        else NetLog("# ERROR: map gone: host actor %d has no actor here (never mapped): it may stay on this map", o->id);
        e->local = 0;
        e->s.have = 0;
        return;
    }
    if (e->local) return;   /* already mapped (repeated line) */
    SpawnOwn *best = NULL;
    float bestD = SPAWN_ADOPT_DIST * SPAWN_ADOPT_DIST;
    for (int i = 0; i < spawnOwnCount; i++)
    {
        SpawnOwn *w = &spawnOwn[i];
        float dx = w->x - o->x, dy = w->y - o->y;
        if (w->adopted || strcmp(w->def, o->def) != 0 || dx * dx + dy * dy > bestD) continue;
        best = w;
        bestD = dx * dx + dy * dy;
    }
    if (best)
    {
        best->adopted = 1;
        e->local = best->id + 1;
        spawnAdopted++;
        NetLog("# map new: host %d %s -> here %d (own, adopted)", o->id, o->def, best->id);
        return;
    }
    void *def = SpawnDefinition(o->def);
    if (!def) { spawnNoDef++; NetLog("# ERROR: map new: host %d %s: no such definition here, not made", o->id, o->def); return; }
    unsigned id = 0;
    float pos[2] = { o->x, o->y }, dir[2] = { o->hx, o->hy };
    if (dir[0] == 0 && dir[1] == 0) dir[0] = 1;
    __try { mapSpawn(entSim, &id, def, pos, o->depth == DEPTH_NONE ? 0 : o->depth, dir); }
    __except (EXCEPTION_EXECUTE_HANDLER) { id = 0; }
    if (!id) { spawnFailed++; NetLog("# ERROR: map new: host %d %s: spawn failed here", o->id, o->def); return; }
    SpawnKnow((int)id);
    e->local = (int)id + 1;
    if (spawnSyncing && syncLocalCount < SYNC_LOCAL) { SyncLocal *l = &syncLocal[syncLocalCount++]; memset(l, 0, sizeof *l); l->id = (int)id; l->claimed = 1; }
    spawnMade++;
    NetLog("# map new: host %d %s -> here %u (spawned)", o->id, o->def, id);
}

typedef struct { ULONGLONG now; } SpawnScanCtx;
static int SpawnScanFn(void *ctx, int id, char *actor)
{
    SpawnScanCtx *c = (SpawnScanCtx *)ctx;
    (void)actor;
    if (id == enemyPlayer || !SpawnKnow(id) || spawnOwnCount >= SPAWN_OWN) return 1;
    SpawnOwn *w = &spawnOwn[spawnOwnCount++];
    float xy[2] = { 0, 0 };
    memset(w, 0, sizeof *w);
    w->id = id;
    w->seen = c->now;
    MapDefName(enemyStore, id, w->def, sizeof w->def);
    MapPos(enemyStore, id, xy);
    w->x = xy[0];
    w->y = xy[1];
    return 1;
}

/* Guest, every map frame before the update (EnemyApply): own new actors, queued host ops, orphans. */
static void SpawnTick(char *mapSim, ULONGLONG now)
{
    char *entSim = SpawnEntSim(mapSim);
    spawnMapSim = mapSim;
    if (!entSim || !mapSpawn || !enemyActorTable) return;
    if (now >= spawnNextScan)
    {
        SpawnScanCtx c = { now };
        spawnNextScan = now + SPAWN_SCAN_MS;
        MapEachIn(enemyActorTable, SpawnScanFn, &c);
    }
    while (spawnOpHead < spawnOpTail) SpawnDo(entSim, &spawnOps[spawnOpHead++ % SPAWN_OPS]);
    if (!MapQuiet()) return;
    for (int i = 0; i < spawnOwnCount; i++)
    {
        SpawnOwn *w = &spawnOwn[i];
        if (w->adopted || now - w->seen < SPAWN_ORPHAN_MS) continue;
        NetLog("# map: own actor %d %s (%.0f, %.0f) not on the host, destroyed", w->id, w->def, w->x, w->y);
        SpawnDestroy(entSim, w->id);
        w->adopted = 1;
        spawnOrphans++;
    }
}

/* Guest: entity id to depth d unless it is there already. */
static void SpawnSetDepth(char *mapSim, void *depthTable, int id, int d)
{
    char *entSim = SpawnEntSim(mapSim);
    if (!entSim || !mapSetDepth || d == DEPTH_NONE || MapDepthOf(depthTable, id) == d) return;
    __try { mapSetDepth(entSim, (unsigned)id, d); spawnDepths++; }
    __except (EXCEPTION_EXECUTE_HANDLER) { spawnFailed++; }
}

/* The map's player sim (its update 0x6c5f40: [psim+0x10] = scene, +0x2c int target depth, +0x30 float dive timer,
 * +0x34 float cooldown). Candidates mapSim+0x338 (WorldMapPlayerSim) / +0x3e0: the one pointing at this scene with a
 * sane target. NULL = none matched. */
static char *SpawnPlayerSim(char *mapSim, char *scene)
{
    static const int at[] = { 0x338, 0x3e0 };
    for (int i = 0; i < 2; i++)
    {
        char *p = NULL, *s = NULL;
        int target;
        if (MapRead(mapSim + at[i], &p, 8) && p && MapRead(p + 0x10, &s, 8) && s == scene && MapRead(p + 0x2c, &target, 4) &&
            target >= 0 && target < 16)
            return p;
    }
    return NULL;
}

/* Guest sub: the host's depth (mapsnap d=). The player sim compares its own target [psim+0x2c] with scene+0x1078 and the
 * depth component every frame and resyncs both to the target (0x6c6156 -> 0x6c81d0), so writing only the scene depth
 * flickered between depths (play test 2026-12-06: 132 sets in 47 s). Set all of them: target, scene depth, component +
 * Box2D world (SetEntityDepth), dive timer / cooldown zeroed (a pending dive would apply its old target at 0x6c6080).
 * OnPlayerDepthChanged is not fired: the host's Lua runs it. */
static void SpawnPlayerDepth(char *mapSim, char *scene, int player, int d)
{
    static ULONGLONG nextLog;
    static long sets;
    static int noSimLogged;
    int cur, target = DEPTH_NONE;
    char *psim = SpawnPlayerSim(mapSim, scene);
    if (d == DEPTH_NONE || !MapRead(scene + SCENE_PLAYER_DEPTH, &cur, 4)) return;
    if (psim) MapRead(psim + 0x2c, &target, 4);
    if (cur == d && (!psim || target == d)) return;
    sets++;
    void *table = MapTableCall(mapDepthTable);
    if (GetTickCount64() >= nextLog)
    {
        NetLog("# map depth: sub %d (target %d) -> %d (host's), component %d, %ld sets so far", cur, target, d, MapDepthOf(table, player), sets);
        nextLog = GetTickCount64() + 2000;
    }
    if (!psim && !noSimLogged) { noSimLogged = 1; NetLog("# ERROR: map depth: player sim not found, only the scene depth set (it may flicker)"); }
    SpawnSetDepth(mapSim, table, player, d);
    __try
    {
        char *comp = MapFindIn(table, player);
        if (comp) *(int *)(comp + 0x10) = d;
        *(int *)(scene + SCENE_PLAYER_DEPTH) = d;
        if (psim)
        {
            *(int *)(psim + 0x2c) = d;
            *(float *)(psim + 0x30) = 0;
            *(float *)(psim + 0x34) = 0;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
}

typedef struct { int id; char def[96]; } SpawnPickCtx;
static int SpawnPickFn(void *ctx, int id, char *actor)
{
    SpawnPickCtx *c = (SpawnPickCtx *)ctx;
    (void)actor;
    if (id == enemyPlayer) return 1;
    MapDefName(enemyStore, id, c->def, sizeof c->def);
    if (!c->def[0] || c->def[0] == '?') return 1;
    c->id = id;
    return 0;
}

/* Host, probe on (stand tests only): 20 s on the map spawns a copy of the first actor's definition far off the sub
 * (no aggro), 28 s puts it on depth 1, 36 s destroys it - the guest's report must show made 1, depth sets 1, destroyed
 * 1 and equal actor sums. */
static void SpawnSelfTest(char *mapSim, char *scene, int player, ULONGLONG now)
{
    static int step, testId;
    static ULONGLONG since;
    char *entSim = SpawnEntSim(mapSim);
    if (now - mapSince < 1000) step = 0;
    if (!entSim || !mapSpawn || step >= 3) return;
    if (step == 0) since = mapSince;
    ULONGLONG at = now - since;
    __try
    {
        if (step == 0 && at >= 20000)
        {
            SpawnPickCtx c = { 0 };
            float xy[2], dir[2] = { 1, 0 };
            unsigned id = 0;
            step = 1;
            MapEachIn(enemyActorTable, SpawnPickFn, &c);
            void *def = c.def[0] ? SpawnDefinition(c.def) : NULL;
            if (def && MapPos(scene + 0xc90, player, xy)) { xy[0] += 2500; xy[1] += 2500; mapSpawn(entSim, &id, def, xy, 0, dir); }
            testId = (int)id;
            fprintf(probeLog, "# spawn test: %s (def %p) -> id %d\n", c.def, def, testId);
            if (!testId) step = 3;
        }
        else if (step == 1 && at >= 28000) { step = 2; mapSetDepth(entSim, (unsigned)testId, 1); fprintf(probeLog, "# spawn test: id %d depth 1\n", testId); }
        else if (step == 2 && at >= 36000) { step = 3; mapDestroy(entSim, (unsigned)testId); fprintf(probeLog, "# spawn test: id %d destroyed\n", testId); }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { fprintf(probeLog, "# spawn test: fault in step %d\n", step); step = 3; }
}

static void *MapDepthTableNow(void) { return MapTableCall(mapDepthTable); }

/* Day number (persistent GameState + 0x1fc; GameState = DaySimulator (mapSim + 0x358) + 0x10), or -1. */
static int MapDay(char *mapSim)
{
    char *daySim, *state;
    int day;
    if (!MapRead(mapSim + 0x358, &daySim, 8) || !daySim || !MapRead(daySim + 0x10, &state, 8) || !state || !MapRead(state + 0x1fc, &day, 4)) return -1;
    return day;
}

/* EnemyReport (probe log). Day: the guest's day sim still runs (day changes come from the same events on both); a
 * mismatch is only reported, the save sync (P4) repairs it. */
static void SpawnReport(void)
{
    fprintf(probeLog, "    spawn: made %ld adopted %ld destroyed %ld orphans %ld nodef %ld failed %ld depth sets %ld; own new %d",
            spawnMade, spawnAdopted, spawnDestroyed, spawnOrphans, spawnNoDef, spawnFailed, spawnDepths, spawnOwnCount);
    int player = 0, depth = DEPTH_NONE;
    char *scene = me == 2 && spawnMapSim ? FollowScene(spawnMapSim, &player) : NULL;
    if (scene) MapRead(scene + SCENE_PLAYER_DEPTH, &depth, 4);
    if (scene) fprintf(probeLog, "; day host %d me %d; sub depth host %d me %d", followSnap.day, MapDay(spawnMapSim), followSnap.depth, depth);
    fputc('\n', probeLog);
}

static void SpawnInstall(void)
{
    char *b = (char *)base;
    if (!ExeRva(RVA_MapSpawn) || !ExeRva(RVA_MapDestroy) || !ExeRva(RVA_MapExists) || !ExeRva(RVA_MapSetDepth)
        || !ExeRva(RVA_MapDepthTable) || !ExeRva(RVA_MapDefFind)) return;
    mapSpawn = (MapSpawn_t)(b + ExeRva(RVA_MapSpawn));
    mapDestroy = (MapDestroy_t)(b + ExeRva(RVA_MapDestroy));
    mapExists = (MapExists_t)(b + ExeRva(RVA_MapExists));
    mapSetDepth = (MapSetDepth_t)(b + ExeRva(RVA_MapSetDepth));
    mapDepthTable = (MapTableOf_t)(b + ExeRva(RVA_MapDepthTable));
    mapDefFind = (MapDefFind_t)(b + ExeRva(RVA_MapDefFind));
}
