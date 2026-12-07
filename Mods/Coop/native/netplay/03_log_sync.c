/* Netplay log writing, command targets as bytes, RNG / entity counter sync, actor lookup and ordinals, sending commands. Part of netplay.c (included in order). */
static void GuestLogFlush(void)
{
    static ULONGLONG last;
    ULONGLONG now = GetTickCount64();
    if (!glogOn || now - last < 200 || NetTcpState() != NET_TCP_CONNECTED) return;
    last = now;
    HANDLE f = CreateFileW(outPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    static char buf[65536];
    LARGE_INTEGER size, at;
    DWORD got = 0;
    at.QuadPart = glogAt;
    if (GetFileSizeEx(f, &size) && size.QuadPart > glogAt && SetFilePointerEx(f, at, NULL, FILE_BEGIN))
        ReadFile(f, buf, (DWORD)(size.QuadPart - glogAt < (long long)sizeof buf - 1 ? size.QuadPart - glogAt : sizeof buf - 1), &got, NULL);
    CloseHandle(f);
    SYSTEMTIME t;
    GetLocalTime(&t);
    int start = 0, sent = 0;
    for (int i = 0; i < (int)got && sent < 200; i++)
    {
        if (buf[i] != '\n') continue;
        int end = i;
        if (end > start && buf[end - 1] == '\r') end--;
        /* + the guest's commands, turn ends, turns (Lua) and spawns: its freeze in laptop test 12 (reinforcements the
         * host's game spawned and the guest's didn't) couldn't be followed without them */
        static const char *kinds[] = { "scene ", "cmd ", "end ", "turn ", "spawn ", "actor " };
        int send = end > start && buf[start] == '#';
        for (int k = 0; k < 6 && !send && end > start; k++)
            send = end - start > (int)strlen(kinds[k]) && memcmp(buf + start, kinds[k], strlen(kinds[k])) == 0;
        if (send)
        {
            char line[460];
            int n = end - start < 400 ? end - start : 400;
            int k = sprintf(line, "glog %02d:%02d:%02d ", t.wHour, t.wMinute, t.wSecond);
            memcpy(line + k, buf + start, n);
            line[k + n] = 0;
            if (!NetTcpSend(line)) break;
            sent++;
        }
        start = i + 1;
    }
    glogAt += start;   /* up to the last complete line sent (or skipped) */
}

/* The per-run logs are cleared at every game start; what matters survives in two places:
 * - swh2_coop_history.log: every "#" line (events, errors) with date, time (ms) and role, across game starts, so host
 *   and guest timelines line up. Over 8 MB it moves to swh2_coop_history.old.log.
 * - coop_logs\<stem>-<yyyyMMdd-HHmmss>.log: the previous runs' full logs (NetLogKeep), last KEEP_RUNS per stem. */
#define KEEP_RUNS 10
static wchar_t historyPath[MAX_PATH];

static void LogHistory(const char *text)
{
    if (!historyPath[0]) return;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (GetFileAttributesExW(historyPath, GetFileExInfoStandard, &fa) && (fa.nFileSizeHigh || fa.nFileSizeLow > (8u << 20)))
    {
        wchar_t old[MAX_PATH];
        _snwprintf(old, MAX_PATH, L"%.*s.old.log", (int)wcslen(historyPath) - 4, historyPath);
        MoveFileExW(historyPath, old, MOVEFILE_REPLACE_EXISTING);
    }
    FILE *f = _wfopen(historyPath, L"a");
    if (!f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d.%03d %s %s\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
            t.wMilliseconds, me == 1 ? "host " : me == 2 ? "guest" : "solo ", text);
    fclose(f);
}

/* Moves dir\name (a log about to be cleared) to dir\coop_logs\<stem>-<its write time>.log; keeps the newest KEEP_RUNS. */
static void NetLogKeep(const wchar_t *dir, const wchar_t *name)
{
    wchar_t from[MAX_PATH], keep[MAX_PATH], stem[64], pattern[MAX_PATH];
    _snwprintf(from, MAX_PATH, L"%s\\%s", dir, name);
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(from, GetFileExInfoStandard, &fa) || (!fa.nFileSizeHigh && !fa.nFileSizeLow)) return;
    const wchar_t *dot = wcsrchr(name, L'.');
    _snwprintf(stem, 64, L"%.*s", dot ? (int)(dot - name) : (int)wcslen(name), name);
    _snwprintf(keep, MAX_PATH, L"%s\\coop_logs", dir);
    CreateDirectoryW(keep, NULL);
    FILETIME local;
    SYSTEMTIME t;
    FileTimeToLocalFileTime(&fa.ftLastWriteTime, &local);
    FileTimeToSystemTime(&local, &t);
    _snwprintf(keep, MAX_PATH, L"%s\\coop_logs\\%s-%04d%02d%02d-%02d%02d%02d.log", dir, stem, t.wYear, t.wMonth, t.wDay,
               t.wHour, t.wMinute, t.wSecond);
    MoveFileExW(from, keep, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    /* Names sort by time: delete the oldest beyond KEEP_RUNS. */
    _snwprintf(pattern, MAX_PATH, L"%s\\coop_logs\\%s-*.log", dir, stem);
    static wchar_t names[64][64];
    int n = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do if (n < 64 && wcslen(fd.cFileName) < 64) wcscpy(names[n++], fd.cFileName);
    while (FindNextFileW(h, &fd));
    FindClose(h);
    qsort(names, n, sizeof names[0], (int (*)(const void *, const void *))wcscmp);
    for (int i = 0; i < n - KEEP_RUNS; i++)
    {
        _snwprintf(from, MAX_PATH, L"%s\\coop_logs\\%s", dir, names[i]);
        DeleteFileW(from);
    }
}

/* A game crash used to leave no text (2026-12-05: guest crash on join). The unhandled-exception filter logs the code,
 * the faulting address and exe return addresses found on the stack (Steam RVAs on Steam; GOG: map back with gog.map),
 * writes coop_logs\crash-<time>.dmp (small minidump) and hands on to the previous filter. */
static LPTOP_LEVEL_EXCEPTION_FILTER previousCrashFilter;
static wchar_t crashDir[MAX_PATH];
static HMODULE crashDbghelp; /* loaded at install: loading a DLL inside the crash filter fails */
void NetLog(const char *fmt, ...);

/* "module+0xoffset" of a code address (faults in the CRT or this dll have no exe rva). */
static void CodeAt(ULONG_PTR at, char *out, size_t size)
{
    HMODULE mod = NULL;
    wchar_t modName[MAX_PATH] = L"?";
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)at, &mod))
        GetModuleFileNameW(mod, modName, MAX_PATH);
    const wchar_t *shortName = wcsrchr(modName, L'\\') ? wcsrchr(modName, L'\\') + 1 : modName;
    _snprintf(out, size, "%S+0x%llx", shortName, (unsigned long long)(at - (ULONG_PTR)mod));
    out[size - 1] = 0;
}

