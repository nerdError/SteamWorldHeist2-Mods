using System.IO.Compression;
using System.Net;
using System.Text.Json;
using SWH2.Core;

namespace SWH2.Modding;

/// <summary>
/// updates.json of the GitHub release (tools/package.ps1 writes it, .github/workflows/release.yml publishes it with
/// the archives): newest loader and mod versions + their archive names and SHA-256.
/// </summary>
public sealed class UpdateIndex
{
    public string? Commit { get; set; }
    public string? Built { get; set; }
    public UpdateEntry? Loader { get; set; }
    public List<UpdateEntry> Mods { get; set; } = [];
}

public sealed class UpdateEntry
{
    /// <summary>Mod id ("SWH2ModLoader" for the loader).</summary>
    public string Id { get; set; } = "";
    public string Version { get; set; } = "";
    /// <summary>File name of the archive, next to updates.json in the release.</summary>
    public string Asset { get; set; } = "";
    public string Sha256 { get; set; } = "";
}

/// <summary>An installed part with a newer version in the release.</summary>
public sealed record UpdateItem(UpdateEntry Entry, string Title, string? InstalledVersion)
{
    public bool IsLoader => Entry.Id == Updater.LoaderId;
    public override string ToString() => $"{Title} {InstalledVersion} → {Entry.Version}";
}

/// <summary>
/// Checks the GitHub release for newer versions of the loader and of the installed mods and installs them: mods
/// through <see cref="ModCatalog.InstallArchive"/>, the loader over its own running files (they are renamed to
/// *.old first — Windows allows renaming a running exe/dll — and deleted on the next start).
/// </summary>
public static class Updater
{
    public const string LoaderId = "SWH2ModLoader";
    /// <summary>Rolling release that the release workflow replaces on every push to main.</summary>
    public const string DefaultIndexUrl = "https://github.com/nerdError/SteamWorldHeist2-Mods/releases/download/latest-build/updates.json";
    /// <summary>The release page (for links).</summary>
    public const string ReleasePage = "https://github.com/nerdError/SteamWorldHeist2-Mods/releases/tag/latest-build";

    /// <summary>SWH2_UPDATE_URL overrides the index (tests: a file path or another release).</summary>
    public static string IndexUrl => Environment.GetEnvironmentVariable("SWH2_UPDATE_URL") is { Length: > 0 } u ? u : DefaultIndexUrl;

    /// <summary>Folder of the running loader / CLI.</summary>
    public static string LoaderDir => AppContext.BaseDirectory.TrimEnd(Path.DirectorySeparatorChar);

    static readonly JsonSerializerOptions Json = new() { PropertyNameCaseInsensitive = true };

    public static UpdateIndex FetchIndex(string? url = null)
    {
        url ??= IndexUrl;
        var bytes = Download(url);
        return JsonSerializer.Deserialize<UpdateIndex>(bytes, Json) ?? throw new InvalidDataException("Empty updates.json.");
    }

    /// <summary>What is newer in the release than installed: the loader (this one) and every installed mod.</summary>
    public static List<UpdateItem> FindUpdates(UpdateIndex index, IEnumerable<ModManifest> installed)
    {
        var result = new List<UpdateItem>();
        var loader = ModCatalog.LoaderVersion.ToString(3);
        if (index.Loader is { } l && IsNewer(l.Version, loader))
            result.Add(new UpdateItem(l, "Mod loader", loader));
        foreach (var mod in installed)
        {
            var entry = index.Mods.FirstOrDefault(e => e.Id.Equals(mod.Id, StringComparison.OrdinalIgnoreCase));
            if (entry != null && IsNewer(entry.Version, mod.Version))
                result.Add(new UpdateItem(entry, string.IsNullOrWhiteSpace(mod.Name) ? mod.Id : mod.Name, mod.Version));
        }
        return result;
    }

