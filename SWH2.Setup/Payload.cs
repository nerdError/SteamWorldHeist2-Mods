using System.IO.Compression;
using System.Text;
using System.Web.Script.Serialization;

namespace SWH2.Setup;

/// <summary>
/// What this setup installs: a zip appended to the exe (tools/package.ps1), laid out like the game folder
/// (SWH2ModLoader\…, Mods\&lt;Id&gt;\…) plus setup.json. The exe ends with the zip's offset (8 bytes) and "SWH2PACK".
/// </summary>
public sealed class Payload
{
    const string Magic = "SWH2PACK";

    public SetupInfo Info { get; private set; } = new();
    public ZipArchive Zip { get; private set; } = null!;

    /// <summary>Mods\&lt;Id&gt; folders in the payload with their mod.json version.</summary>
    public List<(string Id, string Version)> Mods { get; } = [];
    public string LoaderVersion => Info.LoaderVersion ?? "";

    public static Payload Open(string exePath)
    {
        var bytes = File.ReadAllBytes(exePath);
        int n = bytes.Length;
        if (n < 16 || Encoding.ASCII.GetString(bytes, n - 8, 8) != Magic)
            throw new InvalidDataException("This setup has no mods packed into it (build it with build.cmd).");
        long offset = BitConverter.ToInt64(bytes, n - 16);
        var zip = new ZipArchive(new MemoryStream(bytes, (int)offset, (int)(n - 16 - offset), false), ZipArchiveMode.Read);
        var p = new Payload { Zip = zip };
        if (zip.GetEntry("setup.json") is { } info)
            using (var r = new StreamReader(info.Open(), Encoding.UTF8))
                p.Info = new JavaScriptSerializer().Deserialize<SetupInfo>(r.ReadToEnd()) ?? new();
        foreach (var e in zip.Entries.Where(e => e.Name == "mod.json"))
        {
            var parts = e.FullName.Replace('\\', '/').Split('/');
            if (parts.Length != 3 || parts[0] != "Mods") continue;
            using var r = new StreamReader(e.Open(), Encoding.UTF8);
            var json = new JavaScriptSerializer().DeserializeObject(r.ReadToEnd()) as Dictionary<string, object>;
            p.Mods.Add((parts[1], json != null && json.TryGetValue("version", out var v) ? v as string ?? "" : ""));
        }
        return p;
    }

    /// <summary>
    /// Copies the payload into the game folder: the loader's program files are overwritten (Backup\, profile.json,
    /// state.json, Reports\ stay), every packed mod's folder is replaced (its settings live in profile.json).
    /// </summary>
    public void Extract(string gameDir, Action<string> log)
    {
        var root = Path.GetFullPath(gameDir).TrimEnd('\\') + "\\";
        foreach (var (id, version) in Mods)
        {
            var dir = Path.Combine(root, "Mods", id);
            if (Directory.Exists(dir)) Directory.Delete(dir, true);
            log($"Mods\\{id} {version}");
        }
        log($"SWH2ModLoader {LoaderVersion}");
        foreach (var e in Zip.Entries)
        {
            var path = e.FullName.Replace('\\', '/');
            if (e.Name.Length == 0 || path == "setup.json") continue;
            if (path == "README.txt") path = "SWH2ModLoader/GUIDE.txt"; // keeps the game folder clean
            if (!path.StartsWith("SWH2ModLoader/", StringComparison.Ordinal) && !path.StartsWith("Mods/", StringComparison.Ordinal)) continue;
            var target = Path.GetFullPath(Path.Combine(root, path.Replace('/', '\\')));
            if (!target.StartsWith(root, StringComparison.OrdinalIgnoreCase)) continue; // zip-slip guard
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            e.ExtractToFile(target, true);
        }
    }
}

/// <summary>setup.json in the payload.</summary>
public sealed class SetupInfo
{
    /// <summary>Shown in the window, e.g. "Mod loader + Co-op".</summary>
    public string Title { get; set; } = "Mod loader";
    public string? LoaderVersion { get; set; }
    /// <summary>Mods turned on in the profile after installing (then the loader applies them).</summary>
    public List<string> Enable { get; set; } = [];
    /// <summary>Mods turned off first (can't be on together with <see cref="Enable"/>, e.g. RemoteCoop for Coop).</summary>
    public List<string> Disable { get; set; } = [];
}
