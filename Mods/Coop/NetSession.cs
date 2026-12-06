using System.Diagnostics;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Text;
using SWH2.Core;
using SWH2.Modding;

namespace SWH2.Mods.Coop;

/// <summary>
/// Starting a network game (the loader's Network game… window, <c>swh2 nettest play</c>): the player's profile
/// (nickname, last address) and the session file the Coop dll reads at game start:
/// <code>
/// host [address:]port     (or: join address:port)
/// name nickname
/// save path             (host: the save slot file the guest's loader fetches, see FetchSave)
/// </code>
/// The game reads its save slots only at start, so a joining loader first gets the host's save from the host's
/// running game and puts it into one of the guest's slots (the old one kept as a save bank), then starts the game.
/// in %APPDATA%\Thunderful\SteamWorld Heist II\swh2_net_session.txt. The dll renames it to swh2_net_session.used.txt
/// once read, so the next start of the game is single-player again.
/// </summary>
public static class NetSession
{
    public const int DefaultPort = 27015;
    public static string SessionFile(string dir) => Path.Combine(dir, "swh2_net_session.txt");
    public static string ProfileFile => Path.Combine(NetTest.Dir, "swh2_coop_profile.txt");

    public sealed class Profile
    {
        public string Name = Environment.UserName;
        public bool Host = true;
        public int Port = DefaultPort;
        public string Address = "";
        /// <summary>Host: the save slot (0-based) the guest's loader gets; -1 = the most recently saved one; <see cref="NewGameShare"/> = a new game.</summary>
        public int ShareSlot = -1;
        /// <summary>Host, new game: the slot (0-based) the new game goes into (what is there is kept as a save bank).</summary>
        public int NewGameSlot = SaveBanks.GameSlots - 1;
        /// <summary>Guest: fetch the host's save before the game starts, into <see cref="GuestSlot"/> (0-based).</summary>
        public bool GetSave = true;
        public int GuestSlot = SaveBanks.GameSlots - 1;
        /// <summary>Host: a Steam lobby too (session "steam host", steamnet.c): friends join from the Steam friends list.</summary>
        public bool Steam = true;
        /// <summary>Host: open the port on the router (UPnP, <see cref="Connectivity.OpenPort"/>) from the Network game window.</summary>
        public bool Upnp = true;
        /// <summary>Host: listen only on this address ("127.0.0.1": tests on one PC, no firewall question); not kept.</summary>
        public string Bind = "";
        /// <summary>Network game window: size and log height (0 = fit the window to its content).</summary>
        public int WindowWidth, WindowHeight, LogHeight;
    }

    public static Profile Load()
    {
        var p = new Profile();
        if (!File.Exists(ProfileFile)) return p;
        foreach (var line in File.ReadAllLines(ProfileFile))
        {
            int eq = line.IndexOf('=');
            if (eq <= 0) continue;
            string k = line.Substring(0, eq).Trim(), v = line.Substring(eq + 1).Trim();
            switch (k)
            {
                case "name": p.Name = v; break;
                case "mode": p.Host = v != "join"; break;
                case "port": if (int.TryParse(v, out int port)) p.Port = port; break;
                case "address": p.Address = v; break;
                case "share": if (int.TryParse(v, out int share)) p.ShareSlot = share; break;
                case "getsave": p.GetSave = v != "0"; break;
                case "guestslot": if (int.TryParse(v, out int gs) && gs >= 0) p.GuestSlot = gs; break;
                case "steam": p.Steam = v != "0"; break;
                case "upnp": p.Upnp = v != "0"; break;
                case "newslot": if (int.TryParse(v, out int ns) && ns >= 0) p.NewGameSlot = ns; break;
                case "window": if (v.Split('x') is [var w, var h, var l] && int.TryParse(w, out p.WindowWidth) && int.TryParse(h, out p.WindowHeight)) int.TryParse(l, out p.LogHeight); break;
            }
        }
        return p;
    }

