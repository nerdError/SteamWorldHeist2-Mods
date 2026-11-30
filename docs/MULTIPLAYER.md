# Network multiplayer in missions (level 2) — design and known internals

Entry point for netplay work. Goal: **real multiplayer in missions** — each player runs their own game and controls their
own bots; ideally the whole game later. Level 1 (Parsec stream + per-device input lock, now the RemoteCoop mod) is done —
[MODDING.md](MODDING.md), "Coop"; its limits (stream lag, one picture, host needs good upload) motivated level 2.

Related: [EXE_NOTES.md](EXE_NOTES.md) ("Multiplayer: tactics internals"), [LUA_API.md](LUA_API.md).
Tools: `tools/re/xref.py` (strings, callers, call tree, imports — on the ORIGINAL exe from backup), `tools/re/show.py`,
`tools/re/pe.py`. Code map: `Mods/Coop/INDEX.md`, `Mods/Coop/native/netplay/INDEX.md` (netplay.c = 13 topic parts in `native/netplay/`, one translation unit).

> **Log** (human play tests, Coop 2.x versions, polish, run results) — [history/MULTIPLAYER_LOG.md](history/MULTIPLAYER_LOG.md),
> chronological, **newest last** (last entry = current Coop state). This file: how it works + reference only; write new
> test/version results into the log.

## State (2026-11-27 baseline; current state = last log entry)
| What | Status |
|---|---|
| Exe research: command layer, RNG, sim step, Steam API | first pass done (below) |
| Command format (`RequestAction`, target, actor lookup, turn end) | **decoded** ("Command") |
| Loading own DLL | Coop mod: exe patch → `LoadLibraryA("Mods\\Coop\\swh2coop.dll")` before `SDL_Init` |
| Record/replay (step 3) | **matches, guest AI off** (4 runs in a row, all checkpoints). Automated: `swh2 nettest run 6 --autoplay` (fresh record) → `swh2 nettest run 6` (replay + compare). Run 9: 32 checkpoints; state correction, fixed world step, spawn RNG sync |
| Network | **step 1 works**: host → guest over TCP, guest watches live; `swh2 nettest net` (Steam + GOG on one PC) |
| Guest commands, crew split | **work** ("Network step 2"): `swh2 nettest net 6 --guest-plays` — each plays own units, 88/88 and 73/73 |
| UI | net status and "whose turn" HUD counters, owner labels/modifier from the net split; portrait frame colour — see log |
| In game | see the log (human play tests from 2026-11-28) |

## Command
All mission actions (player, AI, Lua, shot consequences, preview) go through one function:
```
void ActorSimulator::RequestAction(ActorSimulator *sim, Actor *actor, int actionIndex, const Target *target, bool flag)   // 0x38b9b0
```
- `actor->actions` — vector `{first,last,end}` at `+0x50`, 0x38-byte elements, first field `std::string` action name;
  `actionIndex` indexes it. Index by name: `0x2bcdd0(actor, string_view)` (how AI finds `enemy_aim`). Action definition
  by name in map `0xeb07c0`; `def+0x110` = bit mask of allowed target types.
- `*(int*)*actor` — actor id (printed in "Actor {} attempted …").
- Actor free (`actor+0x1b4 < 0`, `actor+0x1d8 == 0`, `0x2bd160(actor) < 0`) → run now `0x391e30`, else request
  `{index, Target, flag}` queued on the actor (deque `actor+0x1b8`, element 0x38).
- `Target` — `std::variant`, 0x20 bytes data + index byte at `+0x20`; copy/destroy tables `0xb98c30`/`0xb98c60`:

| # | What | Data | Ctor | Who |
|---|---|---|---|---|
| 0 | none | — | `0x43a930` | evacuate, self abilities |
| 1 | point (2 floats) | 8 B | `0x43a9d0` | AI (`order+0x158`), projectile end (`EndProjectileAction`) |
| 2 | actor/entity id | int | `0x388900` | AI (`order+0x178`), interact after move |
| 3 | aim angle | float | `0x43aa70` | player shot (`0x4595c0`) |
| 4 | move path | vector<16 B> + 8 B | `0x3889a0` | movement (`0x38c2c0` builds the path) |
| 5 | list | vector<8 B> | `0x43ab10` | AI (`order+0x180`) |

  All plain data (no world pointers) → **a command can be sent as bytes**.
- `flag` = 1 on secondary requests (AI `enemy_aim` before a shot, evacuation, projectile actions).
- Callers (by return address): player `0x455eb0…0x45e000` (confirm — `0x4592b0` move/interact, `0x4595c0` shot with angle,
  `0x4597c0` actor/no target, `0x459a10` point, `0x45b920`, `0x45bc40` evacuate), AI `0x43be40` (order: action index
  `order+0x198`), Lua `MoveActorTo` etc. → `0x38c2c0`, projectiles `0x462e30`, preview `0x4548e0` (on a world COPY with its
  own `ActorSimulator`).