/* __except filter that logs where a caught fault happened: __except (NetFault("what", GetExceptionInformation())). */
static int NetFault(const char *what, EXCEPTION_POINTERS *e)
{
    ULONG_PTR at = (ULONG_PTR)e->ExceptionRecord->ExceptionAddress, exe = (ULONG_PTR)base;
    char where[MAX_PATH + 32];
    CodeAt(at, where, sizeof where);
    NetLog("# FAULT %s: code %08lX at %s (exe rva %llx), access %llx/%llx", what, e->ExceptionRecord->ExceptionCode,
           where, at >= exe && at < exe + 0x2000000 ? (unsigned long long)(at - exe) : 0ull,
           e->ExceptionRecord->NumberParameters > 1 ? (unsigned long long)e->ExceptionRecord->ExceptionInformation[0] : 0ull,
           e->ExceptionRecord->NumberParameters > 1 ? (unsigned long long)e->ExceptionRecord->ExceptionInformation[1] : 0ull);
    return EXCEPTION_EXECUTE_HANDLER;
}

static LONG WINAPI CrashFilter(EXCEPTION_POINTERS *e)
{
    static volatile LONG once;
    if (InterlockedExchange(&once, 1)) return previousCrashFilter ? previousCrashFilter(e) : EXCEPTION_CONTINUE_SEARCH;
    ULONG_PTR at = (ULONG_PTR)e->ExceptionRecord->ExceptionAddress, exe = (ULONG_PTR)base, exeEnd = exe + 0x2000000;
    char where[MAX_PATH + 32];
    CodeAt(at, where, sizeof where);
    NetLog("# CRASH: exception %08lX at %s (exe rva 0x%llx), access %llx/%llx", e->ExceptionRecord->ExceptionCode,
           where, at >= exe && at < exeEnd ? (unsigned long long)(at - exe) : 0ull,
           e->ExceptionRecord->NumberParameters > 1 ? (unsigned long long)e->ExceptionRecord->ExceptionInformation[0] : 0ull,
           e->ExceptionRecord->NumberParameters > 1 ? (unsigned long long)e->ExceptionRecord->ExceptionInformation[1] : 0ull);
    char stack[600];
    int len = 0, found = 0;
    ULONG_PTR *sp = (ULONG_PTR *)e->ContextRecord->Rsp;
    for (int i = 0; i < 512 && found < 24 && !IsBadReadPtr(sp + i, sizeof *sp); i++)
        if (sp[i] > exe + 0x1000 && sp[i] < exeEnd) { len += sprintf(stack + len, " %llx", (unsigned long long)(sp[i] - exe)); found++; }
    stack[len] = 0;
    NetLog("# CRASH: exe addresses on the stack (rva):%s", stack);
    NetLog("# CRASH: rip %llx rsp %llx rcx %llx rdx %llx r8 %llx r9 %llx thread %lu", (unsigned long long)e->ContextRecord->Rip,
           (unsigned long long)e->ContextRecord->Rsp, (unsigned long long)e->ContextRecord->Rcx, (unsigned long long)e->ContextRecord->Rdx,
           (unsigned long long)e->ContextRecord->R8, (unsigned long long)e->ContextRecord->R9, GetCurrentThreadId());
    if (crashDir[0])
    {
        HMODULE dbghelp = crashDbghelp ? crashDbghelp : LoadLibraryW(L"dbghelp.dll");
        typedef BOOL(WINAPI * Dump_t)(HANDLE, DWORD, HANDLE, int, void *, void *, void *);
        Dump_t dump = dbghelp ? (Dump_t)GetProcAddress(dbghelp, "MiniDumpWriteDump") : NULL;
        SYSTEMTIME t;
        GetLocalTime(&t);
        wchar_t path[MAX_PATH];
        CreateDirectoryW(crashDir, NULL);
        _snwprintf(path, MAX_PATH, L"%s\\crash-%04d%02d%02d-%02d%02d%02d.dmp", crashDir, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        HANDLE f = dump ? CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL) : INVALID_HANDLE_VALUE;
        if (f != INVALID_HANDLE_VALUE)
        {
            struct { DWORD thread; EXCEPTION_POINTERS *pointers; BOOL client; } info = { GetCurrentThreadId(), e, FALSE };
            BOOL ok = dump(GetCurrentProcess(), GetCurrentProcessId(), f, 0 /* MiniDumpNormal */, &info, NULL, NULL);
            DWORD err = ok ? 0 : GetLastError();
            CloseHandle(f);
            NetLog(ok ? "# CRASH: dump written: %S" : "# CRASH: dump failed (error %lu): %S", err, path);
        }
        else NetLog("# CRASH: no dump: dbghelp %s, file error %lu", dump ? "ok" : "missing", GetLastError());
    }
    return previousCrashFilter ? previousCrashFilter(e) : EXCEPTION_CONTINUE_SEARCH;
}