    public static void Save(Profile p)
    {
        Directory.CreateDirectory(NetTest.Dir);
        File.WriteAllLines(ProfileFile, [$"name={p.Name}", $"mode={(p.Host ? "host" : "join")}", $"port={p.Port}", $"address={p.Address}",
            $"share={p.ShareSlot}", $"getsave={(p.GetSave ? 1 : 0)}", $"guestslot={p.GuestSlot}", $"steam={(p.Steam ? 1 : 0)}", $"upnp={(p.Upnp ? 1 : 0)}", $"newslot={p.NewGameSlot}",
            $"window={p.WindowWidth}x{p.WindowHeight}x{p.LogHeight}"]);
    }

    /// <summary>Profile.ShareSlot: start a new game (the save shipped with the mod) instead of giving an existing slot.</summary>
    public const int NewGameShare = -2;

    /// <summary>
    /// Host, "a new game": the save shipped with the mod (start of the first mission) goes into p.NewGameSlot — what was
    /// there is kept as an "auto …" save bank — and that slot is shared from now on (the next start continues the run
    /// instead of starting over).
    /// </summary>
    static string PutNewGame(GameInstall game, ref SaveBanks? saves, Profile p, string? dataDir)
    {
        // GOG keeps the saves without an account folder; a Steam copy that never saved has no account folder yet.
        saves ??= SaveBanks.ForGame(game)
            ?? throw new InvalidOperationException("No save folder of this game yet: start the game once (to the main menu), close it, then start again.");
        byte[] dat;
        using (var s = typeof(NetSession).Assembly.GetManifestResourceStream("newgame.dat")
                       ?? throw new InvalidOperationException("The new-game save is missing from NE Co-op (reinstall the mod)."))
        using (var ms = new MemoryStream()) { s.CopyTo(ms); dat = ms.ToArray(); }
        int slot = Math.Max(0, p.NewGameSlot);
        var kept = saves.Put(slot, dat);
        p.ShareSlot = slot;
        if (dataDir == null) Save(p);
        var text = $"New game: put into your slot {slot + 1} (start of the first mission)." +
                   (kept != null ? $" What was there is kept as the save bank \"{kept.Name}\" (Save banks… in the loader)." : "");
        var enabled = ModProfile.Load(game).Enabled.Where(id => id is "Randomizer" or "Challenges").ToList();
        if (enabled.Count > 0)
            text += Environment.NewLine + $"Note: the new-game save was made without {string.Join(" / ", enabled)}; their changes may only show from the next mission.";
        return text + Environment.NewLine + "Next time this slot is shared (your run goes on): pick \"a new game\" again only to start over.";
    }

    /// <summary>A nickname the dll and the game's text can carry: printable, no spaces at the ends, at most 20 characters.</summary>
    public static string CleanName(string name)
    {
        var clean = new string(name.Where(c => !char.IsControl(c) && c != '"').ToArray()).Trim();
        if (clean.Length > 20) clean = clean.Substring(0, 20).TrimEnd();
        if (Encoding.UTF8.GetByteCount(clean) > 60) clean = clean.Substring(0, 10);
        return clean;
    }

    /// <summary>"1.2.3.4:27015" / "host.example:27015" / "1.2.3.4" (default port).</summary>
    public static (string Host, int Port) ParseAddress(string text)
    {
        text = text.Trim();
        if (text.Length == 0) throw new InvalidOperationException("Enter the host's address (IP or name, optionally :port).");
        int colon = text.LastIndexOf(':');
        if (colon > 0 && int.TryParse(text.Substring(colon + 1), out int port) && port is > 0 and < 65536) return (text.Substring(0, colon), port);
        if (text.Contains(' ')) throw new InvalidOperationException($"Not an address: {text}");
        return (text, DefaultPort);
    }

    public static bool ParseAddressSafe(string text, out string host, out int port)
    {
        try { (host, port) = ParseAddress(text); return true; }
        catch (InvalidOperationException) { host = ""; port = 0; return false; }
    }

    /// <summary>The host's game can't be reached (not started, wrong address, firewall): worth trying again.</summary>
    public sealed class HostUnreachableException(string message) : InvalidOperationException(message);