- World actors: `sim+0x10` = world; `0x123a00(world+0x1c48, &out)`; `std::list` at `[out[0]+0xd0]`, actor embedded in the
  node at `+0x18` (same walk as `IsActionsOngoing` = `0x38e1e0(sim)`).
- `sim+8` = simulator registry (`S`); faction turn-end object = `[S + 8 + 8*[0xea9068]]`, `FactionDone` = `0x484f60(obj)`
  (called by Lua `SetCurrentFactionDone`, enemy turn end `0x43ac30`, turn manager `0x4840a0`, evacuate dialog `0x45bee0`).
- `ActorSimulator::Update` `0x3896d0(sim, arg)` — every world frame (also on preview copies).

## Automated run (main test method since 2026-11-27)
No user needed: the game enters the mission, plays, closes; result as text.
```
swh2 install --only CheatMenu,Coop,MoreSlots,Turbo --set Turbo.playerSpeed=3 --set Turbo.enemySpeed=4   # Coop with netTest
swh2 nettest run 6 --autoplay     # new record: player commands from the current record, the rest recorded normally
swh2 nettest run 6                # replay against it + compare (DIFF/FIX/divergences)
```
- Slot 6 = bank `nettest start` (start of mission west_caribbea_23 with intro dialogue). User's original record —
  `swh2_net_record_user_run6.log`.
- `NetTest.Run`: bank → slot, writes `swh2_net.txt` (`record`/`replay`/`autoplay`) and autopilot script
  `swh2_net_autorun.txt`, sets windowed mode for the run (`settings.xml` `Screen.Fullscreen`, restored after), starts the
  exe, waits for `# replay finished` / `# mission over` / log silence, kills the game, compares.
- Autopilot (`swh2coop.c`, netTest only): injects key presses into the game's SDL event stream (window may be in the
  background; game gets "focus gained", "focus lost" dropped). Commands: `enter <ms>` (Return until the mission world runs:
  intro, title, slot — cursor already on the newest save), `cutscenes on` (Return every second while Lua reports
  dialogue/camera: `swh2_net_cutscene.txt`), `popups on`, `key`, `pad`, `wait`. Blind Return is unsafe: in tactics
  Return = "execute action".
- Replay sends no commands during dialogue/camera and 90 frames after (else the game hangs on an empty dialogue).
- Lua writes `# mission over: victory|crew lost` (the game has no defeat callback — "crew existed and is gone").

What made it match (runs 7–9):
- **State correction** (guest = replay): before each player command the dll asks Lua (`swh2_net_sync.txt` → `coop.lua
  C.netFix`) to apply the recorded `state` line: positions (`SetEntityPosition(a, Vector(x, y), false)`), health, extras
  `KillObject`. Log: `# FIX`/`fix N …`.
- **Fixed world step**: `0x480a10(world, game, float *dt)` gets 1/60 s steps (accumulator, ≤4 per frame). Before, the same
  enemy shot with the same RNG missed in record and hit in replay.
- **Spawn RNG**: `SpawnReinforcements` `0x4099f0` and entrance spawn `0x40aae0` log `spawn r=`, replay sets the RNG
  (reinforcements came as other types — cosmetics consume RNG between turn end and spawn).
- Calls with `outcomesimulator.cpp` on the stack but on the MAIN world (`sim == mainSim`) are no longer counted as preview.
- Path node tail (4 garbage bytes — pointer leftover) zeroed in log and comparison.
- Input lock off under netTest.
- **Guest AI off** (below). Before that: 73/73 twice, then 49/71 — the guest's enemy "changed its mind".

### Guest AI off
- Replay (`replay`, not `autoplay`) = guest: enemy turn simulator `0x43ac30` is never called (it runs AI planning, executes
  orders via `0x43be40` and may call `FactionDone`), nor AI steps `0x4487b0`. No `ai` lines in the replay log.
- The replay script gets top-level AI commands and **all** turn ends, in record order. The pump issues AI commands after 45
  idle frames (`fl=1` AI, i.e. `enemy_aim`, too, unlike player auto-actions). A turn end the game gives itself (player after
  last AP, Lua, turn manager = `o=other`) counts for the recorded one; after 150 frames it's forced. Replayed AI commands log
  `o=ai`, not `o=replay`.
