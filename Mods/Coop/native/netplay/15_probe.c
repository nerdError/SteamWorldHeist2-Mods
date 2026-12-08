/* Call probe (tests only, docs/MULTIPLAYER_MAP.md P0.5): with netTest on and swh2_probe.txt in the instance dir
 * (lines "steamRva len hexbytes name", tools/re/probe_list.py), every listed function gets an inline hook whose thunk
 * logs the call (args, caller as Steam RVA) to swh2_probe.log and goes on to the original. No probe file = nothing. */

#define PROBE_MAX 64
#define PROBE_HITS 300   /* per function, then only counted */
static struct { char name[48]; DWORD rva; void *tramp; long hits; } probes[PROBE_MAX];
static int probeCount;
static char probeLines[PROBE_MAX][160];   /* hook lines of the probe file, hooked by ProbeHooks */
static int probeLineCount;
static FILE *probeLog;
static ULONGLONG probeStart;
static char probeMission[128];   /* "mission <name>" line: the host starts it from the map by itself (MissionSelfTest) */
static int probeCrewSigBad;       /* "crewsig bad" line: the guest spoils its own battle-entry hash (27_battle_entry.c) */
static int probeMoney;           /* "money <delta>" line: the guest changes its own money on the map (DigestProbeMoney) */

/* frame (thunk stack): [0]=r9 [1]=r8 [2]=rdx [3]=rcx [4]=return address [5..8]=caller's shadow [9]=arg5 [10]=arg6 */
static void __cdecl ProbeHit(int id, ULONG_PTR *frame)
{
    long n = InterlockedIncrement(&probes[id].hits);
    if (!probeLog || n > PROBE_HITS) return;
    ULONG_PTR ret = frame[4];
    DWORD caller = ret >= (ULONG_PTR)base && ret < (ULONG_PTR)base + 0x2000000 ? SteamRva((DWORD)(ret - (ULONG_PTR)base)) : 0;
    fprintf(probeLog, "%llu %s n=%ld from=%#x a=%llx %llx %llx %llx %llx %llx%s\n", GetTickCount64() - probeStart,
            probes[id].name, n, caller, (unsigned long long)frame[3], (unsigned long long)frame[2],
            (unsigned long long)frame[1], (unsigned long long)frame[0], (unsigned long long)frame[9],
            (unsigned long long)frame[10], n == PROBE_HITS ? " (last logged)" : "");
    fflush(probeLog);
}

/* Saves rcx/rdx/r8/r9/xmm0-3, calls hit(id, frame), restores them, jumps to the trampoline. 110 bytes. Also used by
 * 36_ui_watch.c (any argument count passes through untouched). */
static unsigned char *ProbeThunk(unsigned char *p, int id, void *tramp, void (__cdecl *hitFn)(int, ULONG_PTR *))
{
    static const unsigned char head[] = { 0x51,0x52,0x41,0x50,0x41,0x51, 0x48,0x83,0xec,0x68,
        0xf3,0x0f,0x7f,0x44,0x24,0x20, 0xf3,0x0f,0x7f,0x4c,0x24,0x30, 0xf3,0x0f,0x7f,0x54,0x24,0x40, 0xf3,0x0f,0x7f,0x5c,0x24,0x50 };
    static const unsigned char tail[] = { 0xf3,0x0f,0x6f,0x44,0x24,0x20, 0xf3,0x0f,0x6f,0x4c,0x24,0x30, 0xf3,0x0f,0x6f,0x54,0x24,0x40,
        0xf3,0x0f,0x6f,0x5c,0x24,0x50, 0x48,0x83,0xc4,0x68, 0x41,0x59,0x41,0x58,0x5a,0x59 };
    memcpy(p, head, sizeof head); p += sizeof head;
    *p++ = 0xb9; memcpy(p, &id, 4); p += 4;                          /* mov ecx, id */
    static const unsigned char leaRdx[] = { 0x48,0x8d,0x54,0x24,0x68 }; /* lea rdx, [rsp+0x68] */
    memcpy(p, leaRdx, 5); p += 5;
    void *hit = (void *)hitFn;
    *p++ = 0x48; *p++ = 0xb8; memcpy(p, &hit, 8); p += 8;            /* mov rax, ProbeHit */
    *p++ = 0xff; *p++ = 0xd0;                                        /* call rax */
    memcpy(p, tail, sizeof tail); p += sizeof tail;
    *p++ = 0x48; *p++ = 0xb8; memcpy(p, &tramp, 8); p += 8;          /* mov rax, tramp */
    *p++ = 0xff; *p++ = 0xe0;                                        /* jmp rax */
    return p;
}

