/* Guest progression ops on the world map (docs/MULTIPLAYER_MAP.md P5 stage 3). Whitelisted campaign commits - equip
 * utility, vendor buy, sell - run on the host only: the guest's hook swallows its own UI call and sends "gop <seq> <op>"
 * (TCP); the host runs the op (GopHostPump: a map frame, or a shop / bar / submarine frame - GopSceneTick), logs "op <n> <op>" and both games apply that line through the
 * same game function (GopApply; gopApplying keeps the hooks out of it). The host's own UI commits run locally and log the
 * same line. Refused (a persona the owners map gives the host, no money; unmapped ones are open to both): "gopfail <seq> <why>" in the host's log, nothing applied.
 * Crewmate ops (equipu, equipw, cog) are idempotent: the guest also runs its own one at once (its UI redraws as usual)
 * and the host's op line repeats it harmlessly; buy / sell stay host-first. A host refusal leaves the guest's copy
 * different until the map digest repairs it.
 * Ops (one token each, no spaces):  equipu <persona> <slot> <item>  |  buy <type> <name> <price> <count> <extra>  |
 * sell <id>  |  equipw <persona> <item>  |  cog <persona> <cog> <1 on|0 off>.  equipw = weapon (the weapon decides the job): replica of the commit inside the
 * loadout UI's 0x197b70 (inventory check 0xdb280(inv, item, 1), 0x142c10 takes the item off every crewmate, crew entry
 * + 0x20 = item, 0x55b790 refreshes the persona). sell <id>.  buy = AddItem(campaign, &out, entry) + TakeMoney(price) with the vendor's entry (vendor + 8, same layout as an
 * inventory entry: int id, int type, std::string name, int count, int extra) and price at vendor + 0x38 (0x425510).
 * cog = replica of the cog UI (0x1a7e03): rec = 0x116800(CrewState + 0x7e0, &persona view) (find-or-create in a map
 * persona -> cog record; key std::string at rec - 0x20), cog set = rec + 0x90 (open addressing: [+0x18] = end index,
 * [+0x28] = 32-byte std::string slots), find 0xdfa10(set, &view) -> index, insert 0xdcc30(set, &out, &view), erase
 * 0xdf610(set, index), then 0x55b790. Nothing else changes (cog points are derived from the set).
 * The vendor's own stock bookkeeping is not repeated (neither game runs it for a guest buy).
 * Campaign: gopCampaign, taken on every map frame; in a bar / shop / submarine frame from that scene's own context. The
 * campaign object (0xd4210(ctx)) is a 0x30-byte wrapper the game builds with every scene's ctx (ctx initializers
 * 0x47e720 / 0x6d1c50, wrapper ctor 0x13f360: +0x10 shared persistent data, +0x18 wallet, +0x20 = scene + 0x128): the
 * map's wrapper is dead in the shop (every op there faulted, the guest's game hung after a faulted buy). */

#define RVA_EquipU 0x142f30
#define RVA_VendorBuy 0x425518     /* after the entry's "test dl, dl; je": dl is set here */
#define RVA_RemoveItem 0x13fca0
#define RVA_AddItem 0x13f410
#define RVA_TakeMoney 0x141f50
#define RVA_SellPrice 0x140920   /* (campaign, inventory entry): GiveMoney(sell price), returns it; the UI calls it before RemoveItem */
#define RVA_EquipW 0x197b70      /* (loadout ui, &persona view, item, x): loadout UI's weapon pick; commit inline at 0x197c6b..0x197cb0 */
#define RVA_InvFind 0xdb280      /* (inventory = CrewState + 0x260, item, kind 1 weapon / 2 utility): entry or NULL */
#define RVA_UnequipAll 0x142c10  /* (campaign, item): item off every crewmate's weapon / utility slots */
#define RVA_RefreshCrew 0x55b790 /* (CrewState, &persona view) */
#define RVA_CogRec 0x116800      /* (CrewState + 0x7e0, &persona view): the persona's cog record, created if missing */
#define RVA_CogFind 0xdfa10      /* (set, &name view): slot index, == [set + 0x18] if absent */
#define RVA_CogInsert 0xdcc30    /* (set, &out, &name view): generic string-set insert, hooked for the UI's call only */
#define RVA_CogErase 0xdf610     /* (set, index): same, erase */
#define RVA_EquipHat 0xdac10     /* (CrewState + 0x260, &persona view, &hat view): hat = std::string at roster entry + 0x30; no-op if equal */
#define GOP_OP 160
#define GOP_TEST_MAX 8
#define GOP_TEST_GAP_MS 3000
#define RVA_CtxInitA 0x47e720   /* (ctx, scene, data, x): stores the campaign wrapper in ctx's service slot */
#define RVA_CtxInitB 0x6d1c50   /* the other scene kind, same */

