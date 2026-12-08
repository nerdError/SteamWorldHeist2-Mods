/* Pickups (chests, master loot) in a shared roaming scene / bar taken in both games (docs/MULTIPLAYER_MAP.md P6). Every
 * interaction ends in InteractableSimulator 0x444100(interactSim, comp) (only caller 0x4427e7, the walk-to-interact
 * sequence; return ignored): comp = 0xcdc90(0x1332b0(world + 0x1c48), id), [comp] = entity record (+0 id). Pickup
 * branch = no 0x30aaa0 / 0x1251c0 component (door / talk) and 0x2fa390(record) (pickup component); it removes the
 * entity and gives the item through 0x3a7d90 -> 0x3ad900 -> GiveLoot 0x13f410 (random loot rolled from the game RNG).
 * Host in its interior: logs "ipick <interior> <id> <def> <x> <y> <rng z> <rng w>" before its pickup; the guest (in the
 * same interior, 29_interior.c) sets the RNG and runs the same pickup on its entity (same id, definition and place).
 * Guest's own pickup there: not run here; sent as "gipick <interior> <id> <def> <x> <y>", the host runs it (its log line
 * brings it back). Already gone on the other game = nothing happens (both took it at once: the first one counts). */
typedef ULONG_PTR (*Pickup_t)(void *interactSim, void *comp);
typedef void *(*StoreTable_t)(void *store);
typedef char (*HasComp_t)(void *record);
#define RVA_Pickup 0x444100
#define RVA_InteractTable 0x1332b0   /* (world + 0x1c48) -> table of the interactable components */
#define RVA_HasPickup 0x2fa390
#define RVA_HasDoor 0x30aaa0         /* first branch of 0x444100 (0x4447f0) */
#define RVA_HasTalk 0x1251c0         /* second branch (conversation 0x12a890) */
#define WORLD_STORE 0x1c48
#define WORLD_INTERACT_SIM 0x398     /* world -> InteractableSimulator (0x4810dd) */
#define IPICK_SLOTS 16
#define IPICK_SETTLE_MS 1000
#define IPICK_PENDING_MS 60000
#define IPICK_DEF 64
#define IPICK_NEAR 0.5f

static Pickup_t realPickup;
static StoreTable_t ipickTable;
static HasComp_t ipickHasPickup, ipickHasDoor, ipickHasTalk;
static int ipickApplying;
static struct { char tag[MISSION_STR], def[IPICK_DEF]; int id; float xy[2]; unsigned rng[2]; ULONGLONG at; } ipickQueue[IPICK_SLOTS];
static int ipickQueueLen;

