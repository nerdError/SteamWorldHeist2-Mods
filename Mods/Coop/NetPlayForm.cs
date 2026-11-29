using System.Drawing;
using System.Threading;
using System.Windows.Forms;
using SWH2.Core;

namespace SWH2.Mods.Coop;

/// <summary>Loader window: start a network game (nickname, host or join), see <see cref="NetSession"/>.</summary>
public sealed class NetPlayForm : Form
{
    readonly GameInstall? _game;
    readonly TextBox _name = new() { Width = 220, MaxLength = 20 };
    readonly RadioButton _host = new() { Text = "Host a game", AutoSize = true };
    readonly RadioButton _join = new() { Text = "Join a game", AutoSize = true };
    readonly NumericUpDown _port = new() { Minimum = 1, Maximum = 65535, Value = NetSession.DefaultPort, Width = 90 };
    readonly TextBox _address = new() { Width = 260 };
    readonly ComboBox _share = new() { DropDownStyle = ComboBoxStyle.DropDownList, Width = 300 };
    readonly CheckBox _steam = new() { Text = "Through Steam too: friends click Join game in the Steam friends list (no IP, no VPN)", AutoSize = true, Anchor = AnchorStyles.Left };
    readonly CheckBox _getSave = new() { Text = "Get the host's save first, into my slot", AutoSize = true, Anchor = AnchorStyles.Left };
    readonly NumericUpDown _guestSlot = new() { Minimum = 1, Maximum = SaveBanks.GameSlots, Width = 60 };
    readonly Label _hostState = new() { AutoSize = true, MaximumSize = new Size(700, 0), Anchor = AnchorStyles.Left, Margin = new Padding(3, 4, 3, 0) };
    readonly System.Windows.Forms.Timer _probe = new() { Interval = 3000 };
    // Host: router port (UPnP) + Windows Firewall, see Connectivity
    readonly CheckBox _upnp = new() { Text = "Open the port on the router automatically (UPnP)", AutoSize = true, Anchor = AnchorStyles.Left };
    readonly Label _portState = new() { AutoSize = true, MaximumSize = new Size(600, 0), Anchor = AnchorStyles.Left, Margin = new Padding(3, 4, 3, 0) };
    readonly Label _fwState = new() { AutoSize = true, MaximumSize = new Size(560, 0), Anchor = AnchorStyles.Left, Margin = new Padding(3, 4, 3, 0) };
    readonly Button _fwFix = new() { Text = "Allow in firewall…", AutoSize = true, Visible = false };
    readonly Button _copyAddress = new() { Text = "Copy address", AutoSize = true, Visible = false };
    readonly System.Windows.Forms.Timer _portDelay = new() { Interval = 1200 };
    Task<Connectivity.PortResult>? _opening;
    int _openedPort;
    string? _publicAddress;
    int _probing;
    readonly TextBox _out = new() { Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, Dock = DockStyle.Fill, Font = new Font("Consolas", 9F) };

