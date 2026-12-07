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
 * spawns the guest sees a moment later (host 420/421 on the stand) - a false DIFF. Inventory and equipment are in it
 * (inv=, eq=, cog=) so the P5 ops (24_gop.c) that change them show up as a DIFF when they diverge. */

typedef char *(*MapService_t)(char *ctx);
#define RVA_MapService 0xd4210
#define DIGEST_MS 2000
#define DIGEST_RESYNC_MS 5000   /* a change on the host reaches the guest's sim a moment later: only a lasting DIFF counts */

static MapService_t mapService;
static int mapDigestSeen;          /* guest: the host's digest was received on this map visit */
static int mapDigestBad;           /* guest: a DIFF was logged this map visit (log the first one) */
static ULONGLONG mapDiffSince;     /* guest: when the current run of differing digests began (0 = equal now) */
static char mapDigestHost[160];    /* guest: the host's last line (without "mapdigest ") */
static ULONGLONG mapDigestNext;    /* host: when the next digest line goes out */
static char *mapDigestSim;         /* this game's map simulator (set by DigestMapStart / DigestTick) */
static void MapDigest(char *sim, char *out, int cap);
static void DigestProbeMoney(void);
static void GopTestTick(void);
static void GopHostPump(char *campaign);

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

/* Crew roster of the campaign object as count + order-independent name hash; equip = hash over each crewmate's name and
 * the weapon + three utility item ids (entry + 0x20). */
static void DigestCrew(char *svc, int *count, unsigned *hash, unsigned *equip)
{
    char *crew = NULL, *at = NULL, *end = NULL;
    unsigned h = 2166136261u, q = 0;
    int n = 0;
    *count = -1;
    *hash = 0;
    *equip = 0;
    if (!svc || !MapRead(svc + 0x10, &crew, 8) || !crew) return;
    if (!MapRead(crew + 0x368, &at, 8) || !MapRead(crew + 0x370, &end, 8) || end < at || (end - at) % 0x58 || end - at > 0x58 * 64) return;
    for (; at < end; at += 0x58)
    {
        char name[MISSION_STR];
        int items[4] = { -1, -1, -1, -1 };
        unsigned e = 2166136261u;
        if (!MissionStr(at, name)) name[0] = 0;
        for (size_t i = 0; name[i]; i++) e = DigestAdd(e, (unsigned char)name[i]);
        h ^= e + 0x9e3779b9u + (h << 6) + (h >> 2);
        MapRead(at + 0x20, items, sizeof items);
        for (int k = 0; k < 4; k++) e = DigestAdd(e, (unsigned)items[k]);
        if (!MissionStr(at + 0x30, name)) name[0] = 0;   /* hat (EquipHat 0xdac10) */
        for (size_t i = 0; name[i]; i++) e = DigestAdd(e, (unsigned char)name[i]);
        q += e * 0x9e3779b1u;
        n++;
    }
    *count = n;
    *hash = h;
    *equip = q;
}

/* Inventory (campaign + 0x10 CrewState + 0x260: 0x30-byte entries {int id, int type, std::string name, int count, int
 * extra} between + 0x28 and + 0x30 of it) as count + order-independent hash of (id, type, name, count) (sell/equip pass ids between games). */
static void DigestInventory(char *svc, int *count, unsigned *hash)
{
    char *state = NULL, *at = NULL, *end = NULL;
    unsigned h = 0;
    *count = -1;
    *hash = 0;
    if (!svc || !MapRead(svc + 0x10, &state, 8) || !state) return;
    if (!MapRead(state + 0x260 + 0x28, &at, 8) || !MapRead(state + 0x260 + 0x30, &end, 8) || end < at || (end - at) % 0x30 || end - at > 0x30 * 4096) return;
    *count = (int)((end - at) / 0x30);
    for (; at < end; at += 0x30)
    {
        char name[MISSION_STR];
        int type = -1, amount = -1, id = -1;
        unsigned e = 2166136261u;
        MapRead(at, &id, 4);
        if (!MissionStr(at + 8, name)) name[0] = 0;
        MapRead(at + 4, &type, 4);
        MapRead(at + 0x28, &amount, 4);
        for (size_t i = 0; name[i]; i++) e = DigestAdd(e, (unsigned char)name[i]);
        e = DigestAdd(DigestAdd(DigestAdd(e, (unsigned)type), (unsigned)amount), (unsigned)id);
        h += e * 0x9e3779b1u;
    }
    *hash = h;
}

/* Cog choices (24_gop.c "cog"): CrewState + 0x7e0 = MSVC std::map persona -> cog record (head node at [+0]; node:
 * left +0, parent +8, right +0x10, isnil byte +0x19, key std::string +0x20, record +0x40), cog set = record + 0x90
 * (open addressing: capacity [+0x18], int8 distances [+0x20] (< 0 = empty), 32-byte std::string slots [+0x28]).
 * Order-independent hash of the (persona, cog) pairs; empty records (0x116800 creates them on lookup) add nothing. */