    /// <summary>
    /// Writes the session file and (optionally) starts the game. Returns what to tell the player. step: the join's
    /// steps as they start ("connect", "check", "save", "launch"), for the join window (JoinForm).
    /// </summary>
    public static string Start(GameInstall game, Profile p, bool launch, string? dataDir = null, Action<string>? step = null)
    {
        // Kept whatever happens next (a refused join kept nothing before: the player typed everything again).
        if (dataDir == null) Save(p);
        if (game.IsRunning) throw new InvalidOperationException("The game is running: close it first (the network game is set up at game start).");
        if (!NetTest.InstalledWithNetTest(game))
            throw new InvalidOperationException("NE Co-op is not applied to this game: tick it in the loader and click Apply to game first.");
        var sb = new StringBuilder();
        // Mods\Coop updated (new dll) but not applied: the old Lua in the game's pak with the new dll — the host took the
        // battle for a bar (no combat file), the guest's rejoins never worked (2026-11-29, laptop test 10).
        if (dataDir == null && LuaStale(game))
        {
            var log = new StringBuilder();
            Pipeline.Install(game, ModProfile.Load(game), line => log.AppendLine(line));
            if (LuaStale(game))
                throw new InvalidOperationException("NE Co-op in the game is older than the one in Mods\\Coop, and applying the mods again did not fix it: click Apply to game in the loader, then start again.");
            sb.AppendLine("NE Co-op was updated since the last Apply: the mods were applied to the game again.");
        }
        string name = CleanName(p.Name);
        if (name.Length == 0) throw new InvalidOperationException("Enter a nickname.");
        p.Name = name;
        string dir = dataDir ?? NetTest.Dir;
        Directory.CreateDirectory(dir);
        // A test's control file would win over the session (dll): it is only for the developer test runs.
        if (dataDir == null && File.Exists(NetTest.ControlFile)) File.Delete(NetTest.ControlFile);
        var lines = new List<string>();
        if (p.Host)
        {
            if (p.Port is <= 0 or >= 65536) throw new InvalidOperationException("Port: 1–65535.");
            lines.Add(p.Bind.Length > 0 ? $"host {p.Bind}:{p.Port}" : $"host {p.Port}");
            sb.AppendLine($"Hosting on port {p.Port} as {name}. Tell the other player one of your addresses:");
            foreach (var a in LocalAddresses()) sb.AppendLine($"    {a}:{p.Port}");
            sb.AppendLine("Over the internet: the Network game window opens the port on the router (UPnP) and shows your internet address; without UPnP");
            sb.AppendLine("forward TCP port " + p.Port + " on your router to this PC by hand and give your public IP — or both join the same");
            sb.AppendLine("virtual LAN (Radmin VPN, ZeroTier, Tailscale…) and use its address. Windows asks once whether the game may use the network: allow it.");
            var saves = SaveBanks.ForGame(game);
            if (p.ShareSlot == NewGameShare) sb.AppendLine(PutNewGame(game, ref saves, p, dataDir));
            var shared = saves == null ? null : SharedSlot(saves, p.ShareSlot);
            if (shared != null)
            {
                lines.Add($"save {saves!.SlotPath(shared.Index)}");
                lines.Add("continue");   // the game loads that slot by itself at the main menu (as the guest's does)
                sb.AppendLine($"The guest's loader gets your save slot {shared.Index + 1} (saved {shared.Modified:yyyy-MM-dd HH:mm}) when it joins; your game loads that slot by itself.");
                sb.AppendLine("It reads the file at that moment — if you saved later, the guest joins again from its loader to get the new one.");
            }
            else sb.AppendLine("No save to give the guest (no used slot yet): the guest has to bring a copy of your save.");
            lines.Add($"info {Fingerprint(game)}");
            if (p.Steam && game.Store != "GOG")
            {
                lines.Add("steam host");
                sb.AppendLine("Through Steam too: a friend right-clicks you in the Steam friends list → Join game (or you invite them from the");
                sb.AppendLine("Steam overlay, Shift+Tab). No address, no port forwarding, no VPN. Their game must have NE Co-op applied.");
            }
        }
        else
        {
            var (host, port) = ParseAddress(p.Address);
            lines.Add($"join {host}:{port}");
            sb.AppendLine($"Joining {host}:{port} as {name}.");
            step?.Invoke("connect");
            string hostInfo = FetchInfo(host, port);
            step?.Invoke("check");
            sb.AppendLine(CheckSameGame(game, hostInfo));
            if (p.GetSave)
            {
                var saves = SaveBanks.ForGame(game) ?? throw new InvalidOperationException(
                    "Your game has no save folder yet: start it once, make a save, quit, then join (or untick \"Get the host's save\").");
                step?.Invoke("save");
                var got = FetchSave(host, port);
                var (data, hostFile) = (got.Data, got.HostFile);
                // This PC's copy of the same campaign is newer (the host plays an older copy): say so before replacing it.
                if (got.Campaign.Length > 0 && CoopCampaign.NewerCopy(saves, got.Campaign, got.Stamp) is { } newer)
                    sb.AppendLine($"NOTE: your slot {newer.Slot + 1} has a newer copy of this co-op campaign ({newer.Copy.Saved:yyyy-MM-dd HH:mm}) than the host's " +
                                  $"({DateTime.FromFileTimeUtc((long)got.Stamp).ToLocalTime():yyyy-MM-dd HH:mm}): to go on from yours, host it yourself from that slot.");
                var kept = saves.Put(p.GuestSlot, data);
                if (got.Campaign.Length > 0) new CoopCampaign(got.Campaign, "guest", got.HostNick, name, got.Stamp).Write(saves.SlotPath(p.GuestSlot));
                // A save from inside the host's mission: the game takes the host's battle from where it was saved.
                if (got.LogFrom > 0) lines.Add($"from {got.LogFrom} {got.TurnEnds} {(got.InBattle ? "battle" : "map")}");
                lines.Add($"slot {saves.SlotPath(p.GuestSlot)}");   // the game puts the host's next battles there itself
                sb.AppendLine($"Got the host's save ({hostFile}, {data.Length / 1024} KB) and put it into your slot {p.GuestSlot + 1}" +
                              (kept != null ? $"; what was there is kept as save bank \"{kept.Name}\" (Save banks… in the loader)." : "."));
                sb.AppendLine(got.InBattle
                    ? $"The host is in a battle: the game loads slot {p.GuestSlot + 1} by itself — you land in the host's battle."
                    : $"The game loads slot {p.GuestSlot + 1} by itself; then enter the mission the host enters.");
            }
        }
        lines.Add($"name {name}");
        File.WriteAllLines(SessionFile(dir), lines, new UTF8Encoding(false));
        if (dataDir == null) Save(p);   // the cleaned name; --data: a test copy, not the player's profile
        sb.AppendLine(p.Host
            ? "Go into the battle first; then the guest joins (its loader gets your save from inside the battle) and lands in it. Until the guest is in, your crew waits."
            : "Both: the same save and the same mission; your game follows the host's.");
        sb.AppendLine("The network game is for this one start of the game; start it again from here next time.");
        if (launch)
        {
            step?.Invoke("launch");
            Process.Start(new ProcessStartInfo(game.ExePath) { WorkingDirectory = game.Root, UseShellExecute = true })?.Dispose();
            sb.AppendLine("Game started.");
        }
        return sb.ToString().TrimEnd();
    }

