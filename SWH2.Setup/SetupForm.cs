using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using SWH2.Core;

namespace SWH2.Setup;

/// <summary>
/// Finds the game (Steam libraries, GOG), copies the packed loader + mods into it, turns on the mods of this variant
/// and starts the loader (which applies them to the game). Running it again updates everything it installs.
/// </summary>
public sealed class SetupForm : Form
{
    static readonly bool Ru = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "ru";
    static string T(string en, string ru) => Ru ? ru : en;

    readonly Payload _payload;
    readonly ComboBox _game = new() { Dock = DockStyle.Fill, DropDownStyle = ComboBoxStyle.DropDown };
    readonly Label _gameStatus = new() { AutoSize = true, Margin = new Padding(3, 2, 3, 8) };
    readonly CheckBox _apply = new() { AutoSize = true, Checked = true };
    readonly CheckBox _shortcut = new() { AutoSize = true, Checked = true, Text = T("Desktop shortcut to the mod loader", "Ярлык мод-лоадера на рабочем столе") };
    readonly CheckBox _open = new() { AutoSize = true, Checked = true, Text = T("Open the mod loader afterwards", "Открыть мод-лоадер после установки") };
    readonly Button _install = new() { AutoSize = true, Text = T("Install", "Установить"), Font = new Font("Segoe UI", 10F, FontStyle.Bold) };
    readonly TextBox _log = new() { Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, Dock = DockStyle.Fill, Font = new Font("Consolas", 9F) };
    bool _busy;