- The enemy turn is closed by the **turn manager** (`0x483b40`/`0x484c60` → `0x4840a0` → `FactionDone`, hence `end o=other`)
  when nothing runs, the "still to act" list (`[turn+0x18]+0x48`, `vector<int>`) is empty and nobody has usable AP
  (`actor+0x90`). The AI order executor writes `[actor+0x90] = 0` itself, bypassing `RequestAction`, so on the guest a
  just-moved enemy kept AP and the turn never ended. A forced `FactionDone` produced a second nested turn end (manager in the
  same frame) that ate the next recorded one. So on a recorded `end o=other` the guest calls actor turn end `0x390e20` for
  all faction actors and clears the list (`FinishFaction`, log `# turn end N: the host's AI was done, turn of K actors
  ended`); then the game closes the turn itself, once, like the host.
- A direct `0x390e20` call from AI (`0x43cf9c`) is logged as command `i=-1 n=@done`, the guest executes it the same way.
- Results (`tools/nettest_cycle.sh`): 71/71 vs old record; fresh record+replay ×3 — 52/52, 56/56, 45/45; 53/53. 0 `DIFF`.

## Network step 1: host → guest over TCP, guest watches
- **Protocol = the log.** Host = recording game, guest = replaying. `native/nettcp.c`: the host thread listens and sends a
  connected guest its log (`swh2_net_record.log`) from byte 0, then every finished line (file polled every 15 ms). The
  guest thread connects (retrying), truncates its `swh2_net_replay.log` and appends what arrives. Threads touch only files
  and sockets, never the game.
- Guest replay reads the file **as it grows** (`ReadMore`, every 4 frames). Before creating the mission scene and before a
  spawn the guest **waits** for the host's line (up to 180 / 20 s, game frozen meanwhile). A turn end the guest's game gave
  before the host's line arrived is credited when it arrives. Lua correction (`C.netFix`) rereads the record if the needed
  `state` isn't there yet. A live guest never writes `# replay finished`.
- `swh2_net.txt`: `<mode> [host [addr:]port | connect addr:port]`. `record host 27015` — all addresses (Windows asks about
  the firewall once); `host 127.0.0.1:27015` — this PC only; `replay connect 1.2.3.4:27015`.
- **One-PC test**: `swh2 nettest net 6 [--guest DIR] [--port N]` (`NetTest.RunNet`) — Steam copy = host (instance 1,
  autopilot, `autoplay host 127.0.0.1:27015`), after 8 s GOG copy = guest (instance 2, `instance2\`, `replay connect`).
  Guest gets the same start save in its slot (`<data>\Save000` for GOG, `<data>\<account>\Save000` for Steam; old slot
  file → `.nettest-kept`). End: guest "mission over" or log silence; compare host record vs
  `instance2\swh2_net_replayed.log`. Both copies need Coop with Netplay test. GOG loads Steam saves (checked).
- In test runs the autopilot blocks real mouse events: hovering the window put the title menu cursor on Options and the
  autopilot's Return opened settings. The game takes pointer position only from events (`SDL_GetMouseState` — buttons only, `0x7f5362`).
- Unattended runs: 52/52, 52/52, 51/51, 9/9; guest 0 `DIFF`. An interrupted run leaves a truncated record → next host autopilot is short.

## Network step 2: guest commands, crew split, HUD
- **Back channel** — the same TCP connection (`nettcp.c`: guest `NetTcpSend`, host thread queues lines, game takes them via
  `NetTcpPoll`). Guest → host: `gcmd ao= i= t=<type>:<hex> to= fl= f=<guest frame>` and `gend n=<host turn ends read>`.
- **Guest**: a player command (`PlayerTurnSimulator`, `fl=0`) is NOT executed locally — sent to the host (`# to host:`);
  while in flight, further ones (except the same frame: move + door) are dropped; the wait clears after 600 frames. Own
  turn end (button or auto after last AP) is not executed either — `gend`; the host ends the turn only if it's still that
  turn (`n`), else "stale". Auto-actions (`fl=1`) not yet in the host log are left to the host. The command comes back in
  the host log and replays normally.
- **Host** (`HostPump`): when the world is free, executes guest commands (`replaying`, logged `o=player … by=guest`),
  commands of one guest frame back to back. Refused if the actor isn't found or is the host's.
- **Split** (2 players): mission Lua writes the crew in appearance order (`swh2_net_crew.txt`, ids, new ones by id, dead
  stay; `coop.lua C.netCrew`), dll: 1st host, 2nd guest, 3rd host… (`# owners: 41=host 42=guest`). Both games split the same
  battle — no negotiation. Non-crew (mission allies) — nobody's.
- **Can't select others'**: hook "can select" `0x45ac50(pts, id) -> bool` (player faction, AP > 0…; called by `SelectActor`
  `0x45a210`, Tab, turn-start selection `0x45b690`, portraits `0x5fb…`) says no for others'. Auto turn end doesn't depend
  on it (turn manager decides by AP). Selected actor: `[[pts+0x18]+0x40]` (or `[world+0x1ed4]`), selected action
  `[pts+0x30]`, actor pointer `0x459c40(pts)`.
- **HUD**: dll writes `swh2_net_status.txt` every 0.5 s (`host|guest`, link state, how many host/guest units have AP);
  Lua (`C.netStatus`) shows two counters (`counters.xml` `coop_net_*`, text only): "Host · connected: <name>" etc. and
  "Crew turn: both / Acting: <name> / Enemy turn". In a net game `C.owner` takes owners from the split → bot labels and
  owner modifier (level 1) show net owners. Names from Coop settings (player 1 = host, 2 = guest).
- **Test** `swh2 nettest net 6 --guest-plays [--names A,B] [--shots]`: host autopilots the old record; when its script's
  head is a guest unit's command it logs `await guest <n>` and waits; the guest (`replay connect … play`, same record in
  `swh2_net_guestplay.log`) answers with its next command (or `gskip`). No turn counters on either side (they used to wait
  for each other until timeouts when the battle diverged). 71/71, 92/92, ~2 min. Every battle differs: commands of units
  that died earlier than in the record are skipped.