    /// <summary>The slot the host shares: the asked one if it is used, else the most recently saved; null = no save.</summary>
    public static SaveBanks.Slot? SharedSlot(SaveBanks saves, int wanted)
    {
        var used = saves.Slots().Where(s => s.Used).ToList();
        return used.FirstOrDefault(s => s.Index == wanted) ?? used.OrderByDescending(s => s.Modified).FirstOrDefault();
    }

    /// <summary>
    /// Gets the host's save from the host's running game (nettcp.c): "getsave" on the game port, the answer is
    /// "save &lt;size&gt; &lt;file name&gt; &lt;log bytes&gt; &lt;turn ends&gt;" + the bytes, or "nosave &lt;reason&gt;". Log bytes &gt; 0:
    /// the save was written inside the host's mission, when its log was that long.
    /// </summary>
    public sealed record Fetched(byte[] Data, string HostFile, long LogFrom, int TurnEnds, bool InBattle, string Campaign = "", ulong Stamp = 0, string HostNick = "");

    public static Fetched FetchSave(string host, int port, int timeoutMs = 8000)
    {
        using var client = Connect(host, port, timeoutMs);
        var stream = client.GetStream();
        // "getsave 2 0 fresh": "save2 <size> <log bytes> <turn ends> <battle|map> <stamp> <campaign> <host nick>	<file>" (nettcp.c);
        // "fresh": a host on the map saves first (up to ~12 s), so the guest's map has what the host did since its last save
        string line = Ask(stream, "getsave 2 0 fresh", host, port);
        if (line.StartsWith("nosave ", StringComparison.Ordinal)) throw new InvalidOperationException("The host has no save to give: " + line.Substring(7));
        string v2File = "", campaign = "", hostNick = "";
        ulong stamp = 0;
        if (line.StartsWith("save2 ", StringComparison.Ordinal))
        {
            int tab = line.IndexOf('	');
            var f = (tab > 0 ? line.Substring(0, tab) : line).Split(' ');
            if (f.Length < 8 || !ulong.TryParse(f[5], out stamp)) throw new InvalidOperationException($"Unexpected answer from the host: {line}");
            v2File = tab > 0 ? line.Substring(tab + 1) : "save";
            campaign = f[6] == "-" ? "" : f[6];
            hostNick = f[7] == "-" ? "" : f[7];
            line = $"save {f[1]} {v2File} {f[2]} {f[3]} {f[4]}";
        }
        var parts = line.Split(' ');
        if (parts.Length < 2 || parts[0] != "save" || !int.TryParse(parts[1], out int size) || size <= 0 || size > 64 << 20)
            throw new InvalidOperationException($"Unexpected answer from the host: {line}");
        var data = new byte[size];
        try
        {
            for (int got = 0, k; got < size; got += k)
                if ((k = stream.Read(data, got, size - got)) <= 0) throw new InvalidOperationException("The connection to the host broke while getting the save.");
        }
        catch (IOException) { throw new InvalidOperationException("The connection to the host broke while getting the save."); }
        if (size < 4 || Encoding.ASCII.GetString(data, 0, 4) != "SWH2") throw new InvalidOperationException("What the host sent is not a SteamWorld Heist II save.");
        // "save <size> <file> <log bytes> <turn ends> <battle|map>"
        long from = 0;
        int ends = 0;
        bool withLog = parts.Length >= 6 && parts[parts.Length - 1] is "battle" or "map"
            && long.TryParse(parts[parts.Length - 3], out from) && int.TryParse(parts[parts.Length - 2], out ends);
        if (!withLog) { from = 0; ends = 0; }
        bool battle = withLog && parts[parts.Length - 1] == "battle" && from > 0;
        string file = string.Join(" ", parts.Skip(2).Take(parts.Length - 2 - (withLog ? 3 : 0)));
        return new Fetched(data, file.Length > 0 ? file : "save", from, ends, battle, campaign, stamp, hostNick);
    }

