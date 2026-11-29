using System.Text;
using SWH2.Core;

namespace SWH2.Modding;

/// <summary>What one mod looked like when it was applied (kept in state.json): enough to tell an update or new settings.</summary>
public sealed class AppliedMod
{
    public string Version { get; set; } = "";
    /// <summary>SHA-256 over the mod folder (relative paths + contents; readme files in the root don't count).</summary>
    public string Files { get; set; } = "";
    /// <summary>SHA-256 over the setting values (seeds filled in).</summary>
    public string Settings { get; set; } = "";
}

public enum ApplyStatus
{
    /// <summary>Applied as it is now (or disabled and not in the game).</summary>
    UpToDate,
    /// <summary>Enabled, but the game doesn't have it yet.</summary>
    NotApplied,
    /// <summary>The mod's files changed since it was applied (new version / rebuilt).</summary>
    Updated,
    /// <summary>Same files, other settings.</summary>
    SettingsChanged,
    /// <summary>The mod loader (SWH2.Core) changed since the last apply.</summary>
    LoaderUpdated,
    /// <summary>Disabled (or removed), but its changes are still in the game.</summary>
    StillInGame,
    /// <summary>The modded game files were replaced (game update / verify files): nothing applied is in the game any more.</summary>
    GameFilesReplaced,
    /// <summary>No record of the last apply (made by an older loader).</summary>
    Unknown,
}

/// <summary>Compares the mods as they are now with what the last apply put into the game.</summary>
public static class ApplyCheck
{
    public static string Label(ApplyStatus s) => s switch
    {
        ApplyStatus.NotApplied => "not applied",
        ApplyStatus.Updated => "updated",
        ApplyStatus.SettingsChanged => "settings",
        ApplyStatus.LoaderUpdated => "new loader",
        ApplyStatus.StillInGame => "still in game",
        ApplyStatus.GameFilesReplaced => "not applied",
        ApplyStatus.Unknown => "unknown",
        _ => "",
    };

    public static AppliedMod Snapshot(ModManifest mod, ModSettings settings) =>
        new() { Version = mod.Version, Files = FilesHash(mod), Settings = SettingsHash(settings) };

    /// <param name="files">State of the game folder (<see cref="GameFiles"/>).</param>
    /// <param name="mod">The installed mod as it is now.</param>
    /// <param name="enabled">The mod is ticked in the profile.</param>
    /// <param name="settings">Current settings of the mod, including unsaved edits.</param>
    public static ApplyStatus StatusOf(GameFiles files, ModManifest mod, bool enabled, ModSettings settings)
    {
        var st = files.State;
        if (st.AppliedMods == null) return enabled ? ApplyStatus.Unknown : ApplyStatus.UpToDate;
        if (!st.AppliedMods.TryGetValue(mod.Id, out var applied))
            return enabled ? ApplyStatus.NotApplied : ApplyStatus.UpToDate;
        if (files.ModdedFilesReplaced()) return enabled ? ApplyStatus.GameFilesReplaced : ApplyStatus.UpToDate;
        if (!enabled) return ApplyStatus.StillInGame;
        if (applied.Version != mod.Version || applied.Files != FilesHash(mod)) return ApplyStatus.Updated;
        if (applied.Settings != SettingsHash(settings)) return ApplyStatus.SettingsChanged;
        if (st.AppliedLoader != LoaderHash) return ApplyStatus.LoaderUpdated;
        return ApplyStatus.UpToDate;
    }

    /// <summary>
    /// One line per mod whose state differs from the game (also mods applied but no longer installed);
    /// empty = the game is up to date with the profile.
    /// </summary>
    public static List<string> Pending(GameFiles files, IReadOnlyList<ModManifest> mods, Func<ModManifest, bool> enabled, Func<ModManifest, ModSettings> settings)
    {
        var lines = new List<string>();
        foreach (var m in mods)
        {
            var s = StatusOf(files, m, enabled(m), settings(m));
            if (s != ApplyStatus.UpToDate) lines.Add($"{m.Title}: {Label(s)}");
        }
        foreach (var id in files.State.AppliedMods?.Keys.Where(id => !mods.Any(m => m.Id.Equals(id, StringComparison.OrdinalIgnoreCase))) ?? [])
            lines.Add($"{id}: removed, still in game");
        return lines;
    }

    /// <summary>"Applied 2026-11-29 10:42" or why nothing is known.</summary>
    public static string DescribeLastApply(InstallState st) =>
        st.AppliedMods == null ? "No apply recorded yet (apply once to track updates)"
        : st.AppliedAt is { } t ? $"Last applied {t:yyyy-MM-dd HH:mm}" : "Original files";

    // ---- fingerprints -----------------------------------------------------------------

    static string? _loaderHash;
    /// <summary>SHA-256 of SWH2.Core.dll: the pipeline (main menu mod list, game options) lives there.</summary>
    public static string LoaderHash => _loaderHash ??= GameFiles.Hash(typeof(ApplyCheck).Assembly.Location);

    public static string SettingsHash(ModSettings settings)
    {
        var sb = new StringBuilder();
        foreach (var (k, v) in settings.Values.OrderBy(kv => kv.Key, StringComparer.OrdinalIgnoreCase))
            sb.Append(k.ToLowerInvariant()).Append('=').Append(v).Append('\n');
        return Hex.Sha256(Encoding.UTF8.GetBytes(sb.ToString()));
    }

    public static string FilesHash(ModManifest mod)
    {
        if (!Directory.Exists(mod.Dir)) return "";
        var sb = new StringBuilder();
        foreach (var file in Directory.EnumerateFiles(mod.Dir, "*", SearchOption.AllDirectories).OrderBy(f => f, StringComparer.OrdinalIgnoreCase))
        {
            var rel = PathEx.GetRelativePath(mod.Dir, file).Replace('\\', '/');
            if (!rel.Contains('/') && (rel.EndsWith(".md", StringComparison.OrdinalIgnoreCase) || rel.EndsWith(".txt", StringComparison.OrdinalIgnoreCase)))
                continue; // readme: not game content
            sb.Append(rel.ToLowerInvariant()).Append(':').Append(GameFiles.Hash(file)).Append('\n');
        }
        return Hex.Sha256(Encoding.UTF8.GetBytes(sb.ToString()));
    }
}