    public NetPlayForm(GameInstall? game)
    {
        _game = game;
        Text = "NE Co-op — network game";
        Font = new Font("Segoe UI", 10F);
        ClientSize = new Size(760, 560);
        MinimumSize = new Size(620, 460);
        StartPosition = FormStartPosition.CenterParent;

        var p = NetSession.Load();
        _name.Text = p.Name;
        _host.Checked = p.Host;
        _join.Checked = !p.Host;
        _port.Value = Math.Max(1, Math.Min(65535, p.Port));
        _address.Text = p.Address;
        List<SaveBanks.Slot> slots = _game == null ? [] : SaveBanks.ForGame(_game)?.Slots() ?? [];
        _share.Items.Add(new ShareItem(-1, "the most recently saved slot"));
        foreach (var s in slots.Where(s => s.Used)) _share.Items.Add(new ShareItem(s.Index, $"slot {s.Index + 1} — saved {s.Modified:yyyy-MM-dd HH:mm}"));
        _share.SelectedItem = _share.Items.Cast<ShareItem>().FirstOrDefault(i => i.Slot == p.ShareSlot) ?? _share.Items[0];
        _getSave.Checked = p.GetSave;
        _steam.Checked = p.Steam;
        _upnp.Checked = p.Upnp;
        if (_game?.Store == "GOG") { _steam.Checked = false; _steam.Text = "Through Steam: not with the GOG copy (it has no Steam)"; }
        _guestSlot.Maximum = Math.Max(SaveBanks.GameSlots, Math.Max(slots.Count, p.GuestSlot + 1));
        _guestSlot.Value = p.GuestSlot + 1;
        // The two sit in different rows (containers), so WinForms doesn't group them: each one unticks the other.
        _host.CheckedChanged += (_, _) => { if (_host.Checked) _join.Checked = false; UpdateEnabled(); };
        _join.CheckedChanged += (_, _) => { if (_join.Checked) _host.Checked = false; UpdateEnabled(); };
        _getSave.CheckedChanged += (_, _) => UpdateEnabled();
        UpdateEnabled();

        var top = new FlowLayoutPanel { FlowDirection = FlowDirection.TopDown, AutoSize = true, Dock = DockStyle.Top, Padding = new Padding(10), WrapContents = false };
        top.Controls.Add(new Label
        {
            AutoSize = true, MaximumSize = new Size(730, 0),
            Text = "Two players, each with their own game (Steam or GOG) and NE Co-op applied. One hosts, the other joins. " +
                   "The crew is split: 1st crewmate host, 2nd guest, 3rd host… — each controls only their own.",
        });
        top.Controls.Add(Row(Caption("Your nickname:"), _name));
        top.Controls.Add(Row(_host, Caption("port:"), _port));
        top.Controls.Add(Row(Indent(), Caption("give the guest my save:"), _share));
        top.Controls.Add(Row(Indent(), _steam));
        top.Controls.Add(Row(Indent(), _upnp));
        top.Controls.Add(Row(Indent(), _portState, _copyAddress));
        top.Controls.Add(Row(Indent(), _fwState, _fwFix));
        top.Controls.Add(Row(_join, Caption("host's address:"), _address, Hint("e.g. 192.168.1.20 or 26.1.2.3:27015")));
        top.Controls.Add(Row(Indent(), _hostState));
        top.Controls.Add(Row(Indent(), _getSave, _guestSlot, Hint("(what is there now is kept as a save bank)")));
        var start = new Button { Text = "Start the game", AutoSize = true, Font = new Font(Font, FontStyle.Bold) };
        start.Click += (_, _) => StartGame(launch: true);
        var prepare = new Button { Text = "Only prepare (start the game yourself)", AutoSize = true };
        prepare.Click += (_, _) => StartGame(launch: false);
        var logs = new Button { Text = "Collect logs", AutoSize = true };
        logs.Click += (_, _) => CollectLogs();
        var dev = new Button { Text = "Developer tests…", AutoSize = true };
        dev.Click += (_, _) => { var f = new NetTestForm(_game) { Icon = Icon }; f.Show(this); };
        top.Controls.Add(Row(start, prepare, logs, dev));
        top.Controls.Add(new Label
        {
            AutoSize = true, MaximumSize = new Size(730, 0), ForeColor = SystemColors.GrayText,
            Text = "Something went wrong? Collect logs puts every log of the network game into a zip on your desktop: send it to the other player / the mod author. " +
                   "The host's zip has the guest's log too (the guest's game sends it while playing).",
        });
        Controls.Add(_out);
        Controls.Add(top);

        // Join: the host's state while the address is typed (reachable? in a battle?), every few seconds.
        _probe.Tick += (_, _) => Probe();
        _address.TextChanged += (_, _) => _hostState.Text = "";
        Shown += (_, _) => { Probe(); _probe.Start(); CheckConnection(); };
        FormClosed += (_, _) => { _probe.Dispose(); _portDelay.Dispose(); };

        // Host: the router port follows the port box (once typing stops) and the UPnP tick.
        _portDelay.Tick += (_, _) => { _portDelay.Stop(); CheckConnection(); };
        _port.ValueChanged += (_, _) => { _portDelay.Stop(); _portDelay.Start(); };
        _upnp.CheckedChanged += (_, _) =>
        {
            if (!_upnp.Checked && _openedPort > 0)
            {
                int old = _openedPort;
                _openedPort = 0;
                Task.Run(() => Connectivity.ClosePort(old));
            }
            CheckConnection();
        };
        _fwFix.Click += (_, _) => FixFirewall();
        _copyAddress.Click += (_, _) =>
        {
            if (_publicAddress == null) return;
            Clipboard.SetText(_publicAddress);
            Show($"Copied {_publicAddress}: send it to the guest (they type it as the host's address).");
        };

        // What was typed is kept for next time even without a start (closing the window).
        FormClosing += (_, _) => { try { NetSession.Save(Current()); } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { } };

        Show(p.Host
            ? "Your addresses (give one to the other player):" + Environment.NewLine + string.Join(Environment.NewLine, NetSession.LocalAddresses().Select(a => "    " + a))
            : "The host starts their game first. Then enter the host's address and click Start the game: your loader gets the host's save, then starts your game." +
              Environment.NewLine + Environment.NewLine + "Host through Steam: no address needed — in the Steam friends list right-click the host → Join game " +
              "(or accept the host's invite). Steam starts your game, it gets the host's save into your slot " + (p.GuestSlot + 1) +
              " by itself (what was there goes to a save bank) and joins the host's battle.");
    }