    static TcpClient Connect(string host, int port, int timeoutMs)
    {
        var client = new TcpClient();
        try
        {
            var connect = client.BeginConnect(host, port, null, null);
            if (!connect.AsyncWaitHandle.WaitOne(timeoutMs)) throw new SocketException((int)SocketError.TimedOut);
            client.EndConnect(connect);
        }
        catch (SocketException ex)
        {
            client.Dispose();
            throw new HostUnreachableException($"Can't reach the host's game at {host}:{port} ({ex.SocketErrorCode}). " +
                "The host starts their game first (from their loader, Host a game); check the address, the port forwarding / VPN and the host's firewall.");
        }
        client.ReceiveTimeout = 30000;
        return client;
    }

    /// <summary>Sends a request line, returns the first answer line.</summary>
    static string Ask(NetworkStream stream, string request, string host, int port)
    {
        var ask = Encoding.ASCII.GetBytes(request + "\n");
        stream.Write(ask, 0, ask.Length);
        return ReadLine(stream, host, port);
    }

    static string ReadLine(NetworkStream stream, string host, int port)
    {
        var head = new List<byte>();
        try
        {
            for (int b; (b = stream.ReadByte()) != '\n';)
            {
                if (b < 0 || head.Count > 4000) throw new InvalidOperationException($"The host at {host}:{port} didn't answer (an older Co-op version, or not the game?).");
                head.Add((byte)b);
            }
        }
        catch (IOException) { throw new InvalidOperationException($"The host at {host}:{port} didn't answer in time (an older Co-op version?)."); }
        return Encoding.UTF8.GetString(head.ToArray()).TrimEnd('\r');
    }

