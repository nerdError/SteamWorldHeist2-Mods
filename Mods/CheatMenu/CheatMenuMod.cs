using System.Reflection;
using System.Windows.Forms;
using SWH2.Core;
using SWH2.Modding;

namespace SWH2.Mods.CheatMenu;

/// <summary>
/// Cheat menu. The game's own debug menu was stripped from the release exe (docs/EXE_NOTES.md), and Lua can neither
/// read the keyboard nor draw UI, so the menu is a window of this mod in the loader (and <c>swh2 cheat ...</c>).
/// It appends commands to a file; the Lua side polls it from the mission OnUpdate and runs them with engine
/// functions (see <see cref="CheatClient"/> for the file protocol).
///
/// Installed into the game:
///  - Lua/Mod/cheats.lua: backend in the GLOBAL environment (file IO, pcall), loaded from system.lua;
///  - a hook appended to every mission script (runs in the mission SANDBOX: no pcall/io, always calls the
///    original callbacks);
///  - modifiers cheat_god / cheat_spinup / cheat_freeze built from engine StatusFlags, with names in &lt;lang&gt;_mod.csv.
/// </summary>
public sealed class CheatMenuMod : IModPlugin, IModTool, IModCommand
{
    const string Marker = "-- ==== SWH2 CheatMenu (auto-appended) ====";

    static readonly Dictionary<string, string> English = new()
    {
        ["cheat_god_name"] = "[Cheat] Invulnerable",
        ["cheat_spinup_name"] = "[Cheat] Attacks don't end turn",
        ["cheat_freeze_name"] = "[Cheat] Frozen",
    };

    static readonly Dictionary<string, IReadOnlyDictionary<string, string>> Translations = new()
    {
        ["ru"] = new Dictionary<string, string>
        {
            ["cheat_god_name"] = "[Чит] Неуязвимость",
            ["cheat_spinup_name"] = "[Чит] Атака не завершает ход",
            ["cheat_freeze_name"] = "[Чит] Заморожен",
        },
    };

    public void Apply(ModContext ctx)
    {
        if (ctx.Content.ReadText("Lua/Missions/arctica_09.lua").Contains(Marker))
            throw new InvalidOperationException("mission scripts already contain the CheatMenu hook (an old loose-file CheatMenu is enabled too?).");

        ctx.Lua.AddGlobalModule("cheats", Resource("cheats.lua"));
        var hook = Resource("mission_hook.lua");
        int scripts = ctx.Lua.AppendToMissionScripts(script => hook.Replace("{SCRIPT}", script).TrimEnd());

        // Text insert before the closing tag keeps the rest of modifiers.xml byte-identical.
        const string file = "Definitions/modifiers.xml", close = "</ModifierDefinitions>";
        var xml = ctx.Content.ReadText(file);
        int at = xml.IndexOf(close, StringComparison.Ordinal);
        if (at < 0 || xml.IndexOf(close, at + 1, StringComparison.Ordinal) >= 0) throw new InvalidOperationException($"{file}: unexpected layout.");
        var modifiers = Resource("modifiers.xml.txt").TrimStart('\r', '\n');
        ctx.Content.WriteText(file, xml.Insert(at, modifiers), bom: ctx.Content.ReadOriginal(file) is [0xEF, 0xBB, 0xBF, ..]);

        const string mapFile = "Lua/WorldMap/worldmap.lua";
        ctx.Content.WriteText(mapFile, ctx.Content.ReadText(mapFile).TrimEnd() + "\r\n\r\n" + Resource("map_hook.lua").TrimEnd() + "\r\n",
            bom: ctx.Content.ReadOriginal(mapFile) is [0xEF, 0xBB, 0xBF, ..]);
        PatchMapTick(ctx.Exe);

        ctx.Lua.AddStrings(English, Translations);
        ctx.Log($"CheatMenu: backend module, hooks in {scripts} mission scripts + world map tick, 3 modifiers. Open it with the Cheats… button or `swh2 cheat`.");
    }

