/* World map enemies (docs/MULTIPLAYER_MAP.md P2 step 2), netplay on. A guest following the host's sub (MapQuiet) skips
 * its own enemy, movement, behaviour and map script simulators, so nothing on its map acts by itself. Host: every
 * FOLLOW_MS logs the actors (WorldMapActorComponent entities except its sub) whose motion left the dead reckoning of their
 * last line ("mapen t= |id x y hx hy vx vy|..."), and actors that appeared / are gone ("mapnew id def x y" / "mapgone
 * id"). Guest entering the host's map (gstate map): one "mapsync begin", mapnew for every actor, "mapsync end"
 * (20_map_spawn.c reconciles: lines sent while the guest was in a bar / battle were lost). Guest: puts the latest state of each into its entity with the same id (ids are equal after loading the same
 * save) like its sub (MapPlace); new / gone actors and depth: 20_map_spawn.c. Probe log every 5 s: counts + sums. */

typedef void *(*MapTableOf_t)(void *store);
#define RVA_MapRigidTable 0x371160      /* RigidPhysicsComponent table of an entity store */
#define RVA_MapEnemyUpdate 0x6a6ec0     /* WorldMapEnemySimulator update (mapSim + 0x3b8) */
#define RVA_MapMoveUpdate 0x6bdc10      /* WorldMapMovementSimulator (+ 0x3c0) */
#define RVA_MapBehaviorUpdate 0x695620  /* WorldMapBehaviorSimulator (+ 0x3d8) */
#define RVA_MapScriptUpdate 0x6cdc00    /* WorldMapScriptSimulator (+ 0x3a8): worldmap.lua triggers */
#define ENEMY_SLOTS 8192                /* power of 2; a map has ~700 actors */
#define ENEMY_MOVE 2.0f                 /* units off the dead reckoning that make a line */
#define ENEMY_VEL 8.0f                  /* units/s velocity change that makes a line */
#define ENEMY_RESEND_MS 200             /* a moving actor at least this often (guest extrapolates <= FOLLOW_AHEAD_MAX) */
#define ENEMY_APPLY_MS 1500             /* guest: writes an actor this long after its last line, then leaves it */
#define ENEMY_PER_LINE 24
#define ENEMY_REPORT_MS 5000

/* key = host id + 1 (0 = free); gen -1 = gone (host); local = guest's own id + 1 (0 = not mapped); depthSet: guest must
 * apply s.depth */
typedef struct { int key, gen, local, depthSet; MapSnap s; } EnemySlot;
static EnemySlot enemies[ENEMY_SLOTS];
static int enemyGen, enemyBaseline, enemyPlayer, enemyListing;
static char *enemyStore, *enemyActorTable;
static MapTableOf_t mapRigidTable;
static int enemyRigidOk, enemyActorOk;
static MapUpdate_t quietReal[4];
static long quietSkips[4];
static long enemySent, enemyLines, enemyApplied, enemyMissing, enemyNew, enemyGone, enemyBad;
static ULONGLONG enemyNextReport;
static int MapQuiet(void);
static void SpawnStart(void);
static int SpawnBaselineFn(void *ctx, int id, char *actor);
static void SpawnQueue(int gone, const char *p);
static void SpawnTick(char *mapSim, ULONGLONG now);
static void SpawnSetDepth(char *mapSim, void *depthTable, int id, int d);
static void SpawnReport(void);
static void SpawnInstall(void);

static void MissionInstall(void);
static void LootInstall(void);
static EnemySlot *EnemySlotOf(int id, int add)
{
    unsigned h = (unsigned)id * 2654435761u;
    for (int i = 0; i < ENEMY_SLOTS; i++)
    {
        EnemySlot *e = &enemies[(h + i) & (ENEMY_SLOTS - 1)];
        if (e->key == id + 1) return e;
        if (e->key == 0)
        {
            if (!add) return NULL;
            e->key = id + 1;
            return e;
        }
    }
    return NULL;
}