    /// <summary>
    /// Sends a guest's log zip to the host's running game ("putlogs", nettcp.c ReceiveLogs): it lands in the host's
    /// coop_logs\from_guest\. Returns the file name on the host.
    /// </summary>
    public static string SendLogs(string host, int port, string zip, int timeoutMs = 8000)
    {
        var data = File.ReadAllBytes(zip);
        using var client = Connect(host, port, timeoutMs);
        var stream = client.GetStream();
        var head = Encoding.ASCII.GetBytes($"putlogs {data.Length} {Path.GetFileName(zip)}\n");
        try
        {
            stream.Write(head, 0, head.Length);
            stream.Write(data, 0, data.Length);
        }
        catch (IOException) { throw new InvalidOperationException("The connection to the host broke while sending the logs."); }
        string line = ReadLine(stream, host, port);
        if (!line.StartsWith("ok ", StringComparison.Ordinal))
            throw new InvalidOperationException(line.StartsWith("no ", StringComparison.Ordinal) ? line.Substring(3) : $"The host's game didn't take the logs (an older Co-op version?): {line}");
        return line.Substring(3);
    }

    /// <summary>The host's fingerprint (<see cref="Fingerprint"/>) from its running game; "-" = the host's loader gave none.</summary>
    public static string FetchInfo(string host, int port, int timeoutMs = 8000)
    {
        using var client = Connect(host, port, timeoutMs);
        client.ReceiveTimeout = 8000;
        string line = Ask(client.GetStream(), "getinfo", host, port);
        if (!line.StartsWith("info ", StringComparison.Ordinal)) throw new InvalidOperationException($"Unexpected answer from the host: {line}");
        return line.Substring(5);
    }

    /// <summary>Where the host's game is, from its "getstatus" answer (netplay.c StateWatch).</summary>
    public sealed record HostStatus(bool Reachable, string Place, string Guest, string Mission, string Name, string Info, string Error)
    {
        public static HostStatus Unreachable(string error) => new(false, "", "", "", "", "", error);
    }

    /// <summary>
    /// Asks the host's game where it is: "getinfo" first (every version answers it; an older dll would take an unknown
    /// first line for a guest and drop the real one), "getstatus" only when the Co-op dll is the same as this one's.
    /// </summary>
    public static HostStatus FetchStatus(GameInstall? game, string host, int port, int timeoutMs = 2500)
    {
        string info;
        try { info = FetchInfo(host, port, timeoutMs); }
        catch (InvalidOperationException ex) { return HostStatus.Unreachable(ex.Message); }
        var dll = System.Text.RegularExpressions.Regex.Match(info, @"^dll=(\S+)");
        string mine = game == null ? "" : DllId(Path.Combine(game.ModsDir, "Coop", "swh2coop.dll"));
        if (!dll.Success || dll.Groups[1].Value != mine) return new HostStatus(true, "", "", "", "", info, "");
        try
        {
            using var client = Connect(host, port, timeoutMs);
            client.ReceiveTimeout = timeoutMs;
            string line = Ask(client.GetStream(), "getstatus", host, port);
            if (!line.StartsWith("status ", StringComparison.Ordinal)) return new HostStatus(true, "", "", "", "", info, "");
            string Field(string key)
            {
                var m = System.Text.RegularExpressions.Regex.Match(line, $@"\b{key}=(\S+)");
                return m.Success && m.Groups[1].Value != "-" ? m.Groups[1].Value : "";
            }
            return new HostStatus(true, Field("place"), Field("guest"), Field("mission"), Field("name"), info, "");
        }
        catch (InvalidOperationException ex) { return HostStatus.Unreachable(ex.Message); }
    }

