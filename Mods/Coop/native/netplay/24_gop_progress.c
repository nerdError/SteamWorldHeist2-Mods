/* Guest progression ops, stage 4 (docs/MULTIPLAYER_MAP.md P5 stage 4): personal upgrades paid with fragments. Same
 * scheme as 24_gop.c: guest hook swallows the UI commit and sends "gop <seq> persup <persona> <level>", the host checks
 * (guest's persona, fragments, level) and runs it, both games apply the logged "op <n> persup ...".
 * persup = replica of the personal-upgrade UI's commit 0x49f1d0 (V: disasm 0x49f217..0x49f2d1; fragments = int at CrewState + 0x18c):
 * selection getter 0x49fbc0(ui, out): out[1] -> {persona entry ptr, ..., level at +0x10}, persona std::string at
 * entry + 8; cost = table[level] at [0xea19d0] + level * 0x28 + 0xb88 (also the UI's TakeFragments amount);
 * rec = 0x116800(CrewState + 0x7e0, &persona); TakeFragments 0x142680(campaign, cost); [rec + 0x88] = level + 1;
 * 0x55b790 refreshes the persona (G: the UI's own 0x151330/0x151760 calls are UI refreshes and are not repeated).
 * Job change (equipw) and cog toggles (cog) are stage 3's. NOT built: ship upgrade 0x150d90 (G args:
 * simulator + upgrade objects from the ship UI, not reachable from the campaign) - stays local, not shared. */

#define RVA_PersUpUi 0x49f1d0     /* (ui): commit on the selected upgrade */
#define RVA_PersUpSel 0x49fbc0    /* (ui, out): writes 2 pointers (V: disasm 0x49fbc0), out[1] = 0 if none */
#define RVA_TakeFragments 0x142680 /* (campaign, int n): fragments -= n (S: the UI checks cost <= [CrewState + 0x18c] itself) */
#define RVA_PersCostTable 0xea19d0 /* data: pointer to the upgrade table; cost(level) = int at +level*0x28+0xb88 */
#define GOP_PERS_LEVELS 32

typedef ULONG_PTR (*GopPersUp_t)(void *ui);
typedef void (*GopPersSel_t)(void *ui, void *out);
typedef void (*GopTakeFrag_t)(void *campaign, int amount);
static GopPersUp_t realPersUp;
static GopPersSel_t gopPersSel;
static GopTakeFrag_t gopTakeFrag;
static char *gopPersTable;        /* the cost table's base (read once at install; tests set it) */

static int GopFragments(char *campaign)
{
    char *crew = NULL;
    int f = -1;
    if (!campaign || !MapRead(campaign + 0x10, &crew, 8) || !crew || !MapRead(crew + 0x18c, &f, 4)) return -1;
    return f;
}

/* Fragment cost of a personal upgrade level, or -1. */
static int GopPersCost(int level)
{
    int cost = -1;
    if (!gopPersTable || level < 0 || level >= GOP_PERS_LEVELS || !MapRead(gopPersTable + level * 0x28 + 0xb88, &cost, 4)) return -1;
    return cost;
}

/* The persona's personal level ([rec + 0x88], the next upgrade to buy), or -1. */
static int GopPersLevel(char *campaign, const char *persona)
{
    char *crew = NULL;
    int level = -1;
    if (!gopCogRec || !GopCrewEntry(campaign, persona) || !MapRead(campaign + 0x10, &crew, 8) || !crew) return -1;
    struct { const char *text; size_t len; } p = { persona, strlen(persona) };
    __try { level = *(int *)(gopCogRec(crew + 0x7e0, &p) + 0x88); } __except (EXCEPTION_EXECUTE_HANDLER) { level = -1; }
    return level;
}

