/* Evidence for human tests: F9 writes "# MARK n" + a state snapshot into this game's net log, and a 5 s heartbeat line
 * writes the same snapshot (silent freezes show as a heartbeat with a frozen field). tools/coop_triage.py reads both. */

static int markMenuOpen, markAllowed = -1, markMenuMode;   /* swh2coop.c input state, set every frame by NetFrameState */

void NetFrameState(int menuOpen, int allowedDev, int menuMode) { markMenuOpen = menuOpen; markAllowed = allowedDev; markMenuMode = menuMode; }

static void MarkSnapshot(const char *tag, int n)
{
    char head[24] = "";
    if (n) _snprintf(head, sizeof head - 1, " %d", n);
    NetLog("# %s%s: me=%d place=%s live=%d tcp=%d follow=%d menu=%d popup=%d script=%d/%d off=%lld ev=%d gop=%d/%d dig=%d/%d block=%d dev=%d mmode=%d",
           tag, head, me, Place(), live, (int)NetTcpState(), NetMapFollow(), markMenuOpen, NetPopupTick() && GetTickCount64() - NetPopupTick() < 1000, scriptPos, scriptLen,
           scriptOffset, eventSeq, gopSeq, gopOpSeq, mapDigestSeen, mapDigestBad, NetBlockInput(), markAllowed, markMenuMode);
}

/* The game's own UI sound: widget method PlayCue 0x750b70(widget, string_view *cue) (callers do it with "menu_ok" etc.;
 * flag [widget + 0x2c0] bit 19 = silent widget). Any widget's call hands us a widget to play through later. */
typedef void (*PlayCue_t)(void *widget, const void *cueView);
#define RVA_PlayCue 0x750b70
static PlayCue_t realPlayCue;
static void *cueWidget;

static void HookPlayCue(void *widget, const void *cueView)
{
    cueWidget = widget;
    realPlayCue(widget, cueView);
}

static void CueInstall(void)
{
    static const unsigned char pro[] = { 0x48, 0x83, 0xec, 0x68, 0x8b, 0x81, 0xc0, 0x02, 0x00, 0x00, 0xc1, 0xe8, 0x13, 0xa8, 0x01 };
    realPlayCue = (PlayCue_t)InlineHook(RVA_PlayCue, pro, sizeof pro, (void *)HookPlayCue);
    NetLog(realPlayCue ? "# cue hook in" : "# ERROR: cue hook NOT in (F9 falls back to a system beep)");
}

/* A sound of the game; FALSE until some widget has played one (the first menu hover). */
static int PlayGameCue(const char *name)
{
    struct { const char *p; size_t n; } sv = { name, strlen(name) };
    if (!realPlayCue || !cueWidget) return 0;
    __try { realPlayCue(cueWidget, &sv); } __except (EXCEPTION_EXECUTE_HANDLER) { cueWidget = NULL; return 0; }
    return 1;
}

/* Always audible: the game cue is silent for some widgets/menus, so the beep runs on its own thread too. */
static DWORD WINAPI MarkBeepThread(LPVOID unused)
{
    (void)unused;
    /* Beep() volume follows the Windows sound scheme (quiet); play a full-amplitude 16-bit WAV from memory instead.
       winmm is loaded at run time because the dll links kernel32 only. */
    enum { RATE = 44100, SAMPLES = RATE * 35 / 100, BYTES = SAMPLES * 2 };
    static unsigned char wav[44 + BYTES];
    typedef BOOL (WINAPI *PlaySoundAFn)(const void *, HMODULE, DWORD);
    HMODULE winmm = LoadLibraryA("winmm.dll");
    PlaySoundAFn play = winmm ? (PlaySoundAFn)GetProcAddress(winmm, "PlaySoundA") : NULL;
    if (!play) { Beep(1000, 350); return 0; }
    DWORD hdr[11] = { 0x46464952, 36 + BYTES, 0x45564157, 0x20746d66, 16, 0x00010001, RATE, RATE * 2, 0x00100002,
                      0x61746164, BYTES };
    memcpy(wav, hdr, 44);
    short *s = (short *)(wav + 44);
    for (int i = 0; i < SAMPLES; i++) {
        int env = i < 500 ? i * 64 : (SAMPLES - i < 800 ? (SAMPLES - i) * 40 : 32000);
        s[i] = (short)(env * sin(6.2831853 * 1000.0 * i / RATE));
    }
    play(wav, NULL, 0x0004 /* SND_MEMORY, synchronous */);
    return 0;
}

/* swh2_marks.txt next to the net log: one line per mark with time and place, for the user to write a caption after it. */
static void MarkCaptionLine(int n)
{
    wchar_t path[MAX_PATH];
    wcsncpy(path, outPath, MAX_PATH - 1);
    path[MAX_PATH - 1] = 0;
    wchar_t *slash = wcsrchr(path, L'\\');
    if (!slash) return;
    wcsncpy(slash + 1, L"swh2_marks.txt", path + MAX_PATH - slash - 2);
    SYSTEMTIME t;
    GetLocalTime(&t);
    FILE *f = _wfopen(path, L"a");
    if (!f) return;
    fprintf(f, "MARK %d  %02d:%02d:%02d  %s  place=%s  =\n", n, t.wHour, t.wMinute, t.wSecond, me == 1 ? "host" : "guest", Place());
    fclose(f);
}

void NetMarkKey(void)
{
    static int count;
    MarkSnapshot("MARK", ++count);
    MarkCaptionLine(count);
    int cue = PlayGameCue("menu_open_loot_rare");
    NetLog("# mark %d: game cue %s", count, cue ? "played" : "not available");
    HANDLE h = CreateThread(NULL, 0, MarkBeepThread, NULL, 0, NULL);
    if (h) CloseHandle(h);
}

static void HeartbeatWatch(void)
{
    static ULONGLONG last;
    ULONGLONG now = GetTickCount64();
    if (!me || now - last < 5000) return;
    last = now;
    MarkSnapshot("hb", 0);
}
