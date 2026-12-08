/* World map sequences (cutscenes / dialogues on the map): both games log the first not-done one ("# map sequence"); the
 * host also sends "mapseq <name|->". A guest whose map keeps a letterbox sequence the host doesn't have ends it here
 * (12-07/12-08: guest back from a won battle kept black bars + hidden HUD on the map until a reload). Included from netplay.c. */

/* Letterbox bars and HUD hide are recomputed every frame from the scene's sequence vector [scene + 0xd08, + 0xd10)
 * (0x6ed490 bars, 0x612080 HUD: first sequence without Done 0x40000 decides, Letterbox = flag 0x10) — V for the battle
 * scene; G that the map scene ([[sim + 0x3e0] + 0x10], MapDump) has the same layout: the "# map sequence" lines check it. */
#define MAPSEQ_STALE_MS 15000      /* guest letterbox sequence this long with the host having none -> ended here */
#define MAPSEQ_HOST_QUIET_MS 5000  /* the host without a map sequence at least this long */
static char mapSeqHost[48] = "-";
static ULONGLONG mapSeqHostSince;

static void MapSeqFromLine(const char *text)
{
    char name[48];
    if (sscanf(text, "%47s", name) != 1) return;
    if (strcmp(name, mapSeqHost) != 0) { strcpy(mapSeqHost, name); mapSeqHostSince = GetTickCount64(); }
}

static const char *MapSeqName(char *seq)
{
    typedef const char *(*Name_t)(void *seq);
    const char *name = NULL;
    __try { name = (*(Name_t **)seq)[1](seq); } __except (EXCEPTION_EXECUTE_HANDLER) { name = NULL; }
    return name ? name : "?";
}

/* Every map frame (HookMapUpdate), before the game's own update. */
static void MapSeqTick(char *sim)
{
    static char *last, lastName[48];
    static ULONGLONG since;
    static int ended;
    if (!me) return;
    ULONG_PTR sub, scene, vec[2];
    char *first = NULL;
    unsigned flags = 0;
    if (!MapRead(sim + 0x3e0, &sub, 8) || !MapRead((char *)sub + 0x10, &scene, 8) || !MapRead((char *)scene + 0xd08, vec, 16)) return;
    for (ULONG_PTR p = vec[0]; p < vec[1] && p - vec[0] < 64 * 8; p += 8)
    {
        ULONG_PTR seq;
        unsigned f;
        if (!MapRead((void *)p, &seq, 8) || !seq || !MapRead((char *)seq + 0xc, &f, 4)) return;
        if (!(f & 0x40000)) { first = (char *)seq; flags = f; break; }
    }
    ULONGLONG now = GetTickCount64();
    if (first != last)
    {
        last = first; since = now; ended = 0;
        strncpy(lastName, first ? MapSeqName(first) : "-", sizeof lastName - 1);
        for (char *c = lastName; *c; c++) if (*c == ' ') *c = '_';
        NetLog("# map sequence: %s flags %#x (%d in the list)", lastName, flags, (int)((vec[1] - vec[0]) / 8));
        if (me == 1) NetLog("mapseq %s", lastName);
    }
    if (me != 2 || !live || !first || ended || !(flags & 0x10) || now - since < MAPSEQ_STALE_MS) return;
    if (strcmp(mapSeqHost, "-") != 0 || now - mapSeqHostSince < MAPSEQ_HOST_QUIET_MS) return;
    ended = 1;
    __try
    {
        if (strcmp(lastName, "SequenceConversation") == 0) first[0x90] = 1;   /* the skip button's way (ConvWatch) */
        else *(unsigned *)(first + 0xc) |= 0x40000;
        NetLog("# map: letterbox sequence %s held %llu s here, the host has none: ended here", lastName, (now - since) / 1000);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: map sequence %s: ending it faulted", lastName); }
}