    void StartGame(bool launch)
    {
        if (_host.Checked) { StartHost(launch); return; }
        GameInstall game;
        try { game = RequireGame(); }
        catch (InvalidOperationException ex) { Show("ERROR: " + ex.Message); return; }
        _probe.Stop();
        using (var join = new JoinForm(game, Current(), launch) { Icon = Icon })
        {
            join.ShowDialog(this);
            Show(join.Result ?? (join.Error != null ? "ERROR: " + join.Error : "Join cancelled."));
        }
        _probe.Start();
    }

    /// <summary>Host: the router port is opened (or renewed) first, then the session; the port's state goes on top of the answer.</summary>
    void StartHost(bool launch)
    {
        var profile = Current();
        if (!_upnp.Checked || _game == null) { Run(() => NetSession.Start(RequireGame(), profile, launch)); return; }
        UseWaitCursor = true;
        Show("Opening the port on the router…");
        OpenPortAsync(profile.Port).ContinueWith(t => BeginInvoke(new Action(() =>
        {
            UseWaitCursor = false;
            ShowPort(t.Result, profile.Port);
            try { Show(t.Result.Message + Environment.NewLine + Environment.NewLine + NetSession.Start(RequireGame(), profile, launch)); }
            catch (Exception ex) when (ex is InvalidOperationException or IOException or UnauthorizedAccessException) { Show("ERROR: " + ex.Message); }
        })));
    }

    /// <summary>One router request at a time (a new one waits for the one running).</summary>
    Task<Connectivity.PortResult> OpenPortAsync(int port)
    {
        var prev = _opening;
        var task = Task.Run(() =>
        {
            try { prev?.Wait(); } catch (AggregateException) { }
            return Connectivity.OpenPort(port);
        });
        _opening = task;
        return task;
    }

    /// <summary>Host: the firewall state, and with UPnP ticked the port opened on the router; both in the background.</summary>
    void CheckConnection()
    {
        if (!_host.Checked || !Visible) return;
        if (_game is { } game)
            Task.Run(() => Connectivity.CheckFirewall(game)).ContinueWith(t => UI(() => ShowFirewall(t.Result)));
        int port = (int)_port.Value;
        if (!_upnp.Checked)
        {
            _copyAddress.Visible = false;
            SetLabel(_portState, $"Over the internet the guest needs TCP port {port} forwarded on your router to this PC ({Connectivity.LanAddress()}) — or Steam / a VPN.",
                SystemColors.GrayText);
            return;
        }
        SetLabel(_portState, $"● Opening port {port} on the router…", SystemColors.GrayText);
        int old = _openedPort;
        OpenPortAsync(port).ContinueWith(t =>
        {
            if (old > 0 && old != port && t.Result.State == Connectivity.PortState.Opened) Connectivity.ClosePort(old);
            UI(() => { if ((int)_port.Value == port && _upnp.Checked) ShowPort(t.Result, port); });
        });
    }