static char *MapFindIn(void *table, int id)
{
    if (!table || !mapFind) return NULL;
    __try { return (char *)mapFind(table, id); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return NULL; }
}

static void *MapTableCall(MapTableOf_t get)
{
    if (!get || !enemyStore) return NULL;
    __try { return get(enemyStore); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return NULL; }
}

/* Map entry (FollowStart, after the player's components are found). */
static void EnemyStart(char *scene, int player)
{
    memset(enemies, 0, sizeof enemies);
    enemyGen = 0;
    enemyBaseline = 1;
    enemyPlayer = player;
    enemyStore = scene + 0xc90;
    enemyActorTable = MapTableOf(scene, "WorldMapActorComponent", 0);
    /* the generic finder must give the same component as the node walk, else that table is not written */
    enemyActorOk = enemyActorTable && followActor && MapFindIn(enemyActorTable, player) == followActor;
    enemyRigidOk = followBody && MapFindIn(MapTableCall(mapRigidTable), player) == followBody;
    SpawnStart();
    MapEachIn(enemyActorTable, SpawnBaselineFn, NULL);
    if (probeLog) fprintf(probeLog, "# enemies: actor table %p (find %s), rigid find %s, quiet hooks %d %d %d %d\n", enemyActorTable,
                          enemyActorOk ? "ok" : "off", enemyRigidOk ? "ok" : "off", !!quietReal[0], !!quietReal[1], !!quietReal[2], !!quietReal[3]);
}

typedef struct { void *pos, *rigid, *depth; ULONGLONG now; char line[ENEMY_PER_LINE * 64 + 64]; int len, n; } EnemyScanCtx;

static void EnemyFlush(EnemyScanCtx *c)
{
    if (!c->n) return;
    NetLog("%s", c->line);
    enemyLines++;
    c->len = c->n = 0;
}

static int EnemyScanFn(void *ctx, int id, char *actor)
{
    EnemyScanCtx *c = (EnemyScanCtx *)ctx;
    float st[4], v[2] = { 0, 0 };
    (void)actor;
    if (id == enemyPlayer) return 1;
    char *pos = MapFindIn(c->pos, id);
    if (!pos || !MapRead(pos + 0x10, st, 16)) return 1;
    char *rigid = MapFindIn(c->rigid, id);
    if (rigid) MapRead(rigid + 0x40, v, 8);
    int actorDepth = MapDepthOf(c->depth, id);
    EnemySlot *e = EnemySlotOf(id, 1);
    if (!e) return 1;
    int fresh = e->gen == 0;
    e->gen = enemyGen;
    if ((fresh && !enemyBaseline) || enemyListing)
    {
        char def[96];
        MapDefName(enemyStore, id, def, sizeof def);
        NetLog("mapnew %d %s %.1f %.1f %d %.3f %.3f", id, def[0] ? def : "?", st[0], st[1], actorDepth, st[2], st[3]);
        enemyNew++;
    }
    if (!fresh)
    {
        float age = (c->now - e->s.at) / 1000.0f;
        float dx = st[0] - (e->s.x + e->s.vx * age), dy = st[1] - (e->s.y + e->s.vy * age);
        int moving = fabsf(v[0]) + fabsf(v[1]) > 1.0f || fabsf(e->s.vx) + fabsf(e->s.vy) > 1.0f;
        if (dx * dx + dy * dy <= ENEMY_MOVE * ENEMY_MOVE && fabsf(v[0] - e->s.vx) + fabsf(v[1] - e->s.vy) <= ENEMY_VEL
            && actorDepth == e->s.depth && !(moving && c->now - e->s.at >= ENEMY_RESEND_MS))
            return 1;
        if (c->n == 0) c->len = sprintf(c->line, "mapen t=%llu ", c->now - probeStart);
        c->len += sprintf(c->line + c->len, "|%d %.1f %.1f %.3f %.3f %.1f %.1f %d", id, st[0], st[1], st[2], st[3], v[0], v[1], actorDepth);
        enemySent++;
        if (++c->n == ENEMY_PER_LINE) EnemyFlush(c);
    }
    e->s.x = st[0]; e->s.y = st[1]; e->s.hx = st[2]; e->s.hy = st[3]; e->s.vx = v[0]; e->s.vy = v[1];
    e->s.depth = actorDepth;
    e->s.at = c->now;
    return 1;
}

