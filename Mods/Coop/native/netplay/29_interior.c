/* Guest follows the host into its bar / shop (docs/MULTIPLAYER_MAP.md P6, first cut): the host's "mapmission" for an
 * interior starts the same interior here (MissionTick, as for a mission), but as a scene of this game alone (soloScene:
 * no replay, each walks its own captain); once the host's "hplace" is "map" again this game leaves it too
 * (InteriorExit = what the Lua ExitMissionToWorldMap does). Roaming scenes (_roaming_NN) are followed the same way. */

/* Mission name of an interior the guest follows: 1 bar/shop/roaming scene, 0 not an interior. */
static int InteriorKind(const char *name)
{
    const char *tail = strrchr(name, '_');
    if (strstr(name, "_roaming_")) return 1;
    return tail && (strcmp(tail, "_bar") == 0 || strcmp(tail, "_shop") == 0);
}

/* interiorWant (01_state.c): guest, the pending map start (mapJoinPending) is an interior.
 * interiorSince (01_state.c): guest, in the host's interior since (0 = not in one). */
static int interiorHostIn;        /* guest: an "hplace" other than "map" seen since */
static int interiorLeft;          /* guest: exit asked for this interior */
static int interiorRejoin;        /* guest: this solo scene is the one the rejoin save loaded (a submarine / bar when the host is on its map) */

/* HookSceneCreate, guest, the scene of a pending map start: 1 = it is the host's interior (taken as a solo scene). */
static int InteriorSceneStart(void)
{
    interiorSince = 0;
    interiorRejoin = 0;
    if (!interiorWant) return 0;
    interiorWant = 0;
    interiorSince = GetTickCount64();
    interiorHostIn = strcmp(hostPlace, "map") != 0;
    interiorLeft = 0;
    NetLog("# in the host's %s here too (own captain, no replay; leaves when the host is back on the map)", mapMission.name);
    return 1;
}

/* Lua ExitMissionToWorldMap (0x316e90) = SignalEmitBool(O + 0xd88, 1), O = the scene ([[ctx]+0x68]) = sim + 0x10 of the
 * world update (same object as SceneCreate's; its entity store world + 0x1c48 = the Lua side's). Game thread, as Lua. */
typedef void (*SignalEmitBool_t)(void *signal, unsigned char arg);
#define RVA_SignalEmitBool 0x151760
#define SCENE_EXIT_TO_MAP 0xd88
static void InteriorExit(void *sim)
{
    char *scene = NULL;
    DWORD rva = ExeRva(RVA_SignalEmitBool);
    if (!rva || !MapRead((char *)sim + 0x10, &scene, 8) || !scene) { NetLog("# ERROR: interior exit: no scene / no address, walk out by hand"); return; }
    __try { ((SignalEmitBool_t)((char *)base + rva))(scene + SCENE_EXIT_TO_MAP, 1); }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: interior exit faulted, walk out by hand"); }
}

/* SoloTick, guest. A host still "map" 20 s in: it left before this scene ran (its "base" would have come by now). Still
 * here 3 s after the exit (HookSceneCreate of the next scene clears interiorSince): the signal did nothing (a rejoin scene
 * signalled 3 s after its start stayed - test 2026-12-08), so it is sent again (INTERIOR_EXIT_TRIES - 1 sends in all). */
#define INTERIOR_STALE_MS 20000
#define INTERIOR_RETRY_MS 3000
#define INTERIOR_EXIT_TRIES 5
static ULONGLONG interiorLeftAt;
#define REJOIN_EXIT_MIN_MS 3000

/* HookSceneCreate, guest, a solo scene: one loaded from the rejoin save is left for the map once the host is on it (the
 * save of a host in the submarine / bar put the guest there: "rejoins into the submarine only"). Place() tells map from base. */
static void InteriorRejoinStart(int fromSave)
{
    interiorSince = fromSave && me == 2 ? GetTickCount64() : 0;
    interiorRejoin = interiorSince != 0;
    interiorHostIn = 1;
    interiorLeft = 0;
    if (interiorRejoin) NetLog("# rejoin scene: leaves for the map once the host is on it (host place %s)", hostPlace);
}

static void InteriorTick(void *sim)
{
    if (!interiorSince) return;
    ULONGLONG now = GetTickCount64();
    if (interiorRejoin && !interiorLeft && (now - interiorSince < REJOIN_EXIT_MIN_MS || strcmp(Place(), "map") == 0)) return;
    if (interiorLeft)
    {
        if (interiorLeft > INTERIOR_EXIT_TRIES || now - interiorLeftAt < INTERIOR_RETRY_MS) return;
        interiorLeftAt = now;
        if (interiorLeft++ == INTERIOR_EXIT_TRIES) { NetLog("# ERROR: interior exit: still in the scene after %d tries, walk out by hand", INTERIOR_EXIT_TRIES); return; }
        NetLog("# interior exit: still in the scene, sent again (try %d)", interiorLeft);
        InteriorExit(sim);
        return;
    }
    int hostOnMap = strcmp(hostPlace, "map") == 0;
    static ULONGLONG toldAt;
    if (now - toldAt >= 15000) { toldAt = now; NetLog("# interior: waiting for the host on the map (host place '%s', hostIn=%d, rejoin=%d, in the scene %d s)", hostPlace, interiorHostIn, interiorRejoin, (int)((now - interiorSince) / 1000)); }
    if (!hostOnMap && hostPlace[0] && strcmp(hostPlace, "loading") != 0) interiorHostIn = 1;
    if (!hostOnMap || (!interiorHostIn && now - interiorSince < INTERIOR_STALE_MS)) return;
    interiorLeft = 1;
    interiorLeftAt = now;
    NetLog("# the host is back on the map: leaving %s here too", interiorRejoin ? "the rejoin scene" : mapMission.name);
    InteriorExit(sim);
}
