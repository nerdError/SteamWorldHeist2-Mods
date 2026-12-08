/* Host's dialogues in a shared bar / shop play on the guest too (docs/MULTIPLAYER_MAP.md P6). Every conversation start
 * goes through 0x12a890(convSim, string_view *id) (Lua StartConversation 0x26e490, NPC talk, quests: 13 callers). Host
 * in its bar / shop: logs "iconv <interior> <id>" at a start, "iconv <interior> <id> end" once that sequence is done or
 * gone. Guest in the same interior (29_interior.c) starts the same id here (unless it runs here already: its own
 * script's intro) and skips it ([seq + 0x90], the skip button) at the host's "end". The guest's own conversations
 * stay its own. Included from netplay.c. */
#define RVA_ConvStart 0x12a890
#define RVA_SeqList 0xd4090        /* (convSim[+8]) -> object, [+0x10] = vector of sequence pointers (0x12ca50 reads it) */
#define WORLD_CONV_SIM 0x468       /* world -> ConversationSimulator (02_select_camera_skip.c) */
#define SEQ_DONE_FLAG 0x40000      /* [seq + 0xc] */
#define SEQ_SKIP 0x90
#define ICONV_SLOTS 16
#define ICONV_ID 96
#define ICONV_SETTLE_MS 3000       /* guest: own scene script ran its intro (Wait(1) + StartConversation) by then */
#define ICONV_PENDING_MS 60000

typedef struct { const char *p; size_t n; } StrView;
typedef ULONG_PTR (*ConvStart_t)(void *convSim, StrView *id);
typedef char *(*SeqList_t)(void *owner);
static ConvStart_t realConvStart;
static void *iconvSim;   /* the scene's conversation simulator the table below is for */
/* presses: host = its presses on the dialogue's Speak lines (told as "iconv <interior> <id> <n>"); guest = done here.
 * want: guest, the host's count to press up to. host: guest, the host runs it too (else the guest's own, left alone). */
static struct { char id[ICONV_ID]; char *seq; int ended, told, presses, want, host; } iconv[ICONV_SLOTS];
static int iconvPressing;   /* guest: IconvTick presses for the host (HookConvContinue lets it through) */
static int iconvLen;
static char hostInterior[MISSION_STR];   /* host: its bar / shop (HookMissionStart), "" otherwise */
static struct { char tag[MISSION_STR], id[ICONV_ID]; int end, presses; ULONGLONG at; } iconvQueue[ICONV_SLOTS];
static int iconvQueueLen;

/* The sequence vector [begin, end) of convSim; 0 if unreadable. Faults go to the caller's __try. */
static int SeqVector(void *convSim, char ***begin, char ***end)
{
    DWORD rva = ExeRva(RVA_SeqList);
    char *owner = rva ? ((SeqList_t)(base + rva))(*(void **)((char *)convSim + 8)) : NULL;
    char *vec = owner ? *(char **)(owner + 0x10) : NULL;
    if (!vec) return 0;
    *begin = *(char ***)vec; *end = *(char ***)(vec + 8);
    return *begin && *end >= *begin && *end - *begin < 512;
}

static int SeqAlive(void *convSim, char *seq)
{
    char **p, **end;
    if (!seq || !SeqVector(convSim, &p, &end)) return 0;
    for (; p < end; p++) if (*p == seq) return !(*(unsigned *)(seq + 0xc) & SEQ_DONE_FLAG);
    return 0;
}

static int IconvFind(const char *id)
{
    for (int i = 0; i < iconvLen; i++) if (strcmp(iconv[i].id, id) == 0) return i;
    return -1;
}

