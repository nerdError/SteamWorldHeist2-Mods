using SWH2.Modding;
using SWH2.Mods.CoopCommon;

namespace SWH2.Mods.Coop;

/// <summary>
/// NE Co-op: network play in missions — every player runs their own copy of the game (docs/MULTIPLAYER.md). The host's
/// game decides (its player commands, the AI, the dice); the guest's game plays the host's commands live over TCP and
/// sends its own player's commands to the host. The crew is dealt alternately (1st host, 2nd guest, 3rd host…), each
/// player can select only their own. Screen-sharing co-op (Parsec) is the separate mod RemoteCoop.
///
/// Installed into the game:
///  - an exe patch that loads Mods\Coop\swh2coop.dll right before SDL_Init, marked for the network part
///    (native/netplay.c, nettcp.c). It does nothing until a network game is started from the loader window
///    (CoopTools / NetPlayForm: swh2_net_session.txt) — a normal start of the game plays single-player;
///  - Lua/Mod/coop.lua + a hook in every combat mission script (shared with RemoteCoop): owner labels, the crew list
///    for the split, the HUD status;
///  - modifiers coop_owner_1/2, strings (nicknames: the dll puts the players' nicknames into them at run time),
///    HUD counters (network status, whose move), owner colour + name on the crew portraits (ui.me).
/// </summary>
public sealed partial class CoopMod : IModPlugin
{
    const string DllPath = @"Mods\Coop\swh2coop.dll";

    public void Apply(ModContext ctx)
    {
        var s = ctx.Settings;
        ctx.ReportName = "coop";
        CoopInstall.CheckAlone(ctx);
        var crew = CoopInstall.Crew(ctx);

        CoopInstall.AddDllLoader(ctx, DllPath, netplay: true);
        ctx.Lua.AddGlobalModule("coop", CoopInstall.CoopLua(2, [], crew.Personas, crew.Entities,
            s.Bool("labelTurn"), s.Bool("labelSelect"), inputLock: false, netplay: true, ["all", "all", "all", "all"], s.Bool("labelAlways"),
            NetSession.DllId(Path.Combine(ctx.Mod.Dir, "swh2coop.dll")), s.Bool("testAi")));
        int scripts = CoopInstall.HookMissions(ctx);
        int interiors = CoopInstall.HookInteriors(ctx);
        HookWorldMap(ctx);
        CoopInstall.AddModifiers(ctx);
        AddStrings(ctx);
        AddCounters(ctx);
        AddPartySlotOwner(ctx);
        FitSlotName(ctx);
        AddMenuInfo(ctx);
        AddPopups(ctx);
        AddNameTags(ctx);
        if (s.Bool("testAi")) CrewAi(ctx);

        ctx.Report.Section("Co-op (network)");
        ctx.Report.Line("Start a network game from the loader: select NE Co-op → Network game… (host or join, nickname).");
        ctx.Report.Line("The crew is dealt alternately: 1st crewmate host, 2nd guest, 3rd host…");
        ctx.Report.Line($"{scripts} combat mission scripts hooked.");
        ctx.Log($"Co-op: network play, hooks in {scripts} combat mission scripts and {interiors} bar / shop scripts.");
        ctx.Summary = "network play (host / join in the Network game window)";
    }

    /// <summary>
    /// Texts with the players' nicknames. The game's text table is filled from the CSVs at start, the nicknames are
    /// known only in a network game, so: every text <c>K</c> here also has a template <c>coop_tpl_K</c> with {1} = host,
    /// {2} = guest; the dll (netplay.c ApplyNames) writes the template with the nicknames into <c>K</c> in the game's
    /// table whenever they change. Until then <c>K</c> shows the template with the default names "Host" / "Guest".
    /// The dll has the same list of keys (NameKeys) — keep them in step.
    /// </summary>
    static readonly string[] NameKeys =
    [
        "coop_owner_1", "coop_owner_2", "coop_move_1", "coop_move_2",
        "coop_net_host_waiting", "coop_net_host_connected", "coop_net_host_closed", "coop_net_host_failed", "coop_net_host_joining",
        "coop_net_guest_waiting", "coop_net_guest_connected", "coop_net_guest_closed", "coop_net_guest_failed",
        "coop_net_turn_both", "coop_net_turn_p1", "coop_net_turn_p2", "coop_net_turn_enemy",
        "tutorial_coop_net_guest_left", "tutorial_coop_net_guest_left_page1", "tutorial_coop_net_guest_back", "tutorial_coop_net_guest_back_page1",
        "tutorial_coop_net_guest_lost", "tutorial_coop_net_guest_lost_page1", "tutorial_coop_net_host_left", "tutorial_coop_net_host_left_page1",
        "tutorial_coop_net_host_lost", "tutorial_coop_net_host_lost_page1",
        "coop_net_refused_cell", "coop_net_refused_gone", "coop_net_refused_notyours", "coop_net_refused_bad",
        "tutorial_coop_net_version", "tutorial_coop_net_version_page1", "tutorial_coop_net_wait_host", "tutorial_coop_net_wait_host_page1",
        "coop_net_host_loading", "coop_net_host_menu", "coop_net_host_lost", "coop_net_guest_catchup", "coop_net_guest_desync",
        "tutorial_coop_net_guest_desync", "tutorial_coop_net_guest_desync_page1", "tutorial_coop_net_guest_quiet", "tutorial_coop_net_guest_quiet_page1",
        "tutorial_coop_net_desync_stop", "tutorial_coop_net_desync_stop_page1",
        "tutorial_coop_net_evac_host", "tutorial_coop_net_evac_host_page1", "tutorial_coop_net_guest_solo", "tutorial_coop_net_guest_solo_page1",
        "tutorial_coop_net_solo_pick", "tutorial_coop_net_solo_pick_page1", "tutorial_coop_net_solo_guest", "tutorial_coop_net_solo_guest_page1",
        "tutorial_coop_net_solo_host", "tutorial_coop_net_solo_host_page1", "tutorial_coop_net_solo_you", "tutorial_coop_net_solo_you_page1",
    ];

