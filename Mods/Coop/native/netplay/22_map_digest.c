/* World map digest (docs/MULTIPLAYER_MAP.md P4), netplay on: the host logs the campaign state it has on the map every
 * DIGEST_MS ("mapdigest t= day= money= crew= n= sx= sy=", in the log stream); the guest computes the same from its own
 * game and compares. A mismatch means the guest's map is not the host's any more (an old save, a missed change) and is
 * repaired by loading the host's save (the save sync of P4), not by ops: a difference that lasts DIGEST_RESYNC_MS makes
 * the guest Rejoin (06_request.c: "wantsave", the host saves on its map, the guest quits to the menu and Continues from
 * it). Self-test: probe file line "money <delta>" on the guest changes its money once the first digest was equal.
 *
 * Where the state is: the campaign object is a service of the game context (locator 0xd4210(ctx) = ctx->services[idx],
 * see the address table) reached from the map: mapSim + 0x338 = WorldMapPlayerSim, its + 0x8 = ctx. That object:
 *   + 0x10 CrewState (roster vector at + 0x368/+ 0x370, 0x58-byte entries, persona std::string at + 0x00)
 *   + 0x18 int* money (Money writes: SetMoney 0x1421d0, GiveMoney 0x141d00, TakeMoney 0x141f50)
 * Day: MapDay (20_map_spawn.c). Map actors are not in it: they are mirrored live (P2) and their count changes with
 * spawns the guest sees a moment later (host 420/421 on the stand) - a false DIFF. Items not in it yet (no inventory
 * getter found): money + day + crew already catch a stale save. */

typedef char *(*MapService_t)(char *ctx);
#define RVA_MapService 0xd4210
#define DIGEST_MS 2000
#define DIGEST_RESYNC_MS 5000   /* a change on the host reaches the guest's sim a moment later: only a lasting DIFF counts */

static MapService_t mapService;
static int mapDigestSeen;          /* guest: the host's digest was received on this map visit */
static int mapDigestBad;           /* guest: a DIFF was logged this map visit (log the first one) */
static ULONGLONG mapDiffSince;     /* guest: when the current run of differing digests began (0 = equal now) */
static char mapDigestHost[128];    /* guest: the host's last line (without "mapdigest ") */
static ULONGLONG mapDigestNext;    /* host: when the next digest line goes out */
static char *mapDigestSim;         /* this game's map simulator (set by DigestMapStart / DigestTick) */
static void MapDigest(char *sim, char *out, int cap);
static void DigestProbeMoney(void);

/* Campaign object of the map (money, crew), or NULL. */
static char *MapCampaign(char *sim)
{
    char *player = NULL, *ctx = NULL, *svc = NULL;
    if (!mapService) return NULL;
    if (!MapRead(sim + 0x338, &player, 8) || !player) return NULL;
    if (!MapRead(player + 8, &ctx, 8) || !ctx) return NULL;
    __try { svc = mapService(ctx); } __except (EXCEPTION_EXECUTE_HANDLER) { return NULL; }
    return svc;
}

static unsigned DigestAdd(unsigned h, unsigned v) { return h * 16777619u ^ v; }

/* Money, or -1. */
static int DigestMoney(char *svc)
{
    char *wallet = NULL;
    int m = -1;
    if (!svc || !MapRead(svc + 0x18, &wallet, 8) || !wallet || !MapRead(wallet, &m, 4)) return -1;
    return m;
}

/* Crew roster of the campaign object as count + order-independent name hash. */
static void DigestCrew(char *svc, int *count, unsigned *hash)
{
    char *crew = NULL, *at = NULL, *end = NULL;
    unsigned h = 2166136261u;
    int n = 0;
    *count = -1;
    *hash = 0;
    if (!svc || !MapRead(svc + 0x10, &crew, 8) || !crew) return;
    if (!MapRead(crew + 0x368, &at, 8) || !MapRead(crew + 0x370, &end, 8) || end < at || (end - at) % 0x58 || end - at > 0x58 * 64) return;
    for (; at < end; at += 0x58)
    {
        char name[MISSION_STR];
        unsigned e = 2166136261u;
        if (!MissionStr(at, name)) name[0] = 0;
        for (size_t i = 0; name[i]; i++) e = DigestAdd(e, (unsigned char)name[i]);
        h ^= e + 0x9e3779b9u + (h << 6) + (h >> 2);
        n++;
    }
    *count = n;
    *hash = h;
}