    /// <summary>The loader's join steps of this start, for the guest's game: its dll sends them to the host with its log.</summary>
    public static string JoinLogFile => Path.Combine(NetTest.Dir, "swh2_coop_join.log");

    /// <summary>
    /// What both games must share to stay in sync: "dll=&lt;Coop dll&gt; data=&lt;installed paks&gt; mods=&lt;installed mods&gt;".
    /// The modded paks are the same for Steam and GOG (the mods' output is deterministic), the exes are not — exe-only
    /// mod differences show in the mod list.
    /// </summary>
    public static string Fingerprint(GameInstall game)
    {
        var state = new GameFiles(game).State;
        // Per pak (the error then says which one differs). A pak no mod changed counts as "original": the Steam and GOG
        // Game2.pak differ, yet play the same.
        string data = string.Join(",", GameInstall.PakNames.Select(pak =>
            pak + ":" + (state.InstalledHashes.TryGetValue(pak, out var h) ? Short(h) : "original")));
        string mods = state.InstalledHashes.Count > 0 && state.Description != null ? state.Description : "none";
        mods = new string(mods.Where(c => !char.IsControl(c)).ToArray());
        if (Encoding.UTF8.GetByteCount(mods) > 800) mods = mods.Substring(0, 300) + "…";
        return $"dll={DllId(Path.Combine(game.ModsDir, "Coop", "swh2coop.dll"))} data={data} mods={mods}";
    }

    /// <summary>
    /// The Coop dll's source id ("src:" + the hash of its sources that build.cmd compiles in as "SWH2COOP_SRC=..."):
    /// two PCs that built the same sources with different compiler versions get different dll bytes, but the same id.
    /// An older dll without it: "file:" + the file hash. "none" = no dll.
    /// </summary>
    public static string DllId(string dll)
    {
        if (!File.Exists(dll)) return "none";
        var bytes = File.ReadAllBytes(dll);
        var marker = Encoding.ASCII.GetBytes("SWH2COOP_SRC=");
        for (int i = 0; i + marker.Length < bytes.Length; i++)
        {
            int k = 0;
            while (k < marker.Length && bytes[i + k] == marker[k]) k++;
            if (k < marker.Length) continue;
            var id = new StringBuilder();
            for (int j = i + k; j < bytes.Length && id.Length < 16 && bytes[j] != 0; j++) id.Append((char)bytes[j]);
            if (id.Length > 0 && id.ToString() != "unknown") return "src:" + id;
        }
        return "file:" + Short(GameFiles.Hash(dll));
    }

    /// <summary>
    /// The coop.lua in the game's pak was installed with another Coop dll than the one in Mods\Coop now (its
    /// <c>C.dllSrc</c>, filled in by CoopInstall.CoopLua): the mod folder was updated, Apply to game not clicked.
    /// </summary>
    public static bool LuaStale(GameInstall game)
    {
        string dll = DllId(Path.Combine(game.ModsDir, "Coop", "swh2coop.dll"));
        if (!dll.StartsWith("src:", StringComparison.Ordinal)) return false;   // an old dll: nothing to compare
        try
        {
            using var content = new GameContent(GameInstall.PakNames.Select(n => (n, game.PakPath(n))));
            const string lua = "Lua/Mod/coop.lua";
            if (!content.Exists(lua)) return true;
            var m = System.Text.RegularExpressions.Regex.Match(content.ReadText(lua), @"C\.dllSrc = ""([^""]*)""");
            return !m.Success || m.Groups[1].Value != dll;
        }
        catch (IOException) { return false; }
    }

    static string Short(string hash) => hash.Length > 12 ? hash.Substring(0, 12) : hash;