    /// <summary>Notifications in the game's popup window (the dll's events, coop.lua netEvent): tutorials_popup.xml.</summary>
    static readonly string[] Popups = ["guest_left", "guest_back", "guest_lost", "host_left", "host_lost", "version", "wait_host", "guest_desync", "guest_quiet", "desync_stop", "evac_host", "guest_solo", "solo_pick", "solo_guest", "solo_host", "solo_you"];

    static void AddStrings(ModContext ctx)
    {
        var en = new Dictionary<string, string>
        {
            ["coop_net_default_1"] = "Host",
            ["coop_net_default_2"] = "Guest",
            ["coop_owner_1"] = "{1}",
            ["coop_owner_2"] = "{2}",
            ["coop_move_1"] = "[ {1} ]",
            ["coop_move_2"] = "[ {2} ]",
            ["coop_net_host_waiting"] = "Host · waiting for a player",
            ["coop_net_host_connected"] = "Host · {2} connected",
            ["coop_net_host_closed"] = "Host · {2} left",
            ["coop_net_host_failed"] = "Host · port busy, no one can join",
            ["coop_net_host_joining"] = "Host · waiting for {2} to enter the battle",
            ["coop_net_guest_waiting"] = "Guest · connecting…",
            ["coop_net_guest_connected"] = "Guest · connected to {1}",
            ["coop_net_guest_closed"] = "Guest · connection to {1} lost",
            ["coop_net_guest_failed"] = "Guest · connection to {1} lost",
            ["coop_net_turn_both"] = "Crew's turn: {1} and {2}",
            ["coop_net_turn_p1"] = "{1}'s move",
            ["coop_net_turn_p2"] = "{2}'s move",
            ["coop_net_turn_enemy"] = "Enemy turn",
            ["tutorial_coop_net_guest_left"] = "{2} left the battle",
            ["tutorial_coop_net_guest_left_page1"] = "{2} is in the main menu. {2}'s crewmates are yours until {2} comes back to the battle.",
            ["tutorial_coop_net_guest_back"] = "{2} is back",
            ["tutorial_coop_net_guest_back_page1"] = "{2} is in the battle again and controls their own crewmates.",
            ["tutorial_coop_net_guest_lost"] = "Connection to {2} lost",
            ["tutorial_coop_net_guest_lost_page1"] = "{2}'s game doesn't answer. {2}'s crewmates are yours; when {2} is back, they join the battle by themselves.",
            ["tutorial_coop_net_host_left"] = "{1} left the battle",
            ["tutorial_coop_net_host_left_page1"] = "The host is in the main menu. Your game goes to the main menu too; when {1} enters a battle again, you join it by yourself.",
            ["tutorial_coop_net_host_lost"] = "Connection to {1} lost",
            ["tutorial_coop_net_host_lost_page1"] = "The host's game doesn't answer. Your game goes to the main menu; when {1} is in a battle again, you join it by yourself.",
            ["coop_net_refused_cell"] = "{1}'s crewmate is going there",
            ["coop_net_refused_gone"] = "Not accepted by {1}",
            ["coop_net_refused_notyours"] = "Not accepted by {1}",
            ["coop_net_refused_bad"] = "Not accepted by {1}",
            ["tutorial_coop_net_version"] = "Another NE Co-op version than {1}'s",
            ["tutorial_coop_net_wait_host"] = "Waiting for {1}",
            ["tutorial_coop_net_wait_host_page1"] = "The battle is won. When {1} starts the next mission, your game goes there by itself (through the main menu, a few seconds). Until then you can look around the map.",
            ["tutorial_coop_net_version_page1"] = "You and {1} have different versions of NE Co-op. The battle may go differently in the two games: install the same version on both PCs (the loader of the newer one, Apply to game).",
            ["coop_menu_tpl_title"] = "NE Co-op · network game",
            ["coop_menu_tpl_host"] = "You host as {1}",
            ["coop_menu_tpl_guest"] = "You join {1} as {2}",
            ["coop_menu_tpl_waiting_host"] = "Waiting for a player to join",
            ["coop_menu_tpl_waiting_guest"] = "Connecting to {1}…",
            ["coop_menu_tpl_connected_host"] = "{2} is connected",
            ["coop_menu_tpl_connected_guest"] = "Connected to {1}",
            ["coop_menu_tpl_lost"] = "Connection lost",
            ["coop_menu_tpl_slot"] = "Co-op save: slot {3} (loads by itself)",
            ["coop_menu_tpl_noslot"] = "No shared save slot",
            ["coop_net_host_loading"] = "Host · {2} is loading the battle, you play their crew",
            ["coop_net_host_menu"] = "Host · {2} is in the main menu, you play their crew",
            ["coop_net_host_lost"] = "Host · connection to {2} lost, waiting for them to come back",
            ["coop_net_guest_catchup"] = "Guest · catching up with {1}…",
            ["coop_net_guest_desync"] = "Guest · out of step, {1} plays your crew",
            ["tutorial_coop_net_guest_desync"] = "{2} is loading the battle again",
            ["tutorial_coop_net_guest_desync_page1"] = "{2}'s game went out of step with yours and loads your battle again from a new save. Until {2} is back, their crewmates are yours.",
            ["tutorial_coop_net_guest_quiet"] = "{2}'s game doesn't answer",
            ["tutorial_coop_net_guest_quiet_page1"] = "{2} is connected, but their game isn't in the battle (main menu, loading or an error). {2}'s crewmates are yours until {2} is back.",
            ["tutorial_coop_net_desync_stop"] = "Out of step with {1}",
            ["tutorial_coop_net_desync_stop_page1"] = "Your game went out of step with {1}'s again and stopped following it. {1} plays your crewmates now. To play again: pause, quit to the main menu and press Continue — your game joins {1}'s battle afresh.",
            ["tutorial_coop_net_evac_host"] = "{1} decides on the evacuation",
            ["tutorial_coop_net_evac_host_page1"] = "The crew is at the evacuation point. {1} chooses whether to leave the mission now; your game follows that choice by itself.",
            ["tutorial_coop_net_guest_solo"] = "Only {1} starts missions",
            ["tutorial_coop_net_guest_solo_page1"] = "In a network game the missions are the host's. Your game goes to the main menu; when {1} enters a battle, you join it by yourself. Between the missions you may walk around your bars and the submarine.",
            ["tutorial_coop_net_solo_pick"] = "One crewmate in this mission",
            ["tutorial_coop_net_solo_pick_page1"] = "You play it. To let {2} play it instead, press F7 before it acts (F7 again takes it back).",
            ["tutorial_coop_net_solo_guest"] = "{2} plays this mission",
            ["tutorial_coop_net_solo_guest_page1"] = "The crewmate is {2}'s now. F7 takes it back (before it acts).",
            ["tutorial_coop_net_solo_host"] = "You play this mission",
            ["tutorial_coop_net_solo_host_page1"] = "The crewmate is yours again.",
            ["tutorial_coop_net_solo_you"] = "{1} gave you this mission",
            ["tutorial_coop_net_solo_you_page1"] = "There is one crewmate in this mission, and you play it.",
            // guest only (the dll writes them into the game's texts of the world map; "{}" = the game's number)
            ["coop_gtpl_ui_worldmap_gameday"] = "Day {} · {1} picks the missions",
            ["coop_gtpl_ui_worldmap_start_encounter"] = "Start Mission ({1} only)",
            // world map status of the other player (28_map_status.c: coop_mapst_<gstate / host place word>)
            ["coop_mapst_map"] = "{1}: on the map",
            ["coop_mapst_battle"] = "{1}: in a mission",
            ["coop_mapst_base"] = "{1}: in a bar / shop / the sub",
            ["coop_mapst_loading"] = "{1}: loading",
            ["coop_mapst_menu"] = "{1}: in the main menu",
            ["coop_mapst_rejoin"] = "{1}: rejoining",
            ["coop_mapst_noguest"] = "Waiting for a guest to connect",
            ["coop_mapst_lost"] = "{1}: connection lost",
            ["coop_mapst_catchup"] = "{1}: catching up in the mission",
            ["coop_mapst_desync"] = "{1}: out of sync in the mission",
            ["coop_mapst_other"] = "{1}: busy",
            // partner's progression op, shown on the same label for a few seconds (24_gop.c MapNotice)
            ["coop_note_equipu"] = "{1}: changed a utility",
            ["coop_note_equipw"] = "{1}: changed a weapon",
            ["coop_note_hat"] = "{1}: changed a hat",
            ["coop_note_cog"] = "{1}: changed cogs",
            ["coop_note_buy"] = "{1}: bought something",
            ["coop_note_sell"] = "{1}: sold something",
            ["coop_note_other"] = "{1}: changed something",
            ["coop_note_pick"] = "{1}: picked something up",
            // floated over the partner's captain in a bar / shop (coop.lua C.ghost)
            ["coop_say_equipu"] = "changed a utility",
            ["coop_say_equipw"] = "changed a weapon",
            ["coop_say_hat"] = "changed a hat",
            ["coop_say_cog"] = "changed cogs",
            ["coop_say_buy"] = "bought something",
            ["coop_say_sell"] = "sold something",
            ["coop_say_pick"] = "picked something up",
            ["coop_say_other"] = "changed something",
        };
        var ru = new Dictionary<string, string>
        {
            ["coop_net_default_1"] = "Хост",
            ["coop_net_default_2"] = "Гость",
            ["coop_owner_1"] = "{1}",
            ["coop_owner_2"] = "{2}",
            ["coop_move_1"] = "[ {1} ]",
            ["coop_move_2"] = "[ {2} ]",
            ["coop_net_host_waiting"] = "Хост · ждём второго игрока",
            ["coop_net_host_connected"] = "Хост · на связи: {2}",
            ["coop_net_host_closed"] = "Хост · отключился: {2}",
            ["coop_net_host_failed"] = "Хост · порт занят, подключиться нельзя",
            ["coop_net_host_joining"] = "Хост · ждём, пока {2} войдёт в бой",
            ["coop_net_guest_waiting"] = "Гость · подключаемся…",
            ["coop_net_guest_connected"] = "Гость · связь с: {1}",
            ["coop_net_guest_closed"] = "Гость · связь потеряна: {1}",
            ["coop_net_guest_failed"] = "Гость · связь потеряна: {1}",
            ["coop_net_turn_both"] = "Ход экипажа: {1} и {2}",
            ["coop_net_turn_p1"] = "Ходит: {1}",
            ["coop_net_turn_p2"] = "Ходит: {2}",
            ["coop_net_turn_enemy"] = "Ход врагов",
            ["tutorial_coop_net_guest_left"] = "{2}: выход из боя",
            ["tutorial_coop_net_guest_left_page1"] = "{2} в главном меню. Бойцы игрока {2} под твоим управлением, пока {2} не вернётся в бой.",
            ["tutorial_coop_net_guest_back"] = "{2} снова в бою",
            ["tutorial_coop_net_guest_back_page1"] = "{2} снова в бою и управляет своими бойцами.",
            ["tutorial_coop_net_guest_lost"] = "Связь с {2} потеряна",
            ["tutorial_coop_net_guest_lost_page1"] = "Игра {2} не отвечает. Бойцы игрока {2} под твоим управлением; когда связь вернётся, {2} сам(а) войдёт в бой.",
            ["tutorial_coop_net_host_left"] = "{1}: выход из боя",
            ["tutorial_coop_net_host_left_page1"] = "Хост в главном меню. Твоя игра тоже выйдет в главное меню; когда {1} снова войдёт в бой, ты присоединишься сам(а).",
            ["tutorial_coop_net_host_lost"] = "Связь с {1} потеряна",
            ["tutorial_coop_net_host_lost_page1"] = "Игра хоста не отвечает. Твоя игра выйдет в главное меню; когда {1} снова будет в бою, ты присоединишься сам(а).",
            ["coop_net_refused_cell"] = "Туда уже идёт боец игрока {1}",
            ["coop_net_refused_gone"] = "{1}: команда не принята",
            ["coop_net_refused_notyours"] = "{1}: команда не принята",
            ["coop_net_refused_bad"] = "{1}: команда не принята",
            ["tutorial_coop_net_version"] = "Версия NE Co-op не как у {1}",
            ["tutorial_coop_net_wait_host"] = "Ждём {1}",
            ["tutorial_coop_net_wait_host_page1"] = "Бой выигран. Когда {1} начнёт следующую миссию, твоя игра перейдёт туда сама (через главное меню, несколько секунд). А пока можно осмотреть карту.",
            ["tutorial_coop_net_version_page1"] = "У тебя и у {1} разные версии NE Co-op. Бой в двух играх может пойти по-разному: поставьте одну версию на оба ПК (загрузчик новой версии, Apply to game).",
            ["coop_menu_tpl_title"] = "NE Co-op · сетевая игра",
            ["coop_menu_tpl_host"] = "Ты хост: {1}",
            ["coop_menu_tpl_guest"] = "Подключение к {1} как {2}",
            ["coop_menu_tpl_waiting_host"] = "Ждём второго игрока",
            ["coop_menu_tpl_waiting_guest"] = "Подключаемся к {1}…",
            ["coop_menu_tpl_connected_host"] = "На связи: {2}",
            ["coop_menu_tpl_connected_guest"] = "На связи: {1}",
            ["coop_menu_tpl_lost"] = "Связь потеряна",
            ["coop_menu_tpl_slot"] = "Сейв кооператива: слот {3} (загрузится сам)",
            ["coop_menu_tpl_noslot"] = "Общего слота сохранения нет",
            ["coop_net_host_loading"] = "Хост · {2} загружает бой, его бойцы у тебя",
            ["coop_net_host_menu"] = "Хост · {2} в главном меню, его бойцы у тебя",
            ["coop_net_host_lost"] = "Хост · связь с {2} потеряна, ждём переподключения",
            ["coop_net_guest_catchup"] = "Гость · догоняем {1}…",
            ["coop_net_guest_desync"] = "Гость · рассинхрон, твоими бойцами играет {1}",
            ["tutorial_coop_net_guest_desync"] = "{2} заново загружает бой",
            ["tutorial_coop_net_guest_desync_page1"] = "Игра {2} разошлась с твоей и загружает твой бой заново из нового сохранения. Пока {2} не вернётся, его бойцы под твоим управлением.",
            ["tutorial_coop_net_guest_quiet"] = "Игра {2} не отвечает",
            ["tutorial_coop_net_guest_quiet_page1"] = "{2} на связи, но его игра не в бою (главное меню, загрузка или ошибка). Бойцы игрока {2} под твоим управлением, пока {2} не вернётся.",
            ["tutorial_coop_net_desync_stop"] = "Рассинхрон с {1}",
            ["tutorial_coop_net_desync_stop_page1"] = "Твоя игра снова разошлась с игрой {1} и больше не следует за ней. Твоими бойцами теперь играет {1}. Чтобы играть дальше: пауза, выход в главное меню и Continue — игра заново войдёт в бой {1}.",
            ["tutorial_coop_net_evac_host"] = "{1} решает насчёт эвакуации",
            ["tutorial_coop_net_evac_host_page1"] = "Экипаж в точке эвакуации. {1} выбирает, покинуть ли миссию сейчас; твоя игра сама последует этому выбору.",
            ["tutorial_coop_net_guest_solo"] = "Задания начинает только {1}",
            ["tutorial_coop_net_guest_solo_page1"] = "В сетевой игре задания выбирает хост. Твоя игра выйдет в главное меню; когда {1} войдёт в бой, ты присоединишься сам(а). Между заданиями можно свободно ходить по своим барам и подлодке.",
            ["tutorial_coop_net_solo_pick"] = "В этом задании один боец",
            ["tutorial_coop_net_solo_pick_page1"] = "Им играешь ты. Чтобы им играл(а) {2}, нажми F7, пока он ещё не ходил (F7 ещё раз — вернуть себе).",
            ["tutorial_coop_net_solo_guest"] = "Это задание играет {2}",
            ["tutorial_coop_net_solo_guest_page1"] = "Боец теперь у игрока {2}. F7 — вернуть себе (пока он не ходил).",
            ["tutorial_coop_net_solo_host"] = "Это задание играешь ты",
            ["tutorial_coop_net_solo_host_page1"] = "Боец снова твой.",
            ["tutorial_coop_net_solo_you"] = "{1} отдал(а) тебе это задание",
            ["tutorial_coop_net_solo_you_page1"] = "В этом задании один боец, и им играешь ты.",
            ["coop_gtpl_ui_worldmap_gameday"] = "День {} · задания выбирает {1}",
            ["coop_gtpl_ui_worldmap_start_encounter"] = "Начать задание (только {1})",
            ["coop_mapst_map"] = "{1}: на карте",
            ["coop_mapst_battle"] = "{1}: в задании",
            ["coop_mapst_base"] = "{1}: в баре / магазине / на подлодке",
            ["coop_mapst_loading"] = "{1}: загружается",
            ["coop_mapst_menu"] = "{1}: в главном меню",
            ["coop_mapst_rejoin"] = "{1}: переподключается",
            ["coop_mapst_noguest"] = "Ждём подключения гостя",
            ["coop_mapst_lost"] = "{1}: связь потеряна",
            ["coop_mapst_catchup"] = "{1}: догоняет задание",
            ["coop_mapst_desync"] = "{1}: рассинхрон в задании",
            ["coop_mapst_other"] = "{1}: занят(а)",
            ["coop_note_equipu"] = "{1}: сменил(а) утилиту",
            ["coop_note_equipw"] = "{1}: сменил(а) оружие",
            ["coop_note_hat"] = "{1}: сменил(а) шляпу",
            ["coop_note_cog"] = "{1}: изменил(а) шестерни",
            ["coop_note_buy"] = "{1}: купил(а) предмет",
            ["coop_note_sell"] = "{1}: продал(а) предмет",
            ["coop_note_other"] = "{1}: что-то изменил(а)",
            ["coop_note_pick"] = "{1}: подобрал(а) предмет",
            ["coop_say_equipu"] = "сменил(а) утилиту",
            ["coop_say_equipw"] = "сменил(а) оружие",
            ["coop_say_hat"] = "сменил(а) шляпу",
            ["coop_say_cog"] = "изменил(а) шестерни",
            ["coop_say_buy"] = "купил(а) предмет",
            ["coop_say_sell"] = "продал(а) предмет",
            ["coop_say_pick"] = "подобрал(а) предмет",
            ["coop_say_other"] = "что-то изменил(а)",
        };
        Dictionary<string, string> Full(Dictionary<string, string> t)
        {
            var d = new Dictionary<string, string>(t);
            foreach (var k in NameKeys)
            {
                d["coop_tpl_" + k] = t[k];
                d[k] = t[k].Replace("{1}", t["coop_net_default_1"]).Replace("{2}", t["coop_net_default_2"]);
            }
            d["coop_net_empty"] = " ";
            for (int i = 1; i <= MenuLines; i++) d["coop_menu_" + i] = " ";   // filled by the dll in a network game
            return d;
        }
        ctx.Lua.AddStrings(Full(en), new Dictionary<string, IReadOnlyDictionary<string, string>> { ["ru"] = Full(ru) });
    }

