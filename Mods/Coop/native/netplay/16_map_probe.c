/* World map update hook + map state probe. The hook on WorldMapSimulator::Update is always in (netplay on): it drives the
 * map follow (18_map_follow.c). With the call probe on (swh2_probe.txt) it also dumps the map to swh2_probe.log - player
 * ship id/position, every WorldMapActorComponent entity (id, definition, position), first dumps with raw component bytes
 * - so host and guest logs can be compared (tests only, docs/MULTIPLAYER_MAP.md P0.1/P0.2). */

typedef ULONG_PTR (*MapUpdate_t)(void *sim, void *dt);
typedef void *(*MapTable_t)(void *store);
typedef void *(*MapComp_t)(void *table, int id);
typedef void *(*MapDef_t)(void *store, int id);   /* entity definition: + 8 = std::string name */
#define RVA_MapUpdate 0x6d3350
#define RVA_MapPositionTable 0xd2580   /* PositionComponent table (Lua GetEntityPosition); + 0x10 = x, y floats */
#define RVA_MapDefinition 0x742d10     /* Lua GetEntityDefinition */
#define MAP_DUMPS 3                    /* full dumps (map + 4 s, + 14 s, + 24 s), then player position every 3 s */

static MapUpdate_t realMapUpdate;
static MapTable_t mapPositionTable;
static MapComp_t mapFind;
static MapDef_t mapDefinition;
static SIZE_T mapImageSize;
static ULONGLONG mapSince, mapNext;
static int mapDumps;
static void WatchStart(char *sim, char *scene, int player);
static void WatchStop(void);
static void WatchTick(void);
static void FollowStart(char *sim);
static void FollowTick(char *sim, int post);
static void EnemyInstall(void);
static void DigestStart(void);
static void DigestMapStart(char *sim);
static void DigestTick(char *sim);
static void MapSeqTick(char *sim);
static void MapStatusTick(ULONGLONG now);
static void MapStatusInstall(void);
static void DigestFromLine(const char *p);
static void DigestInstall(void);
static void GopInstall(void);

