/* World map loot pickups mirrored to the guest, netplay on. Loot = encounter type 2, taken through StartEncounter
 * 0x69e2d0 (WorldMapEncounterSimulator; only caller WorldMapUI 0x6ef5e2): GiveLoot 0x13f410 inside, contents rolled
 * from the game RNG at pickup (0x6a2500), then the entity is destroyed (lambda 0x6a54d0). Host: logs
 * "maploot <id> <x> <y> <depth> <rng z> <rng w>" (the sub's place and depth, RNG before the call), then runs
 * it. Guest: finds its own encounter there (0x69cf30, the query 0x69d190 runs at the sub), sets the RNG to the host's
 * and runs the same StartEncounter: same item, same entity gone. The guest's own loot pickups are swallowed while
 * it follows the host (MapQuiet). */

typedef ULONG_PTR (*StartEncounter_t)(char *encSim, char *enc);
typedef char *(*EncounterAt_t)(char *encSim, const float *xy, int depth);
#define RVA_StartEncounter 0x69e2d0
#define RVA_EncounterAt 0x69cf30   /* (encSim, float xy[2], depth): best active encounter whose radius (def + 0x88) holds xy, or NULL */
#define ENC_SIM 0x340              /* mapSim + 0x340 = encSim; encSim + 0x10 = map scene */
#define ENC_MISSION 0              /* [[enc + 8] + 8]: 0 mission, 1 ?, 2 loot */
#define ENC_LOOT 2
static void SetupNoteEncounter(char *encSim, int id);   /* 35_map_setup.c */
static void SetupInstall(void);
#define LOOT_QUEUE 32   /* host pickups while the guest is off the map (bar, sub) wait here */
static StartEncounter_t realStartEncounter;
static EncounterAt_t encounterAt;
static int lootApplying;
#define LOOT_RETRY_MS 4000   /* from the first try on the map: the guest's sub trails the host's, the loot may not be in reach yet */
typedef struct { int id, depth; float xy[2]; unsigned rng[2]; ULONGLONG since; } LootOp;   /* since: first try on the map, 0 = not tried */
static LootOp lootQueue[LOOT_QUEUE];
static int lootQueued;

/* enc: +0 entity* (+0 int id), +8 definition* (+8 byte type). */
static int LootRead(char *enc, int *id, int *type)
{
    char *ent = NULL, *def = NULL;
    unsigned char t = 0xff;
    if (!enc || !MapRead(enc, &ent, 8) || !ent || !MapRead(ent, id, 4) || !MapRead(enc + 8, &def, 8) || !def || !MapRead(def + 8, &t, 1)) return 0;
    *type = t;
    return 1;
}

/* The sub's place and depth: StartEncounter's own query 0x69d190 uses exactly these, so the guest's 0x69cf30 there
 * finds the same encounter. */
static int EncounterPlace(char *encSim, float *xy, int *depth)
{
    char *scene = NULL;
    int player = 0;
    if (!MapRead(encSim + 0x10, &scene, 8) || !scene || !MapRead(scene + 0xe18, &player, 4) || !MapPos(scene + 0xc90, player, xy)) return 0;
    *depth = MapDepthOf(MapDepthTableNow(), player);
    return 1;
}

static void LootLog(char *encSim, int id)
{
    float xy[2];
    int depth = 0;
    unsigned *rng = Rng();
    if (!rng || !EncounterPlace(encSim, xy, &depth))
    {
        NetLog("# ERROR: map loot %d: sub place / RNG unreadable, the guest won't get it", id);
        return;
    }
    NetLog("maploot %d %.3f %.3f %d %u %u", id, xy[0], xy[1], depth, rng[0], rng[1]);
}

static ULONG_PTR HookStartEncounter(char *encSim, char *enc)
{
    int id = 0, type = -1;
    if (me == 1 && mode != NET_OFF && LootRead(enc, &id, &type) && type == ENC_MISSION) SetupNoteEncounter(encSim, id);
    if (mode != NET_OFF && !lootApplying && LootRead(enc, &id, &type) && type == ENC_LOOT)
    {
        if (me == 1) LootLog(encSim, id);
        else if (me == 2 && MapQuiet())
        {
            NetLog("# own loot pickup %d skipped: the host's pickups come as maploot lines", id);
            return 0;
        }
    }
    return realStartEncounter(encSim, enc);
}

/* Guest, FollowRead. */
static void LootFromLine(const char *p)
{
    LootOp o;
    if (sscanf(p, "%d %f %f %d %u %u", &o.id, &o.xy[0], &o.xy[1], &o.depth, &o.rng[0], &o.rng[1]) != 6) { NetLog("# ERROR: maploot line not understood: %.120s", p); return; }
    if (lootQueued >= LOOT_QUEUE) { NetLog("# ERROR: map loot %d dropped: queue full", o.id); return; }
    o.since = 0;
    lootQueue[lootQueued++] = o;
}

/* Guest, every map frame before the update (after FollowRead). Lines that came while the guest was off the map are
 * done on its first map frame: leaving the map saves the world blob (SaveWorldMapData 0xc7b80) and coming back loads it
 * (LoadSavedWorldMapData 0xc7f30, synchronous, before map frames), so the loot is still in the guest's world. */
static void LootTick(char *mapSim)
{
    char *encSim = NULL;
    if (!lootQueued) return;
    if (!realStartEncounter || !encounterAt || !MapRead(mapSim + ENC_SIM, &encSim, 8) || !encSim)
    {
        NetLog("# ERROR: %d map loot pickup(s) of the host not done here: no encounter simulator", lootQueued);
        lootQueued = 0;
        return;
    }
    int kept = 0;
    for (int i = 0; i < lootQueued; i++)
    {
        LootOp *o = &lootQueue[i];
        char *enc = encounterAt(encSim, o->xy, o->depth);
        int id = 0, type = -1;
        unsigned *rng = Rng();
        if (!LootRead(enc, &id, &type) || type != ENC_LOOT || !rng)
        {
            if (!o->since) o->since = GetTickCount64();
            if (GetTickCount64() - o->since < LOOT_RETRY_MS) { lootQueue[kept++] = *o; continue; }
            NetLog("# ERROR: the host's map loot %d at %.0f,%.0f depth %d: no loot here (type %d), inventories may differ", o->id, o->xy[0], o->xy[1], o->depth, type);
            continue;
        }
        NetLog("# the host picked up map loot %d: taking it here too (here %d)", o->id, id);
        rng[0] = o->rng[0];
        rng[1] = o->rng[1];
        lootApplying = 1;
        realStartEncounter(encSim, enc);
        lootApplying = 0;
    }
    lootQueued = kept;
}

/* EnemyInstall. */
static void LootInstall(void)
{
    static const unsigned char start[] = { 0x48, 0x8b, 0xc4, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57 };
    if (ExeRva(RVA_EncounterAt)) encounterAt = (EncounterAt_t)((char *)base + ExeRva(RVA_EncounterAt));
    realStartEncounter = (StartEncounter_t)InlineHook(RVA_StartEncounter, start, sizeof start, (void *)HookStartEncounter);
    if (probeLog) fprintf(probeLog, "# map loot hook %s\n", realStartEncounter ? "in" : "NOT in");
    SetupInstall();
}