    /// <summary>
    /// HUD (coop.lua C.netStatus): counters with a text header and no number, one per network status and per "whose
    /// move" state; Lua swaps them. No effects or sounds (they change during play).
    /// </summary>
    static void AddCounters(ModContext ctx)
    {
        const string file = "Definitions/counters.xml", close = "</Counters>";
        var xml = ctx.Content.ReadText(file);
        int at = xml.LastIndexOf(close, StringComparison.Ordinal);
        if (at < 0) throw new InvalidOperationException($"{file}: unexpected layout.");
        var counters = "\t<!-- SWH2 Co-op: network status (text only) -->\r\n" + string.Concat(NameKeys.Where(k => k.StartsWith("coop_net_", StringComparison.Ordinal) && !k.StartsWith("coop_net_refused_", StringComparison.Ordinal)).Select(k =>
            $"\t<Counter Name=\"{k}\">\r\n" +
            "\t\t<PanelTemplate>counter_generic_template</PanelTemplate>\r\n" +
            $"\t\t<HeaderStringId>{k}</HeaderStringId>\r\n" +
            "\t\t<CounterStringId>coop_net_empty</CounterStringId>\r\n" +
            "\t\t<HiddenWhenZero>false</HiddenWhenZero>\r\n" +
            "\t\t<ShowOneNumber>true</ShowOneNumber>\r\n" +
            "\t\t<AutoComplete>false</AutoComplete>\r\n" +
            "\t\t<RemoveDelay>0</RemoveDelay>\r\n" +
            "\t\t<Priority>-10</Priority>\r\n" +
            "\t</Counter>\r\n"));
        ctx.Content.WriteText(file, xml.Insert(at, counters), bom: ctx.Content.ReadOriginal(file) is [0xEF, 0xBB, 0xBF, ..]);
    }

