/* World map: the other player's status in a label at the bottom left (CoopMod.AddMenuInfo: Label "coop_map_status" in
 * UI/ui.me worldmap_ui main_hud). WorldMapUI constructor 0x6eb6a0(this, ...) stores main_hud at this + 0xc0 (FindChild
 * at 0x6ebb08). The UI pointer is kept from the constructor and checked before each write (this + 0xc0 still the same
 * main_hud, its child still the same label), as the map UI may be gone after a scene change. Text: localized
 * "coop_mapst_<word>" with {1} = the other player's nick; host: the guest's gstate word, guest: the host's "hplace". */
/* Arg count unknown (>= 4): 12 pointer slots passed through (extra caller-frame slots are harmless on x64). */
typedef void *(*MapUiCtor_t)(void *ui, void *a, void *b, void *c, void *d, void *e, void *f, void *g, void *h, void *i, void *j, void *k);
#define RVA_MapUiCtor 0x6eb6a0
#define MAP_UI_HUD 0xc0
#define MAP_STATUS_MS 500
static MapUiCtor_t realMapUiCtor;
static char *mapStatusUi, *mapStatusHud, *mapStatusLabel;
static char mapStatusShown[160];

/* A guest progression op the other player did (24_gop.c: equipu / equipw / cog / hat / buy / sell) replaces the status
 * for MAP_NOTICE_MS as "coop_note_<op word>" ({1} = nick). Declared in 24_gop.c. */
#define MAP_NOTICE_MS 6000
static char mapNoticeWord[16];
static ULONGLONG mapNoticeUntil;

static void GhostNotice(const char *word);   /* 32_ghost.c */
static void MapNotice(const char *op)
{
    size_t n = strcspn(op, " ");
    if (!n || n >= sizeof mapNoticeWord) return;
    memcpy(mapNoticeWord, op, n);
    mapNoticeWord[n] = 0;
    mapNoticeUntil = GetTickCount64() + MAP_NOTICE_MS;
    GhostNotice(mapNoticeWord);
}

static void *HookMapUiCtor(void *ui, void *a, void *b, void *c, void *d, void *e, void *f, void *g, void *h, void *i, void *j, void *k)
{
    void *r = realMapUiCtor(ui, a, b, c, d, e, f, g, h, i, j, k);
    mapStatusUi = (char *)ui;
    mapStatusHud = mapStatusLabel = NULL;
    mapStatusShown[0] = 0;
    return r;
}

/* The label, or NULL once the map UI it belongs to is gone / changed. */
static char *MapStatusLabel(void)
{
    char *hud = NULL;
    if (!mapStatusUi || !atFindChild || !MapRead(mapStatusUi + MAP_UI_HUD, &hud, 8) || !hud) return NULL;
    struct { const char *p; size_t n; } sv = { "coop_map_status", 15 };
    char *w = NULL;
    __try { w = (char *)((FindChild_t)atFindChild)(hud, &sv); } __except (EXCEPTION_EXECUTE_HANDLER) { w = NULL; }
    if (!mapStatusHud)
    {
        NetLog(w ? "# map status: label found" : "# ERROR: map status: no label coop_map_status in the map HUD");
        mapStatusHud = hud;
        mapStatusLabel = w;
    }
    if (!w || hud != mapStatusHud || w != mapStatusLabel) { mapStatusUi = NULL; return NULL; }
    return hud;
}

static const char *MapStatusWord(void)
{
    if (NetTcpState() != NET_TCP_CONNECTED) return me == 1 && !guestState[0] ? "noguest" : "lost";
    if (me == 1) return guestState[0] ? guestState : "noguest";
    return hostPlace[0] ? hostPlace : "loading";
}

/* Every map frame (HookMapUpdate), both games. */
static void MapStatusTick(ULONGLONG now)
{
    static ULONGLONG next;
    if (now < next || mode == NET_OFF || !me) return;
    next = now + MAP_STATUS_MS;
    char *hud = MapStatusLabel();
    if (!hud) return;
    char key[48], text[160];
    int notice = mapNoticeWord[0] && now < mapNoticeUntil;
    const char *word = notice ? mapNoticeWord : MapStatusWord(), *nick = me == 1 ? guestName : hostName;
    _snprintf(key, sizeof key - 1, notice ? "coop_note_%s" : "coop_mapst_%s", word);
    key[sizeof key - 1] = 0;
    char *tpl = TextValue(key);
    if (!tpl) tpl = TextValue(notice ? "coop_note_other" : "coop_mapst_other");
    if (!nick[0]) { char *d = TextValue(me == 1 ? "coop_net_default_2" : "coop_net_default_1"); nick = d ? StrText(d) : "?"; }
    const char *t = tpl ? StrText(tpl) : word, *at = strstr(t, "{1}");
    if (at) _snprintf(text, sizeof text - 1, "%.*s%s%s", (int)(at - t), t, nick, at + 3);
    else _snprintf(text, sizeof text - 1, "%s", t);
    text[sizeof text - 1] = 0;
    if (!strcmp(text, mapStatusShown)) return;
    SetChildLabel(hud, "coop_map_status", text);
    strcpy(mapStatusShown, text);
    NetLog("# map status: %s (%s)", word, text);
}

/* GopInstall (16_map_probe.c). */
static void EndDayInstall(void);
static void MapStatusInstall(void)
{
    EndDayInstall();
    IconvInstall();
    CueInstall();
    static const unsigned char ctor[] = { 0x4c, 0x89, 0x4c, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4c, 0x24, 0x08, 0x55 };
    realMapUiCtor = (MapUiCtor_t)InlineHook(RVA_MapUiCtor, ctor, sizeof ctor, (void *)HookMapUiCtor);
    if (probeLog) fprintf(probeLog, "# map status hook %s\n", realMapUiCtor ? "in" : "NOT in");
}