/* The pickup entity id of comp, its definition name and place; 0 = not a pickup (door, talk) or unreadable. */
static int IpickRead(char *world, void *comp, int *id, char *def, float *xy)
{
    char *record = NULL;
    if (!comp || !MapRead(comp, &record, 8) || !record || !MapRead(record, id, 4)) return 0;
    __try { if (ipickHasDoor(record) || ipickHasTalk(record) || !ipickHasPickup(record)) return 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    MapDefName(world + WORLD_STORE, *id, def, IPICK_DEF);
    if (!def[0] || strchr(def, ' ')) strcpy(def, "?");
    return MapPos(world + WORLD_STORE, *id, xy);
}

/* The interactable component of id in world, or NULL. */
static void *IpickComp(char *world, int id)
{
    __try { void *t = ipickTable(world + WORLD_STORE); return t ? mapFind(t, id) : NULL; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return NULL; }
}

static ULONG_PTR HookPickup(char *interactSim, void *comp)
{
    char *world = NULL, def[IPICK_DEF];
    int id = 0;
    float xy[2];
    if (mode == NET_OFF || ipickApplying || !MapRead(interactSim + 0x10, &world, 8) || !world) return realPickup(interactSim, comp);
    if (me == 1 && hostInterior[0] && IpickRead(world, comp, &id, def, xy))
    {
        unsigned *rng = Rng();
        if (rng) NetLog("ipick %s %d %s %.3f %.3f %u %u", hostInterior, id, def, xy[0], xy[1], rng[0], rng[1]);
    }
    else if (me == 2 && soloScene && interiorSince && NetTcpState() == NET_TCP_CONNECTED && IpickRead(world, comp, &id, def, xy))
    {
        char line[256];
        _snprintf(line, sizeof line, "gipick %s %d %s %.3f %.3f", mapMission.name, id, def, xy[0], xy[1]);
        line[sizeof line - 1] = 0;
        if (NetTcpSend(line)) { NetLog("# ipick: own pickup %d (%s) sent to the host, taken when its line comes back", id, def); return 0; }
    }
    return realPickup(interactSim, comp);
}

/* Both: the pickup comp of id in world if it is still there with the same definition and place, else NULL (logged). */
static void *IpickFind(char *world, int id, const char *def, const float *want, const char *who)
{
    char here[IPICK_DEF];
    float xy[2];
    int got = 0;
    void *comp = IpickComp(world, id);
    if (!comp || !IpickRead(world, comp, &got, here, xy) || got != id) { NetLog("# ipick: %s pickup %d (%s) is not here (already taken)", who, id, def); return NULL; }
    if (strcmp(here, def) != 0 || fabsf(xy[0] - want[0]) > IPICK_NEAR || fabsf(xy[1] - want[1]) > IPICK_NEAR)
    {
        NetLog("# ERROR: ipick: %s pickup %d is %s at %.1f,%.1f here, %s at %.1f,%.1f there: not taken, inventories may differ", who, id, here, xy[0], xy[1], def, want[0], want[1]);
        return NULL;
    }
    return comp;
}

/* Host, every scene frame: the guest's pickups (outside the same interior dropped, so none waits for a later visit).
 * A dropped one is lost for the guest too (its pickup was swallowed; the entity stays in its scene until it re-enters). */
static void IpickHostPump(char *world)
{
    char line[256], tag[MISSION_STR], def[IPICK_DEF], *sim = NULL;
    int id;
    float xy[2];
    while (NetTcpPollPrefix("gipick ", line, sizeof line))
    {
        if (sscanf(line + 7, "%127s %d %63s %f %f", tag, &id, def, &xy[0], &xy[1]) != 5) { NetLog("# ERROR: gipick line not understood: %.120s", line); continue; }
        if (strcmp(tag, hostInterior) != 0) { NetLog("# ipick: the guest's pickup %d in %s dropped: the host is in %s", id, tag, hostInterior[0] ? hostInterior : "no interior"); continue; }
        void *comp = IpickFind(world, id, def, xy, "the guest's");
        if (!comp || !MapRead(world + WORLD_INTERACT_SIM, &sim, 8) || !sim) continue;
        NetLog("# ipick: the guest picked up %d (%s): taken here", id, def);
        MapNotice("pick");
        __try { HookPickup(sim, comp); } __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: ipick: the guest's pickup %d faulted", id); }
    }
}

/* Guest, FollowRead: "<interior> <id> <def> <x> <y> <rng z> <rng w>". */
static void IpickFromLine(const char *text)
{
    if (me != 2) return;
    if (ipickQueueLen == IPICK_SLOTS) { memmove(ipickQueue, ipickQueue + 1, sizeof ipickQueue[0] * (IPICK_SLOTS - 1)); ipickQueueLen--; }
    int k = ipickQueueLen;
    if (sscanf(text, "%127s %d %63s %f %f %u %u", ipickQueue[k].tag, &ipickQueue[k].id, ipickQueue[k].def, &ipickQueue[k].xy[0], &ipickQueue[k].xy[1], &ipickQueue[k].rng[0], &ipickQueue[k].rng[1]) != 7)
    {
        NetLog("# ERROR: ipick line not understood: %.120s", text);
        return;
    }
    ipickQueue[k].at = GetTickCount64();
    ipickQueueLen++;
}

/* Guest: one queued line; 1 = done with it, 0 = keep it for later. */
static int IpickApply(char *world, int q)
{
    ULONGLONG now = GetTickCount64();
    if (now - ipickQueue[q].at > IPICK_PENDING_MS) { NetLog("# ERROR: ipick: the host's pickup %d in %s not taken here (this game never got there)", ipickQueue[q].id, ipickQueue[q].tag); return 1; }
    if (!soloScene || !interiorSince || strcmp(ipickQueue[q].tag, mapMission.name) != 0 || now - interiorSince < IPICK_SETTLE_MS) return 0;
    char *sim = NULL;
    unsigned *rng = Rng();
    void *comp = IpickFind(world, ipickQueue[q].id, ipickQueue[q].def, ipickQueue[q].xy, "the host's");
    if (!comp || !rng || !MapRead(world + WORLD_INTERACT_SIM, &sim, 8) || !sim) return 1;
    rng[0] = ipickQueue[q].rng[0];
    rng[1] = ipickQueue[q].rng[1];
    ipickApplying = 1;
    MapNotice("pick");
    __try { realPickup(sim, comp); NetLog("# ipick: the host picked up %d (%s): taken here too", ipickQueue[q].id, ipickQueue[q].def); }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: ipick: the host's pickup %d faulted here", ipickQueue[q].id); }
    ipickApplying = 0;
    return 1;
}

/* HookWorldUpdate, netplay on, every scene, game thread (after IconvTick). */
static void IpickTick(char *world)
{
    if (!realPickup) return;
    if (me == 1) IpickHostPump(world);
    if (me != 2) return;
    int keep = 0;
    for (int q = 0; q < ipickQueueLen; q++) if (!IpickApply(world, q)) ipickQueue[keep++] = ipickQueue[q];
    ipickQueueLen = keep;
}

/* IconvInstall. */
static void IpickInstall(void)
{
    /* push rbp/rsi/rdi/r12-r15; lea rbp,[rsp-0xb0] */
    static const unsigned char pickup[] = { 0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0xac, 0x24, 0x50, 0xff, 0xff, 0xff };
    DWORD t = ExeRva(RVA_InteractTable), p = ExeRva(RVA_HasPickup), d = ExeRva(RVA_HasDoor), k = ExeRva(RVA_HasTalk);
    if (!t || !p || !d || !k || !mapFind || !mapPositionTable || !mapDefinition) { NetLog("# ERROR: pickup sharing not mapped: pickups in a shared scene stay in one game"); return; }
    ipickTable = (StoreTable_t)((char *)base + t);
    ipickHasPickup = (HasComp_t)((char *)base + p);
    ipickHasDoor = (HasComp_t)((char *)base + d);
    ipickHasTalk = (HasComp_t)((char *)base + k);
    realPickup = (Pickup_t)InlineHook(RVA_Pickup, pickup, sizeof pickup, (void *)HookPickup);
    if (!realPickup) NetLog("# ERROR: pickup hook not installed: pickups in a shared scene stay in one game");
}