    // World map tick (Steam RVAs). WorldMapSimulator::Update (0x6d3350, rsi = map sim) calls the region check
    // 0x6c5ab0 every map frame; that call goes through a stub which, every TickFrames frames, queues the global Lua
    // function OnCheatTick on the map's script queue the same way the game queues OnEnterMap (0xcbd45..0xcbd66):
    // QueueScriptCall(GetSystem([[mapSim+0x358]+8]), &{char* name, size_t len}).
    const uint MapCallSiteRva = 0x6d33de, RegionCheckRva = 0x6c5ab0, GetScriptSystemRva = 0xd4e00, QueueScriptCallRva = 0x13c0b0;
    const int TickFrames = 20;
    const string TickFunction = "OnCheatTick";
    // Every queued script call (QueueScriptCall adds a sequence) makes the map UI flicker, so the stub queues it only when
    // the tool signaled this named event (CreateEventW opens the tool's event, or makes a throwaway one if the tool isn't
    // running). kernel32 imports (Steam IAT RVAs; the GOG map covers them).
    public const string PendingEventName = "SWH2CheatMenuPending";
    const uint CreateEventWIat = 0xb47198, WaitForSingleObjectIat = 0xb47218, CloseHandleIat = 0xb47210;

    static void PatchMapTick(ExeImage exe)
    {
        uint site = exe.Map(MapCallSiteRva), regionCheck = exe.Map(RegionCheckRva);
        uint va = exe.Alloc(MapTickStub(exe, 0).Length);   // the length doesn't depend on the address
        exe.Write(va, MapTickStub(exe, va));
        exe.Patch(site, CallBytes(site, regionCheck), CallBytes(site, va + DataSize));
    }

    const int DataSize = 0x50; // counter dword at +0, ascii function name at +8, UTF-16 event name at +0x20, code at +DataSize

    static byte[] MapTickStub(ExeImage exe, uint va)
    {
        uint counter = va, name = va + 8, eventName = va + 0x20;
        var a = new X64(va).Bytes(BitConverter.GetBytes(TickFrames)).Bytes(0, 0, 0, 0).Ascii(TickFunction);
        while (a.Length < 0x20) a.Bytes(0);
        a.Bytes(System.Text.Encoding.Unicode.GetBytes(PendingEventName));
        while (a.Length < DataSize) a.Bytes(0);
        a.Bytes(0x51, 0x52).SubRsp(0x48)                                                  // push rcx/rdx; rsp 16-aligned; [rsp+30h] handle, [rsp+38h] wait result
         .Bytes(0xFF, 0x0D).Bytes(Rel(a.Here + 4, counter))                                // dec dword [counter]
         .Jne("skip")
         .Bytes(0xC7, 0x05).Bytes(Rel(a.Here + 8, counter)).Bytes(BitConverter.GetBytes(TickFrames)) // mov dword [counter], N
         .Bytes(0x31, 0xC9, 0x31, 0xD2, 0x45, 0x31, 0xC0)                                  // xor ecx,ecx; xor edx,edx; xor r8d,r8d
         .Bytes(0x4C, 0x8D, 0x0D).Bytes(Rel(a.Here + 4, eventName))                        // lea r9, [event name]
         .Bytes(0xFF, 0x15).Bytes(Rel(a.Here + 4, exe.Map(CreateEventWIat)))               // call [CreateEventW]
         .Bytes(0x48, 0x85, 0xC0).Je("skip")                                               // test rax,rax; jz skip
         .Bytes(0x48, 0x89, 0x44, 0x24, 0x30)                                              // mov [rsp+30h], rax
         .Bytes(0x48, 0x89, 0xC1, 0x31, 0xD2)                                              // mov rcx, rax; xor edx,edx
         .Bytes(0xFF, 0x15).Bytes(Rel(a.Here + 4, exe.Map(WaitForSingleObjectIat)))         // call [WaitForSingleObject]
         .Bytes(0x89, 0x44, 0x24, 0x38)                                                    // mov [rsp+38h], eax
         .Bytes(0x48, 0x8B, 0x4C, 0x24, 0x30)                                              // mov rcx, [rsp+30h]
         .Bytes(0xFF, 0x15).Bytes(Rel(a.Here + 4, exe.Map(CloseHandleIat)))                // call [CloseHandle]
         .Bytes(0x83, 0x7C, 0x24, 0x38, 0x00).Jne("skip")                                 // cmp dword [rsp+38h],0 (WAIT_OBJECT_0); jnz skip
         .Bytes(0x48, 0x8B, 0x8E).Bytes(BitConverter.GetBytes(0x358))                      // mov rcx, [rsi+0x358]
         .Bytes(0x48, 0x8B, 0x49, 0x08)                                                    // mov rcx, [rcx+8]  (world)
         .Call(exe.Map(GetScriptSystemRva))
         .Bytes(0x48, 0x89, 0xC1)                                                          // mov rcx, rax
         .Bytes(0x48, 0x8D, 0x05).Bytes(Rel(a.Here + 4, name))                             // lea rax, [name]
         .MovRspRax(0x20).MovRspImm(0x28, TickFunction.Length).LeaRsp(X64.Reg.Rdx, 0x20)
         .Call(exe.Map(QueueScriptCallRva))
         .Label("skip").AddRsp(0x48).Bytes(0x5A, 0x59)                                    // pop rdx/rcx (region check args)
         .Jmp(exe.Map(RegionCheckRva));
        return a.ToArray();
    }