    /// <summary>
    /// The dll's notifications in the game's own popup window (TutorialPopup with force, so it shows every time): one
    /// tutorial per event, one page, title tutorial_&lt;name&gt; (the game's rule), texts with the nicknames.
    /// </summary>
    /// <summary>The world map hook (Lua/map_hook.lua, OnEnterMap): a guest back from a won battle is told it waits for the host.</summary>
    static void HookWorldMap(ModContext ctx)
    {
        const string file = "Lua/WorldMap/worldmap.lua";
        var hook = CoopInstall.Resource("map_hook.lua").TrimEnd();
        ctx.Content.WriteText(file, ctx.Content.ReadText(file).TrimEnd() + "\r\n\r\n" + hook + "\r\n", bom: ctx.Content.ReadOriginal(file) is [0xEF, 0xBB, 0xBF, ..]);
    }

    static void AddPopups(ModContext ctx)
    {
        const string file = "Definitions/tutorials_popup.xml", close = "</Tutorials>";
        var xml = ctx.Content.ReadText(file);
        int at = xml.LastIndexOf(close, StringComparison.Ordinal);
        if (at < 0) throw new InvalidOperationException($"{file}: unexpected layout.");
        var popups = "\t<!-- SWH2 Co-op: network notifications -->\r\n" + string.Concat(Popups.Select(p =>
            $"\t<Tutorial Name=\"coop_net_{p}\" Template=\"BASE\">\r\n" +
            "\t\t<Optional>false</Optional>\r\n" +
            $"\t\t<Page>\r\n\t\t\t<Text>tutorial_coop_net_{p}_page1</Text>\r\n\t\t</Page>\r\n" +
            "\t</Tutorial>\r\n")) + "\r\n";
        ctx.Content.WriteText(file, xml.Insert(at, popups), bom: ctx.Content.ReadOriginal(file) is [0xEF, 0xBB, 0xBF, ..]);
    }