static void ProbeInstall(const wchar_t *dir)
{
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"%s\\swh2_probe.txt", dir);
    FILE *f = _wfopen(path, L"r");
    if (!f) return;
    _snwprintf(path, MAX_PATH, L"%s\\swh2_probe.log", dir);
    NetLogKeep(dir, L"swh2_probe.log");
    probeLog = _wfopen(path, L"w");
    probeStart = GetTickCount64();
    char line[512];
    while (fgets(line, sizeof line, f))
    {
        unsigned int rva, len;
        char hex[128], name[48] = "-";
        if (sscanf(line, "mission %127s", probeMission) == 1) { fprintf(probeLog, "# mission self-test: %s\n", probeMission); continue; }
        if (strncmp(line, "gop ", 4) == 0) { GopStage(line + 4); fprintf(probeLog, "# gop self-test: %s", line + 4); continue; }
        if (strncmp(line, "crewsig bad", 11) == 0) { probeCrewSigBad = 1; fprintf(probeLog, "# battle entry self-test: own crew hash spoiled\n"); continue; }
        if (strncmp(line, "own ", 4) == 0) { OwnerStage(line + 4); fprintf(probeLog, "# ownership self-test: %s", line + 4); continue; }
        if (strncmp(line, "uirefresh", 9) == 0) { uiRefreshTest = 1; fprintf(probeLog, "# ui self-test: redraw the last crew / loadout UI after each shared op (36_ui_watch.c)\n"); continue; }
        if (sscanf(line, "money %d", &probeMoney) == 1) { fprintf(probeLog, "# map digest self-test: money %+d\n", probeMoney); continue; }
        if (line[0] == '#' || sscanf(line, "%x %u %127s %47s", &rva, &len, hex, name) < 3 || len > 32 || strlen(hex) != len * 2) continue;
        if (probeLineCount < PROBE_MAX) _snprintf(probeLines[probeLineCount++], 160, "%x %u %s %s", rva, len, hex, name);
    }
    fclose(f);
    fflush(probeLog);
}

/* NetInstall, after all feature hooks: a probe on a function a feature hooks finds other bytes and is skipped (a stale
 * probe list once kept the gop hooks out). */
static void ProbeHooks(void)
{
    unsigned char *code = probeLineCount ? (unsigned char *)VirtualAlloc(NULL, PROBE_MAX * 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE) : NULL;
    for (int i = 0; code && i < probeLineCount; i++)
    {
        unsigned int rva, len;
        char hex[128], name[48] = "-";
        sscanf(probeLines[i], "%x %u %127s %47s", &rva, &len, hex, name);
        unsigned char bytes[32];
        for (unsigned b = 0; b < len; b++) sscanf(hex + 2 * b, "%2hhx", &bytes[b]);
        int id = probeCount;
        unsigned char *thunk = code + id * 128;
        /* InlineHook copies the prologue and jumps to the thunk; the thunk needs the trampoline, so it is written after. */
        void *tramp = InlineHook(rva, bytes, (int)len, thunk);
        if (!tramp) { fprintf(probeLog, "# %s %#x: not hooked (other bytes)\n", name, rva); continue; }
        ProbeThunk(thunk, id, tramp, ProbeHit);
        FlushInstructionCache(GetCurrentProcess(), thunk, 128);
        strcpy(probes[id].name, name);
        probes[id].rva = rva;
        probes[id].tramp = tramp;
        probeCount++;
        fprintf(probeLog, "# %s %#x hooked\n", name, rva);
    }
    if (probeLog) fflush(probeLog);
}
