/* Mission setup (loadout) window mirrored to the guest, netplay on (docs/MULTIPLAYER_MAP.md "P3 setup mirror"). Host:
 * StartEncounter 0x69e2d0 on a mission encounter (type 0) opens the loadout ("loadout" scene 0xef460, opener lambda
 * 0x6a53e0 -> LoadoutUI 0x1abfe0) and logs "mapsetup <id> <x> <y> <depth>" (the sub's place, like maploot). Guest: runs
 * StartEncounter on its own encounter there, so the same window opens with its own crew list (read-only: the confirm
 * lambda 0x6a52a0, std::function vtable 0xbbc3c0, is skipped on the guest; the mission starts from the host's
 * "mapmission" line and MissionCrewSet deploys the host's picks). Not mirrored: the host's picks while the window is
 * open, the host's cancel (the guest closes it with Back). */
typedef void (*SetupConfirm_t)(void *lambda);
#define RVA_SetupConfirm 0x6a52a0
static SetupConfirm_t realSetupConfirm;
static struct { int queued, id, depth; float xy[2]; } setupOp;

/* HookStartEncounter, host, mission encounter. */
static void SetupNoteEncounter(char *encSim, int id)
{
    float xy[2];
    int depth = 0;
    if (!EncounterPlace(encSim, xy, &depth)) { NetLog("# ERROR: mission setup %d: sub place unreadable, the guest won't see the window", id); return; }
    NetLog("mapsetup %d %.3f %.3f %d", id, xy[0], xy[1], depth);
}

/* Guest, FollowRead. */
static void SetupFromLine(const char *p)
{
    if (sscanf(p, "%d %f %f %d", &setupOp.id, &setupOp.xy[0], &setupOp.xy[1], &setupOp.depth) != 4) { NetLog("# ERROR: mapsetup line not understood: %.120s", p); return; }
    setupOp.queued = 1;
}

/* Guest, map tick (after LootTick). */
static void SetupTick(char *mapSim)
{
    char *encSim = NULL, *enc;
    int id = 0, type = -1;
    if (!setupOp.queued) return;
    setupOp.queued = 0;
    if (!realStartEncounter || !encounterAt || !MapRead(mapSim + ENC_SIM, &encSim, 8) || !encSim) { NetLog("# ERROR: the host's mission setup %d: no encounter simulator here, window not shown", setupOp.id); return; }
    enc = encounterAt(encSim, setupOp.xy, setupOp.depth);
    if (!LootRead(enc, &id, &type) || type != ENC_MISSION)
    {
        NetLog("# ERROR: the host's mission setup %d at %.0f,%.0f depth %d: no mission here (type %d), window not shown", setupOp.id, setupOp.xy[0], setupOp.xy[1], setupOp.depth, type);
        return;
    }
    NetLog("# setup: the host opened mission setup %d: showing it here (here %d), read-only", setupOp.id, id);
    lootApplying = 1;
    realStartEncounter(encSim, enc);
    lootApplying = 0;
}

static void HookSetupConfirm(void *lambda)
{
    if (mode != NET_OFF && me != 1) { NetLog("# setup: guest pressed start: ignored, the host starts the mission"); return; }
    realSetupConfirm(lambda);
}

/* LootInstall. */
static void SetupInstall(void)
{
    static const unsigned char confirm[] = { 0x48, 0x8b, 0xc4, 0x55, 0x57, 0x41, 0x56, 0x48, 0x8d, 0x68, 0xa1, 0x48, 0x81, 0xec, 0xe0, 0x00, 0x00, 0x00 };
    realSetupConfirm = (SetupConfirm_t)InlineHook(RVA_SetupConfirm, confirm, sizeof confirm, (void *)HookSetupConfirm);
    if (!realSetupConfirm) NetLog("# ERROR: mission setup confirm hook not installed: the guest's start button acts by itself");
}