typedef ULONG_PTR (*GopEquipU_t)(void *campaign, const void *persona, int slot, int item);
typedef void (*GopEquipHat_t)(void *inventory, const void *persona, const void *hat);
typedef ULONG_PTR (*GopBuy_t)(void *vendor, ULONG_PTR flag);
typedef ULONG_PTR (*GopRemove_t)(void *campaign, int id);
typedef ULONG_PTR (*GopAddItem_t)(void *campaign, void *out, const void *entry);
typedef ULONG_PTR (*GopTakeMoney_t)(void *campaign, int amount);
typedef int (*GopSellPrice_t)(void *campaign, const void *entry);
typedef ULONG_PTR (*GopEquipW_t)(void *ui, const void *persona, int item, void *x);
typedef void *(*GopInvFind_t)(void *inventory, int item, int kind);
typedef ULONG_PTR (*GopUnequipAll_t)(void *campaign, int item);
typedef ULONG_PTR (*GopRefreshCrew_t)(void *crewState, const void *persona);
typedef char *(*GopCogRec_t)(void *table, const void *persona);
typedef size_t (*GopCogFind_t)(void *set, const void *name);
typedef ULONG_PTR (*GopCogInsert_t)(void *set, void *out, const void *name);
typedef ULONG_PTR (*GopCogErase_t)(void *set, size_t index);
static int GopPersUp(char *campaign, const char *op, int check, char *why);   /* 24_gop_progress.c */
static void GopProgressInstall(void);
static void MapNotice(const char *op);   /* 28_map_status.c: "partner did X" on the map label */

typedef ULONG_PTR (*GopCtxInit_t)(char *ctx, void *scene, void *data, void *x);
static GopCtxInit_t realCtxInitA, realCtxInitB;
static char *gopSceneCtx;   /* newest scene context: the running scene's (bar, shop, submarine) */
static GopEquipU_t realEquipU;
static GopEquipHat_t realEquipHat;
static GopBuy_t realBuy;
static GopRemove_t realRemove;
static GopSellPrice_t realSellPrice;
static GopAddItem_t gopAddItem;
static GopTakeMoney_t gopTakeMoney;
static GopEquipW_t realEquipW;
static GopInvFind_t gopInvFind;
static GopUnequipAll_t gopUnequipAll;
static GopRefreshCrew_t gopRefreshCrew;
static GopCogRec_t gopCogRec;
static GopCogFind_t gopCogFind;
static GopCogInsert_t realCogInsert;
static GopCogErase_t realCogErase;
static int gopApplying;              /* this game runs an op itself: the hooks pass through and log nothing */
static int gopSeq;                   /* guest: seq of the ops sent */
static int gopOpSeq;                 /* host: seq of the ops logged */
#define GOP_ANSWER_MS 3000
static char gopPending[GOP_OP];      /* guest: last op sent, until the host's op / gopfail for it (a repeated click is dropped) */
static ULONGLONG gopPendingAt;
#define GOP_HELD_MAX 32
static char gopHeld[GOP_HELD_MAX][GOP_OP];   /* guest: ops that arrived with no campaign known yet, run on the next map frame */
static char gopTest[GOP_TEST_MAX][GOP_OP];   /* tests: ops the guest sends once the first map digest is equal */
static int gopTestLen, gopTestNext;
static ULONGLONG gopTestAt;

static DWORD GopCaller(void *ret) { return (DWORD)SteamRva((DWORD)((char *)ret - base)); }

/* The UI's commit calls (return addresses, Steam RVAs, probe run 1 and 2 of the stage 1 notes). */
static int GopIsUi(DWORD from, const DWORD *list, int n)
{
    for (int i = 0; i < n; i++) if (list[i] == from) return 1;
    return 0;
}
static const DWORD gopEquipCallers[] = { 0x1b15f9, 0x183ebf };
static const DWORD gopEquipWCallers[] = { 0x19754e, 0x19e347 };
static const DWORD gopHatCallers[] = { 0x183f87, 0x1b16e3 };   /* G: crew-screen siblings of the EquipUtility callers (0x183f10 / 0x1b1630); other callers logged */
static const DWORD gopSellCallers[] = { 0x1951b5, 0x1b3a56 };        /* RemoveItem from the shop sell UIs 0x194f20 / 0x1b3940 */
static const DWORD gopSellPriceCallers[] = { 0x1951a9, 0x1b3a3e };   /* their SellPrice calls, just before */
#define GOP_COG_INSERT_CALLER 0x1a8209   /* the cog UI's insert (turn on) */
#define GOP_COG_ERASE_CALLER 0x1a7fb2    /* its erase (turn off) */

/* Inventory entry with this id (layout: DigestInventory, 22_map_digest.c), NULL if none. */
static char *GopInventoryEntry(char *campaign, int id)
{
    char *state = NULL, *at = NULL, *end = NULL;
    if (!MapRead(campaign + 0x10, &state, 8) || !state) return NULL;
    if (!MapRead(state + 0x260 + 0x28, &at, 8) || !MapRead(state + 0x260 + 0x30, &end, 8) || end < at || (end - at) % 0x30) return NULL;
    for (; at < end; at += 0x30)
    {
        int entryId;
        if (MapRead(at, &entryId, 4) && entryId == id) return at;
    }
    return NULL;
}

