using System.Text.RegularExpressions;
using System.Xml.Linq;
using SWH2.Core;
using SWH2.Modding;

namespace SWH2.Mods.Challenges;

/// <summary>
/// Mission definitions as the Lua challenges see them: which scripts belong to combat missions, plus a shared stub
/// script for the procedural combat missions that have none (otherwise mission hooks never run there).
/// </summary>
public sealed class MissionScripts
{
    public const string GenericName = "swh2_generic";
    public const string GenericPath = "Lua/Missions/" + GenericName + ".lua";

    readonly Dictionary<string, XElement> _missions = new();

    /// <summary>Script file names (no extension) used only by combat missions.</summary>
    public HashSet<string> Combat { get; } = new(StringComparer.OrdinalIgnoreCase);
    /// <summary>Subset of <see cref="Combat"/>: only missions the game lets you abort.</summary>
    public HashSet<string> Abortable { get; } = new(StringComparer.OrdinalIgnoreCase);
    /// <summary>Names of all combat missions.</summary>
    public SortedSet<string> CombatMissions { get; } = new(StringComparer.Ordinal);
    /// <summary>Procedural combat missions that got the generic script.</summary>
    public int GenericCount { get; private set; }

    public MissionScripts(ModContext ctx, bool addGeneric)
    {
        foreach (var file in ctx.Content.Find("Definitions", "missions*.de"))
            foreach (var m in ctx.Content.Xml(file).Definitions("Mission"))
                _missions.TryAdd(m.Name(), m);

        if (addGeneric) AddGeneric(ctx);

        var other = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var notAbortable = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var (name, m) in _missions)
        {
            if (m.IsAbstract()) continue;
            bool combat = Resolve(name, "StartingMode") == "Combat";
            if (combat) CombatMissions.Add(name);
            if (Resolve(name, "Script") is not { } script) continue;
            var file = ScriptName(script);
            // The tutorial and the prison break can't be aborted.
            bool abortable = Resolve(name, "Abortable")?.ToLowerInvariant() is not ("false" or "0");
            (combat ? Combat : other).Add(file);
            if (!abortable) notAbortable.Add(file);
        }
        // A script shared with a non-combat mission is left alone.
        Combat.ExceptWith(other);
        Abortable.UnionWith(Combat.Where(s => !notAbortable.Contains(s)));
    }

    public static string ScriptName(string path) => Regex.Replace(path, @"^.*[\\/]|\.lua$", "");

    /// <summary>Bar / shop mission (same rule as the Coop dll's InteriorKind, netplay/29_interior.c).</summary>
    public static bool IsInterior(string name) =>
        name.IndexOf("_roaming_", StringComparison.Ordinal) < 0 && (name.EndsWith("_bar", StringComparison.Ordinal) || name.EndsWith("_shop", StringComparison.Ordinal));

    /// <summary>Script names used only by bar / shop missions. A bar / shop without a script gets one of its own
    /// (Lua/Missions/swh2_interior_&lt;mission&gt;.lua) so a hook runs there.</summary>
    public HashSet<string> InteriorScripts(ModContext ctx)
    {
        var onlyInterior = new Dictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
        foreach (var (name, m) in _missions)
        {
            if (m.IsAbstract()) continue;
            bool interior = IsInterior(name);
            string? script = Resolve(name, "Script");
            if (script == null)
            {
                if (!interior) continue;
                script = $@"Lua\Missions\swh2_interior_{name}.lua";
                string path = script.Replace('\\', '/');
                if (ctx.Content.ExistsInOriginal(path)) throw new InvalidOperationException($"{path} already exists (built from a modded file?)");
                ctx.Content.WriteText(path, "-- SWH2 Coop: script of a bar / shop that has none of its own (the co-op hook runs here).\r\n");
                if (m.Element("Script") is { } own) own.Value = script;
                else m.Add(new XElement("Script", script));
            }
            var file = ScriptName(script);
            onlyInterior[file] = (!onlyInterior.TryGetValue(file, out bool only) || only) && interior;
        }
        return new HashSet<string>(onlyInterior.Where(kv => kv.Value).Select(kv => kv.Key), StringComparer.OrdinalIgnoreCase);
    }

    string? Resolve(string name, string field)
    {
        for (int guard = 0; guard < 20 && _missions.TryGetValue(name, out var m); guard++)
        {
            if (m.Element(field)?.Value.Trim() is { Length: > 0 } v) return v;
            name = m.Attribute("Template")?.Value ?? "";
        }
        return null;
    }

    void AddGeneric(ModContext ctx)
    {
        if (ctx.Content.ExistsInOriginal(GenericPath)) throw new InvalidOperationException($"{GenericPath} already exists (built from a modded file?)");
        // Added by an earlier mod sharing this class (Challenges before Coop): its missions already point at it.
        if (ctx.Content.Exists(GenericPath)) return;
        foreach (var (name, m) in _missions)
        {
            if (m.IsAbstract() || Resolve(name, "StartingMode") != "Combat" || Resolve(name, "Script") != null) continue;
            if (m.Element("Script") is { } own) own.Value = $@"Lua\Missions\{GenericName}.lua";
            else m.Add(new XElement("Script", $@"Lua\Missions\{GenericName}.lua"));
            GenericCount++;
        }
        // None left when an earlier mod (the randomizer) already gave every procedural mission a script of its own.
        if (GenericCount == 0) return;
        ctx.Content.WriteText(GenericPath, "-- SWH2 Challenges: shared script for procedural combat missions (they have none of their own).\r\n");
        ctx.Log($"Mission hooks: {GenericCount} procedural combat missions get the generic script.");
    }
}
