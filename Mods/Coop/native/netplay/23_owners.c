/* Crew ownership by persona (docs/MULTIPLAYER_MAP.md P5): the host's map persona -> owner, kept per campaign in the side
 * file's "owners=" line, sent to the guest as the log line "owners <persona>=<1|2> ..." ("owners -" = empty). Both games
 * hold the same map before a battle's first world update: the line goes out at start, on a change and to a (re)joining guest. */

static char *OwnersText(char *out)
{
    out[0] = 0;
    for (int k = 0; k < ownerMapLen; k++) sprintf(out + strlen(out), "%s%s=%d", k ? " " : "", ownerMap[k].persona, ownerMap[k].owner);
    if (!out[0]) strcpy(out, "-");
    return out;
}

static void OwnersLog(void)
{
    char text[OWNERS_TEXT];
    if (me == 1 && ownerMapLen > 0) NetLog("owners %s", OwnersText(text));
}

/* Replaces the whole map; false when nothing changed. */
static int OwnersParse(const char *text)
{
    char persona[48];
    int owner, used, len = 0;
    struct { char persona[48]; int owner; } next[32];
    memset(next, 0, sizeof next);   /* the memcmp below sees no stale bytes */
    for (const char *p = text; len < 32 && sscanf(p, " %47[^= \r\n]=%d%n", persona, &owner, &used) == 2; p += used)
    {
        if (owner != 1 && owner != 2) continue;
        strcpy(next[len].persona, persona);
        next[len++].owner = owner;
    }
    if (len == ownerMapLen && memcmp(next, ownerMap, len * sizeof next[0]) == 0) return 0;
    memcpy(ownerMap, next, len * sizeof next[0]);
    ownerMapLen = len;
    crewLen = -1;   /* ReadCrew logs the owners and repaints the portraits */
    char shown[OWNERS_TEXT];
    NetLog("# owners map: %s", OwnersText(shown));
    return 1;
}

/* Host, at start: the campaign's saved map, then the test control lines over it. */
static void OwnersStart(void)
{
    char text[OWNERS_TEXT];
    text[0] = 0;
    if (hostSavePath[0]) ReadSide(hostSavePath, "owners", text, sizeof text);
    OwnersParse(text);
    if (ownerStaged[0])
    {
        for (const char *p = ownerStaged; *p;)
        {
            char persona[48];
            int owner, used = 0, k;
            if (sscanf(p, " %47[^= ]=%d%n", persona, &owner, &used) != 2) break;
            p += used;
            for (k = 0; k < ownerMapLen && strcmp(ownerMap[k].persona, persona); k++) {}
            if (k == ownerMapLen && ownerMapLen < 32) { strcpy(ownerMap[ownerMapLen].persona, persona); ownerMapLen++; }
            if (k < 32) ownerMap[k].owner = owner;
        }
        ownerStaged[0] = 0;
        crewLen = -1;
        if (hostSavePath[0]) WriteSide(hostSavePath, "host", myName, guestName);
    }
    OwnersLog();
}