/* At install (13_install.c), once dir is known: history file + crash filter. */
static void NetLogStart(const wchar_t *dir)
{
    _snwprintf(historyPath, MAX_PATH, L"%s\\swh2_coop_history.log", dir);
    _snwprintf(crashDir, MAX_PATH, L"%s\\coop_logs", dir);
    if (!crashDbghelp) crashDbghelp = LoadLibraryW(L"dbghelp.dll");
    static int installed;
    if (!installed) { installed = 1; previousCrashFilter = SetUnhandledExceptionFilter(CrashFilter); }
}

void NetLog(const char *fmt, ...)
{
    if (!outPath[0]) return;
    FILE *f = _wfopen(outPath, L"a");
    if (!f) return;
    va_list a;
    va_start(a, fmt);
    if (fmt[0] == '#')
    {
        char line[1024];
        va_list b;
        va_copy(b, a);
        _vsnprintf(line, sizeof line - 1, fmt, b);
        line[sizeof line - 1] = 0;
        va_end(b);
        LogHistory(line);
    }
    vfprintf(f, fmt, a);
    va_end(a);
    fputc('\n', f);
    fclose(f);
}

const char *NetOriginName(int o)
{
    static const char *names[] = { "other", "player", "ai", "lua", "projectile", "preview", "replay" };
    return o >= 0 && o <= ORIGIN_REPLAY ? names[o] : "?";
}

/* Origin of a call from the game's return addresses (Steam-build RVAs, innermost first). Frames in the ActorSimulator itself
 * (move requests 0x38c2c0 call RequestAction) are skipped. */
int NetClassify(const DWORD *rvas, int n) { return NetClassifyReal(rvas, n, 0); }

/* real: the call is on the main tactics world, so it is no preview even with outcomesimulator.cpp on the stack (run 6:
 * enemy moves after a shot came that way, were counted as previews and never logged). */