/* Host, with each mapsnap. */
static void EnemyScan(char *scene, int player, ULONGLONG now)
{
    static EnemyScanCtx c;
    if (!enemyActorTable || scene + 0xc90 != enemyStore) return;
    enemyPlayer = player;
    enemyGen++;
    c.pos = MapTableCall(mapPositionTable);
    c.rigid = MapTableCall(mapRigidTable);
    c.depth = MapDepthTableNow();
    c.now = now;
    c.len = c.n = 0;
    enemyListing = enemyResync && !enemyBaseline;
    if (enemyListing) NetLog("mapsync begin");
    MapEachIn(enemyActorTable, EnemyScanFn, &c);
    if (enemyListing) { NetLog("mapsync end"); enemyResync = enemyListing = 0; }
    EnemyFlush(&c);
    for (int i = 0; i < ENEMY_SLOTS && !enemyBaseline; i++)
        if (enemies[i].key && enemies[i].gen > 0 && enemies[i].gen != enemyGen)
        {
            NetLog("mapgone %d", enemies[i].key - 1);
            enemies[i].gen = -1;
            enemyGone++;
        }
    enemyBaseline = 0;
}

/* Guest: a "map..." line of the replay file (p after "map"; mapsnap is read by FollowRead). */
static void EnemyLine(const char *p)
{
    if (strncmp(p, "new ", 4) == 0) { enemyNew++; SpawnQueue(0, p + 4); return; }
    if (strncmp(p, "gone ", 5) == 0) { enemyGone++; SpawnQueue(1, p + 5); return; }
    if (strncmp(p, "sync begin", 10) == 0) { SpawnQueue(2, p); return; }
    if (strncmp(p, "sync end", 8) == 0) { SpawnQueue(3, p); return; }
    if (strncmp(p, "en ", 3) != 0) return;
    ULONGLONG now = GetTickCount64();
    for (p = strchr(p, '|'); p; p = strchr(p + 1, '|'))
    {
        MapSnap s;
        int id;
        s.depth = DEPTH_NONE;
        if (sscanf(p + 1, "%d %f %f %f %f %f %f %d", &id, &s.x, &s.y, &s.hx, &s.hy, &s.vx, &s.vy, &s.depth) < 7 || id < 0) { enemyBad++; continue; }
        EnemySlot *e = EnemySlotOf(id, 1);
        if (!e) continue;
        e->depthSet = s.depth != DEPTH_NONE && s.depth != e->s.depth;
        s.have = 1;
        s.at = now;
        e->s = s;
    }
}

/* Guest, every map frame before the update. */
static void EnemyApply(char *sim, ULONGLONG now)
{
    SpawnTick(sim, now);
    void *posTable = MapTableCall(mapPositionTable), *rigidTable = enemyRigidOk ? MapTableCall(mapRigidTable) : NULL;
    void *depthTable = MapDepthTableNow();
    if (!posTable) return;
    for (int i = 0; i < ENEMY_SLOTS; i++)
    {
        EnemySlot *e = &enemies[i];
        if (!e->key || !e->s.have) continue;
        if (now - e->s.at > ENEMY_APPLY_MS) { e->s.have = 0; continue; }
        if (!e->local) { enemyMissing++; e->s.have = 0; continue; }   /* host actor the guest has no counterpart for */
        int id = e->local - 1;
        if (e->depthSet) { SpawnSetDepth(sim, depthTable, id, e->s.depth); e->depthSet = 0; }
        char *pos = MapFindIn(posTable, id);
        if (!pos) { enemyMissing++; e->s.have = 0; continue; }
        float state[4], vel[2];
        MapExtrapolate(&e->s, now, state, vel);
        if (MapPlace(pos, MapFindIn(rigidTable, id), enemyActorOk ? MapFindIn(enemyActorTable, id) : NULL, state, vel)) enemyApplied++;
        else e->s.have = 0;
    }
}

