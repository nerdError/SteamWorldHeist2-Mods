using System.Drawing;
using System.Text;
using System.Threading;
using System.Windows.Forms;
using SWH2.Core;

namespace SWH2.Mods.Coop;

/// <summary>
/// The join, step by step, in a small window over the Network game one (instead of a wall of text): connect to the
/// host, compare the mods, get its save, start the game, wait for the game to be connected. A host that can't be
/// reached is tried again every few seconds until it answers or the player cancels (2026-11-29: a friend's first try
/// ended in "connection timeout" and nothing more). Each step also goes to swh2_coop_join.log, which the guest's game
/// sends to the host with its own log.
/// </summary>
public sealed class JoinForm : Form
{
    const int RetrySeconds = 5, ConnectWaitSeconds = 180;
    static readonly string[] StepNames = ["connect", "check", "save", "launch", "online"];
    static readonly string[] StepTexts =
    [
        "Connect to the host's game", "Compare the mods", "Get the host's save", "Start your game", "Your game connects to the host",
    ];

    readonly GameInstall _game;
    readonly NetSession.Profile _profile;
    readonly bool _launch;
    readonly Label[] _steps = new Label[StepNames.Length];
    readonly Label _status = new() { AutoSize = true, MaximumSize = new Size(500, 0), Font = new Font("Segoe UI", 11F, FontStyle.Bold), Margin = new Padding(3, 12, 3, 3) };
    readonly Label _detail = new() { AutoSize = true, MaximumSize = new Size(500, 0), ForeColor = SystemColors.GrayText };
    readonly Button _retry = new() { Text = "Try again now", AutoSize = true, Visible = false };
    readonly Button _logs = new() { Text = "Collect logs", AutoSize = true, Visible = false };
    readonly Button _close = new() { Text = "Cancel", AutoSize = true };
    readonly CancellationTokenSource _cancel = new();
    readonly ManualResetEventSlim _retryNow = new();
    int _current = -1;
    bool _done;

    /// <summary>What NetSession.Start said (null = it didn't get that far).</summary>
    public string? Result { get; private set; }
    /// <summary>The last error, for the Network game window's text box.</summary>
    public string? Error { get; private set; }