int NetClassifyReal(const DWORD *rvas, int n, int real)
{
    for (int i = 0; i < n; i++)
    {
        DWORD r = rvas[i];
        if (r >= 0x388000 && r < 0x39e000) continue;              /* actorsimulator.cpp */
        if (r >= 0x4548e0 && r < 0x455eb0) { if (real) continue; return ORIGIN_PREVIEW; }  /* outcomesimulator.cpp */
        if (r >= 0x455eb0 && r < 0x45e000) return ORIGIN_PLAYER;   /* playerturnsimulator.cpp */
        if (r >= 0x43a000 && r < 0x43e000) return ORIGIN_AI;       /* enemyturnsimulator.cpp */
        if (r >= 0x460000 && r < 0x465000) return ORIGIN_PROJECTILE;
        if ((r >= 0x316000 && r < 0x32b000) || (r >= 0x26c000 && r < 0x272000)) return ORIGIN_LUA;
    }
    return ORIGIN_OTHER;
}

static int OriginOf(int real)
{
    void *frames[16];
    DWORD rvas[16];
    int n = RtlCaptureStackBackTrace(1, 16, frames, NULL), m = 0;
    for (int i = 0; i < n; i++)
    {
        ULONG_PTR a = (ULONG_PTR)frames[i];
        if (a > (ULONG_PTR)base && a < (ULONG_PTR)base + 0x1000000) rvas[m++] = SteamRva((DWORD)(a - (ULONG_PTR)base));
    }
    return NetClassifyReal(rvas, m, real);
}

static int Origin(void) { return OriginOf(0); }

static void Hex(char *out, const unsigned char *p, int n)
{
    static const char d[] = "0123456789abcdef";
    for (int i = 0; i < n; i++) { out[2 * i] = d[p[i] >> 4]; out[2 * i + 1] = d[p[i] & 15]; }
    out[2 * n] = 0;
}

/* Target variant -> type + flat bytes (vectors: their elements; path: the trailing 8 bytes, then the nodes). */
int NetTargetBytes(const unsigned char *t, unsigned char *out, int max, int *type)
{
    *type = (signed char)t[0x20];
    switch (*type)
    {
    case 0: return 0;
    case 1: memcpy(out, t, 8); return 8;
    case 2: case 3: memcpy(out, t, 4); return 4;
    case 4: case 5:
    {
        const unsigned char *first = *(unsigned char *const *)t, *last = *(unsigned char *const *)(t + 8);
        int extra = *type == 4 ? 8 : 0, n = (int)(last - first);
        if (n < 0 || n + extra > max || n % (*type == 4 ? 16 : 8)) return -1;
        if (extra) memcpy(out, t + 0x18, 8);
        memcpy(out + extra, first, n);
        /* Path nodes: the last 4 bytes are padding holding leftovers of a pointer (differ between game starts). */
        if (*type == 4) for (int k = 12; k < n; k += 16) memset(out + extra + k, 0, 4);
        return n + extra;
    }
    default: return -1;
    }
}

/* Inverse of NetTargetBytes; vectors point into a malloc'ed buffer the caller frees (NetFreeTarget): the game copies
 * the target (variant copy constructor), it never keeps ours. */
int NetBuildTarget(unsigned char *t, int type, const unsigned char *data, int len)
{
    memset(t, 0, TARGET_SIZE);
    t[0x20] = (unsigned char)type;
    switch (type)
    {
    case 0: return len == 0;
    case 1: if (len != 8) return 0; memcpy(t, data, 8); return 1;
    case 2: case 3: if (len != 4) return 0; memcpy(t, data, 4); return 1;
    case 4: case 5:
    {
        int extra = type == 4 ? 8 : 0, n = len - extra;
        if (n < 0 || n % (type == 4 ? 16 : 8)) return 0;
        unsigned char *buf = n ? (unsigned char *)malloc(n) : NULL;
        if (n && !buf) return 0;
        if (n) memcpy(buf, data + extra, n);
        *(unsigned char **)t = buf;
        *(unsigned char **)(t + 8) = buf + n;
        *(unsigned char **)(t + 16) = buf + n;
        if (extra) memcpy(t + 0x18, data, 8);
        return 1;
    }
    default: return 0;
    }
}

void NetFreeTarget(unsigned char *t)
{
    if (t[0x20] == 4 || t[0x20] == 5) free(*(void **)t);
    t[0x20] = 0xff;
}

static unsigned *Rng(void) { return *(unsigned **)atRngPtr; }