typedef struct { void *pos; int n; double sx, sy; } EnemySumCtx;
static int EnemySumFn(void *ctx, int id, char *actor)
{
    EnemySumCtx *c = (EnemySumCtx *)ctx;
    float xy[2];
    char *pos = MapFindIn(c->pos, id);
    (void)actor;
    if (id == enemyPlayer || !pos || !MapRead(pos + 0x10, xy, 8)) return 1;
    c->n++;
    c->sx += xy[0];
    c->sy += xy[1];
    return 1;
}

/* Probe log, both: actor count + position sums (equal on host and guest when the mirror works) and counters. */
static void EnemyReport(ULONGLONG now)
{
    if (now < enemyNextReport || !enemyActorTable) return;
    enemyNextReport = now + ENEMY_REPORT_MS;
    EnemySumCtx c = { MapTableCall(mapPositionTable), 0, 0, 0 };
    MapEachIn(enemyActorTable, EnemySumFn, &c);
    fprintf(probeLog, "%llu enemies me %d: %d actors sum (%.0f, %.0f); sent %ld in %ld lines, new %ld gone %ld; applied %ld missing %ld bad %ld; "
            "skipped enemy %ld move %ld behavior %ld script %ld\n", now - probeStart, me, c.n, c.sx, c.sy, enemySent, enemyLines,
            enemyNew, enemyGone, enemyApplied, enemyMissing, enemyBad, quietSkips[0], quietSkips[1], quietSkips[2], quietSkips[3]);
    SpawnReport();
    fflush(probeLog);
}

/* Guest following the host's sub: its own map simulators that move or script things stay off. */
static int MapQuiet(void)
{
    return me == 2 && followPos && followSnap.have && GetTickCount64() - followSnap.at < FOLLOW_LIVE_MS;
}

static ULONG_PTR QuietCall(int i, void *sim, void *dt)
{
    if (MapQuiet()) { quietSkips[i]++; return 0; }
    return quietReal[i](sim, dt);
}
static ULONG_PTR QuietEnemy(void *sim, void *dt) { return QuietCall(0, sim, dt); }
static ULONG_PTR QuietMove(void *sim, void *dt) { return QuietCall(1, sim, dt); }
static ULONG_PTR QuietBehavior(void *sim, void *dt) { return QuietCall(2, sim, dt); }
static ULONG_PTR QuietScript(void *sim, void *dt) { return QuietCall(3, sim, dt); }

/* MapInstall. */
static void EnemyInstall(void)
{
    static const unsigned char enemy[] = { 0x48, 0x8b, 0xc4, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57 };
    static const unsigned char behavior[] = { 0x48, 0x8b, 0xc4, 0x55, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8b, 0xec };
    static const unsigned char scriptStart[] = { 0x48, 0x8b, 0xc4, 0x55, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0xa8, 0x18, 0xfe, 0xff, 0xff };
    if (ExeRva(RVA_MapRigidTable)) mapRigidTable = (MapTableOf_t)((char *)base + ExeRva(RVA_MapRigidTable));
    SpawnInstall();
    MissionInstall();
    LootInstall();
    quietReal[0] = (MapUpdate_t)InlineHook(RVA_MapEnemyUpdate, enemy, sizeof enemy, (void *)QuietEnemy);
    quietReal[1] = (MapUpdate_t)InlineHook(RVA_MapMoveUpdate, enemy, sizeof enemy, (void *)QuietMove);   /* same prologue */
    quietReal[2] = (MapUpdate_t)InlineHook(RVA_MapBehaviorUpdate, behavior, sizeof behavior, (void *)QuietBehavior);
    quietReal[3] = (MapUpdate_t)InlineHook(RVA_MapScriptUpdate, scriptStart, sizeof scriptStart, (void *)QuietScript);
}