    void ShowPort(Connectivity.PortResult r, int port)
    {
        if (r.State == Connectivity.PortState.Opened) _openedPort = port;
        _publicAddress = r.PublicAddress;
        _copyAddress.Visible = r.PublicAddress != null && _host.Checked;
        SetLabel(_portState, "● " + r.Message, r.State switch
        {
            Connectivity.PortState.Opened => Color.ForestGreen,
            Connectivity.PortState.NoPublicAddress or Connectivity.PortState.Taken => Color.Firebrick,
            _ => Color.DarkOrange,
        });
    }

    void ShowFirewall(Connectivity.FirewallState st)
    {
        SetLabel(_fwState, "● " + Connectivity.Describe(st), st switch
        {
            Connectivity.FirewallState.Allowed or Connectivity.FirewallState.Off => Color.ForestGreen,
            Connectivity.FirewallState.Blocked => Color.Firebrick,
            _ => Color.DarkOrange,
        });
        _fwFix.Visible = _host.Checked && st is not (Connectivity.FirewallState.Allowed or Connectivity.FirewallState.Off);
    }

    void FixFirewall()
    {
        if (_game is not { } game) return;
        var error = Connectivity.AllowInFirewall(game);
        Show(error == null ? "Windows Firewall rule added: the game may accept connections now." : "Firewall rule not added: " + error);
        ShowFirewall(Connectivity.CheckFirewall(game));
    }

    /// <summary>Runs on the window's thread; nothing once the window is closed.</summary>
    void UI(Action a)
    {
        try { if (!IsDisposed) BeginInvoke(a); }
        catch (InvalidOperationException) { }
    }

    static void SetLabel(Label label, string text, Color color)
    {
        label.Text = text;
        label.ForeColor = color;
    }

