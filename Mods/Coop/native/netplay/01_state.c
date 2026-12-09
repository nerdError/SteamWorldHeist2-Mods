/* Netplay state: globals, crew split and owners, AP/recast bookkeeping, net status file, portrait owner frames. Part of netplay.c (included in order). */
static char *base;
static char *atRngPtr, *atActorStorage, *atFactionDoneTypeId, *atIsActionsOngoing;  /* resolved in NetInstall */
static RequestAction_t realRequestAction;
static SimUpdate_t realSimUpdate;
static FactionDone_t realFactionDone;
static int mode = NET_OFF;
static wchar_t outPath[MAX_PATH], replayPath[MAX_PATH], modePath[MAX_PATH];
static unsigned seq, frame, previews;
static void *mainSim;
static int replaying;   /* our own call into the game is in progress */
/* Autoplay (swh2_net.txt = autoplay): replay mode that only plays the player's commands of swh2_net_replay.log and
 * otherwise behaves like a recording (no RNG / counter sync, own AI, no state correction), written as a record to
 * swh2_net_record.log with o=player — a fresh record from an old one with no one at the keyboard. */
static int autoplay;
static int guest;        /* replay, not autoplay: AI off, everything from the record */
/* live (guest over the network, nettcp.c: the replay file grows while the battle runs) is declared further down. */
static int earlyEnds;    /* live: turn ends the game gave before the host's line for them arrived */
static char forcedOverFa[32];   /* guest: faction of a turn end forced for a turn-over that didn't come; the game's own end for it, if it still comes, is refused */
static void ReadMore(void);
static int replayAs = -1;   /* origin of the recorded entry being issued (logged instead of "replay"; -1 = player) */
static const char *OriginLabel(int o)
{
    if (o != ORIGIN_REPLAY) return NetOriginName(o);
    return autoplay ? "player" : replayAs >= 0 ? NetOriginName(replayAs) : "replay";
}
static int depth;       /* RequestAction nesting */
static int inFactionDone;

/* Guest commands (network step 2): the live guest's own player commands and turn ends are not executed locally but
 * sent to the host (NetTcpSend), which plays them (HostPump) and logs them with " by=guest"; they come back to the
 * guest in the host's log and are replayed like the host's own. Lines guest -> host:
 *   gcmd ao=<actor ordinal> i=<action index> t=<type>:<hex> to=<target ordinal> fl=<flag> f=<guest frame>
 *   gend n=<turn ends of the host's log the guest had read>   (the host ends the turn only if it is still that one)
 * Commands sent in the same guest frame (move, then open the door at its end) are played together by the host. */
static int hosting;           /* streams its log to a guest: takes the guest's commands */
static int endsLogged;        /* turn ends logged here (host: the number a gend must match) */
static int endsArrived;       /* guest: turn ends in the host's log read so far */
static int pending;           /* guest: commands sent, not back in the host's log yet */
static unsigned pendingFrame, pendingAt;
static int endAskedFor = -1;  /* guest: endsArrived when a turn end was asked for (one per turn) */
static const char *bySuffix = "";   /* host: " by=guest" on the lines of the guest's commands */
static int guestWait;   /* autoplay host: frames waited for the guest's command at the head */
/* Waiting for both before the battle: the host's battle is held (no selection, no player commands or turn ends, the
 * autoplay script waits) until the guest's game says "ready" from its own mission world — so the host can't play
 * ahead while the guest still loads or watches the intro. The guest says it on every connect (reconnects too). */
static int guestIn;
/* Combat mission or not (2026-11-28, laptop test 9): the bar, the submarine and the shops are tactics scenes too
 * (missions with StartingMode Roaming), so the host's visit to the bar was a "new battle": the guest was sent to the
 * main menu and into the bar after it, came there late, and missed the host's real mission that followed. Only a combat
 * mission's script carries the Co-op mission hook: its C.Enter writes swh2_net_combat.txt (deleted with every new
 * scene). combatScene: -1 not known yet, 0 not a combat mission (known after COMBAT_WAIT frames), 1 combat. battleTick =
 * the world update's heartbeat in a combat mission only: saves "in a battle", "out of the battle" of a guest.
 * sceneTick = the same heartbeat in any scene (Place(): submarine / bar / shop = "base", not "loading"). */
