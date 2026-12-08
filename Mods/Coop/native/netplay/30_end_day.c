/* Network guest can't end the day: the day is the host's (its day change reaches the guest through the map digest).
 * CanEndDay 0x13a520 (bool(worldState)) answers false on the guest for the player's own paths only: the dialogue condition
 * "can_end_day" (barkeeper's <EndDay/> case -> ConversationCannotEndDayFallback; call 0x12c262 in the condition evaluator
 * 0x12bc20) and the UI try-end-day 0x13a6c0 (call 0x13a6ef). The day-start code 0xca280 / 0xcbdf0 and the quest /
 * interactable simulators keep the real answer (the guest's day still follows the host's). Included from netplay.c. */
typedef char (*CanEndDay_t)(void *state);
#define RVA_CanEndDay 0x13a520
static CanEndDay_t realCanEndDay;
static const DWORD endDayPlayerCalls[] = { 0x12c262 + 5, 0x13a6ef + 5 };   /* return addresses of the player's paths */

static char HookCanEndDay(void *state)
{
    char r = realCanEndDay(state);
    if (!r || me != 2 || !live) return r;
    DWORD from = GopCaller(_ReturnAddress());
    for (int i = 0; i < (int)(sizeof endDayPlayerCalls / sizeof *endDayPlayerCalls); i++)
        if (from == endDayPlayerCalls[i])
        {
            static ULONGLONG told;
            ULONGLONG now = GetTickCount64();
            if (now - told > 5000) { told = now; NetLog("# end day: the guest can't end the day (the host's), refused here (from %#lx)", (unsigned long)from); }
            return 0;
        }
    return r;
}

/* MapStatusInstall (28_map_status.c). */
static void EndDayInstall(void)
{
    static const unsigned char canEndDay[] = { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xec, 0x30 };
    realCanEndDay = (CanEndDay_t)InlineHook(RVA_CanEndDay, canEndDay, sizeof canEndDay, (void *)HookCanEndDay);
    if (!realCanEndDay) NetLog("# ERROR: end day hook not installed: the guest can end the day");
}