static unsigned DigestCogs(char *svc)
{
    char *crew = NULL, *head = NULL, *root = NULL, *stack[64];
    unsigned h = 0;
    int top = 0, nodes = 0;
    if (!svc || !MapRead(svc + 0x10, &crew, 8) || !crew || !MapRead(crew + 0x7e0, &head, 8) || !head || !MapRead(head + 8, &root, 8)) return 0;
    stack[top++] = root;
    while (top && nodes++ < 512)
    {
        char *node = stack[--top], *left = NULL, *right = NULL, *dist = NULL, *names = NULL, isnil = 1, persona[MISSION_STR];
        size_t capacity = 0;
        if (!node || node == head || !MapRead(node + 0x19, &isnil, 1) || isnil) continue;
        MapRead(node, &left, 8);
        MapRead(node + 0x10, &right, 8);
        if (top < 62) { stack[top++] = left; stack[top++] = right; }
        char *set = node + 0x40 + 0x90;
        if (!MissionStr(node + 0x20, persona) || !MapRead(set + 0x18, &capacity, 8) || !capacity || capacity > 4096
            || !MapRead(set + 0x20, &dist, 8) || !MapRead(set + 0x28, &names, 8) || !dist || !names) continue;
        for (size_t i = 0; i < capacity; i++)
        {
            signed char d;
            char cog[MISSION_STR];
            unsigned e = 2166136261u;
            if (!MapRead(dist + i, &d, 1) || d < 0 || !MissionStr(names + i * 32, cog)) continue;
            for (size_t k = 0; persona[k]; k++) e = DigestAdd(e, (unsigned char)persona[k]);
            e = DigestAdd(e, '/');
            for (size_t k = 0; cog[k]; k++) e = DigestAdd(e, (unsigned char)cog[k]);
            h += e * 0x9e3779b1u;
        }
    }
    return h;
}

/* The digest text of this game's map (-1 for what is unreadable). Persistent campaign state only. */
static void MapDigest(char *sim, char *out, int cap)
{
    char *svc = MapCampaign(sim);
    int crewCount = -1, invCount = -1;
    unsigned crewHash = 0, equipHash = 0, invHash = 0;
    DigestCrew(svc, &crewCount, &crewHash, &equipHash);
    DigestInventory(svc, &invCount, &invHash);
    int day = MapDay(sim);
    static int lastDay = -2;
    if (day != lastDay) { if (lastDay != -2) NetLog("# day changed %d -> %d (enemy spawns for the new day come from the host's lines)", lastDay, day); lastDay = day; }
    _snprintf(out, cap - 1, "day=%d money=%d crew=%d:%08x inv=%d:%08x eq=%08x cog=%08x", day, DigestMoney(svc), crewCount, crewHash, invCount, invHash, equipHash, DigestCogs(svc));
    out[cap - 1] = 0;
}

/* Guest: money is the only difference (map loot crates, rewards the guest's map doesn't replay): this game takes the
 * host's value instead of a full rejoin through the main menu. mine is recomputed. SetMoney 0x1421d0(campaign, int)
 * assigns and fires the wallet's change signal (UI refresh). */
#define RVA_SetMoney 0x1421d0
typedef void (*SetMoney_t)(void *campaign, int money);
static void DigestTakeHostMoney(char *mine, size_t cap)
{
    int hostDay, hostMoney, day, money;
    const char *hostRest = strstr(mapDigestHost, " crew="), *rest = strstr(mine, " crew=");
    char *svc = MapCampaign(mapDigestSim);
    DWORD setRva = ExeRva(RVA_SetMoney);
    if (!hostRest || !rest || strcmp(hostRest, rest) != 0) return;
    if (sscanf(mapDigestHost, "day=%d money=%d", &hostDay, &hostMoney) != 2 || sscanf(mine, "day=%d money=%d", &day, &money) != 2) return;
    if (day != hostDay || money == hostMoney || hostMoney < 0 || !svc || !setRva) return;
    __try { ((SetMoney_t)((char *)base + setRva))(svc, hostMoney); } __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: map digest: SetMoney faulted"); return; }
    NetLog("# map digest: money %d -> %d (the host's), no rejoin", money, hostMoney);
    MapDigest(mapDigestSim, mine, cap);
}

/* Guest, FollowRead: the host's digest. Compared with this game's own; a difference is logged (the resync itself comes
 * with the save sync of P4 - the host's map save is loaded through the rejoin path). */
static void DigestFromLine(const char *p)
{
    char mine[160];
    int first = !mapDigestSeen;
    mapDigestSeen = 1;
    strncpy(mapDigestHost, p, sizeof mapDigestHost - 1);
    mapDigestHost[sizeof mapDigestHost - 1] = 0;
    mapDigestHost[strcspn(mapDigestHost, "\r\n")] = 0;
    /* mapTick stale = this game left the map (sim pointer dangling): no comparison, no resync */
    if (!mapDigestSim || GetTickCount64() - mapTick > 2000) { mapDiffSince = 0; return; }
    MapDigest(mapDigestSim, mine, sizeof mine);
    if (me == 2 && strcmp(mapDigestHost, mine) != 0) DigestTakeHostMoney(mine, sizeof mine);
    if (strcmp(mapDigestHost, mine) == 0)
    {
        if (first) NetLog("# map digest equal: %s", mine);
        mapDiffSince = 0;
        if (probeMoney && me == 2) DigestProbeMoney();
        GopTestTick();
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

/* Host on the map: the guest's "wantsave" (its map digest differed, or it left a battle the host left unwon). HostPump,
 * which takes it in a battle, doesn't run on the map; HookGameUpdate saves once saveForGuest is set. */
static void MapSaveRequests(void)
{
    char line[16];
    while (NetTcpPollPrefix("wantsave", line, sizeof line))
    {
        if (!saveForGuest) NetLog("# the guest wants a save of the host's map: save asked for");
        saveForGuest = 1;
    }
}

/* Every map frame (both): keep this game's map sim for DigestFromLine. Host: the digest goes out every DIGEST_MS. */
static void DigestTick(char *sim)
{
    char line[160];
    ULONGLONG now = GetTickCount64();
    mapDigestSim = sim;
    gopCampaign = MapCampaign(sim);
    if (me == 1 && hosting) { MapSaveRequests(); GopHostPump(gopCampaign); }
    if (me == 2 && gopHeldLen) GopGuestPump(gopCampaign);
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