static int combatScene = -1;
static ULONGLONG battleTick, sceneTick;
static ULONGLONG mapTick;   /* world map frame heartbeat (HookMapUpdate, 16_map_probe.c) */
static ULONGLONG mapRunTick;   /* last map frame with a non-zero dt (paused / a menu over the map: 0, guessed) */
static char *mapWorldUi;   /* WorldMapUI on the map ([[game+0xf0]+0x420], MapUiWatch), NULL elsewhere */
static int mapUiOpen;   /* a menu over the world map (crew / loadout / cogs / pause): the game reads no sailing input (12_menu_session.c) */
static wchar_t combatPath[MAX_PATH];
#define COMBAT_WAIT 180
/* Guest: a scene of this game alone (the world map, its own bar / submarine / shop, a mission it started itself): the
 * netplay hooks stand aside there. Before, the host's battle went on in them — the world held at the host's step (up
 * to 20 s: "in the submarine everything freezes, the second time it works"), the guest's own moves went to the host
 * (2026-11-29, laptop test 11). */
static int soloScene;
#define HELD() (hosting && !guestIn && !guestAway && combatScene != 0)
static int joinedMid;      /* guest: its save is from inside the host's mission (session "from"): no scene line comes */
static int readySentFor;   /* guest: the connect (NetTcpReconnects() + 1) "ready" was sent on */
static int ordSeeded;      /* guest, joinedMid: the host's ordinals are in (once per joined battle) */
/* The next battle without a restart (see NetIdle): the guest's slot file, the host's save waiting for the main menu,
 * and the one written there, whose battle the replay rebases to when it loads. */
static wchar_t guestSlotPath[MAX_PATH];
static void WriteCoopSlot(void);
static int steamMode;   /* see ReadSession */
static char *nextSave;
static int nextSaveLen, nextEnds, rejoinEnds, rejoinPending;
static int nextBattle, rejoinBattle;   /* guest: the host's save in the slot is from its battle (0 = from its map / bar / submarine) */
static int scenesMade;   /* guest: scenes (battles, the world map) this game made so far */
static int leftMid;   /* the guest quit to the menu inside the host's battle: it may join that battle again */
static long long nextFrom, rejoinFrom;
/* Guest, mission started from the map with the host (21_map_mission.c): the next scenes take the host's scene lines
 * after its "mapmission" line (host log byte mapJoinFrom) instead of being this game's own. */
static int mapJoinPending, mapJoin;
static long long mapJoinFrom;
static int mapJoinEnds;   /* the host's turn-end count at that line: the guest's turn numbers must match it */
static void MapJoinRebased(void);
static void ResetForJoin(int ends);
static int askedFor;    /* autoplay host: scriptPos + 1 the guest was asked to play */
/* Guest: its game went out of step with the host's again soon after a rejoin (Rejoin): it stops sending commands and
 * "ready", the host plays its crewmates (2026-11-29, laptop test 10: a guest kicked to the main menu over and over, the
 * host waited for a player who wasn't there). Its player leaves to the main menu and Continue to join afresh. */
static int gaveUp;
/* Host: when the guest's "ready" last came (it says it every ~5 s from its battle): a guest in its main menu or with
 * an error stops saying it, its crewmates become the host's (WatchOther). */
static ULONGLONG lastReadyAt;
/* Guest: the host gives out saves (the loader got one, or a fetch here did); 0 = a rejoin has nothing to come back from
 * (2026-11-29, stand: a host without a "save" line — the guest waited in the main menu for ever). */
static int hostSaveSeen;
static int loaderSave;   /* see SetFrom */
static int NetLogHasFrom(const char *text, long long from);
/* ---- play diagnostics (2026-11-29, the user: "log every oddity, extra delay, rough edge") ----
 * Lines starting "# timing:" (one event that took long) and "# stats" (a summary every 60 s of battle): frame
 * hitches, the guest's command round trip, its world lag behind the host, dialogue holds, rejoin and catch-up times,
 * turn start until a crewmate of this player is selected. Read them to find what feels slow, not only what breaks. */
