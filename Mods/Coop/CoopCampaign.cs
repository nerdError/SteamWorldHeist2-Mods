// Shared co-op campaign side file "<slot file>.coop.txt" (docs/MULTIPLAYER_MAP.md, P1; written by the dll,
// native/netplay/14_campaign.c, and by the guest's loader when it puts the host's save into a slot).
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using SWH2.Core;

namespace SWH2.Mods.Coop;

/// <summary>Stamp = the host save's write time (FILETIME UTC): which copy of a campaign is newer.</summary>
public sealed record CoopCampaign(string Id, string Role, string Host, string Partner, ulong Stamp)
{
    public DateTime Saved => Stamp == 0 ? DateTime.MinValue : DateTime.FromFileTimeUtc((long)Stamp).ToLocalTime();

    /// <summary>The other player of this campaign, from this PC's side.</summary>
    public string Other => Role == "host" ? Partner : Host;

    public static string SidePath(string slotFile) => slotFile + SaveBanks.CoopSuffix;

    public static CoopCampaign? Read(string slotFile)
    {
        var path = SidePath(slotFile);
        if (!File.Exists(slotFile) || !File.Exists(path)) return null;
        var kv = new Dictionary<string, string>();
        foreach (var line in File.ReadAllLines(path, Encoding.UTF8))
        {
            int eq = line.IndexOf('=');
            if (eq > 0) kv[line.Substring(0, eq)] = line.Substring(eq + 1);
        }
        string Get(string k) => kv.TryGetValue(k, out var v) && v != "-" ? v : "";
        if (Get("campaign").Length == 0) return null;
        ulong.TryParse(Get("stamp"), out ulong stamp);
        return new CoopCampaign(Get("campaign"), Get("role"), Get("host"), Get("partner"), stamp);
    }

    public void Write(string slotFile)
    {
        static string V(string s) => s.Length > 0 ? s : "-";
        File.WriteAllText(SidePath(slotFile), $"campaign={Id}\nrole={Role}\nhost={V(Host)}\npartner={V(Partner)}\nstamp={Stamp}\n", new UTF8Encoding(false));
    }

    /// <summary>For slot lists: "co-op with X, as of 2026-11-30 18:00", "" = not a co-op slot.</summary>
    public static string Label(string slotFile)
    {
        var c = Read(slotFile);
        return c == null ? "" : $"co-op{(c.Other.Length > 0 ? " with " + c.Other : "")}, as of {c.Saved:yyyy-MM-dd HH:mm}";
    }

    /// <summary>A slot of this PC that holds a newer copy of the campaign than stamp (the host's), or null.</summary>
    public static (int Slot, CoopCampaign Copy)? NewerCopy(SaveBanks saves, string id, ulong stamp)
    {
        foreach (var s in saves.Slots().Where(s => s.Used))
            if (Read(saves.SlotPath(s.Index)) is { } c && c.Id == id && c.Stamp > stamp) return (s.Index, c);
        return null;
    }
}