/* World RNG (2026-11-28): the game has one RNG, and between world steps the UI, particles and drawing turn it a
 * different number of times on every PC — a shot started with the same RNG had it different already at the first world
 * step after it, and now and then ended differently (the guest's shot hit, the host's missed). The fixed world steps
 * (HookWorldUpdate) run on their own RNG state: swapped in before each step, out after it. Wherever the log has an
 * RNG (cmd/end/spawn/scene, host and guest alike: the guest logs the synced value) the world RNG is set to it
 * (RngMark), so both games start each stretch of steps from the same state and the steps keep it the same. */
static unsigned worldRng[2];
static int worldRngSet;
/* Animation RNG (2026-11-28, CosmeticRng): the random start point of an animation (0x56529d) and the seed of a new
 * animation component (0x563700) — in the cosmetic RNG they differed on every PC, and with them the poses (lockstep,
 * HookWorldUpdate). Set from the RNG wherever the world RNG is (RngMark), so both games draw the same from there. */
static unsigned *animRng;
static void RngMark(void)
{
    unsigned *r = Rng();
    if (r) { worldRng[0] = r[0]; worldRng[1] = r[1]; worldRngSet = 1; }
    if (r && animRng)
    {
        animRng[0] = (r[0] ^ 0x2545f491u) | 1;
        animRng[1] = (r[1] ^ 0x9e3779b9u) | 1;
    }
}

/* The entity id counter of the world of sim (NULL if unreadable). */
static int *EntityCounter(void *sim)
{
    if (!sim) return NULL;
    __try
    {
        int *c = (int *)(*(char **)((char *)sim + 0x10) + 0x1c48 + 0x58);
        volatile int probe = *c;
        (void)probe;
        return c;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return NULL; }
}

static int EntityCount(void *sim)
{
    int *c = EntityCounter(sim);
    return c ? *c : -1;
}

/* RNG + entity counter to the recorded values (what the host would send). */
static void Sync(const Entry *e, void *sim)
{
    if (autoplay) return;
    unsigned *r = Rng();
    if (r && (e->z || e->w)) { r[0] = e->z; r[1] = e->w; }
    /* Only forwards: a lower counter would hand out ids of entities that still exist (crashed the game in run 2). */
    /* Actors are matched by ordinal, so a counter that ran ahead (more effects here) is no longer an error. */
    int *c = EntityCounter(sim);
    if (c && e->ent > *c) *c = e->ent;
}