static struct { unsigned frames; ULONGLONG gapMax; long long lagSum, lagMax; int lagN; ULONGLONG rttSum, rttMax; int rttN, hitches; } stats;
static ULONGLONG pendingSentAt;   /* guest: when the oldest command still waiting for the host's echo went out */
static ULONGLONG joinStartedAt;   /* guest: a (re)join began (to the menu); cleared when it caught up */
static long long sceneLogAt;   /* this game's log size when the current scene was made */
static int scriptLen, scriptPos;   /* the replay script (below) */
static int live;
static char hostName[64], guestName[64];
#ifndef SWH2COOP_SRC
#define SWH2COOP_SRC "unknown"
#endif
#define GUEST_WAIT 3600   /* the guest always answers (a command or gskip): this is only for a lost connection */
#define PENDING_TIMEOUT 600   /* frames: a sent command that never came back is given up */

/* Owners (network step 2, two players): the crew in the order it came onto the field (the mission Lua writes the
 * entity ids to swh2_net_crew.txt, coop.lua C.netCrew; read twice a second) is dealt alternately: 1st host, 2nd guest,
 * 3rd host... Both games deal the same battle, so they agree without talking. Actors not in the list (allies of the
 * mission) belong to no one. A player can select only their own (CanSelect hook, also skips the others when cycling
 * with Tab); the guest sends only commands for its own and the host refuses the guest's commands for its own. */
static wchar_t crewPath[MAX_PATH];
static int crewIds[64];
static char crewPersona[64][48];   /* persona of each (the portrait slots know only that) */
static void RepaintSlots(void);
static int me;   /* 1 host, 2 guest, 0 = no network game */
static char guestState[64];   /* host: the guest's last "gstate" word (battle, menu, rejoin, map...; "" = none yet) */
static int enemyResync;       /* host: list every map actor once ("mapsync"), the guest just came onto its map */
static char hostPlace[16];    /* guest: the host's last "hplace" word (Place(); "" = none yet) */
/* A mission with one crewmate (2026-11-29, laptop test 11: "the host always plays those"): the host's player picks who
 * plays it (the mission Lua asks, coop.lua C.netSolo -> swh2_net_swap.txt); "swap 1" in the host's log turns the deal
 * round in both games (1st crewmate = guest, 2nd = host...). One battle long; sent again to a guest that (re)joins. */
static int ownerSwap;
/* Persona -> owner (1 host, 2 guest), per campaign (23_owners.c); the host's word, sent to the guest as the log line
 * "owners". Crewmates whose persona is not in it alternate among themselves (host first, ownerSwap turns it round). */
