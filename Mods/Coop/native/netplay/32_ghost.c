/* The other player's captain in a shared bar / shop (docs/MULTIPLAYER_MAP.md P6). The interior Lua (coop.lua C.ghost)
 * writes its own captain to swh2_ghost_out.txt "<scene> <x> <y>"; this sends it to the other game (host: "ghost <text>"
 * in its log, read by the guest's FollowRead; guest: "gghost <text>" to the host, kept by nettcp.c) while both games
 * are in a bar / shop / submarine (Place() "base"), and writes the other one's last text as swh2_ghost_in.txt
 * "<owner> <text>", which the Lua draws. In-file gone 3 s after the last text; out-file deleted off "base". */
static wchar_t ghostOutPath[MAX_PATH], ghostInPath[MAX_PATH], ghostNoticePath[MAX_PATH];
static ULONGLONG ghostInAt;
#define GHOST_SEND_MS 150
#define GHOST_KEEP_MS 1000
#define GHOST_STALE_MS 3000

/* NetInstall: the files in this game's data dir; old ones removed. */
static void GhostPaths(const wchar_t *dir)
{
    _snwprintf(ghostOutPath, MAX_PATH, L"%s\\swh2_ghost_out.txt", dir);
    _snwprintf(ghostInPath, MAX_PATH, L"%s\\swh2_ghost_in.txt", dir);
    DeleteFileW(ghostOutPath);
    DeleteFileW(ghostInPath);
    _snwprintf(ghostNoticePath, MAX_PATH, L"%s\\swh2_notice.txt", dir);
    DeleteFileW(ghostNoticePath);
}

/* The other player did something (MapNotice, 28_map_status.c): "<seq> <word>" for the Lua, which floats
 * coop_say_<word> over the ghost (coop.lua C.ghost). */
static void GhostNotice(const char *word)
{
    static int seq;
    if (!ghostNoticePath[0]) return;
    FILE *f = _wfopen(ghostNoticePath, L"w");
    if (!f) return;
    fprintf(f, "%d %s\n", ++seq, word);
    fclose(f);
}

/* text = "<scene> <x> <y>" of the other game (no newline). */
static void GhostIn(const char *text)
{
    char scene[64];
    float x, y;
    if (!ghostInPath[0] || sscanf(text, "%63s %f %f", scene, &x, &y) != 3) return;
    FILE *f = _wfopen(ghostInPath, L"w");
    if (!f) return;
    fprintf(f, "%d %s\n", me == 1 ? 2 : 1, text);
    fclose(f);
    if (!ghostInAt) NetLog("# ghost: the other captain is in %s here too", scene);
    ghostInAt = GetTickCount64();
}

/* FollowRead, guest: a host "ghost" line (newline included). */
static void GhostFromLine(const char *text)
{
    char t[96];
    strncpy(t, text, sizeof t - 1);
    t[sizeof t - 1] = 0;
    t[strcspn(t, "\r\n")] = 0;
    if (!strcmp(Place(), "base")) GhostIn(t);
}

/* NetIdle, both. */
static void GhostTick(void)
{
    static ULONGLONG last, sentAt;
    static char sent[96];
    static int seenSeq;
    ULONGLONG now = GetTickCount64();
    if (!ghostOutPath[0] || now - last < GHOST_SEND_MS) return;
    last = now;
    int here = !strcmp(Place(), "base");
    if (me == 1)
    {
        char g[96];
        int seq = NetTcpGuestGhost(g, sizeof g);
        if (seq != seenSeq) { seenSeq = seq; if (here) GhostIn(g); }
    }
    if (ghostInAt && now - ghostInAt > GHOST_STALE_MS)
    {
        ghostInAt = 0;
        DeleteFileW(ghostInPath);
        NetLog("# ghost: the other captain gone (no position for 3 s)");
    }
    static int wasHere;
    if (!here)
    {
        if (wasHere) { DeleteFileW(ghostOutPath); sent[0] = 0; wasHere = 0; }
        return;
    }
    wasHere = 1;
    /* the other game is in a bar / shop too: host = the guest's state, guest = the host's place */
    if (strcmp(me == 1 ? guestState : hostPlace, "base") != 0 || NetTcpState() != NET_TCP_CONNECTED) return;
    char line[96] = "";
    FILE *f = _wfopen(ghostOutPath, L"r");
    if (!f) return;
    int got = fgets(line, sizeof line, f) != NULL;
    fclose(f);
    size_t n = strlen(line);
    if (!got || !n || line[n - 1] != '\n') return;   /* the Lua is writing it */
    line[n - 1] = 0;
    if (!strcmp(line, sent) && now - sentAt < GHOST_KEEP_MS) return;
    if (me == 1) NetLog("ghost %s", line);
    else
    {
        char g[112];
        _snprintf(g, sizeof g - 1, "gghost %s", line);
        g[sizeof g - 1] = 0;
        if (!NetTcpSend(g)) return;
    }
    strcpy(sent, line);
    sentAt = now;
}