    /// <summary>Name tag colours (host, guest): bright versions of the portrait colours.</summary>
    static readonly string[] TagColors = ["255,170,60,255", "90,195,255,255"];

    /// <summary>
    /// World texts for the name tags over the crewmates (coop.lua C.netTags): attached to the crewmate, no drift, in
    /// the owner's colour, gone after 4 s (the Lua spawns them again every ~2.5 s), hidden in cutscenes.
    /// </summary>
    static void AddNameTags(ModContext ctx)
    {
        const string file = "Definitions/entities.worldtexts.xml", close = "</EntityDefinitions>";
        var xml = ctx.Content.ReadText(file);
        int at = xml.LastIndexOf(close, StringComparison.Ordinal);
        if (at < 0) throw new InvalidOperationException($"{file}: unexpected layout.");
        var tags = "\t<!-- SWH2 Co-op: name tags over the crewmates (1 = host, 2 = guest) -->\r\n" + string.Concat(Enumerable.Range(1, 2).Select(i =>
            $"\t<Entity Name=\"coop_tag_{i}\" Template=\"WORLDTEXT\">\r\n" +
            "\t\t<WorldText>\r\n" +
            "\t\t\t<AttachToEntity>true</AttachToEntity>\r\n" +
            "\t\t\t<Velocity>0,0</Velocity>\r\n" +
            $"\t\t\t<Color>{TagColors[i - 1]}</Color>\r\n" +
            "\t\t\t<Scale Start=\"1\" Time=\"0\">1.1</Scale>\r\n" +
            "\t\t\t<Fade Delay=\"4\">0.25</Fade>\r\n" +
            "\t\t\t<SpawnDelay IgnoreWhenOver=\"0\">0</SpawnDelay>\r\n" +
            "\t\t\t<Offset>0,-40</Offset>\r\n" +
            "\t\t\t<HideInCutscenes>true</HideInCutscenes>\r\n" +
            "\t\t</WorldText>\r\n" +
            "\t</Entity>\r\n")) +
            // The other player's move target (coop.lua C.netMove): an anchor entity on the tile (a game pointer over it)
            // with "[ nick ]" attached by SpawnWorldText. A WORLDTEXT made by SpawnEntity was never drawn (2.6.0-2.6.2).
            "\t<!-- SWH2 Co-op: the tile the other player points at for a move -->\r\n" + string.Concat(Enumerable.Range(1, 2).Select(i =>
            $"\t<Entity Name=\"coop_move_{i}\" Template=\"WORLDTEXT\">\r\n" +
            "\t\t<WorldText>\r\n" +
            "\t\t\t<AttachToEntity>true</AttachToEntity>\r\n" +
            "\t\t\t<Velocity>0,0</Velocity>\r\n" +
            $"\t\t\t<Color>{TagColors[i - 1]}</Color>\r\n" +
            "\t\t\t<Scale Start=\"1.6\" Time=\"0.15\">1.2</Scale>\r\n" +
            "\t\t\t<Fade Delay=\"3600\">0.2</Fade>\r\n" +
            "\t\t\t<SpawnDelay IgnoreWhenOver=\"0\">0</SpawnDelay>\r\n" +
            "\t\t\t<Offset>0,-30</Offset>\r\n" +
            "\t\t\t<HideInCutscenes>true</HideInCutscenes>\r\n" +
            "\t\t</WorldText>\r\n" +
            "\t</Entity>\r\n")) +
            // The marker itself: the game's own move cursor as a sprite on the tile — its walk one is orange (the host's
            // name colour), its sprint one blue (the guest's), so no Tint (that multiplies: blue on orange came out green).
            string.Concat(Enumerable.Range(1, 2).Select(i =>
            $"\t<Entity Name=\"coop_move_anchor_{i}\">\r\n\t\t<Position/>\r\n\t\t<Texture>\r\n" +
            $"\t\t\t<File>Textures/UI/Targeting/{(i == 1 ? "cursor_target" : "cursor_target_run")}</File>\r\n" +
            "\t\t\t<Origin>0.5, 0.5</Origin>\r\n\t\t\t<Priority>100</Priority>\r\n" +
            "\t\t</Texture>\r\n\t</Entity>\r\n"));
        ctx.Content.WriteText(file, xml.Insert(at, tags), bom: ctx.Content.ReadOriginal(file) is [0xEF, 0xBB, 0xBF, ..]);
    }