static struct { char persona[48]; int owner; } ownerMap[32];
static int ownerMapLen;
static char ownerStaged[256];   /* test control lines "own <persona> <host|guest>" as "persona=1 ...", applied by OwnersStart */
static int MappedOwner(const char *persona)
{
    for (int k = 0; persona[0] && k < ownerMapLen; k++)
        if (strcmp(ownerMap[k].persona, persona) == 0) return ownerMap[k].owner;
    return 0;
}
static void OwnerStage(const char *args)   /* "<persona> <host|guest>" */
{
    char persona[48], who[16];
    if (sscanf(args, "%47s %15s", persona, who) != 2 || (strcmp(who, "host") && strcmp(who, "guest"))) return;
    if (strlen(ownerStaged) < sizeof ownerStaged - 64) sprintf(ownerStaged + strlen(ownerStaged), "%.47s=%d ", persona, strcmp(who, "host") ? 2 : 1);
}
#define OWNERS_TEXT 700
static char *OwnersText(char *out);   /* "persona=1 persona=2", "-" when empty */
static void OwnersStart(void);
static void OwnersLog(void);
static int OwnersParse(const char *text);
static void GopStage(const char *op);   /* 24_gop.c */
static int InteriorKind(const char *name);   /* 29_interior.c */
static void GhostPaths(const wchar_t *dir);   /* 32_ghost.c */
static void GhostFromLine(const char *text);
static void GhostTick(void);
static void IconvFromLine(const char *text);   /* 33_interior_conv.c */
static void IconvHostMission(const char *name);
static void IconvTick(void *world);
static void IconvHostPressed(char *seq);
static int IconvGuestBlocks(char *seq);
static void IconvInstall(void);
static void IpickInstall(void);               /* 34_interior_loot.c */
static void IpickTick(char *world);
static void IpickFromLine(const char *text);
static int InteriorSceneStart(void);
static void InteriorTick(void *sim);
static void InteriorRejoinStart(int fromSave);
static int interiorWant;
static ULONGLONG interiorSince;
static int gopLastApplied;   /* guest: highest "op <n>" line seen; reset when the replay file is rebased */
static int gopHeldLen;       /* guest: ops held off the map (24_gop.c); dropped on a rebase (the host's save has them) */
static char *gopCampaign;   /* campaign object from the last map frame (24_gop.c); NULL from a combat scene / the main menu on */
static void GopGuestPump(char *campaign);
static void GopSceneTick(void);
static void FollowForget(void);   /* 18_map_follow.c */
static void GopFromLine(const char *p);
static int uiRefreshTest;                      /* 36_ui_watch.c: probe line "uirefresh" */
static void UiAfterOp(int n, const char *op);
static void UiTick(void);
static void UiWatchInstall(void);
static void UiForget(void);
static void GopFailFromLine(const char *p);
static void CrewSigTick(void *sim);            /* 27_battle_entry.c */
static void CrewSigFromLine(const char *p);
static int SlotOwner(int i)
{
    int o = MappedOwner(crewPersona[i]);
    if (o) return o;
    int rank = 0;
    for (int j = 0; j < i; j++) rank += !MappedOwner(crewPersona[j]);
    return ((rank % 2 == 0) != (ownerSwap != 0)) ? 1 : 2;
}
static wchar_t swapPath[MAX_PATH];   /* swh2_net_swap.txt "<mission script> <0|1>" (the guest's dll writes "* <0|1>") */
static char combatScript[128];       /* this battle's mission script (the combat file's 1st line) */
static int crewLen;
static void SwapSet(int v, const char *why)
{
    if (v == ownerSwap) return;
    ownerSwap = v;
    crewLen = -1;   /* the owners are logged and the portraits painted again (ReadCrew) */
    NetLog("# one-crewmate mission: %s (%s)", v ? "the guest plays it" : "the host plays it", why);
    if (me == 2 && swapPath[0]) { FILE *f = _wfopen(swapPath, L"w"); if (f) { fprintf(f, "* %d\n", v); fclose(f); } }
}
static int crewCommands;   /* host: crew commands in this scene (F7 only before the first) */
static int soloTold = -1;  /* host: the scene the "one crewmate: F7" note was shown in */
/* Host: the swap kept in the file for this mission (a resumed one keeps its player's pick). */
static void SwapRead(void)
{
    if (me != 1 || !swapPath[0] || !combatScript[0]) return;
    FILE *f = _wfopen(swapPath, L"r");
    if (!f) return;
    char script[128] = "";
    int v = 0;
    int ok = fscanf(f, "%127s %d", script, &v) == 2;
    fclose(f);
    if (!ok || strcmp(script, combatScript) != 0 || (v != 0 && v != 1) || v == ownerSwap) return;
    SwapSet(v, "the host's choice for this mission");
    if (hosting) NetLog("swap %d", v);
}

/* F7, host, a mission with one crewmate, before it acted: that crewmate goes to the guest (F7 again: back). */
static void Notify(const char *name, int actor);
void NetSoloKey(void)
{
    if (me != 1 || combatScene != 1 || crewLen != 1 || !combatScript[0]) return;
    if (crewCommands > 0) { NetLog("# one-crewmate mission: F7 after the crewmate acted: not handed over"); return; }
    int v = !ownerSwap;
    SwapSet(v, "F7");
    if (hosting) NetLog("swap %d", v);
    FILE *f = _wfopen(swapPath, L"w");
    if (f) { fprintf(f, "%s %d\n", combatScript, v); fclose(f); }
    Notify(v ? "solo_guest" : "solo_host", 0);
}