    public SetupForm(Payload payload, string? game, bool installNow)
    {
        _payload = payload;
        Text = $"SteamWorld Heist 2 — {payload.Info.Title} {payload.LoaderVersion}";
        Font = new Font("Segoe UI", 10F);
        AutoScaleMode = AutoScaleMode.Font;
        ClientSize = new Size(640, 470);
        MinimumSize = new Size(520, 400);
        StartPosition = FormStartPosition.CenterScreen;
        try { Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch (ArgumentException) { }

        var grid = new TableLayoutPanel { Dock = DockStyle.Fill, Padding = new Padding(12), ColumnCount = 2 };
        grid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        grid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        var what = new Label
        {
            AutoSize = true, MaximumSize = new Size(600, 0), Margin = new Padding(3, 0, 3, 10),
            Text = T("Installs into the game folder: ", "Ставит в папку игры: ") + $"NE Mod Loader {payload.LoaderVersion}" +
                   (payload.Mods.Count > 0 ? " + " + string.Join(", ", payload.Mods.Select(m => $"{m.Id} {m.Version}")) : "") + ".\n" +
                   T("Game files are changed only by the loader (Apply to game) and can be restored there. Running this again updates everything.",
                     "Файлы игры меняет только лоадер (Apply to game), там же их можно вернуть. Повторный запуск обновляет всё."),
        };
        grid.Controls.Add(what, 0, 0);
        grid.SetColumnSpan(what, 2);
        grid.Controls.Add(new Label { Text = T("Game folder:", "Папка игры:"), AutoSize = true, Margin = new Padding(3, 0, 3, 2) }, 0, 1);
        grid.Controls.Add(_game, 0, 2);
        var browse = new Button { Text = T("Browse…", "Обзор…"), AutoSize = true };
        browse.Click += (_, _) => Browse();
        grid.Controls.Add(browse, 1, 2);
        grid.Controls.Add(_gameStatus, 0, 3);
        grid.SetColumnSpan(_gameStatus, 2);

        var enable = payload.Info.Enable;
        _apply.Text = T($"Turn on {string.Join(", ", enable)} and apply to the game", $"Включить {string.Join(", ", enable)} и применить к игре");
        _apply.Visible = enable.Count > 0;
        grid.Controls.Add(_apply, 0, 4);
        grid.SetColumnSpan(_apply, 2);
        grid.Controls.Add(_shortcut, 0, 5);
        grid.SetColumnSpan(_shortcut, 2);
        grid.Controls.Add(_open, 0, 6);
        grid.SetColumnSpan(_open, 2);
        grid.Controls.Add(_install, 0, 7);
        grid.Controls.Add(_log, 0, 8);
        grid.SetColumnSpan(_log, 2);
        grid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        for (int i = 1; i < 8; i++) grid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        grid.RowStyles.Add(new RowStyle(SizeType.Percent, 100));
        Controls.Add(grid);

        foreach (var dir in GameInstall.DetectAll()) _game.Items.Add(dir);
        _game.Text = game ?? (_game.Items.Count > 0 ? (string)_game.Items[0] : "");
        _game.TextChanged += (_, _) => ValidateGame();
        _install.Click += (_, _) => Install();
        FormClosing += (_, e) => { if (_busy && e.CloseReason == CloseReason.UserClosing) e.Cancel = true; };
        ValidateGame();
        if (installNow) Shown += (_, _) => Install();
    }

    string GameDir => _game.Text.Trim().Trim('"').TrimEnd('\\');

    void ValidateGame()
    {
        bool ok = GameInstall.IsValid(GameDir);
        _gameStatus.Text = ok
            ? "✔ " + T($"Game found ({new GameInstall(GameDir).Store})", $"Игра найдена ({new GameInstall(GameDir).Store})") +
              (_game.Items.Count > 1 ? T(" — several copies found, pick one in the list", " — найдено несколько копий, выберите в списке") : "")
            : "✘ " + T("SteamWorld Heist 2 not found here. Pick the game folder (the one with \"SteamWorld Heist 2.exe\").",
                       "Здесь нет SteamWorld Heist 2. Укажите папку игры (где лежит \"SteamWorld Heist 2.exe\").");
        _gameStatus.ForeColor = ok ? Color.FromArgb(0, 140, 0) : Color.FromArgb(192, 0, 0);
        _install.Enabled = ok && !_busy;
    }

    void Browse()
    {
        using var dlg = new FolderBrowserDialog { Description = T("Select the SteamWorld Heist 2 folder", "Выберите папку SteamWorld Heist 2") };
        if (Directory.Exists(GameDir)) dlg.SelectedPath = GameDir;
        if (dlg.ShowDialog(this) == DialogResult.OK) _game.Text = dlg.SelectedPath;
    }

    void Install()
    {
        if (_busy || !GameInstall.IsValid(GameDir)) return;
        var game = new GameInstall(GameDir);
        if (game.IsRunning)
        {
            MessageBox.Show(this, T("Close the game first.", "Сначала закройте игру."), Text, MessageBoxButtons.OK, MessageBoxIcon.Warning);
            return;
        }
        var loaderDir = Path.Combine(game.Root, "SWH2ModLoader");
        var loaders = ProcessesIn("SWH2ModLoader", loaderDir).Concat(ProcessesIn("swh2", loaderDir)).ToList();
        if (loaders.Count > 0)
        {
            if (MessageBox.Show(this, T("The mod loader is open. Close it and continue?", "Мод-лоадер открыт. Закрыть его и продолжить?"),
                    Text, MessageBoxButtons.OKCancel, MessageBoxIcon.Question) != DialogResult.OK) return;
            foreach (var p in loaders) { p.CloseMainWindow(); p.WaitForExit(15000); }
            if (ProcessesIn("SWH2ModLoader", loaderDir).Any())
            {
                MessageBox.Show(this, T("The mod loader didn't close. Close it by hand and click Install again.", "Мод-лоадер не закрылся. Закройте его вручную и нажмите «Установить» ещё раз."), Text);
                return;
            }
        }
        if (!CanWrite(game.Root))
        {
            // E.g. a game under Program Files whose folder Steam didn't open for users: ask for admin rights.
            try
            {
                Process.Start(new ProcessStartInfo(Application.ExecutablePath, $"--game \"{game.Root}\" --install") { Verb = "runas", UseShellExecute = true });
                Close();
            }
            catch (Win32Exception) { Log(T("No write access to the game folder (administrator rights declined).", "Нет доступа на запись в папку игры (права администратора не даны).")); }
            return;
        }

        bool apply = _apply.Visible && _apply.Checked, open = _open.Checked, shortcut = _shortcut.Checked;
        _busy = true;
        _install.Enabled = _game.Enabled = false;
        UseWaitCursor = true;
        Task.Run(() =>
        {
            bool ok = false;
            try
            {
                Log(T("Installing into ", "Установка в ") + game.Root);
                _payload.Extract(game.Root, s => Log("  " + s));
                if (apply)
                {
                    var installed = Directory.GetDirectories(game.ModsDir).Select(Path.GetFileName).ToList();
                    var off = _payload.Info.Disable.Where(id => installed.Contains(id, StringComparer.OrdinalIgnoreCase)).ToList();
                    if (off.Count > 0) Cli(game, "disable", off);
                    Cli(game, "enable", _payload.Info.Enable);
                }
                if (shortcut)
                    try { Log("  " + CreateShortcut(game)); }
                    catch (Exception ex) { Log(T("  No desktop shortcut: ", "  Ярлык не создан: ") + ex.Message); }
                ok = true;
                Log(T("Done.", "Готово."));
            }
            catch (Exception ex) { Log("ERROR: " + ex.Message); }
            BeginInvoke(() =>
            {
                _busy = false;
                UseWaitCursor = false;
                _game.Enabled = true;
                ValidateGame();
                if (!ok) return;
                var exe = Path.Combine(loaderDir, "SWH2ModLoader.exe");
                if (open || apply)
                {
                    var args = $"--game \"{game.Root}\"" + (apply ? " --apply" : "");
                    try { Process.Start(new ProcessStartInfo(exe, args) { WorkingDirectory = loaderDir, UseShellExecute = false }); }
                    catch (Exception ex) { Log("ERROR: " + ex.Message); return; }
                    Close();
                }
                else MessageBox.Show(this, T("Installed. Start the mod loader: ", "Установлено. Мод-лоадер: ") + exe, Text);
            });
        });
    }

    /// <summary>swh2.exe enable/disable — the loader's own CLI edits profile.json.</summary>
    void Cli(GameInstall game, string command, IEnumerable<string> ids)
    {
        var swh2 = Path.Combine(game.Root, "SWH2ModLoader", "swh2.exe");
        var psi = new ProcessStartInfo(swh2, $"{command} {string.Join(" ", ids)} --game \"{game.Root}\"")
        {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true,
            WorkingDirectory = Path.GetDirectoryName(swh2)!,
        };
        using var p = Process.Start(psi)!;
        var output = p.StandardOutput.ReadToEnd() + p.StandardError.ReadToEnd();
        p.WaitForExit();
        foreach (var line in output.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries)) Log("  " + line);
        if (p.ExitCode != 0) throw new InvalidOperationException($"swh2 {command} failed ({p.ExitCode}).");
    }