/* "persup <persona> <level>" on this game's campaign. */
static int GopPersUp(char *campaign, const char *op, int check, char *why)
{
    char persona[64], *crew = NULL;
    int level, cost, have;
    why[0] = 0;
    if (sscanf(op, "persup %63s %d", persona, &level) != 2) { strcpy(why, "bad persup"); return 0; }
    if (!gopCogRec || !gopTakeFrag || !gopRefreshCrew) { strcpy(why, "not mapped"); return 0; }
    if (check && MappedOwner(persona) == 1) { sprintf(why, "persona %.40s is the host's", persona); return 0; }
    cost = GopPersCost(level);
    have = GopFragments(campaign);
    if (cost < 0 || have < 0) { strcpy(why, "no upgrade cost / fragments"); return 0; }
    if (check && have < cost) { sprintf(why, "not enough fragments (%d of %d)", have, cost); return 0; }
    int current = GopPersLevel(campaign, persona);
    if (current != level) { sprintf(why, "upgrade level is %d, not %d", current, level); return 0; }
    MapRead(campaign + 0x10, &crew, 8);
    struct { const char *text; size_t len; } p = { persona, strlen(persona) };
    gopApplying = 1;
    __try
    {
        gopTakeFrag(campaign, cost);
        *(int *)(gopCogRec(crew + 0x7e0, &p) + 0x88) = level + 1;
        gopRefreshCrew(crew, &p);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { strcpy(why, "persup faulted"); }
    gopApplying = 0;
    return !why[0];
}

/* The UI's selected upgrade: persona + level. */
static int GopPersSelection(void *ui, char *who, int *level)
{
    void *out[8] = { NULL };   /* the getter writes out[0..1]; spare room is a guard */
    char *upgrade = NULL, *owner = NULL;
    if (!gopPersSel) return 0;
    __try { gopPersSel(ui, out); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    upgrade = (char *)out[1];
    return upgrade && MapRead(upgrade, &owner, 8) && owner && MapRead(upgrade + 0x10, level, 4) && MissionStr(owner + 8, who) && strlen(who) < 48;
}

/* Guest: op to the host, nothing here (not enough fragments here: the UI's own refusal runs). Host UI: refused on
 * the guest's persona; its own commits are logged for the guest. */
static ULONG_PTR HookPersUp(void *ui)
{
    char who[MISSION_STR], op[GOP_OP];
    int level = 0;
    if (!me || gopApplying || !GopPersSelection(ui, who, &level)) return realPersUp(ui);
    _snprintf(op, sizeof op, "persup %s %d", who, level);
    op[sizeof op - 1] = 0;
    if (me == 2)
    {
        int cost = GopPersCost(level);
        if (!GopGuestInterceptsNow() || (gopCampaign && cost >= 0 && GopFragments(gopCampaign) < cost)) return realPersUp(ui);
        GopSend(op);
        return 0;
    }
    if (MappedOwner(who) == 2) { NetLog("# gop refused: host UI persup on the guest's %.40s", who); return 0; }
    int before = gopCampaign ? GopPersLevel(gopCampaign, who) : -1;
    ULONG_PTR r = realPersUp(ui);
    if (gopCampaign && GopPersLevel(gopCampaign, who) != before) GopLogLocal(op);
    return r;
}

static void GopProgressInstall(void)
{
    static const unsigned char persUp[] = { 0x48, 0x8b, 0xc4, 0x55, 0x57, 0x41, 0x56, 0x48, 0x8d, 0xa8, 0x38, 0xff, 0xff, 0xff };
    DWORD table = ExeRva(RVA_PersCostTable);
    if (ExeRva(RVA_PersUpSel)) gopPersSel = (GopPersSel_t)((char *)base + ExeRva(RVA_PersUpSel));
    if (ExeRva(RVA_TakeFragments)) gopTakeFrag = (GopTakeFrag_t)((char *)base + ExeRva(RVA_TakeFragments));
    if (table) MapRead((char *)base + table, &gopPersTable, 8);
    realPersUp = (GopPersUp_t)InlineHook(RVA_PersUpUi, persUp, sizeof persUp, (void *)HookPersUp);
    if (probeLog) fprintf(probeLog, "# gop progress hooks: persup %s, selection/fragments/table %s\n", realPersUp ? "in" : "NOT in", gopPersSel && gopTakeFrag && gopPersTable ? "mapped" : "NOT mapped");
    if (!realPersUp || !gopPersSel || !gopTakeFrag) NetLog("# ERROR: gop persup hook missing (%d/%d/%d): personal upgrades aren't shared", !!realPersUp, !!gopPersSel, !!gopTakeFrag);
}