static void ReadCrew(void)
{
    FILE *f = _wfopen(crewPath, L"r");
    if (!f) return;
    /* "id=persona ..." (older: "id ...") */
    int n = 0, id;
    char persona[48];
    while (n < 64 && fscanf(f, "%d", &id) == 1)
    {
        persona[0] = 0;
        if (fgetc(f) == '=' && fscanf(f, "%47s", persona) != 1) persona[0] = 0;
        strcpy(crewPersona[n], persona);
        crewIds[n++] = id;
    }
    fclose(f);
    if (n != crewLen)
    {
        crewLen = n;
        if (me == 1 && n == 1 && combatScene == 1 && soloTold != scenesMade && guestName[0])
        {
            soloTold = scenesMade;
            NetLog("# one-crewmate mission: the host plays it, F7 hands it to the guest (before it acts)");
            Notify("solo_pick", 0);
        }
        RepaintSlots();
        char list[400] = "";
        for (int i = 0; i < n && strlen(list) < sizeof list - 16; i++)
            sprintf(list + strlen(list), " %d=%s(%s)", crewIds[i], SlotOwner(i) == 1 ? "host" : "guest", crewPersona[i]);
        NetLog("# owners:%s", list);
    }
}

/* Network status for the mission Lua's HUD (coop.lua C.netStatus), twice a second:
 *   <host|guest> <waiting|connected|closed|failed> <host's crewmates with action points> <guest's ...>
 *   <event seq> <event name> <event actor id> <the other player's crewmate the camera follows when ours are done, -1>
 *   <this player's first crewmate with action points, -1> (the camera goes there when the crew's turn starts)
 * The event is the last notification (Notify); the Lua shows it when its number changes (not the one already there
 * when the battle starts): the game's popup window (tutorials_popup.xml coop_net_<name>) for a player who left, came
 * back or lost the connection, a text over the crewmate for a refused command (coop_net_<name>). */
static wchar_t statusPath[MAX_PATH];
static void *FindActor(void *sim, int id);
static int IdOfOrdinal(int ordinal, int fallback);
static int OwnerOf(int id);
static int eventSeq, eventActor;
static int otherActive = -1;   /* the other player's crewmate that acted last (the camera follows it: coop.lua C.netFocus) */
static char eventName[32] = "-";

static void Notify(const char *name, int actor)
{
    eventSeq++;
    strncpy(eventName, name, sizeof eventName - 1);
    eventActor = actor;
    NetLog("# notify %d: %s %d", eventSeq, name, actor);
}

/* ---- action points of the other player's crewmates (2026-11-28, laptop test 8) ----
 * The player turn UI (PlayerTurnSimulator) takes a crewmate's action points ([actor + 0x90]) when its player gives a
 * command; a command played from the network goes to RequestAction directly and costs nothing. So in each game the
 * OTHER player's crewmates kept all their points: no turn end in a mission part without enemies (no end turn button),
 * both players stood with nothing to do. Now the owner's game sends its crewmates' points whenever they change
 * (host: "ap ao= v=" in its log, played by the guest after the entries that came before it; guest: "gap ao= v=" to
 * the host, set at once) and the other game sets them.
 * 2026-11-28 (laptop test 9): with the recasts too ("rc=<index>:<uses>,..." — the Reaper's second shot after a kill)
 * and the turn they belong to ("n=<turn ends of the host's log played>"): a guest's "0 left" of the last turn came to
 * the host after its new turn had given everyone their points, the guest's crewmate stood there with none for a
 * while ("one of us had energy, the other none, then it came back"). The host takes a guest's line only for its
 * current turn. */
