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

void NetMarkKey(void)
{
    static int count;
    MarkSnapshot("MARK", ++count);
    MessageBeep(MB_ICONASTERISK);   /* the player's only sign the mark was taken (no popup on the map / in menus); async */
}

static void HeartbeatWatch(void)
{
    static ULONGLONG last;
    ULONGLONG now = GetTickCount64();
    if (!me || now - last < 5000) return;
    last = now;
    MarkSnapshot("hb", 0);
}