## Mods and starting a network game
- **Split**: `Mods/Coop` = network game, `Mods/RemoteCoop` = old Parsec mode. Shared: `Mods/Coop/CoopShared.cs`
  (`CoopInstall`), Lua `Mods/Coop/Lua`, dll `Mods/Coop/native` (RemoteCoop links them, builds its own dll copy into
  `Mods\RemoteCoop\`). Never both (`CoopInstall.CheckAlone`). Player/device/input lock settings — RemoteCoop only.
- **Coop idle by default**: the exe is always marked `NET1`, but the dll hooks nothing (except input heartbeat) without
  `swh2_net.txt` (tests) or `swh2_net_session.txt` (net game). The session is written by the loader window **Network
  game…** (`NetPlayForm`, `NetSession.Start`) or `swh2 nettest play host [PORT] | play join ADDR[:PORT] [--name NICK]
  [--no-launch] [--data DIR]`: `host [addr:]port` / `join addr:port` + `name <nick>`. The dll reads it once and renames to
  `swh2_net_session.used.txt` → the next game start is single-player. Host = `record host`, guest = `replay connect`.
  Window profile (nick, mode, port, address) — `swh2_coop_profile.txt`.
- Test runs delete `swh2_net.txt` afterwards (`NetTest.ClearControlFiles`). Autopilot only with `swh2_net_autorun.txt`.
- **Nicknames**: host logs `name host <nick>` (guest reads it from the stream), guest sends `hello <nick>` on each connect
  (`NetTcpSetHello`), host logs `name guest <nick>`. Named texts (`CoopMod.NameKeys` = `nameKeys` in netplay.c:
  `coop_owner_1/2`, HUD status) default to "Host"/"Guest", each has template `coop_tpl_<key>` with `{1}` (host) / `{2}`
  (guest); the dll (`ApplyNames`) rewrites values in the game's string table: object `*[0xe9fbe8]`, map `+0x100` (open
  addressing: capacity `+0x18`, control bytes `+0x20`, entries `+0x28` of 0x40: key `std::string`, value `std::string`
  `+0x20`), lookup `0x166110(map, std::string*) -> index`, long text buffer from the game's `operator new` `0xa05748`.
  Portrait labels (`#coop_owner_N` in ui.me) take their text when the slot is created.
- **Portraits**: slot `0x5fa900(slot, int, std::string *persona)`, image `0x745de0(image, string_view*)`, child by name
  `0x7536b0`, hidden flag `+0x2c0` bit 4. The mod adds hidden `coop_owner_frame_N` (tinted slot bg) and
  `coop_owner_label_N` to template `tactics_partyslot_template`; the dll shows them to the owner (`PaintSlot`). Portraits
  are in `.ktx` atlases — no own images.
- UI screenshots: `swh2 nettest net … --shots` — windows moved off-screen (not minimized), every 15 s `PrintWindow` →
  `%APPDATA%\…\nettest_shots\host_NNN.png` / `guest_NNN.png`.

## Record/replay test (step 3) — how to run
The Coop dll (`native/netplay.c`) hooks `RequestAction`, `FactionDone` and `Update` (inline: 14-byte `jmp`, trampoline
with the copied prologue, prologue checked byte by byte). Caller found from return addresses.
**The loader window does all steps** (Coop → **Netplay test…**) or `swh2 nettest …` (`Mods/Coop/NetTest.cs`):
0. Coop settings: **Developer → Netplay test** on, Apply.
1. Save mid-mission (enemies alive) → **Store slot as test start** (bank `nettest start`).
2. **Record run**: bank → slot, `swh2_net.txt = record`, start. Play a few turns, quit. Log `swh2_net_record.log`: `cmd`
   (origin, actor `a=` and its ordinal `ao=`, action, target bytes, `to=` target ordinal, flag, RNG, counter), `end`,
   `turn`, `actor <id> o=<n>`, `ai` (AI planning steps), `state` (Lua: all actors `id@x,y#hp` after each action batch).
3. **Replay run**: record → `swh2_net_replay.log`, bank → slot, `swh2_net.txt = replay`, start, load, don't touch. Player
   commands issue when the world is idle 45 frames and everything recorded before them is done (same-frame commands
   together); auto-actions (`fl=1`, reload after last shot) and turn ends — wait for the game, forced after 150 frames.
   Guest AI off: enemy commands and turn ends come from the record in order. Before each command/turn end the recorded
   RNG and id counter are set (forward only). Log — `swh2_net_replayed.log`.
4. **Compare** — first divergence by checkpoints (top-level commands, turn ends/starts + state before them; actors by
   ordinal), where RNG/counter diverge, and replay `# DIFF` notes.
Limit: one mission per game start (counters not reset).

## Why it's feasible
1. **Turn-based, actions go through a queue.** Player (`PlayerTurnSimulator`) and AI (order executor `0x43be40`) only
   queue requests in `ActorSimulator`, executed one by one → send **commands**, not world state.
2. **One RNG for the whole game**, 8 bytes state (Marsaglia MWC), global pointer → set the same state before each command.
3. **World serialization exists**: mid-mission save (≈ once per turn, also the restore point) → joining and desync repair =
   transfer the save and load it ("Continue" → `OnMissionResume`).
4. **Steam P2P without a server**: the game's `steam_api64.dll` exports flat API `SteamNetworkingMessages_v002`,
   `SteamNetworkingSockets_v012`, lobbies `SteamMatchmaking_v009`, `ISteamFriends_ActivateGameOverlayInviteDialog`. The
   game calls `SteamAPI_RunCallbacks` itself — our callbacks (`SteamAPI_RegisterCallback`) get processed. Runs under the
   game's app id (2396240).

## Main risk — replay determinism
- The main simulation uses a **variable step**: main loop `0xc26c8` → `0x480a10(world, state, &dt)`, dt = frame time ×
  `game+0x1b70`. Projectile paths/ricochets/falls may differ by FPS (fixed: own 1/60 accumulator, see above).
- Before an action the game runs an **outcome preview** (`OutcomeSimulator`, `0x4548e0` → `0x455060`): the same
  `0x480a10` with a **fixed** step (`System.UpdatesPerSecond`, default 1/60, ≤ 300 ticks) on a SEPARATE state copy
  (`[sim+0x60]`). Whether the result is applied as the outcome — **unknown**.
- Cosmetics (particles, idle, barks) also consume the shared RNG, differently per PC → **sync RNG before every command**.
Safety nets (by cost): (1) desync check after each action — hash of all actors (id, rounded position, HP, modifiers,
alive) via Lua `GetAllActors`, `GetEntityPosition`, `GetActorHealth`, `HasModifier`; (2) soft correction — host sends
state, client applies via Lua (`SetActorHealth`, `SetEntityPosition`, `KillObject`, `AddModifier`/`RemoveModifier`);
(3) hard correction — host save → client reloads the mission; (4) fixed 1/60 tactics steps (done).

## Architecture (host-authoritative command forwarding)
- **Host** owns the campaign (its save). Guests get the host save before the mission into a separate slot (save banks —
  `SWH2.Core/Core/SaveBanks.cs`).
- **Bot ownership** — split as above; others' bots can't be selected locally.
- **Player turn**: local command for own bot → intercepted in the DLL before queueing → sent to host → host broadcasts with
  sequence number and RNG state → everyone (incl. the author) executes in one order. One action at a time for the team.
- **Enemy turn**: AI runs **only on the host**; its orders (`0x43be40` → `0x38b9b0`) are forwarded as commands; guest AI off.
- **Scripted events** (mission Lua: dialogue, reinforcements, doors) fire from identical events everywhere; if they diverge —
  host-authoritative through the same commands.
- **Transport**: TCP by IP first (debug), then Steam (lobby + overlay invite + `SteamNetworkingMessages`) — see log for
  Coop 2.11 (internet without manual setup).

## Key addresses (RVA of the original Steam exe, SHA-256 `F1C07F03…`)
| What | RVA | Note |
|---|---|---|
| Main loop: per-frame tactics update | `0xc26c8` → `0x480a10` | `r8` = `{ float dt; double time; }` |
| Skeleton poses per frame (outside the world) | `0xc3ad0` → `0x37c100(world+0x3f8)`, `0x57c4d0(world+0x388)` | `(sim, float dt, float x)`; `0x57c4d0` culls by camera `world+0x1c34` |
| `ActorSimulator::Update` (queue) | `0x3896d0` | from `0x480a10` |
| `ActorSimulator::RequestAction` | `0x38b9b0` | 20 call sites; see "Command" |
| `ActorSimulator`: execute action | `0x391e30` | ActionStarted event (`events+0x1688`, `0x399ad0`), outcome preview |
| Move requests (Lua `MoveActorTo` etc.) | `0x38c2c0` | "Actor does not have a movement action" |
| AI order executor | `0x43be40` | "Unknown order type", "Could not queue move action"; writes `[actor+0x90] = 0` (AP) itself |
| Enemy turn simulator (frame) | `0x43ac30(ets, dt)` | from `0x480f82`; AI planning, orders, `FactionDone` |
| AI planning step | `0x4487b0` | `RequestOrders` `0x449a30`, state `[ai+0x210]`, actor `[ai+0x214]` |
| Actor turn end | `0x390e20(ActorSimulator, actor)` | AP → 0; called by AI (`0x43cf9c`), `FactionDone` (all actors) |
| Turn manager: "faction done?" / switch | `0x483b40` → `0x484c60` / `0x4840a0` | from `0x480f5f`/`0x480f6d`; calls `FactionDone` (`end o=other`) |
| Turn state `[turn+0x18]` | — | `+4` round, `+0x08..+0x18` faction name vector (32-byte `std::string`), `+0x20` current index, `+0x24` done, `+0x28..+0x30` turn's units, `+0x48` still-to-act list. Round start `0x483c00` appends living actors' factions; faction start `0x4845d0` gathers its units, skips an empty one (except the player) |
| `PlayerTurnSimulator` (player input) | `0x455eb0`…`0x45dxxx` | SelectActor ≈ `0x45a5xx`, SelectAction ≈ `0x45aexx`/`0x45b0xx`, by target type `0x458780` (→ `0x4592b0`, `0x4595c0`, `0x4597c0`, `0x459a10`), evacuate `0x45bee0` |
| `OutcomeSimulator` (preview) | `0x4548e0`, loop `0x455060` | fixed step, state copy `[sim+0x60]`, ≤ `0x12c` ticks |
| RNG state pointer | `[0xea1b98]` → `{u32 z, u32 w}` | step `z = 36969*(z&0xffff)+(z>>16)`, `w = 18000*(w&0xffff)+(w>>16)`, out `(z<<16)+w`; 118 inlined steps in 83 functions |
| RNG seeding (once at start) | `0x7e11a0`…`0x7e11e2` | from time: `z = t`, `w = t*0xf4efb3` |
| Lua `RandomInt` / `RandomFloat` | `0x5e7d00` / `0x5e7eb0` | same RNG |
| Lua callback dispatcher | name table `0xb785d8` (32 × {char*, len}), handlers `0x4732xx`…`0x4757xx` | event subscription `0x470ec0` (`OnActionStarted` = `0x473410`, signal `+0x1688`) |
| Actor alert flag | `[actor+0x320]` | only alerted units join a faction turn; `SetActorAlert` → `0x393660` |
| Loading our DLL | `0x7f8a7a` (`call [SDL_Init]`) → section `.coop` | `Mods/Coop/CoopMod.cs`, `AddDllLoader` |
| Input: gamepad poll / SDL events | `0x7f4d18` / `0x7f9520` | `Mods/Coop/native/swh2coop.c` |
| Steam imports | `SteamAPI_Init`, `RunCallbacks`, `RegisterCallback`, `SteamInternal_*` | flat net API exported by `steam_api64.dll` |
| Mission save / restore point; load | `0xccc00` → `0xc6c50`; `0xc64e0` | EXE_NOTES, "Load Checkpoint restore points" |
| Pause "quit" yes | `0x1c1660` → signal `0xcfb10(level + 0x428)` | level = battle `[GameState+0xc0]` or map `[GameState+0xe8]` (`[GameState+0x110]`: 0–1 battle, 2–3 map); handler `GameState` `0xcd030` (fade, `new MainMenuState`); `GameState::Update` `0xc2080` |
| Main menu | `MainMenuState::Update` `0x5ee040` (vtable `0xbb5588` slot 4); "Continue" on a slot `0x5f2820` = `0x561d70(slot)` + `LoadingGame 0x5eebe0`; read slots `0x561ae0` (no args) | used for the guest's auto rejoin |
| World map scene | `0x488bb0` | also a scene (guest waits only for the first scene) |

## Next steps (original order; done items struck)
1. ~~Decode `0x38b9b0`~~. 2. ~~Actor identity~~ — by appearance ordinal, not id.
3. Record/replay of a whole battle incl. enemy turns — done; other-FPS run against the same record.
4. Find out whether the preview (`OutcomeSimulator`) result is applied as the action's outcome.
5. Transport: ~~TCP host → guest~~ → ~~guest commands, host enemy turns, desync check/correction~~ (log: "Polish before Steam").
6. Session: ~~host save transfer~~ (the game reads slots only at startup, so the guest's LOADER fetches the save before
   launch — first line `getsave` to the host port, reply `save <size> <name>` + bytes or `nosave <reason>` (nettcp.c); host
   serves the file named by session line `save <path>`, rereads per request; guest puts it in the slot via `SaveBanks.Put`
   (old → auto bank, `.backup` deleted); byte-identical on a live Steam host); ~~mod check~~ (`getinfo` → `info dll=<hash of
   swh2coop.dll> data=<hash of mod-changed pak files, unchanged = "original": Game2.pak differs Steam/GOG> mods=<install
   description>`; guest loader refuses to start on different dll/data, warns on a different mod list only; `swh2 nettest
   info [addr]`); ~~reconnect~~ (guest sends `resume <own file size>` after a drop, host continues from there; partial line
   cut; keep-alive 5 s + 1 s; test `--drop SEC`); ~~joining one mission~~: (a) waiting for both — host "held" (`HELD()`: no
   unit selection, player commands, turn end; autoplay waits) until the guest sends `ready` from its battle world (repeat
   ~5 s; new mission = wait again); HUD `coop_net_host_joining`. (b) joining inside the host's battle — the game writes the
   slot during battle; the host thread watches the file and remembers the log size at that moment; `getsave` → `save <size>
   <name> <log bytes> <turn ends> <battle|map>`; guest session `from …` → first connect = `resume <bytes>`, `endsArrived`
   from the host, no wait for a `scene` line; on each connect the host writes `name host` and `ords <id>…` (host actor
   numbering incl. those dead before the save). Test `--guest-plays --late`: 89/89. A correction that finds no actor kills
   nobody.
   **Menu and back by itself** (test `--rejoin 60`: quit → host save → slot → "Continue" → host battle, 66/67). The host
   listens during play too; a new guest connection replaces the old. Map quit checked (`--map-quit`). Quick tests:
   `--win SEC` (cheat `win` for both), `--next` (host: CheatMenu `mission west_caribbea_23` = Lua `ChangeMission`, guest
   `win` → map → menu → "Continue" → host battle). The guest stops replaying the host stream when it has a new scene the
   guest lacks (`sceneAt`). A host save made on leaving a battle is marked `battle` (world ticked < 3 s ago) — the guest drops
   it by log byte. The dll sends quit from the `GameState::Update` hook (`NetQuitToMenu`, autopilot `quit`); the
   `MainMenuState::Update` hook puts the host save into the guest slot, rereads slots, presses "Continue" after 1.5 s. When
   the host is in the next battle the guest goes to the menu itself; one who quit mid-battle (hook `0xcd030`) also takes the
   host save of that battle. Test `--rejoin SEC`.
7. Steam: lobby, overlay invite, `SteamNetworkingMessages` (see log, Coop 2.11).
8. Multiplayer outside missions (map, shared campaign, guest progression): plan in [MULTIPLAYER_MAP.md](MULTIPLAYER_MAP.md).

## Development and checks
- Two game instances on one PC: Steam + GOG copy (`C:\GOG Games\SteamWorld Heist 2`, no DRM, Galaxy Steam emulator; own
  save folder `<id>`). All exe mods and the Coop dll work on GOG through the address map (`SWH2.Core/Maps/gog.map`,
  `native/map_gog.h`, `tools/re/build_map.py`). The dll numbers instances (mutex `Local\SWH2_GameInstance_N`): first writes
  files as before, second into `%APPDATA%\Thunderful\SteamWorld Heist II\instance2\` (Lua sees `SWH2_INSTANCE_DIR`);
  number and build in the first line of `swh2_coop_input.log` and the netplay log header. RVAs in netplay logs (`bt=`) are
  always Steam ones.
- Repo rules apply: tests never touch the game folder, install = `swh2 install` by the user; exe patches only via
  `ctx.Exe.Patch`/`AddSection`; DLL built by `Mods/Coop/native/build.cmd` (VS C++), offline tests `native/test.cmd`.
- The game is final — hard-coded addresses OK (the dll checks IAT slots before swapping).

## Test stand (2026-11-28)
`bash tools/nettest_stand.sh [SLOT] [nettest net options]` — host and guest from ONE GOG copy
(`C:\GOG Games\SteamWorld Heist 2 copy`, in `GAME_DIRS` of build.local.cmd), `swh2 nettest net SLOT --stand`: game
instances 8 and 9 (`SWH2_INSTANCE_FIRST` for the Coop dll; files in `instance8\` / `instance9\`), port 27115. The player's
games (Steam / GOG, instances 1-2) may run in parallel: nettest closes only processes of the test folder. Saves — GOG
`Save000`: host in SLOT, guest in the next; guest presses "Continue" itself (line `continue` in its `swh2_net.txt`).
Slots 1 and 2 belong to the player — don't touch. Autoplay record — `instance8\swh2_net_record.log` (from
`swh2_net_record_user_run6.log`). First `--guest-plays` run: 57/57 commands, battle to the end; compare stopped at facing
(known) and e=.

Real input: `--no-talk-keys` (autopilot doesn't press in dialogue, "mouse on" lets OS mouse events through) +
`powershell -File tools/nettest_keys.ps1 -Who host|guest -Do space|click|hold` (PostMessage into the SDL window);
dialogue sync shows in `# conv state` lines of both logs.
## AI plays the crew in tests (2026-11-29, stand)
So tests play a mission like people (not replaying an old odd record), the crew is handed to the game's AI. Enabled only
by test setting Coop `testAi` (`--set Coop.testAi=true`) + line `aicrew` in `swh2_net.txt` (`nettest run --ai`); no effect
on normal play. Run (stand, one game, straight into a mission with enemies):
`swh2 nettest run 6 --stand --record --ai --mission west_caribbea_23 --timeout 300` (`--mission ID` = CheatMenu
`mission ID` 5 s after entering the first mission). west_caribbea_23 (Smugglers Run): alarm on deploy and "hold 13 turns"
with reinforcements, one line — combat from turn one.
- `testAi` install: template `CREW` gets `<AI>ai_basic_range</AI>` and AI actions `enemy_aim`, `enemy_open_door` (without
  them the AI won't move a unit); entity `coop_ai_dummy` (template `crew_wesley`, faction `townsfolk`) and modifier
  `coop_ai_dummy` (`invulnerable, harmless, immaterial, hide_health_bar, ai_ignored, player_ignored, movement_disabled`).
- Lua (`mission_hook.lua`, `aiHand`): in `OnCrewDeployed` crew → faction `townsfolk` (allies, as in the rebel campaign), the
  dummy goes into the player faction; the player turn (only the dummy) immediately `SetCurrentFactionDone`; crew dead →
  dummy removed, the game counts defeat.
- The first round starts BEFORE deploy, so the dll (`AiCrewFactions`) appends `townsfolk` itself (a vector of capacity 2 is
  reallocated with the game's `operator new`).
- Found on the way: empty player faction = instant defeat; a non-crew dummy isn't in the player turn (0 units — turn hangs
  without `OnFactionTurnBegin`); `SetActorFaction` doesn't add the faction to the turn order; `SetCurrentFactionDone`
  before the first player turn closed the game (no dump); units moved after the player turn started lose AP at its end;
  the global module `C` is read-only inside a mission.
- Result: from round 1 order `cowbots navy townsfolk`, both units move / enemy_aim / shoot / reload each round; two units
  (slot 6) held 4 rounds against waves, then a normal defeat.

### Over the network: each game gives the AI only its own units (2026-11-29)
`swh2 nettest net 6 --stand --port 27115 --ai --guest-plays --timeout 300` (install with `--set Coop.testAi=true`): host in
record mode, both games with `aicrew`. Both move the crew to `townsfolk`; in the allies' turn (`AI_TURN`) each game's AI
plays only its own units:
- turn unit list (`[turn state+0x28]`) — own only (`AiOwnFilter`); an AI planning step for another's unit is immediately
  "no orders" (`[ai+0x210] = 0`), its `@done` isn't logged (else the other game replays it and zeroes its own unit's AP);
- on the guest the AI simulator (`0x43ac30`) and AI steps run only in the allies' turn, for own units, while no sent command
  is in flight and the host log is fully played; own AI commands count as player commands → `gcmd` to the host (host plays
  them `by=guest`, guest when they return); no AP left → `gend`;
- the host holds the allies' turn until the guest's `gend` (`AiHostHold`), in the turn manager's "turn done?" (`0x484c60`,
  hooked only with `aicrew`): the switch (`0x4840a0`) happens on any FactionDone outcome; the manager's second end of the
  same turn after `gend` isn't logged;
- the guest's turns don't end before the host's: only by the host's turn end (next in the log or already applied to this
  faction, `hostEndedFa`), applied only in the same faction's turn (`fa=` in the host's `end` line, `aicrew` only) — the
  guest's manager starts a faction on the banner timer and lags;
- alert: only units with `[actor+0x320]` join a faction turn; it dropped on the guest — Lua re-sets it on allies every 30 frames.
Result: 0 DIFF on both in early rounds, guest AI plays unit 42 (move/shoot over the net), host 41; one guest reconnect
("1 actors of the host's state gone here") recovered in 10 s, battle until the crew died (~3 rounds). The first run after
`swh2 install` often doesn't enter battle (both games sit in the menu) — the second works.
Didn't work: AI in the player turn (the "to act" list `+0x48` is always empty; the planner outside its faction's turn
answers `@done` immediately).