    /// <summary>Desktop shortcut to the loader of this game copy (Steam and GOG copies get one each).</summary>
    static string CreateShortcut(GameInstall game)
    {
        var exe = Path.Combine(game.Root, "SWH2ModLoader", "SWH2ModLoader.exe");
        var name = "SWH2 Mod Loader" + (game.Store == "GOG" ? " (GOG)" : "") + ".lnk";
        var path = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), name);
        // WScript.Shell through late binding: no COM interop assembly to ship.
        var shellType = Type.GetTypeFromProgID("WScript.Shell") ?? throw new InvalidOperationException("WScript.Shell not available");
        object shell = Activator.CreateInstance(shellType)!;
        try
        {
            object link = shellType.InvokeMember("CreateShortcut", System.Reflection.BindingFlags.InvokeMethod, null, shell, [path])!;
            var t = link.GetType();
            void Set(string prop, object value) => t.InvokeMember(prop, System.Reflection.BindingFlags.SetProperty, null, link, [value]);
            Set("TargetPath", exe);
            Set("WorkingDirectory", Path.GetDirectoryName(exe)!);
            Set("IconLocation", exe + ",0");
            Set("Description", "NE Mod Loader & Manager — SteamWorld Heist 2");
            t.InvokeMember("Save", System.Reflection.BindingFlags.InvokeMethod, null, link, null);
            System.Runtime.InteropServices.Marshal.FinalReleaseComObject(link);
        }
        finally { System.Runtime.InteropServices.Marshal.FinalReleaseComObject(shell); }
        return T("Desktop shortcut: ", "Ярлык на рабочем столе: ") + name;
    }

    static bool CanWrite(string dir)
    {
        try
        {
            var probe = Path.Combine(dir, $".swh2-setup-{Guid.NewGuid():N}.tmp");
            File.WriteAllText(probe, "");
            File.Delete(probe);
            return true;
        }
        catch (Exception ex) when (ex is UnauthorizedAccessException or IOException) { return false; }
    }

    static IEnumerable<Process> ProcessesIn(string name, string dir)
    {
        var prefix = Path.GetFullPath(dir).TrimEnd('\\') + "\\";
        foreach (var p in Process.GetProcessesByName(name))
            if (GameInstall.ProcessPath(p.Id) is { } path && path.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)) yield return p;
            else p.Dispose();
    }

    void Log(string message)
    {
        if (InvokeRequired) { BeginInvoke(() => Log(message)); return; }
        _log.AppendText(message + Environment.NewLine);
    }
}