    /// <summary>
    /// Downloads and installs the updates (mods first, the loader last). Returns true when the loader was replaced:
    /// the caller should restart it.
    /// </summary>
    public static bool Install(GameInstall game, IEnumerable<UpdateItem> items, Action<string> log, string? indexUrl = null)
    {
        indexUrl ??= IndexUrl;
        bool loaderUpdated = false;
        foreach (var item in items.OrderBy(i => i.IsLoader))
        {
            log($"Downloading {item.Entry.Asset}…");
            var zip = Path.Combine(Path.GetTempPath(), $"swh2-update-{Guid.NewGuid():N}.zip");
            try
            {
                var bytes = Download(AssetUrl(indexUrl, item.Entry.Asset));
                if (item.Entry.Sha256.Length > 0 && !Hex.Sha256(bytes).Equals(item.Entry.Sha256, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException($"{item.Entry.Asset}: checksum mismatch (download damaged?), not installed.");
                File.WriteAllBytes(zip, bytes);
                if (item.IsLoader)
                {
                    InstallLoader(zip, LoaderDir);
                    loaderUpdated = true;
                }
                else ModCatalog.InstallArchive(game, zip);
                log($"Updated {item}.");
            }
            finally { try { File.Delete(zip); } catch (IOException) { } }
        }
        return loaderUpdated;
    }

    /// <summary>
    /// Copies the SWH2ModLoader/ entries of a loader archive into <paramref name="dir"/>. Files in use (the running
    /// exe and its dlls) are renamed to *.old first; everything else in the folder (Backup\, profile, state) stays.
    /// </summary>
    public static void InstallLoader(string zipPath, string dir)
    {
        const string prefix = LoaderId + "/";
        using var zip = ZipFile.OpenRead(zipPath);
        var entries = zip.Entries.Where(e => e.FullName.Replace('\\', '/').StartsWith(prefix, StringComparison.OrdinalIgnoreCase) && e.Name.Length > 0).ToList();
        if (!entries.Any(e => e.Name.Equals("SWH2.Core.dll", StringComparison.OrdinalIgnoreCase)))
            throw new InvalidDataException($"{Path.GetFileName(zipPath)} is not a mod loader archive.");
        var root = Path.GetFullPath(dir).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        var written = new List<(string Target, bool HadOld)>();
        try
        {
            foreach (var e in entries)
            {
                var target = Path.GetFullPath(Path.Combine(root, e.FullName.Replace('\\', '/')[prefix.Length..]));
                if (!target.StartsWith(root, StringComparison.OrdinalIgnoreCase)) continue; // zip-slip guard
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                bool hadOld = File.Exists(target);
                if (hadOld)
                {
                    var old = target + ".old";
                    if (File.Exists(old)) File.Delete(old);
                    File.Move(target, old);
                }
                written.Add((target, hadOld));
                e.ExtractToFile(target);
            }
        }
        catch
        {
            // Half an update would leave a loader that may not start: put the old files back.
            foreach (var (target, hadOld) in written)
                try
                {
                    if (File.Exists(target)) File.Delete(target);
                    if (hadOld) File.Move(target + ".old", target);
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
            throw;
        }
    }

    /// <summary>Deletes the *.old files a loader update left behind (they were in use then).</summary>
    public static void CleanupOldFiles(string? dir = null)
    {
        try
        {
            foreach (var f in Directory.GetFiles(dir ?? LoaderDir, "*.old", SearchOption.AllDirectories))
                try { File.Delete(f); } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
    }

    /// <summary>"1.10.0" &gt; "1.9.2"; non-numeric versions compare as text.</summary>
    public static bool IsNewer(string remote, string? local)
    {
        if (string.IsNullOrWhiteSpace(local)) return true;
        if (Version.TryParse(remote, out var r) && Version.TryParse(local, out var l)) return Normalize(r) > Normalize(l);
        return string.CompareOrdinal(remote, local) > 0;
    }

    static Version Normalize(Version v) => new(v.Major, Math.Max(v.Minor, 0), Math.Max(v.Build, 0), Math.Max(v.Revision, 0));

    static string AssetUrl(string indexUrl, string asset)
    {
        int slash = indexUrl.LastIndexOfAny(['/', '\\']);
        return indexUrl[..(slash + 1)] + Uri.EscapeDataString(asset);
    }

    static byte[] Download(string url)
    {
        if (!url.StartsWith("http", StringComparison.OrdinalIgnoreCase)) return File.ReadAllBytes(url);
        ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
        var request = (HttpWebRequest)WebRequest.Create(url);
        request.UserAgent = "SWH2ModLoader/" + ModCatalog.LoaderVersion.ToString(3);
        request.Timeout = 30000;
        request.ReadWriteTimeout = 60000;
        request.AutomaticDecompression = DecompressionMethods.GZip | DecompressionMethods.Deflate;
        // A fresh index every time (GitHub's CDN may otherwise hand out the previous one for a while).
        request.CachePolicy = new System.Net.Cache.RequestCachePolicy(System.Net.Cache.RequestCacheLevel.NoCacheNoStore);
        using var response = request.GetResponse();
        using var stream = response.GetResponseStream()!;
        using var ms = new MemoryStream();
        stream.CopyTo(ms);
        return ms.ToArray();
    }
}