/* Roster entry (CrewState + 0x368/+ 0x370, 0x58 bytes, persona std::string at + 0, weapon id at + 0x20) of a persona, NULL if none. */
static char *GopCrewEntry(char *campaign, const char *persona)
{
    char *crew = NULL, *at = NULL, *end = NULL, name[MISSION_STR];
    if (!campaign || !MapRead(campaign + 0x10, &crew, 8) || !crew) return NULL;
    if (!MapRead(crew + 0x368, &at, 8) || !MapRead(crew + 0x370, &end, 8) || end < at || (end - at) % 0x58 || end - at > 0x58 * 64) return NULL;
    for (; at < end; at += 0x58)
        if (MissionStr(at, name) && strcmp(name, persona) == 0) return at;
    return NULL;
}

/* Runs one op on this game's campaign. 0 = refused/failed, why says. Calls the originals (the trampolines). */
static int GopRun(char *campaign, const char *op, int check, char *why)
{
    char persona[64], name[MISSION_STR];
    int slot, item, id, type, price, count, extra;
    why[0] = 0;
    if (!campaign) { strcpy(why, "no campaign"); return 0; }
    if (sscanf(op, "equipu %63s %d %d", persona, &slot, &item) == 3)
    {
        if (!realEquipU) { strcpy(why, "not hooked"); return 0; }
        if (check && MappedOwner(persona) == 1) { sprintf(why, "persona %.40s is the host's", persona); return 0; }
        struct { const char *text; size_t len; } p = { persona, strlen(persona) };
        gopApplying = 1;
        __try { realEquipU(campaign, &p, slot, item); } __except (EXCEPTION_EXECUTE_HANDLER) { strcpy(why, "equip faulted"); }
        gopApplying = 0;
        return !why[0];
    }
    if (sscanf(op, "equipw %63s %d", persona, &item) == 2)
    {
        if (!gopInvFind || !gopUnequipAll || !gopRefreshCrew) { strcpy(why, "not mapped"); return 0; }
        if (check && MappedOwner(persona) == 1) { sprintf(why, "persona %.40s is the host's", persona); return 0; }
        char *entry = GopCrewEntry(campaign, persona), *crew = NULL;
        int now = 0;
        if (!entry || !MapRead(entry + 0x20, &now, 4)) { sprintf(why, "no crewmate %.40s", persona); return 0; }
        if (now == item) return 1;
        MapRead(campaign + 0x10, &crew, 8);
        struct { const char *text; size_t len; } p = { persona, strlen(persona) };
        gopApplying = 1;
        __try
        {
            if (!gopInvFind(crew + 0x260, item, 1)) sprintf(why, "no weapon %d", item);
            else { gopUnequipAll(campaign, item); *(int *)(entry + 0x20) = item; gopRefreshCrew(crew, &p); }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { strcpy(why, "equipw faulted"); }
        gopApplying = 0;
        return !why[0];
    }
    if (sscanf(op, "hat %63s %127s", persona, name) == 2)
    {
        if (!realEquipHat) { strcpy(why, "not hooked"); return 0; }
        if (check && MappedOwner(persona) == 1) { sprintf(why, "persona %.40s is the host's", persona); return 0; }
        char *crew = NULL;
        if (!GopCrewEntry(campaign, persona) || !MapRead(campaign + 0x10, &crew, 8) || !crew) { sprintf(why, "no crewmate %.40s", persona); return 0; }
        struct { const char *text; size_t len; } p = { persona, strlen(persona) }, h = { name, strlen(name) };
        gopApplying = 1;
        __try { realEquipHat(crew + 0x260, &p, &h); } __except (EXCEPTION_EXECUTE_HANDLER) { strcpy(why, "hat faulted"); }
        gopApplying = 0;
        return !why[0];
    }
    if (sscanf(op, "cog %63s %127s %d", persona, name, &count) == 3)
    {
        if (!gopCogRec || !gopCogFind || !realCogInsert || !realCogErase || !gopRefreshCrew) { strcpy(why, "not mapped"); return 0; }
        if (check && MappedOwner(persona) == 1) { sprintf(why, "persona %.40s is the host's", persona); return 0; }
        char *crew = NULL;
        if (!GopCrewEntry(campaign, persona) || !MapRead(campaign + 0x10, &crew, 8)) { sprintf(why, "no crewmate %.40s", persona); return 0; }
        struct { const char *text; size_t len; } p = { persona, strlen(persona) }, c = { name, strlen(name) };
        gopApplying = 1;
        __try
        {
            char *set = gopCogRec(crew + 0x7e0, &p) + 0x90, out[32];
            size_t at = gopCogFind(set, &c);
            if (count && at == *(size_t *)(set + 0x18)) realCogInsert(set, out, &c);
            else if (!count && at != *(size_t *)(set + 0x18)) realCogErase(set, at);
            gopRefreshCrew(crew, &p);
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { strcpy(why, "cog faulted"); }
        gopApplying = 0;
        return !why[0];
    }
    if (sscanf(op, "buy %d %127s %d %d %d", &type, name, &price, &count, &extra) == 5)
    {
        if (!gopAddItem || !gopTakeMoney) { strcpy(why, "not mapped"); return 0; }
        /* count 0 is normal: vendor utility entries carry 0 (play test 2026-12-05) */
        if (check && (price < 0 || count < 0)) { strcpy(why, "bad price/count"); return 0; }
        if (check && DigestMoney(campaign) < price) { strcpy(why, "not enough money"); return 0; }
        char entry[0x30], out[64];
        size_t len = strlen(name);
        memset(entry, 0, sizeof entry);
        memset(out, 0, sizeof out);
        *(int *)(entry + 4) = type;
        *(int *)(entry + 0x28) = count;
        *(int *)(entry + 0x2c) = extra;
        if (len < 16) memcpy(entry + 8, name, len + 1);
        else
        {
            DWORD newRva = ExeRva(RVA_OpNew);   /* the game's heap: it may move and free the string */
            char *heap = newRva ? (char *)((OpNew_t)(base + newRva))(len + 1) : NULL;
            if (!heap) { strcpy(why, "out of memory"); return 0; }
            memcpy(heap, name, len + 1);
            *(char **)(entry + 8) = heap;
        }
        *(size_t *)(entry + 0x18) = len;
        *(size_t *)(entry + 0x20) = len < 16 ? 15 : len;
        gopApplying = 1;
        __try { gopAddItem(campaign, out, entry); gopTakeMoney(campaign, price); } __except (EXCEPTION_EXECUTE_HANDLER) { strcpy(why, "buy faulted"); }
        gopApplying = 0;
        return !why[0];
    }
    if (sscanf(op, "sell %d", &id) == 1)
    {
        if (!realRemove || !realSellPrice) { strcpy(why, "not hooked"); return 0; }
        char *entry = GopInventoryEntry(campaign, id);
        if (!entry) { sprintf(why, "no item %d", id); return 0; }
        gopApplying = 1;
        __try { realSellPrice(campaign, entry); realRemove(campaign, id); } __except (EXCEPTION_EXECUTE_HANDLER) { strcpy(why, "sell faulted"); }
        gopApplying = 0;
        return !why[0];
    }
    if (strncmp(op, "persup ", 7) == 0) return GopPersUp(campaign, op, check, why);
    strcpy(why, "unknown op");
    return 0;
}

/* Guest: the op goes to the host. Own check first (a refused one never leaves): 0 = refused here. */
static int GopSend(const char *op)
{
    char line[GOP_OP + 32], persona[64];
    int slot, item;
    if ((sscanf(op, "equipu %63s %d %d", persona, &slot, &item) == 3 || sscanf(op, "equipw %63s %d", persona, &item) == 2 || sscanf(op, "cog %63s", persona) == 1 || sscanf(op, "persup %63s", persona) == 1 || sscanf(op, "hat %63s", persona) == 1) && MappedOwner(persona) == 1)
    {
        NetLog("# gop refused: %.40s is the host's crewmate", persona);
        return 0;
    }
    /* repeated click on a buy / sell; crewmate ops always go (the guest already ran them) */
    if ((strncmp(op, "buy ", 4) == 0 || strncmp(op, "sell ", 5) == 0 || strncmp(op, "persup ", 7) == 0) && gopPending[0] && strcmp(gopPending, op) == 0 && GetTickCount64() - gopPendingAt < GOP_ANSWER_MS)
    {
        NetLog("# gop dropped: %s (the same one is still on its way to the host)", op);
        return 0;
    }
    _snprintf(line, sizeof line - 1, "gop %d %s", ++gopSeq, op);
    line[sizeof line - 1] = 0;
    strncpy(gopPending, op, GOP_OP - 1);
    gopPendingAt = GetTickCount64();
    if (NetTcpSend(line)) NetLog("# gop sent: %s", line + 4);
    else NetLog("# ERROR: gop not sent (no connection): %s", op);
    return 1;
}

/* Host: a commit of its own UI is logged for the guest to apply. */
static void GopLogLocal(const char *op)
{
    if (me == 1 && hosting && !gopApplying) NetLog("op %d %s", ++gopOpSeq, op);
}

static int GopGuestInterceptsNow(void)
{
    return me == 2 && !gopApplying && mapDigestSeen && NetTcpState() == NET_TCP_CONNECTED;
}

/* String view argument ({char *text, size_t len}) as one token shorter than size, or empty. */
static int GopView(const void *arg, char *out, size_t size)
{
    const char *text = NULL;
    size_t len = 0;
    out[0] = 0;
    if (!MapRead(arg, &text, 8) || !MapRead((const char *)arg + 8, &len, 8) || len == 0 || len >= size || !MapRead(text, out, len)) return 0;
    out[len] = 0;
    for (size_t i = 0; i < len; i++) if ((unsigned char)out[i] <= ' ') return 0;
    return 1;
}

/* Persona of an EquipUtility argument. */
static int GopPersona(const void *arg, char *out) { return GopView(arg, out, 48); }

static ULONG_PTR HookEquipU(void *campaign, const void *persona, int slot, int item)
{
    DWORD from = GopCaller(_ReturnAddress());
    char who[48], op[GOP_OP];
    int ui = me && !gopApplying && GopIsUi(from, gopEquipCallers, 2) && GopPersona(persona, who);
    if (ui) { _snprintf(op, sizeof op, "equipu %s %d %d", who, slot, item); op[sizeof op - 1] = 0; }
    if (ui && GopGuestInterceptsNow() && !GopSend(op)) return 0;
    ULONG_PTR r = realEquipU(campaign, persona, slot, item);
    if (ui) GopLogLocal(op);
    return r;
}

/* Hat pick in the crew UI. Hat ids with whitespace stay local (op lines are whitespace-split). */
static void HookEquipHat(void *inventory, const void *persona, const void *hat)
{
    DWORD from = GopCaller(_ReturnAddress());
    char who[48], name[MISSION_STR], op[GOP_OP];
    int ui = me && !gopApplying && GopIsUi(from, gopHatCallers, 2) && GopPersona(persona, who) && GopView(hat, name, sizeof name) && !strpbrk(name, " 	");
    if (me && !gopApplying && !ui)
    {
        static DWORD told[8];
        int k = 0;
        while (k < 8 && told[k] && told[k] != from) k++;
        if (k < 8 && !told[k]) { told[k] = from; NetLog("# gop: hat set from %x (not a known UI call, not shared)", from); }
    }
    if (ui) { _snprintf(op, sizeof op, "hat %s %s", who, name); op[sizeof op - 1] = 0; }
    if (ui && me == 2 && !GopGuestInterceptsNow()) NetLog("# gop: %s stays here (map digest %d, connection %d)", op, mapDigestSeen, NetTcpState());
    if (ui && GopGuestInterceptsNow() && !GopSend(op)) return;
    realEquipHat(inventory, persona, hat);
    if (ui) GopLogLocal(op);
}

/* Weapon pick in the loadout UI. Guest: op to the host and run here; refused here = the original runs with the current
 * weapon (its commit sees no change and is skipped; the UI refresh after it still runs). */
static ULONG_PTR HookEquipW(void *ui, const void *persona, int item, void *x)
{
    char who[48], op[GOP_OP];
    int fromUi = me && !gopApplying && item && GopIsUi(GopCaller(_ReturnAddress()), gopEquipWCallers, 2) && GopPersona(persona, who);
    if (fromUi) { _snprintf(op, sizeof op, "equipw %s %d", who, item); op[sizeof op - 1] = 0; }
    if (fromUi && GopGuestInterceptsNow())
    {
        char *entry = GopCrewEntry(gopCampaign, who);
        int now = 0;
        if (!entry || !MapRead(entry + 0x20, &now, 4) || now != item)
            if (!GopSend(op) && now) return realEquipW(ui, persona, now, x);
    }
    char *entry = fromUi ? GopCrewEntry(gopCampaign, who) : NULL;
    int before = 0, after = 0;
    if (entry) MapRead(entry + 0x20, &before, 4);
    ULONG_PTR r = realEquipW(ui, persona, item, x);
    if (entry && MapRead(entry + 0x20, &after, 4) && after != before) GopLogLocal(op);
    return r;
}

/* Persona owning a cog set (the key in front of its record), checked by looking the record up again. */
static int GopCogPersona(char *set, char *who)
{
    char *crew = NULL, *rec = NULL;
    if (!gopCogRec || !gopCampaign || !MapRead(gopCampaign + 0x10, &crew, 8) || !crew || !MissionStr(set - 0x90 - 0x20, who)) return 0;
    struct { const char *text; size_t len; } p = { who, strlen(who) };
    __try { rec = gopCogRec(crew + 0x7e0, &p); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return rec + 0x90 == set;
}

static void GopCogOp(char *op, const char *who, const char *cog, int on)
{
    _snprintf(op, GOP_OP, "cog %s %s %d", who, cog, on);
    op[GOP_OP - 1] = 0;
}

/* Cog toggles of the job UI. Guest: op to the host and run here; refused here = the set stays as it is (the UI's
 * refresh after it still runs; the UI ignores both results). */
static ULONG_PTR HookCogInsert(char *set, void *out, const void *name)
{
    char who[MISSION_STR], cog[64], op[GOP_OP];
    if (!me || gopApplying || GopCaller(_ReturnAddress()) != GOP_COG_INSERT_CALLER || !GopView(name, cog, sizeof cog) || !GopCogPersona(set, who))
        return realCogInsert(set, out, name);
    GopCogOp(op, who, cog, 1);
    if (GopGuestInterceptsNow() && !GopSend(op)) return (ULONG_PTR)out;
    ULONG_PTR r = realCogInsert(set, out, name);
    GopLogLocal(op);
    return r;
}

static ULONG_PTR HookCogErase(char *set, size_t index)
{
    char who[MISSION_STR], cog[MISSION_STR], op[GOP_OP], *cogSlots = NULL;
    if (!me || gopApplying || GopCaller(_ReturnAddress()) != GOP_COG_ERASE_CALLER || !MapRead(set + 0x28, &cogSlots, 8) || !cogSlots
        || !MissionStr(cogSlots + index * 32, cog) || strlen(cog) >= 64 || !GopCogPersona(set, who))
        return realCogErase(set, index);
    GopCogOp(op, who, cog, 0);
    if (GopGuestInterceptsNow() && !GopSend(op)) return 0;
    ULONG_PTR r = realCogErase(set, index);
    GopLogLocal(op);
    return r;
}

static ULONG_PTR HookVendorBuy(void *vendor, ULONG_PTR flag)
{
    char name[MISSION_STR], op[GOP_OP];
    int type = 0, count = 0, extra = 0, price = 0;
    int ui = me && !gopApplying && MapRead((char *)vendor + 8 + 4, &type, 4) && MapRead((char *)vendor + 8 + 0x28, &count, 4) &&
         MapRead((char *)vendor + 8 + 0x2c, &extra, 4) && MapRead((char *)vendor + 0x38, &price, 4) && MissionStr((char *)vendor + 8 + 8, name);
    for (size_t i = 0; ui && name[i]; i++) if ((unsigned char)name[i] <= ' ') ui = 0;   /* one token; the original runs locally */
    if (ui) { _snprintf(op, sizeof op, "buy %d %s %d %d %d", type, name, price, count, extra); op[sizeof op - 1] = 0; }
    if (ui && GopGuestInterceptsNow()) { GopSend(op); return 0; }
    ULONG_PTR r = realBuy(vendor, flag);
    if (ui) GopLogLocal(op);
    return r;
}

/* The guest's sell UI: no local credit - the sell op credits both games (GopRun). The UIs ignore the return or only
 * total it for display. */
static int HookSellPrice(void *campaign, const void *entry)
{
    if (me && !gopApplying && GopIsUi(GopCaller(_ReturnAddress()), gopSellPriceCallers, 2) && GopGuestInterceptsNow()) return 0;
    return realSellPrice(campaign, entry);
}

static ULONG_PTR HookRemoveItem(void *campaign, int id)
{
    int ui = me && !gopApplying && GopIsUi(GopCaller(_ReturnAddress()), gopSellCallers, 2);
    char op[GOP_OP];
    if (ui) { _snprintf(op, sizeof op, "sell %d", id); op[sizeof op - 1] = 0; }
    if (ui && GopGuestInterceptsNow()) { GopSend(op); return 0; }
    ULONG_PTR r = realRemove(campaign, id);
    if (ui) GopLogLocal(op);
    return r;
}

/* Both games apply a logged op "<n> <op>" (guest: FollowRead; host: its own just-run ops are not read back). */
static void GopFromLine(const char *p)
{
    char why[64];
    int n;
    const char *op = strchr(p, ' ');
    if (me != 2 || sscanf(p, "%d", &n) != 1 || !op) return;
    op++;
    if (n <= gopLastApplied) return;   /* replayed after a rejoin */
    gopLastApplied = n;
    char text[GOP_OP];
    strncpy(text, op, GOP_OP - 1);
    text[GOP_OP - 1] = 0;
    text[strcspn(text, "\r\n")] = 0;
    if (gopPending[0] && strcmp(gopPending, text) == 0) gopPending[0] = 0;
    else MapNotice(text);
    if (!gopCampaign)
    {
        /* no campaign known since the last menu / battle: run it on the next map frame */
        if (gopHeldLen >= GOP_HELD_MAX) { NetLog("# ERROR: gop op %d arrived off the map, hold list full: out of step until the digest repairs it", n); return; }
        _snprintf(gopHeld[gopHeldLen], GOP_OP - 1, "%d %s", n, op);
        gopHeld[gopHeldLen][GOP_OP - 1] = 0;
        gopHeld[gopHeldLen][strcspn(gopHeld[gopHeldLen], "\r\n")] = 0;
        gopHeldLen++;
        NetLog("# gop op %d arrived with no campaign here: held until the map", n);
        return;
    }
    int money = DigestMoney(gopCampaign);
    if (GopRun(gopCampaign, text, 0, why)) { NetLog("# gop applied: op %d %s (money %d -> %d)", n, text, money, DigestMoney(gopCampaign)); UiAfterOp(n, text); }
    else NetLog("# ERROR: gop op %d (%s) failed here: %s", n, text, why);
}

/* Guest, every map frame (before the next digest is compared): the held ops, in order. */
static void GopGuestPump(char *campaign)
{
    char why[64];
    for (int i = 0; i < gopHeldLen; i++)
    {
        const char *op = strchr(gopHeld[i], ' ');
        if (!op) continue;
        op++;
        if (GopRun(campaign, op, 0, why)) { NetLog("# gop applied (held): op %s", gopHeld[i]); UiAfterOp(atoi(gopHeld[i]), op); }
        else NetLog("# ERROR: held gop op %s failed here: %s", gopHeld[i], why);
    }
    gopHeldLen = 0;
}

static void GopFailFromLine(const char *p)
{
    gopPending[0] = 0;
    NetLog("# gop refused by the host: %.100s", p);
}

/* Host, every map frame: the guest's ops, run in arrival order. */
static void GopHostPump(char *campaign)
{
    char line[GOP_OP + 48], why[64];
    while (NetTcpPollPrefix("gop ", line, sizeof line))
    {
        int seq;
        char *op = strchr(line + 4, ' ');
        if (sscanf(line + 4, "%d", &seq) != 1 || !op) { NetLog("# gop line unreadable: %.60s", line); continue; }
        op++;
        int money = DigestMoney(campaign);
        if (!campaign) strcpy(why, "no campaign here (battle / menu)");
        if (campaign && GopRun(campaign, op, 1, why))
        {
            MapNotice(op);
            NetLog("op %d %s", ++gopOpSeq, op);
            NetLog("# gop applied: op %d %s (guest's %d, money %d -> %d)", gopOpSeq, op, seq, money, DigestMoney(campaign));
            UiAfterOp(gopOpSeq, op);
        }
        else
        {
            NetLog("gopfail %d %s", seq, why);
            NetLog("# gop refused: guest's %d %s: %s", seq, op, why);
        }
    }
}

static ULONG_PTR HookCtxInitA(char *ctx, void *scene, void *data, void *x) { ULONG_PTR r = realCtxInitA(ctx, scene, data, x); gopSceneCtx = ctx; return r; }
static ULONG_PTR HookCtxInitB(char *ctx, void *scene, void *data, void *x) { ULONG_PTR r = realCtxInitB(ctx, scene, data, x); gopSceneCtx = ctx; return r; }

/* The running non-map scene's campaign wrapper (NULL = unknown / faulted). */
static char *GopSceneCampaign(void)
{
    static char *loggedCtx;
    char *c = NULL;
    if (!gopSceneCtx || !mapService) return NULL;
    __try { c = mapService(gopSceneCtx); } __except (EXCEPTION_EXECUTE_HANDLER) { c = NULL; }
    if (gopSceneCtx != loggedCtx) { loggedCtx = gopSceneCtx; NetLog("# gop: scene campaign %p (ctx %p, money %d)", c, gopSceneCtx, c ? DigestMoney(c) : -1); }
    return c;
}

/* A shop / bar / submarine frame (10_world.c, netplay on): host runs the guest's ops, guest takes the host's op lines. */
static void GopSceneTick(void)
{
    static ULONGLONG next;
    ULONGLONG now = GetTickCount64();
    gopCampaign = GopSceneCampaign();
    if (me == 1 && hosting) GopHostPump(gopCampaign);
    if (me != 2 || now < next) return;
    next = now + 100;
    FollowRead(0);
    if (gopHeldLen && gopCampaign) GopGuestPump(gopCampaign);
}

/* Tests: control-file / probe-file line "gop <op>" (guest). Sent one by one once the first map digest is equal. */
static void GopStage(const char *op)
{
    if (gopTestLen >= GOP_TEST_MAX) return;
    strncpy(gopTest[gopTestLen], op, GOP_OP - 1);
    gopTest[gopTestLen][strcspn(gopTest[gopTestLen], "\r\n")] = 0;
    gopTestLen++;
}

/* Guest, from DigestFromLine when the digests are equal. */
static void GopTestTick(void)
{
    ULONGLONG now = GetTickCount64();
    if (me != 2 || gopTestNext >= gopTestLen || now < gopTestAt) return;
    gopTestAt = now + GOP_TEST_GAP_MS;
    NetLog("# gop self-test: %s", gopTest[gopTestNext]);
    GopSend(gopTest[gopTestNext++]);
}

static void GopInstall(void)
{
    static const unsigned char equipU[] = { 0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0xac, 0x24, 0x00, 0xff, 0xff, 0xff };
    static const unsigned char vendorBuy[] = { 0x48, 0x8b, 0xc4, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x68, 0xa1, 0x48, 0x81, 0xec, 0xc0, 0x00, 0x00, 0x00 };
    static const unsigned char removeItem[] = { 0x48, 0x89, 0x5c, 0x24, 0x18, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54 };
    static const unsigned char ctxInit[] = { 0x4c, 0x89, 0x4c, 0x24, 0x20, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57 };
    realCtxInitA = (GopCtxInit_t)InlineHook(RVA_CtxInitA, ctxInit, sizeof ctxInit, (void *)HookCtxInitA);
    realCtxInitB = (GopCtxInit_t)InlineHook(RVA_CtxInitB, ctxInit, sizeof ctxInit, (void *)HookCtxInitB);
    if (ExeRva(RVA_AddItem)) gopAddItem = (GopAddItem_t)((char *)base + ExeRva(RVA_AddItem));
    if (ExeRva(RVA_TakeMoney)) gopTakeMoney = (GopTakeMoney_t)((char *)base + ExeRva(RVA_TakeMoney));
    realEquipU = (GopEquipU_t)InlineHook(RVA_EquipU, equipU, sizeof equipU, (void *)HookEquipU);
    static const unsigned char equipHat[] = { 0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0xac, 0x24, 0x50, 0xff, 0xff, 0xff };
    realEquipHat = (GopEquipHat_t)InlineHook(RVA_EquipHat, equipHat, sizeof equipHat, (void *)HookEquipHat);
    static const unsigned char equipW[] = { 0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x6c, 0x24, 0xf0 };
    realEquipW = (GopEquipW_t)InlineHook(RVA_EquipW, equipW, sizeof equipW, (void *)HookEquipW);
    if (ExeRva(RVA_InvFind)) gopInvFind = (GopInvFind_t)((char *)base + ExeRva(RVA_InvFind));
    if (ExeRva(RVA_UnequipAll)) gopUnequipAll = (GopUnequipAll_t)((char *)base + ExeRva(RVA_UnequipAll));
    if (ExeRva(RVA_RefreshCrew)) gopRefreshCrew = (GopRefreshCrew_t)((char *)base + ExeRva(RVA_RefreshCrew));
    if (ExeRva(RVA_CogRec)) gopCogRec = (GopCogRec_t)((char *)base + ExeRva(RVA_CogRec));
    if (ExeRva(RVA_CogFind)) gopCogFind = (GopCogFind_t)((char *)base + ExeRva(RVA_CogFind));
    static const unsigned char cogInsert[] = { 0x40, 0x57, 0x48, 0x83, 0xec, 0x50, 0x48, 0xc7, 0x44, 0x24, 0x20, 0xfe, 0xff, 0xff, 0xff };
    static const unsigned char cogErase[] = { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18 };
    realCogInsert = (GopCogInsert_t)InlineHook(RVA_CogInsert, cogInsert, sizeof cogInsert, (void *)HookCogInsert);
    realCogErase = (GopCogErase_t)InlineHook(RVA_CogErase, cogErase, sizeof cogErase, (void *)HookCogErase);
    realBuy = (GopBuy_t)InlineHook(RVA_VendorBuy, vendorBuy, sizeof vendorBuy, (void *)HookVendorBuy);
    realRemove = (GopRemove_t)InlineHook(RVA_RemoveItem, removeItem, sizeof removeItem, (void *)HookRemoveItem);
    static const unsigned char sellPrice[] = { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0x83, 0x7a, 0x20, 0x10 };
    realSellPrice = (GopSellPrice_t)InlineHook(RVA_SellPrice, sellPrice, sizeof sellPrice, (void *)HookSellPrice);
    if (probeLog) fprintf(probeLog, "# gop hooks: equip %s, hat %s, weapon %s, cog %s/%s, buy %s, sell %s, add/take money %s, scene ctx %s/%s\n", realEquipU ? "in" : "NOT in", realEquipHat ? "in" : "NOT in", realEquipW ? "in" : "NOT in", realCogInsert ? "in" : "NOT in", realCogErase ? "in" : "NOT in", realBuy ? "in" : "NOT in",
                          realRemove ? "in" : "NOT in", gopAddItem && gopTakeMoney ? "mapped" : "NOT mapped", realCtxInitA ? "in" : "NOT in", realCtxInitB ? "in" : "NOT in");
    if (!realCtxInitA || !realCtxInitB) NetLog("# ERROR: gop scene context hooks not installed: shop ops can't run in the shop");
    if (!realEquipU || !realEquipHat || !realEquipW || !realCogInsert || !realCogErase || !realBuy || !realRemove)
        NetLog("# ERROR: gop hooks missing: equip %d hat %d weapon %d cog %d/%d buy %d sell %d (those crew / shop changes aren't shared)", !!realEquipU, !!realEquipHat, !!realEquipW, !!realCogInsert, !!realCogErase, !!realBuy, !!realRemove);
    GopProgressInstall();
}
