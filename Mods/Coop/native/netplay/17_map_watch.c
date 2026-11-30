/* World map field watcher (tests only, docs/MULTIPLAYER_MAP.md P0.1): with the map probe on, finds every component of
 * the player ship (any EntityComponentTable, not only WorldMap*) plus the map scene and simulator objects, and every
 * WATCH_MS logs the 4-byte words that changed (as float and int) - shows velocity/target fields while sailing and the
 * day clock. Capped at WATCH_LINES lines per map entry. */

#define WATCH_MS 250
#define WATCH_LINES 4000
#define WATCH_COMP 0x100     /* bytes watched per component (node + 0x18 = component, shared header first) */
#define WATCH_OBJ 0x1000     /* bytes watched of the scene / simulator */
#define WATCH_MAX 48

typedef struct { const char *name; char *at; int size; unsigned char old[WATCH_OBJ]; } WatchArea;
static WatchArea watch[WATCH_MAX];
static int watchCount, watchLines;
static ULONGLONG watchNext;

static void WatchAdd(const char *name, char *at, int size)
{
    if (watchCount >= WATCH_MAX || !MapRead(at, watch[watchCount].old, size)) return;
    watch[watchCount].name = name;
    watch[watchCount].at = at;
    watch[watchCount].size = size;
    fprintf(probeLog, "  watch %s at %p (%#x bytes)\n", name, at, size);
    watchCount++;
}

/* Called on map entry with the scene: collect the player's components. */
static void WatchStart(char *sim, char *scene, int player)
{
    ULONG_PTR tables;
    watchCount = 0;
    watchLines = 0;
    watchNext = 0;
    WatchAdd("sim", sim, WATCH_OBJ);
    WatchAdd("scene", scene, WATCH_OBJ);
    if (!MapRead(scene + 0xc90, &tables, 8)) return;
    for (int i = 0; i < 400; i++)
    {
        ULONG_PTR t, head, node;
        size_t size = 0;
        if (!MapRead((char *)tables + 8 * i, &t, 8)) break;
        const char *cls = t ? MapClassOf((void *)t) : NULL;
        if (!cls || !strstr(cls, "EntityComponentTable")) continue;
        MapRead((char *)t + 0xd8, &size, 8);
        if (!MapRead((char *)t + 0xd0, &head, 8) || !MapRead((void *)head, &node, 8)) continue;
        for (size_t n = 0; n < size && n < 20000 && node && node != head; n++)
        {
            int id = 0;
            MapRead((char *)node + 0x10, &id, 4);
            if (id == player) { WatchAdd(cls, (char *)node + 0x18, WATCH_COMP); break; }
            if (!MapRead((void *)node, &node, 8)) break;
        }
    }
    fflush(probeLog);
}

static void WatchStop(void) { watchCount = 0; }

static void WatchTick(void)
{
    ULONGLONG now = GetTickCount64();
    if (!watchCount || watchLines >= WATCH_LINES || now < watchNext) return;
    watchNext = now + WATCH_MS;
    for (int a = 0; a < watchCount; a++)
    {
        WatchArea *w = &watch[a];
        unsigned char cur[WATCH_OBJ];
        if (!MapRead(w->at, cur, w->size)) continue;
        for (int off = 0; off < w->size; off += 4)
        {
            if (!memcmp(cur + off, w->old + off, 4)) continue;
            float f0, f1;
            int i0, i1;
            memcpy(&f0, w->old + off, 4); memcpy(&f1, cur + off, 4);
            memcpy(&i0, w->old + off, 4); memcpy(&i1, cur + off, 4);
            fprintf(probeLog, "%llu w %s +%03x %g -> %g (%d -> %d)\n", now - probeStart, w->name, off, f0, f1, i0, i1);
            if (++watchLines >= WATCH_LINES) { fprintf(probeLog, "# watch: line cap\n"); break; }
        }
        memcpy(w->old, cur, w->size);
        if (watchLines >= WATCH_LINES) break;
    }
    fflush(probeLog);
}