static int ActorId(void *actor)
{
    __try { return **(int **)actor; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

static void ActionName(void *actor, int index, char *out, int max)
{
    out[0] = 0;
    __try
    {
        unsigned char *first = *(unsigned char **)((char *)actor + 0x50), *last = *(unsigned char **)((char *)actor + 0x58);
        if (index < 0 || index >= (last - first) / 0x38) return;
        unsigned char *s = first + index * 0x38;
        size_t len = *(size_t *)(s + 0x10), cap = *(size_t *)(s + 0x18);
        const char *p = cap >= 16 ? *(const char **)s : (const char *)s;
        if (len >= (size_t)max) len = max - 1;
        for (size_t i = 0; i < len; i++) out[i] = p[i] > ' ' && p[i] < 127 ? p[i] : '_';
        out[len] = 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { strcpy(out, "?"); }
}

/* Index of the action named name in actor's list, or -1. The host's command carries its index AND name; the lists differ
 * when the crewmate's abilities do (2026-12-06: host daisy i=13 tank_charge_hammer_01_rare, guest i=13 shifty). */
static int ActionIndexByName(void *actor, const char *name)
{
    char here[64];
    int count = 0;
    __try { count = (int)((*(unsigned char **)((char *)actor + 0x58) - *(unsigned char **)((char *)actor + 0x50)) / 0x38); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
    for (int i = 0; i < count && i < 256; i++)
    {
        ActionName(actor, i, here, sizeof here);
        if (strcmp(here, name) == 0) return i;
    }
    return -1;
}

/* All action names of actor, space separated (DIFF lines). */
static void ActionNames(void *actor, char *out, int max)
{
    char here[64];
    int count = 0, len = 0;
    out[0] = 0;
    __try { count = (int)((*(unsigned char **)((char *)actor + 0x58) - *(unsigned char **)((char *)actor + 0x50)) / 0x38); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    for (int i = 0; i < count && i < 256 && len < max - 1; i++)
    {
        ActionName(actor, i, here, sizeof here);
        len += _snprintf(out + len, max - 1 - len, "%s%d:%s", i ? " " : "", i, here);
        if (len < 0 || len >= max - 1) { len = max - 1; break; }
    }
    out[max - 1] = 0;
}

/* Actor with this id in the world of sim: same walk as IsActionsOngoing (std::list, actor embedded at node+0x18). */
static void *FindActor(void *sim, int id)
{
    __try
    {
        void *out[4] = {0};
        char *world = *(char **)((char *)sim + 0x10);
        ((ActorStorage_t)atActorStorage)(world + 0x1c48, out);
        char **head = *(char ***)((char *)out[0] + 0xd0);
        int guard = 0;
        for (char **node = (char **)*head; node != head && guard < 4096; node = (char **)*node, guard++)
        {
            void *actor = (char *)node + 0x18;
            if (ActorId(actor) == id) return actor;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return NULL;
}

static int OrdinalOf(int id)
{
    for (int i = 0; i < ordLen; i++)
        if (ordIds[i] == id) return i;
    return -1;
}

static int IdOfOrdinal(int ordinal, int fallback) { return ordinal >= 0 && ordinal < ordLen ? ordIds[ordinal] : fallback; }

/* New actors get the next ordinals, in list order. A new world (another mission) starts over. */
static void StdString(const char *s, char *out, int cap);
static void MapDefName(void *store, int id, char *out, int cap);
static int MapDefReady(void);

/* The mission's crew selection (loadout): CrewState = [world + 0x1aa8], vector +0x368..+0x370 of 0x58-byte entries,
 * persona name std::string at +0 (mission spawn 0x400240) — host and guest must deploy the same personas. */
/* Logs the persona names of a crew vector (owner + 0x368..+0x370, 0x58-byte entries, name at +0, byte +0x50 shown as *). */
static void CrewList(const char *label, const char *owner)
{
    char line[512], name[64];
    int k = _snprintf(line, sizeof line - 1, "# %s:", label);
    __try
    {
        char *at = *(char **)(owner + 0x368), *end = *(char **)(owner + 0x370);
        for (int i = 0; at < end && i < 16; at += 0x58, i++)
        {
            StdString(at, name, sizeof name);
            k += _snprintf(line + k, sizeof line - k - 1, " %s%s", name, at[0x50] ? "*" : "");
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { k += _snprintf(line + k, sizeof line - k - 1, " (unreadable)"); }
    line[sizeof line - 1] = 0;
    NetLog("%s", line);
}

static void CrewLog(void *sim)
{
    char *crew = NULL;
    __try { crew = *(char **)(*(char **)((char *)sim + 0x10) + 0x1aa8); }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (crew) CrewList("loadout", crew);
}

static void ScanActors(void *sim)
{
    if (sim != ordSim)
    {
        ordSim = sim;
        ordLen = 0;
        CrewLog(sim);
        /* Joined inside the host's mission: the host's numbering (it counts actors gone before the save too). */
        if (joinedMid && !ordSeeded && live)
        {
            /* The host writes its table when the guest (re)joins: it may still be on its way. */
            ULONGLONG until = GetTickCount64() + 2000;
            do { ReadMore(); if (ordSeedLen < 0) Sleep(20); } while (ordSeedLen < 0 && GetTickCount64() < until);
            if (ordSeedLen > 0)
            {
                ordSeeded = 1;
                memcpy(ordIds, ordSeed, ordSeedLen * sizeof ordIds[0]);
                ordLen = ordSeedLen;
                NetLog("# joined inside the host's mission: %d actor ordinals taken from the host", ordLen);
            }
            else
            {
                /* Without the host's numbering the actors here get other ordinals than at the host: every correction
                 * found "missing" actors and rejoined again (laptop test 10). Asked again; taken when it comes. */
                NetLog("# ERROR: joined inside the host's mission, but no actor table from the host yet: asked again");
                NetTcpSend("rejoin");
            }
        }
    }
    else if (joinedMid && !ordSeeded && live && ordSeedLen > 0)
    {
        ordSeeded = 1;
        memcpy(ordIds, ordSeed, ordSeedLen * sizeof ordIds[0]);
        ordLen = ordSeedLen;
        NetLog("# the host's actor table came late: %d actor ordinals taken from the host", ordLen);
    }
    __try
    {
        void *out[4] = {0};
        char *world = *(char **)((char *)sim + 0x10);
        ((ActorStorage_t)atActorStorage)(world + 0x1c48, out);
        char **head = *(char ***)((char *)out[0] + 0xd0);
        /* Actors new since the last scan, numbered in id order = creation order (the list order of actors spawned in
         * the same frame differs between runs: run 4 had 177,176,175 against 179,180). */
        int fresh[64], n = 0, guard = 0;
        for (char **node = (char **)*head; node != head && guard < MAX_ACTORS; node = (char **)*node, guard++)
        {
            int id = ActorId((char *)node + 0x18);
            if (id < 0 || OrdinalOf(id) >= 0 || n >= 64) continue;
            int k = n++;
            while (k > 0 && fresh[k - 1] > id) { fresh[k] = fresh[k - 1]; k--; }
            fresh[k] = id;
        }
        for (int i = 0; i < n && ordLen < MAX_ACTORS; i++)
        {
            ordIds[ordLen] = fresh[i];
            NetLog("actor %d o=%d f=%u", fresh[i], ordLen, frame);
            if (MapDefReady()) { char def[96]; MapDefName(world + 0x1c48, fresh[i], def, sizeof def); NetLog("# actor %d is %s", fresh[i], def); }
            ordLen++;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

/* Recorded target -> local bytes: an actor target (type 2 with to=) gets the local id of that ordinal. */
static void LocalTargetData(const Entry *e, unsigned char *data)
{
    memcpy(data, e->data, e->dataLen);
    if (e->type == 2 && e->dataLen == 4 && e->to >= 0)
    {
        int id = IdOfOrdinal(e->to, *(int *)e->data);
        memcpy(data, &id, 4);
    }
}

static void OwnAimHold(int id);

/* Guest: one command to the host (see "Guest commands"); 0 = not connected. */
static int SendCommand(int ao, int index, int type, const unsigned char *data, int len, int to, int flag, const char *name)
{
    static char hex[2 * (MAX_VEC_BYTES + 8) + 1], line[2 * (MAX_VEC_BYTES + 8) + 128];
    if (gaveUp) { NetLog("# out of step with the host: command %s of actor ordinal %d not sent", name, ao); return 0; }
    Hex(hex, data, len);
    /* n= last: the host resolves the action by name (the crewmate's action lists can differ between the games). */
    sprintf(line, "gcmd ao=%d i=%d t=%d:%s to=%d fl=%d f=%u n=%.60s", ao, index, type, hex, to, flag, frame, name && name[0] && !strchr(name, ' ') ? name : "?");
    if (!NetTcpSend(line)) { NetLog("# not connected: command %s of actor ordinal %d not sent to the host", name, ao); return 0; }
    if (!pending) { pendingFrame = frame; pendingAt = frame; pendingSentAt = GetTickCount64(); }
    pending++;
    NetLog("# to host: %s %s", name, line);
    if (type == 3 && (strstr(name, "shoot") || strstr(name, "shot"))) OwnAimHold(IdOfOrdinal(ao, -1));   /* the weapon's own shots: a grenade's aim is another weapon */
    return 1;
}

/* Guest: asks the host to end the turn (once per turn). */
static void SendEnd(const char *why)
{
    if (endAskedFor == endsArrived || gaveUp) return;
    char line[64];
    sprintf(line, "gend n=%d", endsArrived);
    if (!NetTcpSend(line)) { NetLog("# not connected: turn end not sent to the host"); return; }
    endAskedFor = endsArrived;
    NetLog("# to host: %s (%s)", line, why);
}

static void *FactionDoneObject(void *sim)
{
    __try
    {
        int slot = *(int *)atFactionDoneTypeId;
        char *sims = *(char **)((char *)sim + 8);
        if (slot < 0 || slot > 256 || !sims) return NULL;
        return *(void **)(sims + 8 + slot * 8);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return NULL; }
}

/* The faction whose turn it is: turn state [+0x08..] faction names (MSVC std::string, 32 bytes: inline text or pointer,
 * size +0x10, capacity +0x18), [+0x20] the current one's index. */
static const char *FactionName(void *sim)   /* "" between two factions */
{
    static char name[32];
    name[0] = 0;
    __try
    {
        char *turn = sim ? (char *)FactionDoneObject(sim) : NULL, *state = turn ? *(char **)(turn + 0x18) : NULL;
        if (!state) return name;
        int i = *(int *)(state + 0x20);
        char **v = (char **)(state + 8);
        if (i < 0 || i >= (v[1] - v[0]) / 32) return name;
        char *s = v[0] + i * 32;
        unsigned long long size = *(unsigned long long *)(s + 0x10), cap = *(unsigned long long *)(s + 0x18);
        if (size < sizeof name) { memcpy(name, cap >= 16 ? *(char **)s : s, size); name[size] = 0; }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { name[0] = 0; }
    return name;
}
static int FactionIs(void *sim, const char *name) { return strcmp(FactionName(sim), name) == 0; }
#define AI_TURN(sim) (aiCrew && me && FactionIs(sim, "townsfolk"))   /* the AI crew's turn in a network game */

/* A faction's turn is on (the turn state's index is set: not between two factions / before the first). */
static int TurnBegun(void *sim)
{
    __try
    {
        char *turn = sim ? (char *)FactionDoneObject(sim) : NULL, *state = turn ? *(char **)(turn + 0x18) : NULL;
        return state && *(int *)(state + 0x20) >= 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static int Busy(void *sim)
{
    __try { return ((IsActionsOngoing_t)atIsActionsOngoing)(sim) != 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 1; }
}

/* ---- the other player's aim: its crewmate raises the weapon and shows the sight line ----
 * Aiming is a mode of TacticsTargetUI: every UI frame it runs 0x608da0(ui, float *dt, AimState *s = ui + 0x20)
 * (ui + 0xfc actor id, + 0x100 action index; s + 0x6d angle valid, s + 0xc8 sight line shown). The aim angle lives in
 * the actor: + 0xe0 (shown, with the sway) and + 0xe4 (where the stick / mouse points); the sight line is a trace
 * projectile held by the actor (shared_ptr at + 0xf8): 0x376e30 makes it if there is none, 0x377290 points it along
 * + 0xe0 — what the UI does every frame for the selected crewmate, and charging enemies (modifier
 * ShowActorProjectileTrace, 0x3ba750) do for one that isn't selected.
 * The player's own aim is sent ~15 times a second (host: "aim ..." lines in its log, the guest reads them with it;
 * guest: "gaim ..." to the host), "off" when the aim mode is left:
 *   aim ao=<actor ordinal> i=<action index> a=<angle +0xe0> b=<angle +0xe4> s=<sight line shown> v=<angle valid>
 *   aim ao=<actor ordinal> off
 * The other game sets the angles of that crewmate, the "aim" animation input and the sight line — only while its world
 * is idle and (guest) has played everything the host sent before, and takes it all down when a command of that actor
 * starts. Not synchronized: the actor's facing (aiming behind turns it around: the angle is relative to the facing). */
typedef void (*AimUpdate_t)(void *ui, float *dt, void *state);
typedef void *(*Store_t)(void *components);
typedef void *(*Component_t)(void *storage, int id);
typedef void *(*WeaponDef_t)(void *unused, void *name);
typedef ULONG_PTR (*MapFind_t)(void *map, void *view);
typedef void *(*TraceMake_t)(void *body, void *actor, void *weapon, void *action, float a);
typedef void (*TraceAim_t)(void *body, void *actor, void *trace, float a, unsigned char valid);
typedef void (*PtrReset_t)(void *sharedPtr);
typedef void (*AnimInput_t)(void *unused, void *anim, void *view, unsigned char on);
#define RVA_AimUpdate 0x608da0
#define RVA_ActorStore 0x124a70    /* (world + 0x1c48) -> actor storage */
#define RVA_BodyStore 0xd2580      /* (world + 0x1c48) -> storage of the component the sight line code gets first */
#define RVA_AnimStore 0x27ee00     /* (world + 0x1c48) -> animation storage */
#define RVA_Component 0xcdc90      /* (storage, id) -> component or NULL */
#define RVA_WeaponDef 0x11ba20     /* (-, std::string *weapon name: actor + 0x288, or + 0x268 when that is empty) */
#define RVA_ActionMap 0xeb07c0     /* action definitions by name: find 0xbad10(map, string_view *) -> index */
#define RVA_ActionMapEnd 0xeb07d8
#define RVA_ActionMapIdx 0xeb07e8  /* entries of 40 bytes, value index at + 0x20 */
#define RVA_ActionDefs 0xeb07a8    /* value index * 2 -> definition */
#define RVA_MapFind 0xbad10
#define RVA_TraceMake 0x376e30
#define RVA_TraceSystem 0x27ec60   /* (world) -> the system the trace code wants first: what the modifier passes */
#define RVA_TraceAim 0x377290
#define RVA_PtrReset 0x18d8f0
#define RVA_AnimInput 0x565890
#define AIM_SEND_MS 40   /* 25 a second (~1.5 KB/s); the other game glides between them (AIM_GLIDE) */
#define AIM_GLIDE 0.3f   /* share of the way to the last received angle the shown one goes per frame */
#define AIM_OFF_MS 200

static AimUpdate_t realAimUpdate;
static char *atActorStore, *atBodyStore, *atAnimStore, *atComponent, *atWeaponDef, *atMapFind, *atTraceMake, *atTraceAim,
            *atPtrReset, *atAnimInput, *atActionMap, *atActionMapEnd, *atActionMapIdx, *atActionDefs, *atTraceSystem;
typedef struct { const char *p; size_t n; } View;