    /// <summary>Owner colours of the crew portraits at the bottom of the tactics HUD (player 1 = host, 2 = guest).</summary>
    static readonly string[] OwnerColors = ["255, 150, 40, 150", "60, 170, 255, 150"];

    /// <summary>
    /// The frame texture per player. The tint multiplies: the orange "selected" frame tinted blue came out green
    /// (2026-11-28, laptop test 9) — the guest's is the game's cyan hover frame, tinted blue.
    /// </summary>
    static readonly string[] OwnerFrames = ["party_slot_selected", "party_slot_hover"];

    /// <summary>Owner name colours over the portraits (full alpha: the text must read on the battlefield).</summary>
    static readonly string[] OwnerTextColors = ["255, 165, 30, 255", "90, 185, 255, 255"];

    /// <summary>
    /// The crew portrait slot (ui.me template tactics_partyslot_template) gets per player a tinted slot background behind
    /// the portrait (coop_owner_frame_N) and the player's name on top (coop_owner_label_N), all hidden; the Coop dll shows
    /// the owner's after the game fills a slot (netplay.c, "party slots"). Text inserts keep the rest of ui.me as it is.
    /// </summary>
    static void AddPartySlotOwner(ModContext ctx)
    {
        const string file = "UI/ui.me";
        var xml = ctx.Content.ReadText(file);
        int template = xml.IndexOf("Name=\"tactics_partyslot_template\"", StringComparison.Ordinal);
        int button = template < 0 ? -1 : xml.IndexOf("<Button Style=\"CombatPartySlot\"", template, StringComparison.Ordinal);
        int open = button < 0 ? -1 : xml.IndexOf('>', button) + 1;
        int close = button < 0 ? -1 : xml.IndexOf("</Button>", button, StringComparison.Ordinal);
        int styles = xml.IndexOf("<Style Name=\"CombatPartySlotAP\">", StringComparison.Ordinal);
        if (open <= 0 || close < open || styles < 0 || styles > template) throw new InvalidOperationException($"{file}: unexpected party slot layout.");
        string indent = "\r\n\t\t\t\t";
        var frames = string.Concat(Enumerable.Range(1, 2).Select(i =>
            $"{indent}<Panel Name=\"coop_owner_frame_{i}\" Width=\"100%\" Height=\"100%\" Anchor=\"Center\" Style=\"CoopOwnerFrame{i}\" Hidden=\"True\" />"));
        // The name above the slot (it covered the portrait), in a font with letters: the health bar's has digits only — the
        // host's "nerdError" showed nothing, the guest's nick only its "228" (2026-11-28, laptop test 9).
        // Margins: left top right bottom.
        var labels = string.Concat(Enumerable.Range(1, 2).Select(i =>
            $"\t<Label Name=\"coop_owner_label_{i}\" Text=\"#coop_owner_{i}\" Style=\"CoopOwnerLabel{i}\" Anchor=\"North\" Margins=\"auto -50 auto auto\" Width=\"300\" Height=\"48\" MaxWidth=\"300\" MinScale=\"0.5\" Hidden=\"True\" />\r\n\t\t\t"));
        var style = string.Concat(Enumerable.Range(1, 2).Select(i =>
            $"<Style Name=\"CoopOwnerFrame{i}\">\r\n\t\t\t<Background>\r\n\t\t\t\t<Texture>Textures/UI/Combat/{OwnerFrames[i - 1]}.png</Texture>\r\n" +
            $"\t\t\t\t<TextureColor>{OwnerColors[i - 1]}</TextureColor>\r\n\t\t\t</Background>\r\n\t\t</Style>\r\n\t\t" +
            $"<Style Name=\"CoopOwnerLabel{i}\">\r\n\t\t\t<TextSettings>label_generic_small_drop</TextSettings>\r\n" +
            $"\t\t\t<ContentAlignment>c</ContentAlignment>\r\n\t\t\t<ContentColor>{OwnerTextColors[i - 1]}</ContentColor>\r\n\t\t</Style>\r\n\t\t"));
        xml = xml.Insert(close, labels).Insert(open, frames).Insert(styles, style);   // back to front: offsets stay valid
        ctx.Content.WriteText(file, xml, bom: ctx.Content.ReadOriginal(file) is [0xEF, 0xBB, 0xBF, ..]);
    }

