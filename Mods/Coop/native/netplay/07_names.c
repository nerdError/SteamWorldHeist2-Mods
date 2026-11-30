/* Nicknames in the game's string table, main-menu net info labels. Part of netplay.c (included in order). */
/* The value std::string of a text key in the game's table (NULL: no table yet / no such key). */
static char *TextValue(const char *key)
{
    DWORD tableRva = ExeRva(RVA_TextTable), findRva = ExeRva(RVA_TextFind);
    if (!tableRva || !findRva) return NULL;
    __try
    {
        char *loc = *(char **)(base + tableRva);
        if (!loc) return NULL;
        char *map = loc + 0x100;
        size_t len = strlen(key);
        struct { const char *p; size_t pad; size_t size, cap; } k = { key, 0, len, len < 16 ? 16 : len };   /* pointer form */
        size_t i = ((TextFind_t)(base + findRva))(map, &k), cap = *(size_t *)(map + 0x18);
        if (i >= cap) return NULL;
        char *e = *(char **)(map + 0x28) + i * 0x40;
        const char *ek = *(size_t *)(e + 0x18) >= 16 ? *(char **)e : e;
        if (*(size_t *)(e + 0x10) != len || memcmp(ek, key, len) != 0) return NULL;   /* layout not as expected */
        return e + 0x20;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return NULL; }
}

static const char *StrText(const char *s) { return *(size_t *)(s + 0x18) >= 16 ? *(char *const *)s : s; }