    public JoinForm(GameInstall game, NetSession.Profile profile, bool launch)
    {
        _game = game;
        _profile = profile;
        _launch = launch;
        Text = "Joining " + (profile.Address.Length > 0 ? profile.Address : "the host");
        Font = new Font("Segoe UI", 10F);
        FormBorderStyle = FormBorderStyle.FixedDialog;
        MaximizeBox = MinimizeBox = false;
        StartPosition = FormStartPosition.CenterParent;
        AutoSize = true;
        AutoSizeMode = AutoSizeMode.GrowAndShrink;
        Padding = new Padding(14);

        var list = new FlowLayoutPanel { FlowDirection = FlowDirection.TopDown, AutoSize = true, WrapContents = false };
        for (int i = 0; i < _steps.Length; i++)
        {
            string text = i == 3 && !launch ? "Prepare (you start the game yourself)" : StepTexts[i];
            _steps[i] = new Label { AutoSize = true, Text = "○  " + text, ForeColor = SystemColors.GrayText, Tag = text, Margin = new Padding(3, 3, 3, 0) };
            list.Controls.Add(_steps[i]);
        }
        list.Controls.Add(_status);
        list.Controls.Add(_detail);
        var buttons = new FlowLayoutPanel { AutoSize = true, WrapContents = false, Margin = new Padding(0, 12, 0, 0) };
        buttons.Controls.AddRange([_retry, _logs, _close]);
        list.Controls.Add(buttons);
        Controls.Add(list);

        _retry.Click += (_, _) => _retryNow.Set();
        _close.Click += (_, _) => Close();
        _logs.Click += (_, _) =>
        {
            try { LogCollector.ShowInExplorer(LogCollector.Collect(_game, _profile.Name)); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { MessageBox.Show(this, ex.Message, Text); }
        };
        FormClosing += (_, _) => _cancel.Cancel();
        Shown += (_, _) => Task.Run(Work);
    }

    void Work()
    {
        try { File.WriteAllText(NetSession.JoinLogFile, "", new UTF8Encoding(false)); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        Log($"join {_profile.Address} as {_profile.Name}, launch {_launch}, get save {_profile.GetSave} (slot {_profile.GuestSlot + 1})");
        var token = _cancel.Token;
        for (int attempt = 1; !token.IsCancellationRequested; attempt++)
        {
            try
            {
                Ui(() => { _retry.Visible = false; Step(0); Status("Connecting to the host…", $"{_profile.Address}" + (attempt > 1 ? $" — try {attempt}" : "")); });
                Result = NetSession.Start(_game, _profile, _launch, step: name => Ui(() => Step(Array.IndexOf(StepNames, name))));
                Log("started: " + Result.Replace(Environment.NewLine, " | "));
                break;
            }
            catch (NetSession.HostUnreachableException ex)
            {
                Error = ex.Message;
                Log("unreachable: " + ex.Message);
                for (int left = RetrySeconds; left > 0 && !token.IsCancellationRequested; left--)
                {
                    int s = left, a = attempt;
                    Ui(() =>
                    {
                        _retry.Visible = true;
                        Status($"The host doesn't answer — trying again in {s} s (try {a})",
                               "Is the host's game started from their loader (Host a game)? Check the address, the VPN (both in the same one) or the port forwarding, and the host's firewall.");
                    });
                    if (WaitHandle.WaitAny([_retryNow.WaitHandle, token.WaitHandle], 1000) != WaitHandle.WaitTimeout) break;
                }
                _retryNow.Reset();
            }
            catch (Exception ex) when (ex is InvalidOperationException or IOException or UnauthorizedAccessException)
            {
                Error = ex.Message;
                Log("failed: " + ex.Message);
                Ui(() => { Fail(); Status("Can't join", ex.Message); _logs.Visible = true; _close.Text = "Close"; });
                return;
            }
        }
        if (token.IsCancellationRequested || Result == null) return;
        Ui(() => { Step(4); Status(_launch ? "Game started — waiting for it to connect to the host…" : "Prepared — start your game now", "The game loads the host's save by itself."); });
        if (!NetSession.ParseAddressSafe(_profile.Address, out var host, out var port)) return;
        var until = DateTime.Now.AddSeconds(ConnectWaitSeconds);
        while (!token.IsCancellationRequested && DateTime.Now < until)
        {
            var st = NetSession.FetchStatus(_game, host, port);
            if (st.Reachable && st.Guest is "on" or "in")
            {
                Log($"online: host place {st.Place}, guest {st.Guest}");
                Ui(() =>
                {
                    _done = true;
                    Step(5);
                    Status(st.Guest == "in" ? "You're in the host's battle ✓" : "Your game is connected to the host ✓",
                           st.Guest == "in" ? "Switch to the game." : st.Place == "battle" ? "It's loading the host's battle — switch to the game." : "Switch to the game; you follow the host into its next battle.");
                    _close.Text = "Close";
                });
                Thread.Sleep(st.Guest == "in" ? 4000 : 8000);
                Ui(Close);
                return;
            }
            if (token.WaitHandle.WaitOne(2000)) return;
        }
        if (!token.IsCancellationRequested)
        {
            Log("not online after " + ConnectWaitSeconds + " s");
            Ui(() =>
            {
                Status("Your game hasn't connected to the host yet",
                       "If the game shows an error or stays in the main menu, click Collect logs and send the zip to the host.");
                _logs.Visible = true;
                _close.Text = "Close";
            });
        }
    }

    void Step(int index)
    {
        if (index < 0) return;
        for (int i = 0; i < _steps.Length; i++)
        {
            string text = (string)_steps[i].Tag;
            if (i < index) { _steps[i].Text = "✓  " + text; _steps[i].ForeColor = Color.ForestGreen; }
            else if (i == index && index < _steps.Length) { _steps[i].Text = "►  " + text; _steps[i].ForeColor = SystemColors.ControlText; }
            else { _steps[i].Text = "○  " + text; _steps[i].ForeColor = SystemColors.GrayText; }
        }
        _current = index;
    }

    void Fail()
    {
        if (_current < 0 || _current >= _steps.Length) return;
        _steps[_current].Text = "✗  " + (string)_steps[_current].Tag;
        _steps[_current].ForeColor = Color.Firebrick;
    }

    void Status(string status, string detail)
    {
        _status.Text = status;
        _status.ForeColor = status.EndsWith("✓") ? Color.ForestGreen : status.StartsWith("Can't") ? Color.Firebrick : SystemColors.ControlText;
        _detail.Text = detail;
        if (!_done) Log("status: " + status);
    }

    void Ui(Action a)
    {
        if (IsDisposed || _cancel.IsCancellationRequested) return;
        try { BeginInvoke(a); }
        catch (Exception ex) when (ex is InvalidOperationException or ObjectDisposedException) { }
    }

    static void Log(string line)
    {
        try { File.AppendAllText(NetSession.JoinLogFile, $"{DateTime.Now:HH:mm:ss} {line}{Environment.NewLine}", new UTF8Encoding(false)); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
    }
}