    /// <summary>
    /// Tests (setting testAi): the crew gets the enemies' ranged AI (&lt;AI&gt; and the AI's actions in the CREW template's Actor), so the game's own
    /// AI can play the crewmates in an unattended network test (netplay.c, "AI crew"). Never for playing.
    /// </summary>
    static void CrewAi(ModContext ctx)
    {
        const string file = "Definitions/entities.crew.xml", anchor = "<Faction>cowbots</Faction>";
        var xml = ctx.Content.ReadText(file);
        int crew = xml.IndexOf("<Entity Name=\"CREW\"", StringComparison.Ordinal);
        int at = crew < 0 ? -1 : xml.IndexOf(anchor, crew, StringComparison.Ordinal);
        if (at < 0) throw new InvalidOperationException($"{file}: CREW template not as expected.");
        // The AI aims with enemy_aim and opens doors with enemy_open_door (ENEMY_BASE); without them the crew stood still (2026-11-29).
        const string melee = "<Action>melee</Action>";
        int act = xml.IndexOf(melee, at, StringComparison.Ordinal);
        if (act < 0) throw new InvalidOperationException($"{file}: CREW actions not as expected.");
        xml = xml.Insert(act + melee.Length, "\r\n\t\t\t\t<Action>enemy_aim</Action>\r\n\t\t\t\t<Action>enemy_open_door</Action>");
        xml = xml.Insert(at + anchor.Length, "\r\n\t\t\t<AI>ai_basic_range</AI>");
        // The dummy's entity (mission_hook.lua aiSpawnDummy): a crewmate (the player's turn takes crew only) whose own
        // faction is townsfolk — SetActorFaction alone gave that faction no turn (2026-11-29).
        const string end = "</EntityDefinitions>";
        xml = xml.Insert(xml.LastIndexOf(end, StringComparison.Ordinal),
            "\t<Entity Name=\"coop_ai_dummy\" Template=\"crew_wesley\">\r\n\t\t<Actor>\r\n\t\t\t<Faction>townsfolk</Faction>\r\n\t\t</Actor>\r\n\t</Entity>\r\n");
        ctx.Content.WriteText(file, xml, bom: ctx.Content.ReadOriginal(file) is [0xEF, 0xBB, 0xBF, ..]);
        // The dummy that keeps the player's faction from being empty (mission_hook.lua aiCrewHand).
        const string mods = "Definitions/modifiers.xml", close = "</ModifierDefinitions>";
        var m = ctx.Content.ReadText(mods);
        ctx.Content.WriteText(mods, m.Insert(m.IndexOf(close, StringComparison.Ordinal), "\t<Modifier Name=\"coop_ai_dummy\">\r\n" +
            "\t\t<StatusFlags>invulnerable, harmless, immaterial, hide_health_bar, ai_ignored, player_ignored, movement_disabled</StatusFlags>\r\n" +
            "\t</Modifier>\r\n"), bom: ctx.Content.ReadOriginal(mods) is [0xEF, 0xBB, 0xBF, ..]);
        ctx.Log("Co-op: TEST setting on — the game's AI plays the crew.");
    }

