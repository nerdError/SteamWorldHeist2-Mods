namespace SWH2.Setup;

internal static class Program
{
    /// <summary>
    /// SWH2-Setup-*.exe [--game DIR] [--install]
    ///   --game DIR  preselect this game folder
    ///   --install   start installing at once (used after restarting as administrator)
    /// </summary>
    [STAThread]
    static int Main(string[] args)
    {
        string? game = null;
        bool install = false;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "--install") install = true;
            else if (args[i] == "--game" && i + 1 < args.Length) game = args[++i];
        }
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        Payload payload;
        try { payload = Payload.Open(Application.ExecutablePath); }
        catch (Exception ex)
        {
            MessageBox.Show(ex.Message, "SWH2 Setup", MessageBoxButtons.OK, MessageBoxIcon.Error);
            return 1;
        }
        Application.Run(new SetupForm(payload, game, install));
        return 0;
    }
}