/* Starts id through the real function and records the new sequence (the one not in the vector before). */
static ULONG_PTR IconvStart(void *convSim, StrView *id)
{
    char *before[64], **p, **end, *seq = NULL;
    int nBefore = 0, ok = 0;
    char name[ICONV_ID];
    if (convSim != iconvSim) { iconvSim = convSim; iconvLen = 0; }
    __try { ok = SeqVector(convSim, &p, &end); for (; ok && p < end && nBefore < 64; p++) before[nBefore++] = *p; }
    __except (EXCEPTION_EXECUTE_HANDLER) { ok = 0; }
    ULONG_PTR r = realConvStart(convSim, id);
    if (!ok || !id || !id->p || id->n == 0 || id->n >= ICONV_ID) return r;
    __try
    {
        memcpy(name, id->p, id->n); name[id->n] = 0;
        if (SeqVector(convSim, &p, &end))
            for (; p < end && !seq; p++)
            {
                int old = 0;
                for (int i = 0; i < nBefore && !old; i++) old = before[i] == *p;
                if (!old) seq = *p;
            }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return r; }
    for (size_t i = 0; i < id->n; i++) if ((unsigned char)name[i] <= ' ') return r;   /* one token in the log line */
    int k = IconvFind(name);
    if (k < 0) { k = iconvLen < ICONV_SLOTS ? iconvLen++ : ICONV_SLOTS - 1; strcpy(iconv[k].id, name); }
    iconv[k].seq = seq; iconv[k].ended = 0; iconv[k].presses = iconv[k].want = iconv[k].host = 0;
    iconv[k].told = me == 1 && hostInterior[0] && strcmp(Place(), "base") == 0;
    if (iconv[k].told) NetLog("iconv %s %s", hostInterior, name);
    if (!seq) NetLog("# iconv: %s started but no new sequence seen", name);
    return r;
}

static ULONG_PTR HookConvStart(void *convSim, StrView *id)
{
    if (mode == NET_OFF || !(me == 1 ? hostInterior[0] : soloScene)) return realConvStart(convSim, id);
    return IconvStart(convSim, id);
}

/* Host, HookMissionStart: the scene it enters. */
static void IconvHostMission(const char *name)
{
    if (me != 1) return;
    if (InteriorKind(name) == 1) strcpy(hostInterior, name); else hostInterior[0] = 0;
}

/* Guest, FollowRead: "<interior> <id> [end | <presses>]". */
static void IconvFromLine(const char *text)
{
    char tag[MISSION_STR], id[ICONV_ID], end[8] = "";
    if (me != 2 || sscanf(text, "%127s %95s %7s", tag, id, end) < 2) return;
    if (iconvQueueLen == ICONV_SLOTS) { memmove(iconvQueue, iconvQueue + 1, sizeof iconvQueue[0] * (ICONV_SLOTS - 1)); iconvQueueLen--; }
    strcpy(iconvQueue[iconvQueueLen].tag, tag);
    strcpy(iconvQueue[iconvQueueLen].id, id);
    iconvQueue[iconvQueueLen].end = strcmp(end, "end") == 0;
    iconvQueue[iconvQueueLen].presses = atoi(end);
    iconvQueue[iconvQueueLen].at = GetTickCount64();
    iconvQueueLen++;
}