static int SetText(char *s, const char *text)
{
    size_t n = strlen(text);
    __try
    {
        size_t cap = *(size_t *)(s + 0x18);
        if (n > cap)
        {
            DWORD newRva = ExeRva(RVA_OpNew);
            char *buf = newRva ? (char *)((OpNew_t)(base + newRva))(n + 1) : NULL;
            if (!buf) return 0;
            *(char **)s = buf;
            *(size_t *)(s + 0x18) = n;
        }
        char *p = *(size_t *)(s + 0x18) >= 16 ? *(char **)s : s;
        memcpy(p, text, n + 1);
        *(size_t *)(s + 0x10) = n;
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static void Fill(char *out, size_t max, const char *tpl, const char *n1, const char *n2, const char *n3);
static void ApplyNames(void)
{
    char *d1 = TextValue("coop_net_default_1"), *d2 = TextValue("coop_net_default_2");
    if (!d1 || !d2) return;   /* table not there (yet), or the mod's strings missing: try again later */
    char def1[64], def2[64], tplKey[96], out[512];
    strncpy(def1, StrText(d1), 63); def1[63] = 0;
    strncpy(def2, StrText(d2), 63); def2[63] = 0;
    const char *n1 = hostName[0] ? hostName : def1, *n2 = guestName[0] ? guestName : def2;
    int done = 0;
    for (int i = 0; i < (int)(sizeof nameKeys / sizeof *nameKeys); i++)
    {
        sprintf(tplKey, "coop_tpl_%s", nameKeys[i]);
        char *tpl = TextValue(tplKey), *val = TextValue(nameKeys[i]);
        if (!tpl || !val) continue;
        const char *t = StrText(tpl);
        size_t o = 0;
        for (; *t && o < sizeof out - 1; t++)
        {
            if (t[0] == '{' && (t[1] == '1' || t[1] == '2') && t[2] == '}')
            {
                const char *n = t[1] == '1' ? n1 : n2;
                size_t l = strlen(n);
                if (o + l >= sizeof out) break;
                memcpy(out + o, n, l);
                o += l;
                t += 2;
            }
            else out[o++] = *t;
        }
        out[o] = 0;
        done += SetText(val, out);
    }
    /* Guest only: game texts of its world map get a co-op note (templates coop_gtpl_K, CoopMod; "{}" stays for the
     * game's own number) — "Day 5 · nerdError picks the missions" (the user, laptop test 11: "show the guest between
     * the missions that the host hasn't started one yet"; it can't start one itself, SoloTick). */
    static const char *const guestKeys[] = { "ui_worldmap_gameday", "ui_worldmap_start_encounter" };
    for (int i = 0; me == 2 && i < (int)(sizeof guestKeys / sizeof *guestKeys); i++)
    {
        sprintf(tplKey, "coop_gtpl_%s", guestKeys[i]);
        char *tpl = TextValue(tplKey), *val = TextValue(guestKeys[i]);
        if (!tpl || !val) continue;
        Fill(out, sizeof out, StrText(tpl), n1, n2, "");
        done += SetText(val, out);
    }
    namesDirty = 0;
    if (battleTick && GetTickCount64() - battleTick < 1000) RepaintSlots();   /* the portrait labels built before the nick came */
    NetLog("# names: host %s, guest %s (%d texts)", n1, n2, done);
}

/* ---- network game info in the main menu (2026-11-29, the user: "like the mod list, on the left") ----
 * Labels coop_menu_1..4 at the bottom left of the main menu (CoopMod.AddMenuInfo, " " = nothing in single-player);
 * this game writes them from localized templates (coop_menu_tpl_*: {1} host, {2} guest, {3} slot) while the menu
 * runs — what a label shows is read when the menu builds it. */
static int ContinueSlot(void);
static void Fill(char *out, size_t max, const char *tpl, const char *n1, const char *n2, const char *n3)
{
    size_t o = 0;
    for (const char *t = tpl; *t && o < max - 1; t++)
    {
        if (t[0] == '{' && t[1] >= '1' && t[1] <= '3' && t[2] == '}')
        {
            const char *n = t[1] == '1' ? n1 : t[1] == '2' ? n2 : n3;
            size_t l = strlen(n);
            if (o + l >= max) break;
            memcpy(out + o, n, l);
            o += l;
            t += 2;
        }
        else out[o++] = *t;
    }
    out[o] = 0;
}

static void MenuInfo(void)
{
    static ULONGLONG last;
    static char shown[4][256];
    ULONGLONG now = GetTickCount64();
    if (!me || now - last < 500) return;
    last = now;
    char *d1 = TextValue("coop_net_default_1"), *d2 = TextValue("coop_net_default_2");
    if (!d1 || !d2) return;
    char def1[64], def2[64], slot[16];
    strncpy(def1, StrText(d1), 63); def1[63] = 0;
    strncpy(def2, StrText(d2), 63); def2[63] = 0;
    const char *n1 = hostName[0] ? hostName : def1, *n2 = guestName[0] ? guestName : def2;
    int st = NetTcpState(), sl = ContinueSlot();
    sprintf(slot, "%d", sl + 1);
    const char *tpl[4] = {
        "coop_menu_tpl_title",
        me == 1 ? "coop_menu_tpl_host" : "coop_menu_tpl_guest",
        st == NET_TCP_CONNECTED ? (me == 1 ? "coop_menu_tpl_connected_host" : "coop_menu_tpl_connected_guest")
            : st >= 3 ? "coop_menu_tpl_lost" : (me == 1 ? "coop_menu_tpl_waiting_host" : "coop_menu_tpl_waiting_guest"),
        sl >= 0 ? "coop_menu_tpl_slot" : "coop_menu_tpl_noslot" };
    for (int i = 0; i < 4; i++)
    {
        char key[32], out[256];
        sprintf(key, "coop_menu_%d", i + 1);
        char *t = TextValue(tpl[i]), *v = TextValue(key);
        if (!t || !v) continue;
        Fill(out, sizeof out, StrText(t), n1, n2, slot);
        if (strcmp(out, shown[i]) == 0) continue;
        if (SetText(v, out)) strcpy(shown[i], out);
    }
}

static void SetName(char *dst, const char *src)
{
    char clean[64];
    int n = 0;
    for (; *src && n < 60; src++)
        if ((unsigned char)*src >= ' ' && *src != '{' && *src != '}') clean[n++] = *src;
    while (n > 0 && clean[n - 1] == ' ') n--;
    clean[n] = 0;
    if (strcmp(dst, clean) != 0) { strcpy(dst, clean); namesDirty = 1; }
}

static int FromHex(const char *s, unsigned char *out, int max);
static ULONG_PTR HookFactionDone(void *turn);

/* ---- guest play (test of the guest commands, swh2_net.txt "replay connect <host> play") ----
 * No one sits at the guest: it plays its crewmates' commands of swh2_net_guestplay.log (the old record the host
 * autoplays too), sent to the host the way a player's would be. The host decides when: when the head of its autoplay
 * script is a command of the guest's crewmate it logs "await guest <n>", and the guest answers with its next own
 * command (or "gskip" when it has none). No counters on either side to agree on — a battle that went its own way
 * (an enemy turn with nothing to do, a crewmate dead earlier) cannot make both wait for each other (2026-11-27). */
static int guestPlay;
static Entry *play;
static int playLen, playPos, playIdle;
static int awaitsArrived, awaitsServed;   /* "await guest" requests in the host's log / answered */