static int MapRead(const void *at, void *out, size_t n)
{
    __try { memcpy(out, at, n); return 1; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static int MapInImage(ULONG_PTR p) { return p >= (ULONG_PTR)base && p < (ULONG_PTR)base + mapImageSize; }

/* RTTI class name (without ".?AV") of a polymorphic object, or NULL. */
static const char *MapClassOf(const void *obj)
{
    ULONG_PTR vt, col;
    DWORD td;
    char head[4];
    if (!obj || !MapRead(obj, &vt, 8) || !MapInImage(vt)) return NULL;
    if (!MapRead((const char *)vt - 8, &col, 8) || !MapInImage(col)) return NULL;
    if (!MapRead((const char *)col + 12, &td, 4) || td >= mapImageSize) return NULL;
    const char *name = (char *)base + td + 0x10;
    if (!MapRead(name, head, 4) || memcmp(head, ".?AV", 4) != 0) return NULL;
    return name + 4;
}

static int MapPos(void *store, int id, float *xy)
{
    __try
    {
        void *table = mapPositionTable(store);
        char *c = table ? (char *)mapFind(table, id) : NULL;
        if (!c) return 0;
        memcpy(xy, c + 0x10, 8);
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static int MapDefReady(void) { return mapDefinition != NULL; }

static void MapDefName(void *store, int id, char *out, int cap)
{
    out[0] = 0;
    __try
    {
        char *d = (char *)mapDefinition(store, id);
        if (d) StdString(d + 8, out, cap);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { strcpy(out, "?"); }
}

static void MapHex(const void *p, int n)
{
    unsigned char b[128];
    if (n > 128) n = 128;
    if (!MapRead(p, b, n)) { fprintf(probeLog, "        ?\n"); return; }
    for (int i = 0; i < n; i += 32)
    {
        fprintf(probeLog, "        +%02x", i);
        for (int k = i; k < n && k < i + 32; k++) fprintf(probeLog, " %02x", b[k]);
        fputc('\n', probeLog);
    }
}

static void MapDump(char *sim)
{
    ULONGLONG now = GetTickCount64();
    ULONG_PTR sub, sceneP, tables;
    if (!MapRead(sim + 0x3e0, &sub, 8) || !MapRead((char *)sub + 0x10, &sceneP, 8)) { fprintf(probeLog, "%llu map: no scene\n", now - probeStart); return; }
    char *scene = (char *)sceneP;
    void *store = scene + 0xc90;
    int player = 0;
    float xy[2] = { 0, 0 };
    MapRead(scene + 0xe18, &player, 4);
    int havePos = MapPos(store, player, xy);
    if (mapDumps >= MAP_DUMPS)
    {
        fprintf(probeLog, "%llu map player %d pos %s(%.2f, %.2f)\n", now - probeStart, player, havePos ? "" : "? ", xy[0], xy[1]);
        fflush(probeLog);
        return;
    }
    mapDumps++;
    fprintf(probeLog, "%llu === map dump %d: scene %p player %d pos %s(%.2f, %.2f)\n", now - probeStart, mapDumps, scene, player,
            havePos ? "" : "? ", xy[0], xy[1]);
    if (!MapRead(store, &tables, 8)) return;
    for (int i = 0; i < 400; i++)
    {
        ULONG_PTR t, head, node;
        size_t size = 0;
        if (!MapRead((char *)tables + 8 * i, &t, 8)) break;
        const char *cls = t ? MapClassOf((void *)t) : NULL;
        if (!cls || !strstr(cls, "WorldMap")) continue;
        MapRead((char *)t + 0xd8, &size, 8);
        fprintf(probeLog, "  table[%d] %s size %zu\n", i, cls, size);
        if (!strstr(cls, "WorldMapActorComponent") && !strstr(cls, "WorldMapPlayerShipComponent")) continue;
        if (!MapRead((char *)t + 0xd0, &head, 8) || !MapRead((void *)head, &node, 8)) continue;
        for (int n = 0; n < 120 && node && node != head; n++)
        {
            int id = 0;
            char def[96];
            float p[2] = { 0, 0 };
            MapRead((char *)node + 0x10, &id, 4);
            MapDefName(store, id, def, sizeof def);
            int ok = MapPos(store, id, p);
            fprintf(probeLog, "    id %d %s pos %s(%.2f, %.2f)%s\n", id, def, ok ? "" : "? ", p[0], p[1], id == player ? " PLAYER" : "");
            if (mapDumps == 1 && (n < 2 || id == player)) MapHex((char *)node + 0x18, 0x80);
            if (!MapRead((void *)node, &node, 8)) break;
        }
    }
    if (havePos && mapDumps == 1)
    {
        void *pc = NULL;
        __try { pc = mapFind(mapPositionTable(store), player); } __except (EXCEPTION_EXECUTE_HANDLER) { pc = NULL; }
        fprintf(probeLog, "  player position component:\n");
        if (pc) MapHex(pc, 0x60);
    }
    if (mapDumps == 1) WatchStart(sim, scene, player);
    fflush(probeLog);
}

static ULONG_PTR HookMapUpdate(void *sim, void *dt)
{
    ULONGLONG now = GetTickCount64();
    if (!mapTick || now - mapTick > 2000)
    {
        mapSince = now;
        mapDumps = 0;
        mapNext = now + 4000;
        WatchStop();
        if (probeLog) fprintf(probeLog, "%llu map runs, sim %p\n", now - probeStart, sim);
        FollowStart((char *)sim);
        DigestMapStart((char *)sim);
        if (probeLog) fflush(probeLog);
    }
    mapTick = now;
    {
        /* dt is &float (guess: a double's low half is non-zero too). Its transitions are logged to check the guess. */
        static int wasRunning = -1;
        unsigned bits = 0;
        int running = dt && MapRead((char *)dt, &bits, 4) && (bits & 0x7fffffff);
        if (running) mapRunTick = now;
        if (me == 2 && running != wasRunning) NetLog("# map: %s", running ? "runs (dt > 0)" : "stands (dt 0: paused / a menu?)");
        wasRunning = running;
    }
    if (probeLog && now >= mapNext)
    {
        mapNext = now + (mapDumps < MAP_DUMPS ? 10000 : 3000);
        MapDump((char *)sim);
    }
    if (probeLog) WatchTick();
    DigestTick((char *)sim);
    MapStatusTick(now);
    MapSeqTick((char *)sim);
    FollowTick((char *)sim, 0);
    ULONG_PTR r = realMapUpdate(sim, dt);
    FollowTick((char *)sim, 1);
    return r;
}

/* NetInstall, netplay on (after ProbeInstall, so the probe log is open when there is one; probe hooks go in later). */
static void MapInstall(void)
{
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((char *)base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    mapImageSize = nt->OptionalHeader.SizeOfImage;
    if (ExeRva(RVA_MapPositionTable) && ExeRva(RVA_Component) && ExeRva(RVA_MapDefinition))
    {
        mapPositionTable = (MapTable_t)((char *)base + ExeRva(RVA_MapPositionTable));
        mapFind = (MapComp_t)((char *)base + ExeRva(RVA_Component));
        mapDefinition = (MapDef_t)((char *)base + ExeRva(RVA_MapDefinition));
    }
    static const unsigned char mapUpdate[] = { 0x40, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xec, 0x80, 0x00, 0x00, 0x00 };
    realMapUpdate = (MapUpdate_t)InlineHook(RVA_MapUpdate, mapUpdate, sizeof mapUpdate, (void *)HookMapUpdate);
    if (realMapUpdate) EnemyInstall();
    DigestInstall();
    GopInstall();
    UiWatchInstall();
    MapStatusInstall();
    if (probeLog) { fprintf(probeLog, "# map hook %s\n",realMapUpdate ? "in" : "NOT in"); fflush(probeLog); }
}