/* Guest: one queued line; 1 = done with it, 0 = keep it for later. */
static int IconvApply(void *convSim, int q)
{
    ULONGLONG now = GetTickCount64();
    if (now - iconvQueue[q].at > ICONV_PENDING_MS) return 1;
    if (!interiorSince || strcmp(iconvQueue[q].tag, mapMission.name) != 0) return 0;
    if (now - interiorSince < ICONV_SETTLE_MS) return 0;
    if (convSim != iconvSim) { iconvSim = convSim; iconvLen = 0; }
    const char *id = iconvQueue[q].id;
    int k = IconvFind(id);
    if (iconvQueue[q].presses > 0)
    {
        if (k < 0) return 0;   /* its start line is still queued */
        if (iconvQueue[q].presses > iconv[k].want) iconv[k].want = iconvQueue[q].presses;
        iconv[k].host = 1;
        return 1;
    }
    if (iconvQueue[q].end)
    {
        if (k < 0 || iconv[k].ended) return 1;
        iconv[k].ended = 1;
        __try
        {
            if (SeqAlive(convSim, iconv[k].seq) && !iconv[k].seq[SEQ_SKIP])
            {
                iconv[k].seq[SEQ_SKIP] = 1;
                NetLog("# iconv: the host's dialogue %s ended: skipped here", id);
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: iconv: skipping %s faulted", id); }
        return 1;
    }
    int running = 0;
    __try { running = k >= 0 && SeqAlive(convSim, iconv[k].seq); } __except (EXCEPTION_EXECUTE_HANDLER) { running = 0; }
    if (running) { iconv[k].host = 1; NetLog("# iconv: the host's dialogue %s already runs here", id); return 1; }
    StrView sv = { id, strlen(id) };
    __try
    {
        IconvStart(convSim, &sv);
        if ((k = IconvFind(id)) >= 0) iconv[k].host = 1;
        NetLog("# iconv: the host's dialogue %s started here", id);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { NetLog("# ERROR: iconv: starting %s faulted", id); }
    return 1;
}

static int IconvOfSeq(char *seq)
{
    for (int i = 0; i < iconvLen; i++) if (seq && iconv[i].seq == seq && !iconv[i].ended && (me == 1 || iconv[i].host)) return i;
    return -1;
}

/* HookConvContinue, a press on a Speak line of seq (after the game took it). Host: tells it for a shared dialogue. */
static void IconvHostPressed(char *seq)
{
    int k = me == 1 && hostInterior[0] ? IconvOfSeq(seq) : -1;
    if (k < 0 || !iconv[k].told) return;
    iconv[k].presses++;
    NetLog("iconv %s %s %d", hostInterior, iconv[k].id, iconv[k].presses);
}

/* HookConvContinue, guest in a solo scene: 1 = drop this player's own press (the dialogue is the host's: it goes on
 * when the host presses, IconvTick). */
static int IconvGuestBlocks(char *seq)
{
    if (me != 2 || iconvPressing) return 0;
    int k = IconvOfSeq(seq);
    if (k < 0) return 0;
    static char *toldFor;
    if (toldFor != seq) { toldFor = seq; NetLog("# iconv: own press in the host's dialogue %s ignored: it follows the host", iconv[k].id); }
    return 1;
}

/* Guest: presses the host's dialogues on to the host's press count, as ConvWatch does in a battle (the UI's own answer;
 * without one after 2 s: the sequence's press fields directly, the box may lag a line). */
static void IconvGuestPress(void *convSim)
{
    static int waitFrames;
    for (int i = 0; i < iconvLen; i++)
    {
        char *seq = iconv[i].seq;
        if (iconv[i].ended || iconv[i].presses >= iconv[i].want || !SeqAlive(convSim, seq)) continue;
        int lines;
        if (*(int *)(seq + 0x68) != 3 || seq[0x98] || !IsSpeak(ConvNode(seq, &lines))) continue;
        char *ui = *(char **)((char *)convSim + 0x20);
        DWORD answer = ExeRva(RVA_ConvAnswer);
        if (ui && answer && *(void **)(ui + 0xf0))
        {
            iconvPressing = 1;
            ((ConvAnswer_t)(base + answer))(ui, -1);
            iconvPressing = 0;
        }
        else if (++waitFrames < 120) return;
        else { *(int *)(seq + 0x94) = -1; seq[0x98] = 1; NetLog("# iconv: %s: the box takes no answer: line passed without it", iconv[i].id); }
        waitFrames = 0;
        iconv[i].presses++;
        return;
    }
    waitFrames = 0;
}

/* HookWorldUpdate, netplay on, every scene, game thread. */
static void IconvTick(void *world)
{
    void *convSim = NULL;
    if (me == 1 && hostInterior[0] && strcmp(Place(), "map") == 0) hostInterior[0] = 0;
    if (!realConvStart || !MapRead((char *)world + WORLD_CONV_SIM, &convSim, 8) || !convSim) return;
    if (me == 2)
    {
        int keep = 0;
        for (int q = 0; q < iconvQueueLen; q++) if (!IconvApply(convSim, q)) iconvQueue[keep++] = iconvQueue[q];
        iconvQueueLen = keep;
        if (convSim == iconvSim)
            __try { IconvGuestPress(convSim); }
            __except (EXCEPTION_EXECUTE_HANDLER) { iconvPressing = 0; NetLog("# ERROR: iconv: pressing on faulted"); }
        return;
    }
    if (me != 1 || convSim != iconvSim || !hostInterior[0]) return;
    for (int i = 0; i < iconvLen; i++)
    {
        if (iconv[i].ended || !iconv[i].told || !iconv[i].seq) continue;
        int alive = 1;
        __try { alive = SeqAlive(convSim, iconv[i].seq); } __except (EXCEPTION_EXECUTE_HANDLER) { alive = 0; }
        if (alive) continue;
        iconv[i].ended = 1;
        NetLog("iconv %s %s end", hostInterior, iconv[i].id);
    }
}

static void IconvInstall(void)
{
    /* mov rax,rsp; push rbp; push rdi; push r14; lea rbp,[rax-0xc8] */
    static const unsigned char convStart[] = { 0x48, 0x8b, 0xc4, 0x55, 0x57, 0x41, 0x56, 0x48, 0x8d, 0xa8, 0x38, 0xff, 0xff, 0xff };
    realConvStart = (ConvStart_t)InlineHook(RVA_ConvStart, convStart, sizeof convStart, (void *)HookConvStart);
    if (!realConvStart) NetLog("# ERROR: conversation start hook not installed: bar / shop dialogues are not shared");
    IpickInstall();
}