/* The digest text of this game's map (-1 for what is unreadable). Persistent campaign state only. */
static void MapDigest(char *sim, char *out, int cap)
{
    char *svc = MapCampaign(sim);
    int crewCount = -1;
    unsigned crewHash = 0;
    DigestCrew(svc, &crewCount, &crewHash);
    _snprintf(out, cap - 1, "day=%d money=%d crew=%d:%08x", MapDay(sim), DigestMoney(svc), crewCount, crewHash);
    out[cap - 1] = 0;
}

/* Guest, FollowRead: the host's digest. Compared with this game's own; a difference is logged (the resync itself comes
 * with the save sync of P4 - the host's map save is loaded through the rejoin path). */
static void DigestFromLine(const char *p)
{
    char mine[128];
    int first = !mapDigestSeen;
    mapDigestSeen = 1;
    strncpy(mapDigestHost, p, sizeof mapDigestHost - 1);
    mapDigestHost[sizeof mapDigestHost - 1] = 0;
    mapDigestHost[strcspn(mapDigestHost, "\r\n")] = 0;
    /* mapTick stale = this game left the map (sim pointer dangling): no comparison, no resync */
    if (!mapDigestSim || GetTickCount64() - mapTick > 2000) { mapDiffSince = 0; return; }
    MapDigest(mapDigestSim, mine, sizeof mine);
    if (strcmp(mapDigestHost, mine) == 0)
    {
        if (first) NetLog("# map digest equal: %s", mine);
        mapDiffSince = 0;
        if (probeMoney && me == 2) DigestProbeMoney();
        return;
    }
    ULONGLONG now = GetTickCount64();
    if (!mapDiffSince) mapDiffSince = now;
    if (!mapDigestBad)
    {
        mapDigestBad = 1;
        NetLog("# DIFF: map digest: host [%s] here [%s]", mapDigestHost, mine);
        if (probeLog) fprintf(probeLog, "# DIFF: map digest: host [%s] here [%s]\n", mapDigestHost, mine);
    }
    if (me != 2 || now - mapDiffSince < DIGEST_RESYNC_MS || rejoinAskedAt) return;
    mapDiffSince = 0;
    Rejoin("the map digest differs from the host's");
}

/* Self-test (guest): the probe file's "money <delta>" added to this game's money, once. */
static void DigestProbeMoney(void)
{
    char *svc = MapCampaign(mapDigestSim), *wallet = NULL;
    int m;
    if (!svc || !MapRead(svc + 0x18, &wallet, 8) || !wallet || !MapRead(wallet, &m, 4)) return;
    *(int *)wallet = m + probeMoney;
    NetLog("# map digest self-test: money %d -> %d here only", m, m + probeMoney);
    if (probeLog) fprintf(probeLog, "# map digest self-test: money %d -> %d\n", m, m + probeMoney);
    probeMoney = 0;
}

/* Every map frame (both): keep this game's map sim for DigestFromLine. Host: the digest goes out every DIGEST_MS. */
static void DigestTick(char *sim)
{
    char line[128];
    ULONGLONG now = GetTickCount64();
    mapDigestSim = sim;
    if (me != 1 || !hosting || now < mapDigestNext) return;
    mapDigestNext = now + DIGEST_MS;
    MapDigest(sim, line, sizeof line);
    NetLog("mapdigest %s", line);
    if (probeLog) fprintf(probeLog, "%llu mapdigest %s\n", now - probeStart, line);
}

/* Guest map entry: a new map, the host's digest is expected again; the map sim is known from it on. */
static void DigestStart(void)
{
    mapDigestSeen = 0;
    mapDigestBad = 0;
    mapDiffSince = 0;
    mapDigestHost[0] = 0;
    mapDigestNext = 0;
}

static void DigestMapStart(char *sim)
{
    DigestStart();
    mapDigestSim = sim;
}

/* EnemyInstall (map tables are in by then). */
static void DigestInstall(void)
{
    if (ExeRva(RVA_MapService)) mapService = (MapService_t)((char *)base + ExeRva(RVA_MapService));
    if (probeLog) fprintf(probeLog, "# map digest: service locator %s, money/crew/day in the digest\n", mapService ? "in" : "NOT mapped");
}