    const int MenuLines = 4;

    /// <summary>
    /// Network game info at the bottom left of the main menu (the mod list of the loader is at the bottom right): labels
    /// coop_menu_1..4, " " in single-player; the dll writes them in a network game (netplay.c MenuInfo).
    /// </summary>
    static void AddMenuInfo(ModContext ctx)
    {
        const string file = "UI/ui.me";
        var xml = ctx.Content.ReadText(file);
        int template = xml.IndexOf("Name=\"main_menu_start\"", StringComparison.Ordinal);
        int main = template < 0 ? -1 : xml.IndexOf("Name=\"main\"", template, StringComparison.Ordinal);
        int open = main < 0 ? -1 : xml.IndexOf('>', main) + 1;
        int styles = xml.IndexOf("<Style Name=\"CombatPartySlotAP\">", StringComparison.Ordinal);
        if (open <= 0 || styles < 0 || styles > template || xml.IndexOf("</Template>", template, StringComparison.Ordinal) < open)
            throw new InvalidOperationException($"{file}: main menu layout not found.");
        var indent = "\r\n\t\t\t\t\t\t";
        var labels = string.Concat(Enumerable.Range(1, MenuLines).Select(i =>
            $"{indent}<Label Name=\"coop_menu_{i}\" Text=\"#coop_menu_{i}\" Style=\"{(i == 1 ? "CoopMenuTitle" : "CoopMenuLine")}\" Anchor=\"West\" Width=\"1400\" Height=\"75\" />"));
        // Margins: left top right bottom (as the loader's mod list at the bottom right: "auto auto 30 30").
        var panel = "\r\n\t\t\t\t\t<Panel Name=\"coop_menu\" Anchor=\"SouthWest\" Margins=\"30 auto auto 30\" LayoutChildren=\"flow-vertical\">" + labels + "\r\n\t\t\t\t\t</Panel>";
        string Style(string name, string color) =>
            $"<Style Name=\"{name}\">\r\n\t\t\t<Font></Font>\r\n\t\t\t<TextSettings>label_generic_drop</TextSettings>\r\n" +
            $"\t\t\t<ContentAlignment>nw</ContentAlignment>\r\n\t\t\t<ContentColor>{color}</ContentColor>\r\n\t\t</Style>\r\n\t\t";
        xml = xml.Insert(open, panel).Insert(styles, Style("CoopMenuTitle", OwnerTextColors[0]) + Style("CoopMenuLine", "255, 255, 255, 255"));
        // World map: the other player's status (dll 28_map_status.c), a direct child of main_hud at the bottom left.
        int map = xml.IndexOf("Name=\"worldmap_ui\"", StringComparison.Ordinal);
        int hud = map < 0 ? -1 : xml.IndexOf("Name=\"main_hud\"", map, StringComparison.Ordinal);
        int hudOpen = hud < 0 ? -1 : xml.IndexOf('>', hud) + 1;
        if (hudOpen <= 0) throw new InvalidOperationException($"{file}: world map HUD not found.");
        xml = xml.Insert(hudOpen, "\r\n\t\t\t\t\t<Label Name=\"coop_map_status\" Text=\"#coop_net_empty\" Style=\"CoopMenuLine\" Anchor=\"SouthWest\" " +
            "Margins=\"30 auto auto 30\" Width=\"1400\" Height=\"75\" />");
        ctx.Content.WriteText(file, xml, bom: ctx.Content.ReadOriginal(file) is [0xEF, 0xBB, 0xBF, ..]);
    }

    /// <summary>
    /// The main menu slot name (ui.me template main_menu_profile_slot, label "name"), where the Coop dll writes
    /// "Co-op: &lt;nick&gt;": a fixed width with MinScale, so a long name gets smaller instead of cut ("Game 1" stays as it is).
    /// </summary>
    static void FitSlotName(ModContext ctx)
    {
        const string file = "UI/ui.me";
        const string label = "Name=\"name\" Style=\"MainMenuButtonLabel\"";
        var xml = ctx.Content.ReadText(file);
        int template = xml.IndexOf("Name=\"main_menu_profile_slot\"", StringComparison.Ordinal);
        int at = template < 0 ? -1 : xml.IndexOf(label, template, StringComparison.Ordinal);
        if (at < 0 || at - template > 1000) throw new InvalidOperationException($"{file}: unexpected profile slot layout.");
        xml = xml.Insert(at + label.Length, " Width=\"640\" MinScale=\"0.6\"");
        ctx.Content.WriteText(file, xml, bom: ctx.Content.ReadOriginal(file) is [0xEF, 0xBB, 0xBF, ..]);
    }
}