static void RecastSet(void *actor, const char *list);
static void ApSet(int ao, int v, const char *rc)
{
    int id = IdOfOrdinal(ao, -1);
    void *a = id >= 0 && mainSim ? FindActor(mainSim, id) : NULL;
    if (!a || OwnerOf(id) == me) return;
    __try { *(int *)((char *)a + 0x90) = v; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    RecastSet(a, rc ? rc : "");
}

/* "rc=" of an ap line into out ("" when the line has none: no recasts). */
static void RcOf(const char *line, char *out, int max)
{
    const char *p = strstr(line, " rc=");
    out[0] = 0;
    if (p) sscanf(p + 4, "%63[0-9:,]", out);
    (void)max;
}

static int saveForGuest;   /* host: the guest left mid-battle: a save of this battle now (the one it comes back from) */
/* Host: the guest left the battle (quit to the menu, or the connection is gone): its crewmates are the host's until it
 * is back ("ready" from its battle again), and a new battle doesn't wait for it. */
static int guestAway;
/* Tests (control line "aicrew", Coop setting testAi): the game's AI plays the crew as the ally faction townsfolk
 * (mission_hook.lua aiCrew). In a network game each game's AI plays only its own crewmates (AiOwnFilter): the host's
 * are logged as AI commands, the guest's AI commands go to the host like a player's; the guest ends its part with gend. */
static int aiCrew;
static int AiHostHold(void);
static char hostEndedFa[32];   /* guest: the faction whose turn end of the host was applied here (until the next begins) */
static int aiEndedAt = -1;   /* endsLogged after the allies' turn end that went through */
static int userLeft;   /* guest: its player quit the battle (HookQuit): no Continue pressed by itself */
static ULONGLONG inputBlockUntil;   /* guest: the player's keys / mouse / pad go nowhere until then (Continue by itself) */
int NetBlockInput(void) { return inputBlockUntil && GetTickCount64() < inputBlockUntil; }
static int loaderSlot;   /* guest: the loader put the host's save into slot guestSlotPath (session "slot"): Continue at start */
static ULONGLONG hostLeftAt;   /* live guest: when the host's "hostleft" line came (0 = not) */

/* Recasts (2026-11-28, laptop test 9: the guest's Reaper killed with a shot, its second shot — kill_shot's
 * GrantActionRecast — was never there: the host's TurnWatch saw 0 action points and ended the turn). A recast is a use
 * of one action granted after the points are gone: [action entry + 0x28] (GrantActionRecast 0x390f00 adds to it, the
 * wait / skip_recast 0x390a90 zeroes it). The game's own "is this actor done" (0x390dd0) asks 0x2bd030(actor): the
 * index of the first action that may be recast, -1 none. */
#define RVA_RecastIndex 0x2bd030
typedef int (*RecastIndex_t)(void *actor);

static int HasRecast(void *actor)
{
    DWORD f = ExeRva(RVA_RecastIndex);
    if (!f) return 0;
    __try { return ((RecastIndex_t)(base + f))(actor) >= 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static int HasPoints(void *actor)
{
    int ap = 0;
    __try { ap = *(int *)((char *)actor + 0x90); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return ap > 0 || HasRecast(actor);
}

/* The recasts of an actor's actions as "<index>:<uses>,..." (only those above 0; "" = none). */
static void RecastList(void *actor, char *out, int max)
{
    out[0] = 0;
    __try
    {
        unsigned char *first = *(unsigned char **)((char *)actor + 0x50), *last = *(unsigned char **)((char *)actor + 0x58);
        int n = (int)((last - first) / 0x38), len = 0;
        for (int i = 0; i < n && i < 64 && len < max - 16; i++)
        {
            int uses = *(int *)(first + i * 0x38 + 0x28);
            if (uses > 0) len += sprintf(out + len, "%s%d:%d", len ? "," : "", i, uses);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; }
}

/* Sets the recasts from RecastList's text: the listed ones, the others above 0 to 0. */
static void RecastSet(void *actor, const char *list)
{
    __try
    {
        unsigned char *first = *(unsigned char **)((char *)actor + 0x50), *last = *(unsigned char **)((char *)actor + 0x58);
        int n = (int)((last - first) / 0x38);
        int want[64];
        for (int i = 0; i < 64; i++) want[i] = 0;
        for (const char *p = list; p && *p;)
        {
            int i, uses, used = 0;
            if (sscanf(p, "%d:%d%n", &i, &uses, &used) < 2) break;
            if (i >= 0 && i < 64) want[i] = uses;
            p += used;
            if (*p != ',') break;
            p++;
        }
        for (int i = 0; i < n && i < 64; i++)
        {
            int *uses = (int *)(first + i * 0x38 + 0x28);
            if (*uses > 0 || want[i] > 0) *uses = want[i];
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
}

static void WriteStatus(void *sim)
{
    static const char *states[] = { "waiting", "waiting", "connected", "closed", "failed" };
    int left[3] = { 0, 0, 0 }, st = NetTcpState(), follow = -1, own = -1;
    for (int i = 0; i < crewLen; i++)
    {
        void *a = FindActor(sim, crewIds[i]);
        if (a && HasPoints(a))
        {
            left[SlotOwner(i)]++;
            if (SlotOwner(i) != me && (follow < 0 || crewIds[i] == otherActive)) follow = crewIds[i];
            if (SlotOwner(i) == me && own < 0) own = crewIds[i];
        }
    }
    static int reconnectsSeen;
    if (me == 2 && NetTcpReconnects() != reconnectsSeen)
    {
        reconnectsSeen = NetTcpReconnects();
        NetLog("# net: connected to the host again (%d), going on where the connection broke", reconnectsSeen);
    }
    FILE *f = _wfopen(statusPath, L"w");
    if (!f) return;
    /* host, guest connected but not in the battle yet: "joining" (the host's battle is held); connected but out of the
     * battle (loading it again, its main menu): "loading", its crewmates are the host's. Guest: "catchup" while it plays
     * the host's commands that came while it loaded, "desync" when it gave up following (gaveUp). */
    const char *word = st >= 0 && st <= 4 ? states[st] : "waiting";
    if (me == 1 && st == NET_TCP_CONNECTED) word = !guestIn ? "joining" : guestAway ? "loading" : word;
    /* What the guest's game says it is doing (gstate): its main menu — not "loading" for minutes; a connection gone
     * after a guest was on: "lost" (it comes back by itself), not "waiting for a player". */
    if (me == 1 && st == NET_TCP_CONNECTED && (!guestIn || guestAway) && !strcmp(guestState, "menu")) word = "menu";
    if (me == 1 && st != NET_TCP_CONNECTED && st != NET_TCP_FAILED && guestState[0]) word = "lost";
    if (me == 2 && st == NET_TCP_CONNECTED) word = gaveUp ? "desync" : scriptLen - scriptPos > 6 ? "catchup" : word;
    fprintf(f, "%s %s %d %d %d %s %d %d %d\n", me == 1 ? "host" : "guest", word, left[1], left[2], eventSeq, eventName, eventActor, follow, own);
    fclose(f);
}

/* 1 host, 2 guest, 0 no one. */
static int OwnerOf(int id)
{
    for (int i = 0; i < crewLen; i++)
        if (crewIds[i] == id) return SlotOwner(i);
    return 0;
}

static int Mine(int id)
{
    int o = OwnerOf(id);
    if (me == 2 && gaveUp && o) return 0;   /* out of step: the host plays the whole crew */
    return !me || !o || o == me || (me == 1 && guestAway);
}

/* Camera to an actor of the other game: the mission Lua pans to it (coop.lua C.netFocus). "<seq> <actor id>". */
static wchar_t focusPath[MAX_PATH];
static void FocusOn(int id)
{
    static int focusSeq;
    FILE *f = _wfopen(focusPath, L"w");
    if (!f) return;
    fprintf(f, "%d %d\n", ++focusSeq, id);
    fclose(f);
}


/* ---- party slots: owner colour + name on the crew portraits (tactics HUD) ----
 * Slot update 0x5fa900(slot, int, const std::string *persona) fills a portrait slot of the pool for a crewmate: persona
 * -> entity -> CombatHudPortrait, Image::SetTexture 0x745de0(slot[+0x80], &path). slot[+0x78] = the slot's button
 * (ui.me template tactics_partyslot_template). The Coop mod adds hidden children to that template per player
 * (coop_owner_frame_N: tinted slot background, coop_owner_label_N: the name); after the game's update the owner's are
 * shown. Children by name: 0x7536b0(widget, string_view *) (the slot constructor uses it); widget flags +0x2c0, bit 4 =
 * hidden (the game sets it the same way on its images). Slots are reused for other crewmates: every update sets all. */
typedef ULONG_PTR (*SlotUpdate_t)(void *slot, ULONG_PTR flag, const void *persona);
typedef void *(*FindChild_t)(void *widget, const void *name);
static SlotUpdate_t realSlotUpdate;
static char *atFindChild;
#define RVA_SlotUpdate 0x5fa900
#define RVA_FindChild 0x7536b0
#define MAX_SLOTS 8
static struct { void *slot; char persona[48]; } slots[MAX_SLOTS];

static int OwnerOfPersona(const char *persona)
{
    for (int i = 0; i < crewLen; i++)
        if (persona[0] && strcmp(crewPersona[i], persona) == 0) return SlotOwner(i);
    return 0;
}

static void ShowChild(void *button, const char *name, int show)
{
    struct { const char *p; size_t n; } sv = { name, strlen(name) };
    __try
    {
        char *w = (char *)((FindChild_t)atFindChild)(button, &sv);
        if (!w) return;
        unsigned *flags = (unsigned *)(w + 0x2c0);
        *flags = show ? *flags & ~4u : *flags | 4u;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

/* The owner label's text: the template's "#coop_owner_N" is read when the portrait is built — at the battle start,
 * often before the guest's hello: the label said "Guest" all battle long (2026-11-29, a friend's game). Set from the
 * nick each paint (Label::SetText, as the main menu's slot mark). */
#define RVA_LabelSetText 0x747ff0
#define RVA_DynCast 0xa08489
#define RVA_RttiWidget 0xe6cd90
#define RVA_RttiLabel 0xe6cdb8
static char myName[64], hostName[64], guestName[64];
static void SetChildLabel(void *button, const char *name, const char *text)
{
    typedef void *(*Cast_t)(void *p, long delta, void *src, void *dst, int ref);
    typedef void (*Set_t)(void *label, void *text);
    DWORD cast = ExeRva(RVA_DynCast), set = ExeRva(RVA_LabelSetText), rw = ExeRva(RVA_RttiWidget), rl = ExeRva(RVA_RttiLabel);
    if (!cast || !set || !rw || !rl || !text[0]) return;
    __declspec(align(16)) struct { const char *p; size_t n; } sv = { name, strlen(name) };
    __try
    {
        void *w = ((FindChild_t)atFindChild)(button, &sv);
        char *label = w ? (char *)((Cast_t)(base + cast))(w, 0, base + rw, base + rl, 0) : NULL;
        if (!label) return;
        sv.p = text;
        sv.n = strlen(text);
        ((Set_t)(base + set))(label, &sv);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void PaintSlot(void *slot, const char *persona)
{
    void *button = NULL;
    __try { button = *(void **)((char *)slot + 0x78); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    if (!button) return;
    int owner = me ? OwnerOfPersona(persona) : 0;
    char name[40];
    for (int i = 1; i <= 2; i++)
    {
        sprintf(name, "coop_owner_frame_%d", i);
        ShowChild(button, name, owner == i);
        sprintf(name, "coop_owner_label_%d", i);
        ShowChild(button, name, owner == i);
        if (owner == i) SetChildLabel(button, name, i == 1 ? hostName : guestName);
    }
}

static ULONG_PTR HookSlotUpdate(void *slot, ULONG_PTR flag, const void *persona)
{
    ULONG_PTR r = realSlotUpdate(slot, flag, persona);
    char p[48] = "";
    __try
    {
        size_t len = *(size_t *)((char *)persona + 0x10), cap = *(size_t *)((char *)persona + 0x18);
        const char *text = cap >= 16 ? *(const char *const *)persona : (const char *)persona;
        if (len < sizeof p) { memcpy(p, text, len); p[len] = 0; }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { p[0] = 0; }
    int k = 0;
    while (k < MAX_SLOTS && slots[k].slot && slots[k].slot != slot) k++;
    if (k < MAX_SLOTS) { slots[k].slot = slot; strcpy(slots[k].persona, p); }
    PaintSlot(slot, p);
    return r;
}

/* The owners arrive half a second into the mission (after the first slot updates): paint again when they change. */
static void RepaintSlots(void)
{
    for (int k = 0; k < MAX_SLOTS && slots[k].slot; k++) PaintSlot(slots[k].slot, slots[k].persona);
}

/* PlayerTurnSimulator: "can this actor be selected" (0x45ac50(pts, id) -> bool: player faction, action points left...),
 * asked by SelectActor 0x45a210, the Tab cycling, the start-of-turn pick and the portraits. */
typedef unsigned char (*CanSelect_t)(void *pts, int id);
static CanSelect_t realCanSelect;
#define RVA_CanSelect 0x45ac50