    void CollectLogs()
    {
        try
        {
            string zip = LogCollector.Collect(_game, _name.Text);
            Show($"Logs collected: {zip}{Environment.NewLine}Send this file to the other player / the mod author.");
            LogCollector.ShowInExplorer(zip);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { Show("ERROR: logs not collected: " + ex.Message); }
    }

    /// <summary>Asks the host's game where it is (NetSession.FetchStatus) in the background; the answer in one line.</summary>
    void Probe()
    {
        if (!_join.Checked || !Visible) { _hostState.Text = ""; return; }
        string text = _address.Text.Trim();
        if (text.Length == 0) { SetHostState("Enter the host's address to see whether their game is ready.", SystemColors.GrayText); return; }
        if (!NetSession.ParseAddressSafe(text, out var host, out var port)) { SetHostState("● Not an address", Color.Firebrick); return; }
        if (Interlocked.Exchange(ref _probing, 1) == 1) return;
        var game = _game;
        Task.Run(() =>
        {
            NetSession.HostStatus st;
            try { st = NetSession.FetchStatus(game, host, port); }
            catch (Exception ex) { st = NetSession.HostStatus.Unreachable(ex.Message); }
            try
            {
                BeginInvoke(new Action(() =>
                {
                    Interlocked.Exchange(ref _probing, 0);
                    if (_join.Checked && _address.Text.Trim() == text) ShowHostState(st, game);
                }));
            }
            catch (Exception ex) when (ex is InvalidOperationException or ObjectDisposedException) { Interlocked.Exchange(ref _probing, 0); }
        });
    }

    void ShowHostState(NetSession.HostStatus st, GameInstall? game)
    {
        Color red = Color.Firebrick, amber = Color.DarkOrange, green = Color.ForestGreen;
        if (!st.Reachable) { SetHostState("● Host not reachable: their game isn't started from their loader yet, or the address / VPN / firewall is wrong", red); return; }
        if (st.Place.Length == 0)
        {
            SetHostState(st.Info.StartsWith("dll=", StringComparison.Ordinal)
                ? "● The host's game is on, but its NE Co-op is another version than yours: both need the same mod pack"
                : "● The host's game is on (an older NE Co-op: no more details)", amber);
            return;
        }
        string who = st.Name.Length > 0 ? st.Name : "The host";
        bool mine = game?.IsRunning == true;
        string guest = st.Guest switch
        {
            "in" => mine ? " · your game is in their battle" : " · another player is in their battle already",
            "on" => mine ? " · your game is connected" : " · another player is connected already",
            _ => "",
        };
        var (line, color) = st.Place switch
        {
            "battle" => ($"● {who} is in a battle ({(st.Mission.Length > 0 ? st.Mission : "a mission")}): join now, you land in it", green),
            "map" => ($"● {who} is on the world map: you can join, you follow them into their next battle", green),
            "base" => ($"● {who} is in a bar / the submarine: you can join, you follow them into their next battle", green),
            "menu" => ($"● {who} is in the main menu: wait until their game has loaded", amber),
            _ => ($"● {who}'s game is loading…", amber),
        };
        if (st.Guest is "on" or "in" && !mine) color = amber;
        SetHostState(line + guest, color);
    }

    void SetHostState(string text, Color color)
    {
        _hostState.Text = text;
        _hostState.ForeColor = color;
    }

    void UpdateEnabled()
    {
        _port.Enabled = _host.Checked;
        _address.Enabled = _join.Checked;
        _share.Enabled = _host.Checked;
        _steam.Enabled = _host.Checked && _game?.Store != "GOG";
        _upnp.Visible = _portState.Visible = _fwState.Visible = _host.Checked;
        if (!_host.Checked) _fwFix.Visible = _copyAddress.Visible = false;
        else if (Visible) CheckConnection();
        _getSave.Enabled = _join.Checked;
        if (!_join.Checked) _hostState.Text = "";
        _guestSlot.Enabled = _join.Checked && _getSave.Checked;
    }

    sealed record ShareItem(int Slot, string Text)
    {
        public override string ToString() => Text;
    }

    NetSession.Profile Current() => new()
    {
        Name = _name.Text, Host = _host.Checked, Port = (int)_port.Value, Address = _address.Text.Trim(),
        ShareSlot = (_share.SelectedItem as ShareItem)?.Slot ?? -1, GetSave = _getSave.Checked, GuestSlot = (int)_guestSlot.Value - 1,
        Steam = _steam.Checked, Upnp = _upnp.Checked,
    };

    GameInstall RequireGame() => _game ?? throw new InvalidOperationException("No game folder set in the loader.");

    void Run(Func<string> action)
    {
        try { Show(action()); }
        catch (Exception ex) when (ex is InvalidOperationException or IOException or UnauthorizedAccessException) { Show("ERROR: " + ex.Message); }
    }

    void Show(string text) => _out.Text = text.Replace("\r\n", "\n").Replace("\n", Environment.NewLine);

    static Label Caption(string text) => new() { Text = text, AutoSize = true, Anchor = AnchorStyles.Left, Margin = new Padding(3, 6, 3, 0) };
    static Label Indent() => new() { AutoSize = false, Width = 24 };
    static Label Hint(string text) => new() { Text = text, AutoSize = true, ForeColor = SystemColors.GrayText, Anchor = AnchorStyles.Left, Margin = new Padding(3, 6, 3, 0) };

    static FlowLayoutPanel Row(params Control[] controls)
    {
        var row = new FlowLayoutPanel { AutoSize = true, WrapContents = false, Margin = new Padding(0, 6, 0, 0) };
        row.Controls.AddRange(controls);
        return row;
    }
}
