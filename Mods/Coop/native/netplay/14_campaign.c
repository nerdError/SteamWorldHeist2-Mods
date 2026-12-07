/* Shared campaign (docs/MULTIPLAYER_MAP.md, P1): the host's save slot is the campaign; the guest keeps a byte copy of
 * every new host save in its co-op slot (guestSlotPath), its own game's saving off in a net session so nothing
 * overwrites the copy. Side file <slot file>.coop.txt, key=value lines (loader: Mods/Coop/CoopCampaign.cs):
 *   campaign=<id>   role=host|guest   host=<nick>   partner=<nick>   stamp=<the host save's write time, FILETIME>
 *   owners=<persona=1|2 ...>   (crew ownership, 23_owners.c; "-" = none) */

/* Byte: the disableSave cheat's flag. CanSave 0xcc640 (every save request: map, mission, quit) returns false while it
 * is set; the map checkpoint 0xc75b0 only logs a warning. Nothing in the release writes it. The guest never loads its
 * own saves or restore points (it rejoins the host's), so nothing it needs is lost. */
#define RVA_SavesDisabled 0xea27f1

static char campaignId[40];
static unsigned long long campaignStamp;   /* the host save the slot / side file holds now */

static void SidePath(const wchar_t *slot, wchar_t *out) { _snwprintf(out, MAX_PATH, L"%s.coop.txt", slot); }

/* "key=" of the side file into out ("" when absent). */
static void ReadSide(const wchar_t *slot, const char *key, char *out, int max)
{
    wchar_t path[MAX_PATH];
    char line[256];
    size_t k = strlen(key);
    out[0] = 0;
    SidePath(slot, path);
    FILE *f = _wfopen(path, L"r");
    if (!f) return;
    while (fgets(line, sizeof line, f))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (strncmp(line, key, k) == 0 && line[k] == '=') { strncpy(out, line + k + 1, max - 1); out[max - 1] = 0; }
    }
    fclose(f);
}

/* tmp + rename: the game (or the loader) never sees half a file; fails while the game has the file open. */
static DWORD lastWriteError;   /* Win32 error of the last failed WriteAtomic */
static int WriteAtomic(const wchar_t *path, const void *data, int len)
{
    wchar_t tmp[MAX_PATH + 16];
    _snwprintf(tmp, MAX_PATH + 16, L"%s.coop.tmp", path);
    FILE *f = _wfopen(tmp, L"wb");
    if (!f) { lastWriteError = GetLastError(); return 0; }
    int ok = fwrite(data, 1, len, f) == (size_t)len;
    ok = fclose(f) == 0 && ok;
    if (ok && MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 1;
    lastWriteError = GetLastError();
    DeleteFileW(tmp);
    return 0;
}

static void WriteSide(const wchar_t *slot, const char *role, const char *host, const char *partner)
{
    char text[512];
    wchar_t path[MAX_PATH];
    int n = _snprintf(text, sizeof text - 1, "campaign=%s\nrole=%s\nhost=%s\npartner=%s\nstamp=%llu\n",
                      campaignId, role, host[0] ? host : "-", partner[0] ? partner : "-", campaignStamp);
    SidePath(slot, path);
    if (n > 0) WriteAtomic(path, text, n);
}

static unsigned long long WriteStamp(const wchar_t *path)
{
    WIN32_FILE_ATTRIBUTE_DATA fa;
    return GetFileAttributesExW(path, GetFileExInfoStandard, &fa) ? ((unsigned long long)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime : 0;
}

static void CampaignStart(void)
{
    if (me == 1 && hostSavePath[0])
    {
        /* The slot's campaign id stays when a former guest hosts its copy: both copies stay one campaign. */
        ReadSide(hostSavePath, "campaign", campaignId, sizeof campaignId);
        if (!campaignId[0])
        {
            LARGE_INTEGER q;
            QueryPerformanceCounter(&q);
            FILETIME t;
            GetSystemTimeAsFileTime(&t);
            unsigned long long x = (unsigned long long)q.QuadPart * 0x9E3779B97F4A7C15ull ^ ((unsigned long long)t.dwHighDateTime << 32 | t.dwLowDateTime) ^ GetCurrentProcessId();
            sprintf(campaignId, "%016llx", x);
        }
        NetTcpSetCampaign(campaignId, myName);
        NetLog("# campaign %s: the host's slot %d is the shared campaign", campaignId, hostSlotIndex + 1);
    }
    if (me == 1) OwnersStart();
    if (me == 2)
    {
        DWORD rva = ExeRva(RVA_SavesDisabled);
        if (rva) base[rva] = 1;
        NetLog(rva ? "# guest: this game does not save (the host's saves are copied into slot %d)" : "# ERROR: guest: saving not turned off (address not mapped), slot %d",
               GuestSlotIndex() + 1);
    }
}

/* Host, game thread, every 2 s: the shared slot written again → its side file follows (stamp, partner). */
static void CampaignWatch(void)
{
    static ULONGLONG last;
    ULONGLONG now = GetTickCount64();
    if (me != 1 || !hostSavePath[0] || now - last < 2000) return;
    last = now;
    unsigned long long stamp = WriteStamp(hostSavePath);
    if (!stamp || stamp == campaignStamp) return;
    campaignStamp = stamp;
    WriteSide(hostSavePath, "host", myName, guestName);
}

/* Guest, out of a battle: a host save fetched (NetIdle) — a new one goes into the co-op slot as it is. */
static void CampaignStore(const char *data, int len)
{
    unsigned long long stamp;
    char id[40], nick[64];
    NetTcpFetchInfo(&stamp, id, sizeof id, nick, sizeof nick);
    if (!stamp || stamp == campaignStamp || !guestSlotPath[0]) return;
    char had[40];
    ReadSide(guestSlotPath, "campaign", had, sizeof had);
    if (strcmp(had, id) != 0) BankGuestSlot();   /* another campaign (or the player's own) was there */
    if (!WriteAtomic(guestSlotPath, data, len)) { NetLog("# campaign: slot %d busy (error %lu, %S), the host's save is copied later", GuestSlotIndex() + 1, (unsigned long)lastWriteError, guestSlotPath); return; }
    wchar_t backup[MAX_PATH + 8];
    _snwprintf(backup, MAX_PATH + 8, L"%s.backup", guestSlotPath);
    DeleteFileW(backup);
    campaignStamp = stamp;
    strcpy(campaignId, id);
    WriteSide(guestSlotPath, "guest", nick, myName);
    NetLog("# campaign %s: the host's save (%d bytes, stamp %llu) copied into slot %d", id, len, stamp, GuestSlotIndex() + 1);
}
