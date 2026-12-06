using System.Diagnostics;
using System.IO.Compression;
using System.Text;
using SWH2.Core;
using SWH2.Modding;

namespace SWH2.Mods.Coop;

/// <summary>
/// Network game → Collect logs: everything worth reading after a co-op session in one zip on the desktop — the
/// netplay logs of this game and of its instance folders (a host's has the guest's log too: swh2_net_guest.log), the
/// Steam / slot / input logs, the session and profile files, plus a summary (loader, game copy, applied mods).
/// </summary>
public static class LogCollector
{
    const long MaxFileBytes = 40L << 20;   // a longer log: its last 40 MB

    /// <summary>Writes the zip, returns its path.</summary>
    public static string Collect(GameInstall? game, string nick)
    {
        string desktop = Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);
        if (desktop.Length == 0 || !Directory.Exists(desktop)) desktop = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        string who = new string(NetSession.CleanName(nick).Select(c => char.IsLetterOrDigit(c) || c is '-' or '_' ? c : '_').ToArray());
        string zip = Path.Combine(desktop, $"SWH2-coop-logs-{(who.Length > 0 ? who + "-" : "")}{DateTime.Now:yyyyMMdd-HHmmss}.zip");
        var added = new List<string>();
        using (var file = new FileStream(zip, FileMode.Create, FileAccess.Write))
        using (var archive = new ZipArchive(file, ZipArchiveMode.Create))
        {
            string data = NetTest.Dir;
            if (Directory.Exists(data))
            {
                AddFolder(archive, data, "", added);
                AddKept(archive, data, "", added);
                foreach (var dir in Directory.GetDirectories(data, "instance*"))
                {
                    AddFolder(archive, dir, Path.GetFileName(dir) + "/", added);
                    AddKept(archive, dir, Path.GetFileName(dir) + "/", added);
                }
            }
            if (game != null)
            {
                foreach (var path in new[] { game.ProfilePath, game.StatePath })
                    if (File.Exists(path)) AddFile(archive, path, "loader/" + Path.GetFileName(path), added);
            }
            var entry = archive.CreateEntry("summary.txt");
            using var w = new StreamWriter(entry.Open(), new UTF8Encoding(false));
            w.Write(Summary(game, nick, added));
        }
        return zip;
    }

    /// <summary>A guest's zip to the host's running game (NetSession.SendLogs); the outcome as one line for the window.</summary>
    public static string SendToHost(string address, string zip)
    {
        if (!NetSession.ParseAddressSafe(address.Trim(), out var host, out var port)) return "Not sent to the host: no host address.";
        try { return $"Sent to the host: {NetSession.SendLogs(host, port, zip)} (on the host: coop_logs\\from_guest\\)."; }
        catch (Exception ex) when (ex is InvalidOperationException or IOException or System.Net.Sockets.SocketException)
        { return "Not sent to the host (its game must be running with Co-op): " + ex.Message; }
    }

    /// <summary>Opens Explorer on the zip's folder with the zip selected.</summary>
    public static void ShowInExplorer(string path) =>
        Process.Start(new ProcessStartInfo("explorer.exe", $"/select,\"{path}\"") { UseShellExecute = true })?.Dispose();

    static void AddFolder(ZipArchive archive, string dir, string prefix, List<string> added)
    {
        foreach (var path in Directory.GetFiles(dir))
        {
            string name = Path.GetFileName(path);
            if (!name.StartsWith("swh2_", StringComparison.OrdinalIgnoreCase)) continue;
            string ext = Path.GetExtension(name).ToLowerInvariant();
            if (ext is not (".log" or ".txt")) continue;
            if (name.Contains("_user_")) continue;   // the developer's kept copies of old sessions
            AddFile(archive, path, prefix + name, added);
        }
    }

    /// <summary>coop_logs\ (Coop dll NetLogKeep / CrashFilter): previous runs' logs of the last 2 days + the newest crash dump.</summary>
    static void AddKept(ZipArchive archive, string dir, string prefix, List<string> added)
    {
        string kept = Path.Combine(dir, "coop_logs");
        if (!Directory.Exists(kept)) return;
        var since = DateTime.Now.AddDays(-2);
        foreach (var path in Directory.GetFiles(kept, "*.log").Where(p => File.GetLastWriteTime(p) >= since))
            AddFile(archive, path, prefix + "coop_logs/" + Path.GetFileName(path), added);
        var dump = Directory.GetFiles(kept, "crash-*.dmp").OrderByDescending(p => p).FirstOrDefault();
        if (dump != null) AddFile(archive, dump, prefix + "coop_logs/" + Path.GetFileName(dump), added);
    }

    static void AddFile(ZipArchive archive, string path, string entryName, List<string> added)
    {
        try
        {
            // The game may have them open (it appends as it plays).
            using var src = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            if (src.Length > MaxFileBytes) src.Seek(-MaxFileBytes, SeekOrigin.End);
            var entry = archive.CreateEntry(entryName, CompressionLevel.Optimal);
            entry.LastWriteTime = File.GetLastWriteTime(path);
            using var dst = entry.Open();
            src.CopyTo(dst);
            added.Add($"{entryName}  ({new FileInfo(path).Length / 1024} KB, {File.GetLastWriteTime(path):yyyy-MM-dd HH:mm:ss})");
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            added.Add($"{entryName}  NOT READ: {ex.Message}");
        }
    }

    static string Summary(GameInstall? game, string nick, List<string> added)
    {
        var sb = new StringBuilder();
        sb.AppendLine($"SWH2 co-op logs, collected {DateTime.Now:yyyy-MM-dd HH:mm:ss} by {nick}");
        sb.AppendLine($"Loader {ModCatalog.LoaderVersion}, Windows {Environment.OSVersion.Version}");
        if (game != null)
        {
            sb.AppendLine($"Game: {game.Root} ({game.Store}), running: {game.IsRunning}");
            try { sb.AppendLine("Fingerprint: " + NetSession.Fingerprint(game)); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException) { sb.AppendLine("Fingerprint: " + ex.Message); }
            try
            {
                sb.AppendLine("Mods in the Mods folder:");
                foreach (var m in ModCatalog.Discover(game)) sb.AppendLine($"    {m.Id} {m.Version}");
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException) { sb.AppendLine("    " + ex.Message); }
        }
        else sb.AppendLine("Game: no game folder set in the loader");
        sb.AppendLine();
        sb.AppendLine("Files:");
        foreach (var a in added) sb.AppendLine("    " + a);
        return sb.ToString();
    }
}