    /// <summary>rel32 from the end of an instruction (<paramref name="next"/>) to <paramref name="target"/>. In the chains above
    /// a.Here is read after the opcode bytes are emitted, so next = Here + 4 (+ imm size).</summary>
    static byte[] Rel(uint next, uint target) => BitConverter.GetBytes(checked((int)((long)target - next)));
    static byte[] CallBytes(uint at, uint target) => [0xE8, .. Rel(at + 5, target)];

    /// <summary>Embedded Lua/XML source, stored with LF; the game's files use CRLF.</summary>
    static string Resource(string name)
    {
        using var s = Assembly.GetExecutingAssembly().GetManifestResourceStream(name)
                      ?? throw new InvalidOperationException($"missing resource {name}");
        return new StreamReader(s).ReadToEnd().Replace("\r\n", "\n").Replace("\n", "\r\n");
    }

    // ---- tool window + CLI ----------------------------------------------------------------

    static CheatForm? _form;

    public void OpenTool(ModToolContext ctx)
    {
        if (_form is null || _form.IsDisposed) _form = new CheatForm(ctx.Game);
        if (ctx.Owner is Form owner) _form.Icon = owner.Icon;
        _form.Show(ctx.Owner as IWin32Window);
        _form.Activate();
    }

    public int RunCommand(IReadOnlyList<string> a, ModToolContext ctx)
    {
        if (a.Count == 0 || a[0] == "status")
        {
            var st = CheatClient.ReadStatus();
            ctx.Log(st == null ? "No status yet (CheatMenu not applied to the game, or no mission started)."
                : $"{(st.InMission ? "In mission" : "Last mission")}: {st.Script} (seen {st.LastSeen.ToLocalTime():HH:mm:ss}); "
                  + string.Join(", ", st.Toggles.Select(t => $"{t.Key}={(t.Value ? "on" : "off")}")));
            foreach (var line in CheatClient.ReadLogTail(5)) ctx.Log("  " + line);
            return 0;
        }
        try
        {
            string? arg = a.Count > 1 ? a[1] : null;
            if (CheatClient.Toggles.Contains(a[0]))
                arg = arg is "on" or "1" ? "1" : arg is "off" or "0" ? "0" : throw new ArgumentException($"{a[0]}: expected on|off");
            else if (a[0] == "give" && arg == null) throw new ArgumentException("give: ITEM required");
            else if (a[0] is "mission" or "mission_tp" or "mission_spawn" && arg == null) throw new ArgumentException("mission: MISSION id required (e.g. west_caribbea_b_bar)");
            var id = CheatClient.Send(a[0], arg);
            CheatClient.WaitConsumed(2000);
            ctx.Log($"Queued '{string.Join(" ", a)}' (id {id}).");
            return 0;
        }
        catch (ArgumentException ex)
        {
            ctx.Log(ex.Message);
            return 2;
        }
    }
}
