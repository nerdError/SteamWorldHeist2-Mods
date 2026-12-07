# Coop human test checklist / Чек-лист теста Coop

**Any problem: press F9 in the game where you see it, note "mark N = what happened".** The guest's log reaches the host
live — nothing to send after the test (Collect logs only if the guest's game crashed).
**Любая проблема: F9 в той игре, где видно, записать "метка N = что случилось".** Лог гостя приходит хосту сам — после
теста ничего слать не надо (Collect logs только если у гостя вылетела игра).

Report as / Отчёт: `1 ok, 2 ok, 3 fail mark 1 (стрелки не работают), 4 skip ...`

| # | Do / Сделать | Expect / Ожидание |
|---|---|---|
| 1 | Host loads a map save, guest joins / Хост загружает сейв на карте, гость подключается | Guest sees the sub, crew not frozen, can walk / Гость видит лодку, экипаж не застыл, может ходить |
| 2 | Host sails ~1 min, turns sharply / Хост плавает ~1 мин, резко поворачивает | Guest follows smoothly, no jerks or stalls / Гость едет плавно, без рывков и замираний |
| 3 | Guest opens the map menu, uses arrows / Гость открывает меню карты, жмёт стрелки | Arrows work / Стрелки работают |
| 4 | Host swaps a crew member in the crew menu (guest has crew menu open) / Хост меняет члена экипажа (у гостя открыто меню экипажа) | Guest's menu updates without reopen / У гостя обновилось без переоткрытия |
| 5 | Guest equips a weapon, utility, cog on own unit / Гость меняет оружие, предмет, шестерёнку своему | Host sees the same / Хост видит то же |
| 6 | Guest changes a hat / Гость меняет шляпу | Note if host sees it (not synced yet) / Отметить, видит ли хост (пока не синхронизируется) |
| 7 | Host enters a shop, guest follows; guest buys 1 and sells 1 / Хост в магазин, гость за ним; гость покупает 1 и продаёт 1 | Money equal on both, bought once / Деньги одинаковые, куплено один раз |
| 8 | Host enters a bar, guest follows; host talks to an NPC, then leaves / Хост в бар, гость за ним; хост говорит с NPC и выходит | Guest inside with the host, dialogue in sync, both back on the map / Гость внутри вместе с хостом, диалог синхронно, оба снова на карте |
| 9 | In battle: use dash and word-master abilities, win / В бою: рывок и word master, победить | Both see the same, victory on both / Одинаково у обоих, победа у обоих |
| 10 | Map mission from the map (not a bar), win / Миссия с карты (не из бара), победить | Both return to the map together / Оба вернулись на карту |
| 11 | Host picks up map loot, guest watches / Хост подбирает лут на карте, гость смотрит | Crates/turrets gone on guest too / Ящики/турели пропали и у гостя |
| 12 | Guest quits mid-battle and rejoins / Гость выходит посреди боя и заходит снова | Guest back in the same battle / Гость снова в том же бою |
| 13 | Host quits to the main menu while guest is in the crew menu / Хост выходит в главное меню, пока гость в меню экипажа | Guest gets a clear message, no hang / Гостю понятное сообщение, без зависания |
| 14 | Host on the map, guest has an OLD own save: guest joins, then continues / Хост на карте, у гостя старый свой сейв: гость подключается и жмёт Continue | Guest gets the host's save (same money, day), back on the host's map / Гость получает сейв хоста (деньги, день те же), на карте хоста |
| 15 | Host passes to a new day (sleep / next day) on the map, guest watches / Хост переходит на новый день, гость смотрит | Enemies/spawns same on both, log `# day changed` / Враги те же у обоих |
| 16 | After 13: host quits to the menu, loads a save again (note if the game crashes) / После 13: хост в меню и снова грузит сейв (отметить, если вылет) | No crash; guest rejoins / Без вылета; гость заходит снова |

Analysis (Claude): `python tools/coop_triage.py` (last host session + guest stream, marks with context);
`--session 2` = previous session, `--zip latest` = guest's full log from coop_logs/from_guest.