    /// <summary>Throws with what differs when the host's game can't stay in sync with this one; else a line for the player.</summary>
    public static string CheckSameGame(GameInstall game, string hostInfo)
    {
        if (hostInfo == "-") return "Note: the host's loader didn't say which mods it has — make sure both applied the same mods.";
        static (string Dll, string Data, string Mods) Parse(string s)
        {
            var m = System.Text.RegularExpressions.Regex.Match(s, @"^dll=(\S+) data=(\S+) mods=(.*)$");
            return m.Success ? (m.Groups[1].Value, m.Groups[2].Value, m.Groups[3].Value) : ("?", "?", s);
        }
        var host = Parse(hostInfo);
        var mine = Parse(Fingerprint(game));
        string nl = Environment.NewLine;
        string both = $"{nl}  Mods, host: {host.Mods}{nl}  Mods, you:  {mine.Mods}";
        if (host.Dll != mine.Dll)
        {
            string why = host.Dll.StartsWith("src:") && mine.Dll.StartsWith("src:")
                ? "the two Co-op dlls were built from different sources (different mod pack versions, or one of you changed / didn't rebuild it)"
                : host.Dll == "none" || mine.Dll == "none"
                    ? "one of you has no Co-op dll in Mods\\Coop (apply NE Co-op in the loader)"
                    : "one of you has an older NE Co-op whose dll can't say its source version";
            throw new InvalidOperationException($"NE Co-op differs between you and the host: {why}.{nl}" +
                $"  Co-op dll, host: {host.Dll}{nl}  Co-op dll, you:  {mine.Dll}{both}{nl}" +
                "Both install the same mod pack version (the same build), Apply, then try again.");
        }
        if (host.Data != mine.Data)
        {
            var differs = DataParts(host.Data).Where(kv => DataParts(mine.Data).TryGetValue(kv.Key, out var v) ? v != kv.Value : true)
                .Select(kv => $"{kv.Key} (host {kv.Value}, you {(DataParts(mine.Data).TryGetValue(kv.Key, out var v) ? v : "?")})").ToList();
            throw new InvalidOperationException("Your game data differs from the host's — the battle would go out of sync." +
                (differs.Count > 0 ? $" Different: {string.Join(", ", differs)}." : $"{nl}  data, host: {host.Data}{nl}  data, you:  {mine.Data}") +
                $"{both}{nl}Both apply exactly the same mods with the same settings (Randomizer: the same seed), then try again.");
        }
        if (host.Mods != mine.Mods)
            return "Warning: the game data matches the host's, but the mod lists differ (exe mods, e.g. Turbo or More Save Slots):" + both;
        return $"Same mods and game data as the host (Co-op dll {mine.Dll}).";
    }

    /// <summary>"Game.pak:ABC,Game2.pak:original" -> pak -> id; an older loader's single hash -> "paks" -> it.</summary>
    static Dictionary<string, string> DataParts(string data)
    {
        var d = new Dictionary<string, string>();
        foreach (var part in data.Split(','))
        {
            int c = part.LastIndexOf(':');
            if (c > 0) d[part.Substring(0, c)] = part.Substring(c + 1);
            else d["paks"] = part;
        }
        return d;
    }

    /// <summary>IPv4 addresses of the network adapters that are up (loopback excluded).</summary>
    public static IEnumerable<string> LocalAddresses()
    {
        var list = new List<string>();
        try
        {
            foreach (var nic in NetworkInterface.GetAllNetworkInterfaces())
            {
                if (nic.OperationalStatus != OperationalStatus.Up || nic.NetworkInterfaceType == NetworkInterfaceType.Loopback) continue;
                foreach (var a in nic.GetIPProperties().UnicastAddresses)
                    if (a.Address.AddressFamily == AddressFamily.InterNetwork && !IPAddress.IsLoopback(a.Address))
                        list.Add($"{a.Address}  ({nic.Name})");
            }
        }
        catch (NetworkInformationException) { }
        return list.Count > 0 ? list : ["127.0.0.1  (no network adapter found)"];
    }
}
