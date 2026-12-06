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
    readonly CheckBox _steam = new() { Text = "Also through Steam (friends: Join game in the friends list)", AutoSize = true, Anchor = AnchorStyles.Left };
    readonly CheckBox _getSave = new() { Text = "Get the host's save first, into my slot", AutoSize = true, Anchor = AnchorStyles.Left };
    readonly NumericUpDown _guestSlot = new() { Minimum = 1, Maximum = SaveBanks.GameSlots, Width = 60 };
    /// <summary>Host, "a new game": the slot it goes into.</summary>
    readonly NumericUpDown _newSlot = new() { Minimum = 1, Maximum = SaveBanks.GameSlots, Width = 60 };
    readonly Label _newSlotCaption = new() { Text = "into my slot", AutoSize = true, Anchor = AnchorStyles.Left, Margin = new Padding(3, 6, 3, 0) };
    readonly Label _hostState = new() { AutoSize = true, Anchor = AnchorStyles.Left, Margin = new Padding(3, 4, 3, 0) };
    readonly System.Windows.Forms.Timer _probe = new() { Interval = 3000 };
    // Host: router port (UPnP) + Windows Firewall, see Connectivity
    readonly CheckBox _upnp = new() { Text = "Open the port on the router (UPnP)", AutoSize = true, Anchor = AnchorStyles.Left };
    readonly Label _portState = new() { AutoSize = true, Anchor = AnchorStyles.Left, Margin = new Padding(3, 4, 3, 0) };
    readonly Label _fwState = new() { AutoSize = true, Anchor = AnchorStyles.Left, Margin = new Padding(3, 4, 3, 0) };
    readonly Button _fwFix = new() { Text = "Allow in firewall…", AutoSize = true, Visible = false };
    readonly Button _copyAddress = new() { Text = "Copy address", AutoSize = true, Visible = false };
    readonly System.Windows.Forms.Timer _portDelay = new() { Interval = 1200 };
    Task<Connectivity.PortResult>? _opening;
    int _openedPort;
    string? _publicAddress;
    int _probing;
    readonly TextBox _out = new() { Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, Dock = DockStyle.Fill, Font = new Font("Consolas", 9F) };
    // Layout like the loader's main window: settings over the log, draggable splitter, size kept in the profile.
    readonly SplitContainer _split = new() { Dock = DockStyle.Fill, Orientation = Orientation.Horizontal, FixedPanel = FixedPanel.Panel2, SplitterWidth = 6 };
    readonly Panel _scroll = new() { Dock = DockStyle.Fill, AutoScroll = true };
    readonly FlowLayoutPanel _top = new() { FlowDirection = FlowDirection.TopDown, AutoSize = true, Location = Point.Empty, Padding = new Padding(10, 8, 10, 8), WrapContents = false };
    readonly List<Label> _wrapping = [];
    readonly NetSession.Profile _saved;
    /// <summary>The player resized the window: it no longer grows by itself when a status line gets longer.</summary>
    bool _userSized, _fitted;

    public NetPlayForm(GameInstall? game)
    {
        _game = game;
        Text = "NE Co-op — network game";
        Font = new Font("Segoe UI", 10F);
        AutoScaleMode = AutoScaleMode.Font;
        ClientSize = new Size(780, 600);
        MinimumSize = new Size(560, 420);
        StartPosition = FormStartPosition.CenterParent;

        var p = NetSession.Load();
        _saved = p;
        _name.Text = p.Name;
        _host.Checked = p.Host;
        _join.Checked = !p.Host;
        _port.Value = Math.Max(1, Math.Min(65535, p.Port));
        _address.Text = p.Address;
        List<SaveBanks.Slot> slots = _game == null ? [] : SaveBanks.ForGame(_game)?.Slots() ?? [];
        _share.Items.Add(new ShareItem(NetSession.NewGameShare, "a new game (first mission)"));
        _share.Items.Add(new ShareItem(-1, "the most recently saved slot"));
        var saves = _game == null ? null : SaveBanks.ForGame(_game);
        foreach (var s in slots.Where(s => s.Used))
        {
            string coop = saves == null ? "" : CoopCampaign.Label(saves.SlotPath(s.Index));
            _share.Items.Add(new ShareItem(s.Index, $"slot {s.Index + 1} — " + (coop.Length > 0 ? coop : $"saved {s.Modified:yyyy-MM-dd HH:mm}")));
        }
        _share.SelectedItem = _share.Items.Cast<ShareItem>().FirstOrDefault(i => i.Slot == p.ShareSlot) ?? _share.Items[0];
        _getSave.Checked = p.GetSave;
        _steam.Checked = p.Steam;
        _upnp.Checked = p.Upnp;
        if (_game?.Store == "GOG") { _steam.Checked = false; _steam.Text = "Through Steam: not with the GOG copy"; }
        _guestSlot.Maximum = Math.Max(SaveBanks.GameSlots, Math.Max(slots.Count, p.GuestSlot + 1));
        _guestSlot.Value = p.GuestSlot + 1;
        _newSlot.Maximum = _guestSlot.Maximum;
        _newSlot.Value = Math.Min(_newSlot.Maximum, p.NewGameSlot + 1);
        _share.SelectedIndexChanged += (_, _) => UpdateEnabled();
        // The two sit in different rows (containers), so WinForms doesn't group them: each one unticks the other.
        _host.CheckedChanged += (_, _) => { if (_host.Checked) _join.Checked = false; UpdateEnabled(); };
        _join.CheckedChanged += (_, _) => { if (_join.Checked) _host.Checked = false; UpdateEnabled(); };
        _getSave.CheckedChanged += (_, _) => UpdateEnabled();
        UpdateEnabled();

        var top = _top;
        top.Controls.Add(Wrap(new Label
        {
            AutoSize = true, ForeColor = SystemColors.GrayText,
            Text = "One player hosts, the other joins. The crew is split: 1st crewmate host, 2nd guest, 3rd host…",
        }));
        top.Controls.Add(Row(Caption("Your nickname:"), _name));
        top.Controls.Add(Row(_host, Caption("port:"), _port));
        top.Controls.Add(Row(Indent(), Caption("give the guest my save:"), _share, _newSlotCaption, _newSlot));
        top.Controls.Add(Row(Indent(), _steam));
        top.Controls.Add(Row(Indent(), _upnp));
        top.Controls.Add(Row(Indent(), _portState, _copyAddress));
        top.Controls.Add(Row(Indent(), _fwState, _fwFix));
        top.Controls.Add(Row(_join, Caption("host's address:"), _address, Hint("IP or IP:port")));
        top.Controls.Add(Row(Indent(), _hostState));
        top.Controls.Add(Row(Indent(), _getSave, _guestSlot));
        var start = new Button { Text = "Start the game", AutoSize = true, Font = new Font(Font, FontStyle.Bold) };
        start.Click += (_, _) => StartGame(launch: true);
        var prepare = new Button { Text = "Only prepare (start the game yourself)", AutoSize = true };
        prepare.Click += (_, _) => StartGame(launch: false);
        var logs = new Button { Text = "Collect logs", AutoSize = true };
        logs.Click += (_, _) => CollectLogs();
        var dev = new Button { Text = "Developer tests…", AutoSize = true };
        dev.Click += (_, _) => { var f = new NetTestForm(_game) { Icon = Icon }; f.Show(this); };
        top.Controls.Add(Row(start, prepare, logs, dev));
        var tips = new ToolTip { AutoPopDelay = 20000 };
        tips.SetToolTip(logs, "Every log of the network game in one zip on your desktop: send it to the other player / the mod author.\n" +
                              "The host's zip has the guest's log too.");
        tips.SetToolTip(_getSave, "What is in that slot now is kept as a save bank.");
        tips.SetToolTip(_share, "A new game: a fresh save at the start of the first mission goes into the slot on the right, and both of you start there.\n" +
                                "What was in that slot is kept as a save bank. Later starts continue that slot.");
        tips.SetToolTip(_newSlot, "What is in that slot now is kept as a save bank (Save banks… in the loader).");
        tips.SetToolTip(_address, "e.g. 192.168.1.20 or 26.1.2.3:27015");
        tips.SetToolTip(_steam, "Friends right-click you in the Steam friends list → Join game: no IP, no VPN.");
        _wrapping.AddRange([_portState, _fwState, _hostState]);
        _scroll.Controls.Add(top);
        _split.Panel1.Controls.Add(_scroll);
        _split.Panel2.Controls.Add(_out);
        Controls.Add(_split);
        _scroll.Resize += (_, _) => FitLabels();
        // Status lines change their text (and so their height) all the time: the settings area follows.
        foreach (var l in _wrapping) l.TextChanged += (_, _) => FitLabels();
        Shown += (_, _) => FitWindow();
        var sizeBefore = Size.Empty;
        ResizeBegin += (_, _) => sizeBefore = Size;
        ResizeEnd += (_, _) => { if (Size != sizeBefore) _userSized = true; }; // not when only moved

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

        // What was typed (and the window size) is kept for next time even without a start (closing the window).
        FormClosing += (_, _) => { try { NetSession.Save(Current()); } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { } };

        Show(p.Host
            ? "Your addresses (give one to the other player):" + Environment.NewLine + string.Join(Environment.NewLine, NetSession.LocalAddresses().Select(a => "    " + a))
            : "The host starts first. Then enter their address and click Start the game." + Environment.NewLine +
              "Host on Steam: no address needed — Steam friends list → right-click the host → Join game.");
    }

    Label Wrap(Label l) { _wrapping.Add(l); return l; }

    /// <summary>
    /// Wrapping labels get the width that is left in their row; a status row without text is hidden (no gaps); the
    /// window grows when the settings no longer fit (until the player sizes it by hand).
    /// </summary>
    void FitLabels()
    {
        int width = _scroll.ClientSize.Width - _top.Padding.Horizontal - 8;
        if (width <= 0) return;
        _top.SuspendLayout();
        foreach (var l in _wrapping)
        {
            if (l.Parent is not FlowLayoutPanel row || row == _top) { l.MaximumSize = new Size(width - l.Margin.Horizontal, 0); continue; }
            bool wanted = l == _hostState ? _join.Checked : _host.Checked;
            row.Visible = wanted && l.Text.Length > 0; // its buttons only show with a status text
            int used = 0;
            foreach (Control c in row.Controls)
                if (c != l && c.Visible) used += c.Width + c.Margin.Horizontal;
            l.MaximumSize = new Size(Math.Max(160, width - used - l.Margin.Horizontal), 0);
        }
        _top.ResumeLayout();
        if (_fitted && !_userSized && WindowState == FormWindowState.Normal) BeginInvoke(new Action(GrowToFit));
    }

    void GrowToFit()
    {
        int need = _top.PreferredSize.Height - _scroll.ClientSize.Height;
        if (need <= 0) return;
        var area = Screen.FromControl(this).WorkingArea;
        Height = Math.Min(Height + need, area.Height);
        Top = Math.Max(area.Top, Math.Min(Top, area.Bottom - Height));
    }

    /// <summary>The saved size; the first time the window grows to show everything (within the screen).</summary>
    void FitWindow()
    {
        var area = Screen.FromControl(this).WorkingArea;
        _split.Panel1MinSize = 120;
        _split.Panel2MinSize = 80;
        if (_saved.WindowWidth > 0 && _saved.WindowHeight > 0)
            Size = new Size(Math.Min(_saved.WindowWidth, area.Width), Math.Min(_saved.WindowHeight, area.Height));
        FitLabels();
        int log = _saved.LogHeight > 0 ? _saved.LogHeight : 150;
        Location = new Point(Math.Max(area.Left, Math.Min(Left, area.Right - Width)), Math.Max(area.Top, Math.Min(Top, area.Bottom - Height)));
        int distance = _split.Height - log - _split.SplitterWidth;
        _split.SplitterDistance = Math.Max(_split.Panel1MinSize, Math.Min(_split.Height - _split.Panel2MinSize - _split.SplitterWidth, distance));
        _fitted = true;
        if (!_userSized) GrowToFit();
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
        if (!_upnp.Checked || _game == null) { Run(() => NetSession.Start(RequireGame(), profile, launch)); SyncShare(profile); return; }
        UseWaitCursor = true;
        Show("Opening the port on the router…");
        OpenPortAsync(profile.Port).ContinueWith(t => BeginInvoke(new Action(() =>
        {
            UseWaitCursor = false;
            ShowPort(t.Result, profile.Port);
            try { Show(t.Result.Message + Environment.NewLine + Environment.NewLine + NetSession.Start(RequireGame(), profile, launch)); }
            catch (Exception ex) when (ex is InvalidOperationException or IOException or UnauthorizedAccessException) { Show("ERROR: " + ex.Message); }
            SyncShare(profile);
        })));
    }

    /// <summary>
    /// After "a new game" was put into a slot, the list shows that slot: closing the window saves the choice, and a
    /// next start must continue the run, not start it over.
    /// </summary>
    void SyncShare(NetSession.Profile profile)
    {
        if ((_share.SelectedItem as ShareItem)?.Slot != NetSession.NewGameShare || profile.ShareSlot == NetSession.NewGameShare) return;
        var item = _share.Items.Cast<ShareItem>().FirstOrDefault(i => i.Slot == profile.ShareSlot);
        if (item == null) _share.Items.Add(item = new ShareItem(profile.ShareSlot, $"slot {profile.ShareSlot + 1} — the new game"));
        _share.SelectedItem = item;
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
            if (!_join.Checked)
            {
                Show($"Logs collected: {zip}{Environment.NewLine}Send this file to the other player / the mod author.");
                LogCollector.ShowInExplorer(zip);
                return;
            }
            // A guest's logs go straight to the host's game; the zip stays on the desktop as well.
            string address = _address.Text;
            Show($"Logs collected: {zip}{Environment.NewLine}Sending them to the host...");
            Task.Run(() =>
            {
                string sent = LogCollector.SendToHost(address, zip);
                if (!IsDisposed) BeginInvoke(new Action(() => Show($"Logs collected: {zip}{Environment.NewLine}{sent}")));
            });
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
        bool newGame = (_share.SelectedItem as ShareItem)?.Slot == NetSession.NewGameShare;
        _newSlot.Visible = _newSlotCaption.Visible = newGame;
        _newSlot.Enabled = _newSlotCaption.Enabled = _host.Checked;
        _steam.Enabled = _host.Checked && _game?.Store != "GOG";
        _upnp.Visible = _portState.Visible = _fwState.Visible = _host.Checked;
        if (_upnp.Parent is FlowLayoutPanel upnpRow) upnpRow.Visible = _host.Checked; // no empty row while joining
        if (!_host.Checked) _fwFix.Visible = _copyAddress.Visible = false;
        else if (Visible) CheckConnection();
        _getSave.Enabled = _join.Checked;
        if (!_join.Checked) _hostState.Text = "";
        _guestSlot.Enabled = _join.Checked && _getSave.Checked;
        FitLabels(); // status rows of the other mode go away
    }

    sealed record ShareItem(int Slot, string Text)
    {
        public override string ToString() => Text;
    }

    NetSession.Profile Current() => new()
    {
        Name = _name.Text, Host = _host.Checked, Port = (int)_port.Value, Address = _address.Text.Trim(),
        ShareSlot = (_share.SelectedItem as ShareItem)?.Slot ?? -1, GetSave = _getSave.Checked, GuestSlot = (int)_guestSlot.Value - 1,
        Steam = _steam.Checked, Upnp = _upnp.Checked, NewGameSlot = (int)_newSlot.Value - 1,
        WindowWidth = WindowState == FormWindowState.Normal ? Width : RestoreBounds.Width,
        WindowHeight = WindowState == FormWindowState.Normal ? Height : RestoreBounds.Height,
        LogHeight = _split.Height - _split.SplitterDistance - _split.SplitterWidth,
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
