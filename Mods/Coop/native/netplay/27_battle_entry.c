/* Battle-entry invariant (docs/plans/coop_stabilize.md S2): at the crew's first turn of a battle, before any crew command,
 * the host logs "crewsig <mission script> <persona>:<actions>:<hash> ..." (hash over the crewmate's action names in list
 * order) and its full action lists as "# crew actions" lines. The guest takes the same snapshot in its battle and
 * compares; any difference (progression drift: perks, cogs, jobs, items) is a DIFF and a Rejoin from the host's save of
 * this battle, before a command can replay into another ability (same index, other action).
 * A guest joined inside the battle (joinedMid) loaded the host's own save: no compare (the host's line is from before
 * its commands). Probe line "crewsig bad" (guest) spoils its own first hash: the stand check of the DIFF path. */

#define CREWSIG_TEXT 600
static char crewSigHost[CREWSIG_TEXT];   /* guest: the host's last line, not compared yet ("" = none) */
static char crewSigMine[CREWSIG_TEXT];   /* guest: its own snapshot of this battle, not compared yet */
static void *crewSigSim;                 /* the world the snapshot was taken in (one per battle) */

/* "<script> <persona>:<n>:<hash> ..." of this battle's crew, 0 while the crew's turn is not on or a crewmate is unread. */
static int CrewSig(void *sim, char *out, int cap)
{
    int ids[64], n = CurrentFactionActors(sim, ids, 64), k, crewTurn = 0;
    if (!crewLen || !combatScript[0]) return 0;
    for (int i = 0; i < n; i++) crewTurn |= ids[i] == crewIds[0];
    if (!crewTurn) return 0;
    k = _snprintf(out, cap - 1, "%s", combatScript);
    for (int c = 0; c < crewLen; c++)
    {
        void *actor = FindActor(sim, crewIds[c]);
        int count = 0;
        unsigned h = 2166136261u;
        char name[64];
        if (!actor || !crewPersona[c][0]) return 0;
        __try { count = (int)((*(unsigned char **)((char *)actor + 0x58) - *(unsigned char **)((char *)actor + 0x50)) / 0x38); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
        for (int i = 0; i < count && i < 256; i++)
        {
            ActionName(actor, i, name, sizeof name);
            for (const char *p = name; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
            h = (h ^ '|') * 16777619u;
        }
        if (c == 0 && probeCrewSigBad && me == 2) h ^= 1;
        k += _snprintf(out + k, cap - 1 - k, " %s:%d:%08x", crewPersona[c], count, h);
        if (k < 0 || k >= cap - 1) return 0;
    }
    out[cap - 1] = 0;
    return 1;
}

static void CrewActionsLog(void *sim)
{
    char names[900];
    for (int c = 0; c < crewLen; c++)
    {
        void *actor = FindActor(sim, crewIds[c]);
        if (!actor) continue;
        ActionNames(actor, names, sizeof names);
        NetLog("# crew actions %s: %s", crewPersona[c], names);
    }
}

/* Guest: both snapshots in and of the same mission script: compare, then both are used up. */
static void CrewSigCompare(void)
{
    const char *hs = strchr(crewSigHost, ' '), *ms = strchr(crewSigMine, ' ');
    if (!crewSigHost[0] || !crewSigMine[0] || !hs || !ms) return;
    if (hs - crewSigHost != ms - crewSigMine || strncmp(crewSigHost, crewSigMine, hs - crewSigHost) != 0) return;
    if (strcmp(hs, ms) == 0) NetLog("# battle entry: crew actions equal (%s)", ms + 1);
    else
    {
        NetLog("# DIFF: battle entry: crew actions differ: host [%s] here [%s]", hs + 1, ms + 1);
        if (crewSigSim) CrewActionsLog(crewSigSim);
        if (!gaveUp) Rejoin("crew actions differ from the host's at battle entry");
    }
    crewSigHost[0] = crewSigMine[0] = 0;
}

/* Every battle frame (HookSimUpdate, after ScanActors). */
static void CrewSigTick(void *sim)
{
    char sig[CREWSIG_TEXT];
    if (!me || combatScene != 1 || sim == crewSigSim || !CrewSig(sim, sig, sizeof sig)) return;
    crewSigSim = sim;
    if (me == 1)
    {
        NetLog("crewsig %s", sig);
        CrewActionsLog(sim);
        return;
    }
    if (joinedMid) { crewSigHost[0] = 0; NetLog("# battle entry: joined inside the host's battle, crew actions not compared"); return; }
    strcpy(crewSigMine, sig);
    CrewSigCompare();
}

static void CrewSigFromLine(const char *p)
{
    strncpy(crewSigHost, p, sizeof crewSigHost - 1);
    crewSigHost[sizeof crewSigHost - 1] = 0;
    crewSigHost[strcspn(crewSigHost, "\r\n")] = 0;
    CrewSigCompare();
}
