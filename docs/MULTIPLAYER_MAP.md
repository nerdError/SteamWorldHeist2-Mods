# Co-op outside missions: world map + shared campaign — plan and known internals

Extends the mission netplay ([MULTIPLAYER.md](MULTIPLAYER.md), log [history/MULTIPLAYER_LOG.md](history/MULTIPLAYER_LOG.md))
to the whole game. Write test/version results into the log, keep this file = plan + reference.

## User decisions (2026-11-30)
- **Map: guest watches the host's map live** (host's sub, enemies, fog, mission choice) and can place a "sail here" ping.
  Host steers. Keep the design open for a later upgrade to **a sub per player** (protocol per ship entity, see P8).
- **One shared campaign**: the host's save is the campaign; the guest keeps an always-current copy; either player can host
  it next time. The guest's own single-player campaign is never touched.
- **Guest decides for itself**: equipment of its own crewmates (loadout), shop purchases (shared money/inventory),
  jobs/perks/personal upgrades of its own crewmates, ship upgrades.

- 2026-12-06 narrowed: guest stays with the host outside missions (no solo bars/shops), see docs/plans/coop_stabilize.md.

## Current state (Coop 2.13.8; P1 in 2.14.0)
- Missions: host-authoritative command log, guest replays; crew split alternately by appearance order.
- Outside missions the guest is passive: after a win it sits on **its own** copy of the map (popup "waiting for host",
  `map_hook.lua`), bars/sub/shops of the host are not followed (`soloScene`), and it enters the host's next battle via
  menu → host save in a slot → "Continue". Battle saves exist only from the first turn start → the guest misses the
  opening dialogue (open issue of test 17). Guest saves get overwritten by the next host save; nothing flows back.
- `Mods/MapCoop` = only a probe dll (`swh2map.c`, `swh2 maptest probe`), never run with a kept result.

## Lessons from 17 human tests that shape this plan
1. **Scene transitions caused most bugs** (mission 2, defeat/restart, abandon, rejoin, bar taken for a battle). → One
   explicit place/state machine on both sides (`gstate` already exists: menu/map/base/battle/loading) with handshakes at
   every transition, and a stand test that runs the **whole loop** map → mission → map → bar → mission from day one.
2. **Lockstep replay is expensive** (fixed step, RNG per command, spawn RNG, AI off, state correction — dozens of fixes).
   The map is real-time with ship combat → **no lockstep on the map**: host-authoritative snapshots, self-healing.
3. **Drive the game's own entry points, not raw flags** (2.13.6 dialogue box: setting +0x94/+0x98 left the UI callback).
   Same for the map: start encounters, open UIs, apply progression through the game's functions.
4. **Joining by save is slow and lossy** (menu trip, loading, missed intro). → Normal flow: both games start the same
   mission from the map at the same moment; save-join stays for late join / reconnect / desync only.
5. **Real input differs from the autopilot** (autopilot drops OS mouse events) → test map UI with
   `tools/nettest_keys.ps1`-style real input on the stand before a human test.
6. Persistent state changes during a session must go through one channel, or the guest drifts silently.
7. Comment edits in `native/*.c` change the dll source id — group native edits per version.

## Architecture
- **One dll, one session, one connection**: map netplay goes into the Coop dll (`native/netplay/14_*.c`…), not a second
  dll (MapCoop's IAT chain on `SDL_PollEvent` with Coop is fragile). `Mods/MapCoop` → keep only `maptest` tooling, or merge
  it into `swh2 nettest`; drop it from releases.
- **Two message kinds** (exist already): *logged* lines in the host log (ordered, replayed, survive reconnect) and
  *unlogged* immediate lines (like `move`/aim). Map snapshots = unlogged (10–20 Hz, latest wins). Progression ops, map
  events, encounter start = logged.
- **Invariant for progression**: on the guest, persistent state (money, items, equipment, crew, jobs, perks, quests,
  ship upgrades, day) changes **only by host op lines**. The guest's own calls of those mutators are either suppressed
  (rewards, loot, scripts — the host's will arrive) or, when they come from a whitelisted guest UI, sent to the host as a
  request (`gop …`) and executed on both only when they come back in the host log (same pattern as `gcmd`). Host
  arbitrates conflicts (both buy the last item → the second request fails, guest UI refreshes).
- **Campaign save**: host save file → pushed to the guest after every host save (host thread already watches the slot
  file for battle saves); the guest keeps it in its co-op slot ("Co-op with <nick>"). Guest's game saving disabled in a
  net session (`disableSave` path, EXE_NOTES "Load Checkpoint") so it can't overwrite the copy. Campaign id + save
  generation in a side file (`<slot>.coop.txt`: campaign id, host nick, generation, sha256) → the loader shows who has
  the newest copy; either can host.
- **Drift check**: at quiet points (entering map, before encounter start) both games compute a digest of persistent
  state (Lua: money, item list, crew + jobs/levels, completed missions/quests, day) → `digest` line; mismatch → hard
  resync (host save → guest reload via the existing rejoin path) + log both digests' inputs.

## Phases (each ends with an automated stand gate; human test only after the gate)
**P0 — RE + probes (no player code).** Stand `swh2 maptest`/`nettest` on the GOG copy, instances 8/9. Needs a map start
save: bank `mapcoop start` made on the stand (cheat `win` in slot 6 → map → the game saves). Find:
1. Map ship: player entity, position/velocity components, movement target the player simulator writes (`0x6c8240`
   area, `worldmapplayersimulator.cpp`), how to block local steering without breaking camera/pause; how to place an
   entity at a position each frame (Lua `MoveWorldMapActorTo`/`StopWorldMapActor` exist; direct position write as in the
   probe's `EntityPos`).
2. Enemy ships / spawns: enemy simulator `0x6a8240`…, spawns (`RespawnSpawned`, spawn entries), how to freeze them on the
   guest; actor ids — are they equal on both games after loading the same save? (decides id mapping).
3. Encounter start: `StartEncounter 0x69e2d0(encounterSim, encounter)` (only caller WorldMapUI `0x6ef4b0`; current
   encounter `0x69d190(sim)`, checks `0x69e070`/`0x69e160`; bars/roaming go elsewhere — "Tried to start a bar/roaming
   encounter directly"); loadout path ("loadout" → `0xef460`, `LoadoutUI 0x1abfe0`…, validate `0x1aca90`). Mission scene
   creation → which RNG draws happen before the first `scene` line (`levelgenerator.cpp` `0x4c7440`…).
4. Map scripts: `worldmap.lua` callbacks (`OnEnterMap`, `OnDayBegan`, `OnPlayerAggroed`, `OnActorDestroyed`,
   `OnPlayerDepthChanged`, ~60 trigger functions), script simulator `0x6cdc00`/`0x6ce470` (who calls the trigger
   functions) → hook point to suppress on the guest and replay host `mapevent` lines. Map conversations: same
   conversation system as missions? (then `ConvWatch` sync works as is).
5. **Persistent mutators** — the op list. Candidates: GiveLoot `0x13f410` (9 callers), GiveCrew `0x140120`, GiveMoney
   `0x141d00` (6), rare buyback `0x140bf0`/`0x1419f0`, inventory AddItem `0xd9e80`, `0xda390`, EquipHat `0xdac10`, build
   ship upgrade `0x150d90`, job UI `0x1a3840`, personal upgrade UI `0x49ddb0`, recruit `0x1c4960`, item shop
   `0x19fd50`, equipment UI `0x17ecd0`/`0x1803d0`, ship equipment `0x1c8130`, quest simulator `0x1465d0`…, persistent
   `ship.cpp 0x11f920`, `queststate.cpp 0x11cd50`. Method: a logging probe hooks every candidate (+ return address), stand
   plays map → mission → victory → loot → bar shop → loadout; result = table "mutator, args, callers by origin (UI /
   reward / Lua / loot)". Missing writers show up as digest changes with no logged call.
6. Interiors (bar, sub, shops = roaming tactics scenes, `StartingMode Roaming`): what the guest can open there locally
   (shop/job/upgrade UIs) and which interactions are story (quest NPCs, dialogues) → host only.
Output: section "World map internals" below filled with addresses; GOG map regenerated if new RVAs are hooked.
P0.5 tool (Coop 2.14.1): call probe `netplay/15_probe.c` — `swh2_probe.txt` in the instance dir (lines from
`python tools/re/probe_list.py rva:name …`) → every call logged to `swh2_probe.log` (args, caller as Steam RVA), no dll
rebuild per list. First result (stand, cheat `win` → reward screens → map, both instances): host and guest call the SAME
reward functions in the same order and count (QuestRewards `0x149320` ×7 via GiveQuestRewards `0x14b220`, master loot
`0x3ad030`/`0x3ad900`, mission complete UI `0x49acf0`); vendor stock (`0x140bf0`/`0x1419f0` = rare buyback list,
vendorsimulator `0x425980`) rolls on map entry on both. GiveLoot/GiveMoney/GiveCrew not called (cheat win = no swag).
→ Mission-end progression needs no op channel: the guest plays the same mission and applies the same rewards itself;
remaining drift is repaired by the save sync below (revised P4).
P0.1/P0.2 tool (Coop 2.14.2): map state probe `netplay/16_map_probe.c` (on with the call probe) hooks
`WorldMapSimulator::Update` and dumps to `swh2_probe.log`: player id/pos, all `WorldMap*` component tables, every
actor/player-ship entity (id, definition, pos). First result (stand, cheat win -> map, no input, ~25 s on the map):
`0x6d3350` confirmed per frame on GOG too; host and guest dumps byte-identical (121 entities: same ids, definitions,
positions; player `wm_player_ship_noram` id 1970) -> **entity ids are equal after loading the same state, no id
mapping needed**. Idle map: nothing moves, EnemySim `0x6a8240`/MoveSim `0x6c2060` never called, PlayerSim `0x6c8240`
2-3x (map entry); per frame: whirlpool `0x6d3eb0`, script sim `0x6cdc00`, `0x6c5ab0` (per-frame region check, not an
event), CurEncounter `0x69d190`. Steering on the stand (Coop 2.14.3): autopilot `hold <w|a|s|d|shift> <ms>` (key held in
the SDL key state; map binds WASD, boost LeftShift, depth Q/E — `Controls/default_controls.cfg`), `nettest net --map-quit
--sail` steers the host ~40 s. Result: the sub moves (~1500 units/4 s hold, stops when released, no drift), the guest's
sub stays put (no sync yet); enemy positions unchanged across dumps while sailing far from them; MoveSim `0x6c2060` 2
calls (from `0x6c1fd5`) during sailing, EnemySim 0. Field watcher (Coop 2.14.4, `netplay/17_map_watch.c`, on with the
map probe): every 250 ms logs changed words of the sim, the scene and every player component (`w <area> +off old -> new`).
Result (host sails, guest idle): only PositionComponent, RigidPhysicsComponent, WorldMapActorComponent,
WorldMapShipAudioComponent and scene camera fields change; no target/waypoint field — steering = velocity from input
(table below). Follow experiment (Coop 2.14.5, `netplay/18_map_follow.c`, on with the map probe): host logs `mapsnap t= x=
y= hx= hy= vx= vy=` every 100 ms into its log stream; the guest reads them from its replay file (own offset) and puts its
sub there. A write AFTER the update does not stick (the Box2D body owns the position, next update puts it back). Written
BEFORE the update with RigidPhysicsComponent dirty byte `+0x59` = 1 and the velocity in the b2Body (table below), plus
extrapolation snap + v*age (age <= 0.25 s): the guest's sub follows the host's 40 s sail, update moves it ~v*dt (<= 6.8
units/frame at 400 u/s), final position identical. Open: day clock (scene `+0xed0` is time since map entry, not the
day), enemies near the sub (aggro); StartEncounter not reached.
**P2 step 1 BUILT (Coop 2.15.0):** follow is a feature, no longer probe-gated: `16_map_probe.c` `MapInstall` hooks the map
update whenever netplay is on (probe dumps only with `swh2_probe.txt`); host logs `mapsnap` (10 Hz, logged lines like
`aim`); guest reads them every 30 ms; a snapshot older than 0.5 s holds the sub still (velocity 0). Guest sailing input
muted while following (`NetMapFollow`: me 2, snapshot < 2 s, map updating < 300 ms; swh2coop.c `MapSailing`): keys W A S D
Q E LShift, pad left stick / X / LB RB / dpad up-down, right mouse; free while the pause menu (Esc toggle) or a popup is
open. NOT `MenuMode()`: its `Stalled()` (tactics world not ticking) is always true on the map. Transitions logged in
`swh2_coop_input.log` ("map: sailing input muted/free (follow, menu, popup)"). Stand gate: guest holds A/W/Shift while
the host sails → guest sub on the host's path, final position equal. Still open on the guest: its own enemies/aggro and
map scripts run, encounter popups can appear (P3), depth not in the snapshot (Q/E muted instead).

**P2 step 2 BUILT (Coop 2.16.0, `netplay/19_map_enemies.c`):** guest following (`MapQuiet`: snapshot < 2 s) skips the
updates of WorldMapEnemy `0x6a6ec0`, WorldMapMovement `0x6bdc10`, WorldMapBehavior `0x695620`, WorldMapScript `0x6cdc00`
(inline hooks; the call probe must not list these RVAs, it hooks first). Host with each mapsnap walks the
WorldMapActorComponent table and logs actors off their dead reckoning (> 2 units / velocity change > 8 / every 200 ms while
moving) as `mapen t= |id x y hx hy vx vy|...` (24 per line), plus `mapnew id def x y` / `mapgone id`; guest writes them by
id with `MapPlace` (same as its sub) for 1.5 s after the last line. Probe log every 5 s: `enemies me N: <count> actors sum
(x, y)` + counters on both. Stand gate (host sails 40 s, enemies move): 702 actors, final sums equal on host and guest, 0
missing, script/enemy/move/behavior skipped every guest frame. Not mirrored yet: spawns/despawns (only counted; 0 in the
stand run), enemy HP/projectiles, depth, day clock, encounter popups (P3).

**P2 step 3 BUILT (Coop 2.17.0, `netplay/20_map_spawn.c`):** host `mapnew id def x y depth hx hy` / `mapgone id`, actor
depth as the 8th field of each `mapen` entry, `mapsnap ... d=<sub depth> day=<day>`. Guest keeps host id -> own id
(`EnemySlot.local`): identity for actors present at its map entry; on `mapnew` it adopts its own new actor of the same
definition within 600 units (own new actors found by a 200 ms scan) or spawns one (`0x6bcec0`, definition by name);
`mapgone` destroys the mapped one (`0x5716b0`); own new actors not adopted within 3 s are destroyed while following.
Depth via SetEntityDepth `0x6bcf10` (actors when the line's depth changes; sub from `d=`, also writes scene `+0x1078`,
OnPlayerDepthChanged not fired). Day only compared (probe log `day host H me G`; save sync repairs). Stand self-test
(probe on, host): 20 s on the map spawns a copy of the first actor's definition 2500 units off the sub, 28 s depth 1,
36 s destroy. Stand gate: guest made 2 (test + a real `wm_enemy_ship_loot`), destroyed 2 (test + real id 3524), 1 depth
set, final sums of 702 actors equal. Dive run (Coop 2.17.1, `--dive --start <nettest_starts/map_dive_endgame.dat>` = the
player's finished-game save, loads ON the map by a dive spot; E/Q dive/rise only work at such spots): host depth 0->1->0->1,
guest sub depth follows (`sub depth host H me G`), spawn made 1 destroyed 1, final sums of 420 actors equal. Not seen
yet: day change, an adoption. Autopilot `cheat <cmd> [arg]` writes a CheatMenu command (CheatMenu 1.2 `map` =
ExitMissionToWorldMap). Not mirrored: enemy HP/projectiles, encounter popups (P3).

**P3 step 1 BUILT (Coop 2.18.0, `netplay/21_map_mission.c`):** host hooks the mission start `0xc97f0` (only listener of the
map scene's signal `+0x488`, emitted by the loadout confirm `0x6a52a0`) and logs `mapmission <enc id> <threat> <immediate>
<mission> <enc string|->`; the guest (FollowRead) emits the same MissionRequest on its own map scene (`0x13bc10`,
strings from the game's heap: a static buffer corrupted the heap), no loadout UI; `mapJoinPending` → its next scene
rebases the replay to the line's host byte (`ResetForJoin(0)`, `joinedMid = 0`, `mapJoin`) and takes the host's scene
lines in order (one scene line per map → mission; `mapJoin` ends at the first tactics world update); NetIdle's save join
is off meanwhile; 60 s without a scene = given up. Stand self-test: probe file line `mission <name>` → host starts it 45 s
into each map visit (3 per game); nettest `--map-missions N` (with `--start <map save> --win S`). First run: guest took
the same scene RNG, 0 DIFF, conversation synced from line 1, no menu trip. Encounter id mapped through EnemySlot
(identity otherwise). Stand `--map-missions 2`: both map missions entered together, 0 DIFF, guest stays on the map
between them (host saves after `won` no longer count as battle saves: NetBattleTick).
Crew (Coop 2.18.2): the selection is a vector of persona std::strings at `[state+0xa0]+0x5a0` (0x20 each); 0xc97f0's
`0xca280` keeps it across the mission data reset; deploy `0x402800` (TacticsSpawnSimulator, from `0x3a64b0`) reads it
as `[[sim+0x18]+0x5a0]`, trims to the spawn group's max (`def+0x320`), spawns each via `0x3ff740`; empty → filled from
the CrewState roster skipping entries with `+0x50` set. It persists, so a guest without the loadout redeployed
mission 1's pair. Fix: `mapmission ... <crew a,b|-|?>`; the guest's HookMissionStart assigns it with `0xd53c0`
(vector, first, last) before the start. `0x400240` is not the deploy path (never hit). Loadout's writer of the vector
not found (guess: slot toggles). Stand: guest `# mission crew set to the host's` + `# crew deploy` equal to the host's on
both missions (2nd: crow,adventure_boy).

**P3 step 2 BUILT (Coop 2.18.3, stand gate passed):** the autopilot's "over" now waits for a NEW "# mission over" each
time (`NetLogTake`; before it matched mission 1's line on every later "over"), and `nettest --map-missions N` waits until
BOTH games run the mission (the guest's "runs here" line and the host's "# mission script") before sending "win", then
resends it every 8 s while that mission has no "# mission over" — CheatMenu drops commands older than 10 s, and the host
can still be loading when the guest is already in. Stand `--map-missions 3` (`--start nettest_starts/map_dive_endgame.dat
--win 20`): map → mission → map ×3 on both, 0 DIFF, 7 identical checkpoints, the host's crew deployed on the guest each
time (2nd poe,adventure_boy; 3rd empty → both filled from the roster), the conversation synced from line 1, no menu trip
(the guest's own map/bar scenes between). Not stand-tested: defeat / restart / abandon on the map path.

**P3 setup mirror (Coop 2.25.0, `netplay/35_map_setup.c`, untested):** host's StartEncounter on a mission encounter
(type 0) logs `mapsetup <id> <x> <y> <depth>`; guest runs StartEncounter on its encounter at that place → its own loadout
window opens (own crew list). Guest's confirm lambda `0x6a52a0` is skipped (log `# setup: guest pressed start`); mission
starts from the host's `mapmission`. Not mirrored yet: host's live picks, host's cancel (guest presses Back).
Loadout RE (V unless G): StartEncounter → `0xef460("loadout")` at `0x69ef32` → `0x6a4d70` at `0x69ef83` builds
std::function lambdas: vtable `0xbbc388` → `0x6a53e0` (opener: calls `0x6a5b90`, then LoadoutUI init
`0x1abfe0(ui, [cap+0x20], ?, &std::function)`), `0xbbc3c0` → confirm `0x6a52a0`, `0xbbc378`/`0xbbc3b0` → `0x6a5b90`/
`0x6a5c10`, `0xbbc308` → (bool,bool) `0x6a6110`. ValidateLoadout `0x1aca90` called from `0x1abe78` in `0x1abcf0`
(input handler; G that it is the loadout's). `0x1b0fc0` = hide (`0x1ad7b0`) + callback `[ui+0x88]` vfunc+0x10 with
`false` + `[ui+0x40]=0` + `0x1af100` — G: the Back/cancel path; check by call probe on Back. UI class built by `0x1ab070`
("loadout_ui"); `[ui+0x40]` = shown flag (G).
Live picks + cancel (Coop 2.27.0, untested): commit `0x1ad6c0(ui)` hooked (runs after every assign/unassign/open/start);
host logs `mapsetupcrew <id> name,name,-` (record names per slot), guest empties differing slots with unassign
`0x1adae0(ui, idx)` then assigns `0x1ad940(ui, idx, rec)` (rec from `[S+0x368..]` stride 0x58 by name; never NULL).
Host window closed without its confirm → `mapsetupend <id>` → guest calls Back lambda `0x1b0fc0` with a fake capture
`{?, ui}` (V: std::function vtable `0xb87eb8` registered in ctor `0x1ab070` on `generic_back`/`menu_cancel`). Slot
record `[w+0x7e8]` (V), `0x168620(w)` clears it, player pick path `0x1ade70` → popup → `0x1b1430` → `0x1ae360` (by name)
→ `0x1ad940`. GOG: same RVAs for the four loadout functions (bytes checked). Log: `# setup:` lines.
Setup pages (2.29.5, untested; RE V by disassembly): two UIs, not one with a page field: info page = `mission_info_ui` (WorldMapUI+0x80, builder `0x6e6850`, Show `0x6e7180`, shown flag `[mi+0x20]`), crew page = LoadoutUI (`0x1abfe0` open, only caller open-lambda `0x6a53e0`). Info's loadout button lambda `0x6e8b00` = `0x6e80c0(mi, 1)` (dl=0 = cancel). Host: first commit of a window logs `mapsetuppage <id>`; guest calls `0x6e80c0(mi,1)` once `[mi+0x20]` is set (`SetupPageTick`, waits 900 map ticks). `mapWorldUi` = `[[game+0xf0]+0x420]` set by MapUiWatch. GOG RVA `0x6e80c0` mapped via ExeRva (unchecked on GOG).

**UI refresh on sync — watch (Coop 2.26.0, `netplay/36_ui_watch.c`, untested).** Map UIs copy data into widgets when
built; no observer / version counter / per-frame re-read found (V-negative, static), so data changed by a remote op stays
stale on an open screen until the game rebuilds it. Rebuild entry points (S = static read, G = guess):
crew screen select `0x1a3410(screen, &persona view, ..)` (callers `0x1a2c80`/`0x1a2e10`) and re-populate for its current
persona `0x1a62d0(ui)` (callers: job change `0x1a62af`, cog toggle `0x1a7f25`, hat picks), both → `0x1a46b0` populate;
G persona std::string `ui+0xd0`, CrewState `[ui+0x68]`. Map UIs = plain structs, no vtable, built once as
persistent members of WorldMapUI (ctor `0x6eb6a0`, from `0xc7f30`): `+0x50` LoadoutUI (ctor `0x1ab070` "loadout_ui",
children crewselect `0x162cb0`, equipment_ui `0x17d1d0`, job_ui `0x1a1ca0`; also built by the tactics UI `0x60fca0`),
`+0x60` loot_ui, `+0x80` mission_info_ui, `+0xa0` PauseUI (`0x1bd600`, tabs; item / crew inventory sub-UIs `0x190190`
/ `0x162f70`; update `0x1bd430`, open flag `[pause+0x88]`). No screen stack: shown = a flag. LoadoutUI open `0x1abfe0`
sets `[ui+0x40]=1` (S `0x1ac221`). No global path to WorldMapUI found (hook its ctor or take `this`). Item inventory
panel (iteminventoryui): SetItems `0x1910d0` sets dirty `[panel+0x78]=1` (S `0x191185`; also `0x1915f0`),
refresh-if-dirty `0x191990(panel)` (S `cmp [rcx+0x78],0; je` in prologue, not hookable; callers incl. PauseUI update,
shop `0x194570`, sell `0x1953a0`). Shop UI ctor `0x19fd50` (from vendor `0x423f70`). Screen "open" for missions =
scene change `0xef460(sceneObj+8, &name)`. EquipHat `0xdac10` callers S: `0x1405b5`, `0x166c06`, `0x181ca0` (in `0x181b20`, which
then calls loadout `0x17f990`/`0x180150`: G hat pick in loadout, NOT in `gopHatCallers`), `0x183f87`, `0x1b16e3`, Lua,
`0x3ae853`, `0x558653`. EquipCaptainHat `0xdaff0` callers: Lua + `0x1c13e4` (G captain hat UI; not shared by gop).
Watch: pass-through thunks (`ProbeThunk`) on crewopen/crewrepop/loadout/invset/shopbuild/caphat (+ pause: only on
ui/open-flag change) log `# ui: <name> ui= from=
...` (80 per hook, all inside an op window) and keep the last ui per hook; after each applied shared op (guest `op`, host
applying a guest op) `# ui: op N applied; last seen: crew .. persona= .. loadout .. dirty= ..` and 3 s later
`# ui: op N: game redrew in 3000 ms: <hooks> | nothing`. Probe line `uirefresh` (swh2_probe.txt, tests) also calls
`0x1a62d0(last crew ui)` and dirty=1 + `0x191990(last inventory panel)` after each op under SEH.
Questions for the next log: does `persona(+0xd0)` read the right persona; is the crew ui pointer stable across
open/close; which hook fires on hat change (`from=`); does `uirefresh` redraw visibly. JobUI (job/cog screen, `operator new 0x228`, ctor `0x1a1ca0`, init
`0x1a2ce0`) = child of LoadoutUI `[+0x30]` (siblings: crewselect `[+0x18]` 0x198, item_inventory_popup `[+0x20]` 0x368,
EquipmentUI `[+0x28]` 0x1d8) and of the crew-select UI `0x163200` `[+0x38]`; freed with the scene (WorldMapUI dtor path
`0x6ecfe5`, LoadoutUI dtor `0x1abab0`) -> watch drops pointers at each scene start. `0x1a3410(JobUI, ?, r8 = &persona
view, r9b)`; `0x1a65a0` 2nd arg = pointer to a >= 0x28-byte job/cog view (not a bool; don't call). Next: confirm r8 persona
+ `+0xd0`, refresh only shown UIs (loadout `[+0x40]`, pause `[+0x88]`), share hat picks from `0x181ca0` if `equiphatui` fires.

**P1 — Shared campaign save — BUILT (Coop 2.14.0, stand gate pending).** As built: pull, not push — the guest's dll
already asked "getsave" every 3 s out of a battle; now "getsave 2 <stamp>" (nettcp.c top comment: "same" when the file is
unchanged, else "save2 … <stamp> <campaign> <nick>"), every new host save goes byte-for-byte into the guest's co-op slot
(tmp + rename, `netplay/14_campaign.c` `CampaignStore`); guest saving off via the disableSave flag byte `0xea27f1`
(CanSave `0xcc640` false; nothing in the release writes it). Side file `<slot>.coop.txt` (`campaign/role/host/partner/
stamp`; `Mods/Coop/CoopCampaign.cs`) — host dll writes it on each own save, guest dll/loader on each copy; SaveBanks
moves it with the slot. Loader: host slot list shows "co-op with X, as of …"; join warns when this PC has a newer copy of
the same campaign. Not done: a separate "Co-op campaigns" list. Original plan text: Host pushes each new save (debounced 2 s, only when
complete) as a logged `savepush <gen> <size> <sha>` + bytes over the existing channel; guest writes it to its co-op slot
atomically (tmp + rename; game reads slots only at startup). Guest saving disabled in session. Side file with campaign
id/generation. Loader: "Co-op campaigns" list (partner, last played, newest copy here / at partner) → Host from it.
Gate: stand plays 2 missions; after each the guest slot is byte-identical to the host's; swap roles, the new host
continues from the same file.

**P2 — Guest on the host's map (spectator).** Guest's map runs normally for rendering/fog/UI, but: local steering blocked
(pause/overview/camera free), guest's map scripts and enemy simulator/spawns off, the player sub placed from host
snapshots (`mapsnap` unlogged: tick, sub pos/vel/depth/hp; interpolation ~100 ms behind), then enemies mirrored
(spawn/destroy by definition, host id → guest id table, pos/hp) and map projectiles optional. Host map Lua events →
`mapevent <function>` → the guest runs the same function's presentation (conversation/popup) with its state changes
coming as ops. Guest ping: click → `gping x y` → shown on both (world text entity like `coop_move_N`). HUD:
"<host> steers". Gate: stand 10 min sailing (autopilot steers the host), position error < 1 tile at 100 ms, enemy count
equal, 0 guest-side script fires.

**P3 — Mission start from the map together.** Host `StartEncounter` → logged `encounter <mission> <x> <y> rng=` → guest
(on the mirrored map, same spot) finds the same encounter (by mission id) and calls `0x69e2d0` itself. Loadout:
initially the guest follows the host's confirmed loadout (`loadout <persona list>`), then P5 makes it shared. RNG of
mission generation set from the host line before the scene is built; first `state` compared → mismatch falls back to
save-join. Replaces menu → "Continue" for normal flow → fixes "guest misses the opening dialogue". Return: both get their
own reward screen, persistent changes only via ops, then map; digest check. Defeat/restart/abandon flows covered by the
same state machine. Gate: stand runs map → mission → map ×3, 0 DIFF, conv sync from the first line, no menu trips,
digests equal.

**P4 — revised after P0.5: save sync instead of an op channel for host-side changes.** The guest already holds the host's
newest save (P1) and is only a spectator outside missions, so at quiet points (map entry after the reward screens, before
an encounter start) it compares a digest and, on mismatch or always on map entry, loads the host's map save through the
existing rejoin path. Ops stay only for the guest's own UIs (P5).
**P4 RE (2026-12-01, Steam RVAs) — what the digest reads.** One object holds the campaign state, reached by the service
locator `0xd4210(ctx, 0)`: `+0x10` CrewState (roster vector `+0x368/+0x370`, 0x58-byte entries, persona std::string at
`+0x0`), `+0x18` wallet (money = `**`), `+0x20` change signal. Money writers: `SetMoney 0x1421d0`, `GiveMoney 0x141d00`,
`TakeMoney 0x141f50` — all `(owner, int)`, in-place `*(int*)*[owner+0x18]` then signal `0xcfb10([owner+0x20])`; clamp
`0x3473bc0`; a negative amount is a warning and is ignored. GiveLoot `0x13f410` and GiveCrew `0x140120` take the same
`owner`, so a probe hooking money/crew/loot learns how to reach it at run time (no hardcoded chain to the map sim yet).
Day is already read (`20_map_spawn.c MapDay`: int at `GameState+0x1fc`, GameState = `[DaySim(mapSim+0x358)+0x10]`); the
map actor count/sum already exists (`SpawnReport` / `EnemySumFn`). Items: no inventory getter found yet — use
`GetAllRecruitedCrewmatePersonas 0x3296e0` for crew and skip items in digest v1 (money+day+crew+actors is enough to catch
stale host saves), or read the inventory through the same owner once the probe names its offset.
Digest plan: host logs `mapdigest day=<d> money=<m> crew=<hash> actors=<n>` at map entry and every N s; guest compares the
first line of each map visit, on mismatch (or no line within 10 s) → `Rejoin()`/`wantsave` (06_request.c), i.e. the guest
loads the host's map save.
**P4 step 1 BUILT (Coop 2.19.0, stand passed): digest only, no resync yet.** `22_map_digest.c`: host logs
`mapdigest day= money= crew=<n>:<hash>` every 2 s on its map; the guest compares with its own (`# map digest equal: ...`
once per map visit, else `# DIFF: map digest: host [..] here [..]` once). Chain verified: `[mapSim+0x338]+8` = ctx,
`0xd4210(ctx)` = campaign object (stand: day=5 money=2789 crew=10). Map actor count left out: live spawns made it 420/421
on the host (false DIFF).

**P4 step 2 BUILT (Coop 2.19.1, stand passed): resync on DIFF.** A digest DIFF lasting `DIGEST_RESYNC_MS` (5 s)
makes the guest `Rejoin` (06_request.c: `wantsave`, quit to menu, Continue from the host's next save). Host: `saveForGuest`
on its map (`!battle && gameLevel >= 2`) sets `[GameState+0xb4]` (12_menu_session.c; the game saves when 0xcc360 says it is
safe; other writers of +0xb4: 0xccc00, 0x293c90). Self-test: guest probe file line `money <delta>` (15_probe.c) changes
the guest's money once after the first equal digest. Stand (`--start <abs path>/map_dive_endgame.dat --win 20
--map-missions 1`, guest probe `money 500`): DIFF money 3289/2789 -> rejoin; the host had already started its map mission,
so the guest joined that battle from a battle save (38 s), won, back on the map digest equal (money 2789). Checkpoint #2
differs only because the guest was in its menu trip then (harness artifact). nettest counts `# joining the host's battle
from its save` as entering a map mission. Not yet seen: a rejoin that lands on the map (host stays on it). Open: clear
`mapDigestSim` when the guest leaves its map. Original plan: **P4 — Op channel for host-side changes.** All mutators from P0.5 hooked on both: host logs `op <kind> <args>` after each
call (origin noted), guest suppresses its local calls and applies host ops through the same functions. Covers loot
pickup on the map, mission rewards, quest rewards, day change, story Lua. Gate: stand loop with loot + rewards: digest
equal at every check, guest slot copy loads with the same state.

**P5 — Guest progression.** Crew ownership by persona, stored per campaign (side file): loadout decides who is whose
(guest picks own crewmates, host the rest) → battle split uses it (replaces alternation; F7 stays for 1-unit missions).
Guest UIs whitelisted: loadout equipment of own crewmates, item shop buy/sell, job change / perks / personal upgrades of
own crewmates, ship upgrades. Each commit → `gop` → host executes through the same function → logged op → both apply.
Host UIs limited the same way for the guest's crewmates. Gate: stand script exercises each UI via real input
(`nettest_keys.ps1`-style), digests equal, conflicting purchase resolved.


**P5 stage 1 RE (static, Steam RVAs; V = seen in disasm, G = guess, check by call probe `swh2_probe.txt`).**
`campaign` = `0xd4210([mapSim+0x338]+8)`; `[campaign+0x10]` = persistent data: `+0x260` Inventory, `+0x368/+0x370`
roster vector, `+0x190` another container (used by `0x1432f0`). Ops can replay through the campaign-level functions
(rcx = campaign), not per UI; UI refreshes (`0x17f990`/`0x181040`/`0x1803d0`/`0x180150`) follow a commit.
Crew selection (loadout):
- `0x1ad6c0(ui)` V: rebuilds `[[ui]]+0x5a0` (`[ui]` = mission state, G that it is `[state+0xa0]`) after EVERY slot
  toggle: clears via `0xce8d0`, loops crew list `[ui+0xd8]..[ui+0xe0]` (CrewMember*), push_back persona (`0x162bb0`) of
  each with `[crew+0x7e8] != 0`; order = crew list order, not slot order.
- Callers V: assign `0x1adae0(ui, idx)` (unassign `0x168620(crew)`, "Tried to unassign incorrect slot index"; from slot
  builder `0x1ac310`), reassign `0x1ad940(ui, idx)` (`0x168270(crew, [ui])` assign; from `0x1ac7c0`, `0x1ae360`),
  `0x1ad5d0` from ValidateLoadout `0x1aca90`. Entry points of `0x1adae0`/`0x1ad940` approximate (G).
- Other `+0x5a0` writers G: `0xc4560`, `0xc7470` (copy/serialize), `0xc1390` (init), `0xc6c50` unknown, `0xca280` (keep).
Campaign mutators:
| UI | commit | args | writes | status |
|---|---|---|---|---|
| any item add (Lua GiveItem `0x328320`, loot `0x6a2870`, shop) | `0x13f410` | campaign, &item params, &out | Inventory::AddItem `0xd9e80(inv,&outId,type,&item)`; money items → GiveMoney | V fn, G args |
| item remove (Lua RemoveItem `0x26e2c0`→`0x13ffa0`, sell) | `0x13fca0` | campaign, item id, count/flag | inventory; calls GiveMoney at `0x13fea3` | V fn, G args |
| shop buy | `0x425510` (vendor, vtable) | vendor sim, item | AddItem `0x425567` + TakeMoney `0x42557e` | V calls, G entry |
| shop sell | `0x194f20` (also `0x1b3940`) | UI | price `0x140920(campaign,&item)`, then `0x13fca0` | V order, G args |
| money | GiveMoney `0x141d00`, TakeMoney `0x141f50`, SetMoney `0x1421d0`/`0x1428d0`, TakeFragments `0x142680` | campaign, amount | `+0x18` money / fragments | V |
| equip utility | `0x142f30` EquipUtility | campaign, &{char*,len} persona, slot, item id | crew slot `+0x24`; from LoadoutUI `0x183e60`, `0x166aa0`, `0x1b1520` | V |
| equip weapon | `0x1432f0` / `0x1433d9` | campaign, item id, flag, slot | crewmate weapon | G |
| hat | EquipHat `0xdac10` (Lua SetHat `0x3287c0`), EquipCaptainHat `0xdaff0` | inventory-level | persona hat | V fn, G args |
| personal upgrade | `0x49f1d0` (UI) | UI | `0x116800(roster,persona)`, TakeFragments, `[crew+0x88]` = level+1, `0x151330`/`0x151760` | V |
| job / cogs | JobUI toggle handler `0x1a7eae` (pending set = hash map `[ui+0x90]`); apply G `0x55b790(campaign,&persona)` from `0x1a7fe1`/`0x1a8235`/`0x1a62af`; outset JobName/JobLevel/Cogs in `0x557500` -> G `0x55a4f0`/`0x55b000`; crew lookup `0x1185b0(campaign,&persona)` (string at record+0x1f0 = G job) | ? | storage not found | G |
| ship upgrade | `0x150d90` ShipUpgradeSimulator build | sim, upgrade | TakeFragments + `0x151330` (mark built) | V fn, G args |
| ship equipment | ShipEquipmentUI `0x1c8130` | UI | ? | G |
| recruit | GiveCrew `0x140120` | campaign, persona | roster append | V |
Probe list to confirm (stand, one run through loadout/shop/equip/job/upgrade): `0x1ad6c0:loadout_commit
0x1adae0:loadout_assign 0x1ad940:loadout_reassign 0x168270:crew_assign 0x168620:crew_unassign 0x13f410:additem
0x13fca0:removeitem 0x425510:vendorbuy 0x142f30:equipu 0x1432f0:equipw 0x1433d9:equipx 0x55b790:refreshcrew 0x1a7eae:jobui_toggle 0x55a4f0:outset_a 0x55b000:outset_b
0x150d90:shipup 0x151330:shipbuilt 0x1c8130:shipeq 0x49f1d0:persupg`.

**P5 stage 1 probe run (1 game, loadout + shop; `swh2_probe.log`).** V = observed.
- Loadout (ui = `a1` of loadout_*; crew list idx = rdx): open → `loadout_assign 0x1adae0` ×N from `0x1ac783` (init per slot) and
  `loadout_reassign 0x1ad940` from `0x1ac9ca` (init); user toggle on slot idx → `loadout_assign` from `0x184aed` (rdx idx, r8 0/1)
  → `crew_unassign 0x168620` from `0x1add12` → `loadout_commit 0x1ad6c0` from `0x1ade2b`; user picks a persona → `loadout_reassign`
  from `0x1ae43d` (rdx idx, r8 = persona entry ptr) → `crew_assign 0x168270` from `0x1ad985` → commit from `0x1adaae`.
  Also `crew_assign` from `0x168067` (rebuild, 2 per swap). Final commit from `0x1ad671` (leaving loadout / start mission).
  So hook points for ownership: `loadout_reassign`/`loadout_assign` entry (idx + persona), commit = done. V
- `equipu 0x142f30` from `0x1b15f9` (LoadoutUI equip utility): a1 campaign, a2 &{char* persona,len}, a3 slot, a4 item id (0xfa). V
- Shop: `additem 0x13f410` from `0x42556c` = vendor buy (inside `0x425510`); `removeitem 0x13fca0` from `0x1951b5` = sell. V
- Run 2 (user did all UI actions; misses = hook problem): `equipu` from `0x183ebf` (loadout utility slots 1,2: a4 item id) and
  `0x1b15f9` (slot 0, item 0xc0 = probably weapon via same fn); `equipw 0x1432f0` + `shipeq 0x1c8130` fire TOGETHER from
  `0x1caf3b`/`0x1c82c2`/`0x19896a` = ship equipment UI (a2 = slot 7/8, a3 = item id 0x100/0xc5) → equipw is ship equipment,
  not crew weapons. `additem` also from `0x6a2cac` (loot/reward, items 0x4d1, 0x48f). `0x143790` = component getter (V, not a setter; its `0x181159` hits = equipment stats UI); `0xe0310` = vector clear (V). Never hit: `shipup 0x150d90`, `shipbuilt 0x151330`, `persupg 0x49f1d0` (UI fn; hook on the wrong
  function or the action goes elsewhere) — find the real commit via TakeFragments `0x142680` caller probe instead.

**Job/cog probe run (2026-12-06, 1 game, user changed a job + toggled a cog).** V = observed in probe log, S = static read.
- Probe list lines must be `rva len hex name` (`python tools/re/probe_list.py 0xRVA:name`); bare `rva:name` is skipped silently.
- Job change = weapon pick (S, 2.20.13): the job follows the equipped weapon. `0x197b70(loadout ui, &persona view, item,
  x)` (callers 0x197549/0x19e342 = UI) finds the roster entry (CrewState+0x368..0x370, stride 0x58, persona string at +0,
  weapon id +0x20); if item != weapon: `0xdb280(CrewState+0x260, item, 1)` inventory check (kind 1 weapon, 2 utility) ->
  `0x142c10(campaign, item)` (item off every crewmate's +0x20 / +0x24..+0x30, refreshes them) -> `[entry+0x20]=item` ->
  `0x55b790(CrewState, &persona)`. Built as gop op `equipw <persona> <item>` (24_gop.c); digest `eq=` now covers +0x20.
- Cog toggle (S, built 2.20.14): UI fn 0x1a7e03, this = rdi, CrewState = [rdi+0x68], persona std::string = rdi+0xd0.
  rec = `0x116800(CrewState+0x7e0, &persona view)` = find-or-create in an FNV-1a hash map persona -> cog record (node
  key std::string at node+0x20, returns node+0x40, so key = rec-0x20); rec+0x20 = cog name -> index, cost dword +0x20 of
  40-byte entries at [rec+0x48]. Cog set = rec+0x90: open addressing, [+0x18] = end index, [+0x20] metadata bytes,
  [+0x28] 32-byte std::string slots. `0xdfa10(set,&view)` find -> index, `0xdcc30(set,&out,&view)` insert (on, ret
  0x1a8209), `0xdf610(set,index)` erase (off, ret 0x1a7fb2), then `0x55b790(CrewState,&persona)`; nothing else stored
  (free points derived). Not the roster entry (CrewState+0x368). gop op `cog <persona> <cog> <1|0>` (24_gop.c).
  Open: digest doesn't cover cogs; guest's cog UI may show the old state until reopened (G).
- Crew UI refresh (S, 2026-12-06, not built): no vtable/RTTI/singleton for cog/loadout/equip UIs (plain structs, std::function
  lambdas hold the UI pointer). Cog handler (lambda 0x1a7e00, built in 0x1a46b0) after 0x55b790: `0x1a5980(ui)` cog list
  rebuild + `0x1a65a0(ui,&flag)` job/ability panel (flag = handler's [rbp-0x19], untraced); whole-screen populate
  0x1a3410/0x1a62d0. Loadout: 0x197b70 ends with `0x191990(ui)` = refresh-if-dirty (byte [ui+0x78], children
  [+0x2c8/+0x2d0/+0x2e0]). Utility equip handler 0x183e60: `0x17f990`,`0x181040`,`0x180150` on [rdi+8]; 0x1b15f9 path ends
  `0x1ae830([rsi+8])`. Plan: capture ui ptr at those entries, call refresh on main thread after a remote op. Risk: menu
  close fn unknown -> stale ptr. Probe first (rcx stable per open menu, cleared on close?), lines:
  `0x1a5980 17 488bc4554154415541564157488d6c2490 cogrebuild`, `0x1a65a0 14 488bc45556574154415541564157 jobpanel`,
  `0x17f990 16 488bc4554154415541564157488d68a1 equip_a`, `0x1ae830 15 48895c2408488974241048897c2418 equipslots`
  (0x191990 not probeable: branch in prologue).
- Static xref V: TakeFragments `0x142680` has exactly 2 callers: `0x150f3c` in ship upgrade build `0x150d90` (only caller: ship
  upgrade UI `0x1ccf90` at `0x1cd0cd`) and `0x49f2c7` in personal upgrade UI `0x49f1d0` (true entry, no direct callers = vtable).
  Both `0x151330` marks at `0x150f8d`/`0x49f377`; third caller `0x14f8b0` (loop, "celestial") = load/rebuild. So the addresses
  were right: "never hit" = purchase not possible in that run (user: test save had max-level crew and a fully upgraded ship). Rerun
  on a save with unspent upgrades, or accept static evidence.


**P5 stage 2 BUILT (Coop 2.19.2, stand not run yet): persona ownership.** `netplay/01_state.c` `ownerMap` (persona -> 1 host / 2 guest) + `SlotOwner(i)`: mapped persona -> its owner, unmapped ones alternate among themselves (rank among unmapped; empty map = old rule; `ownerSwap`/F7 turns only the unmapped). `netplay/23_owners.c`: host loads the map from the side file key `owners=<persona=n ...>` at `CampaignStart` (`WriteSide` keeps it), logs `owners <persona=n ...>` at start and on guest `joined`/`rejoin` (next to `swap`); guest replaces its map on that line (`11_scene.c`). Test set: control-file / probe-file (`swh2_probe.txt`) lines `own <persona> <host|guest>` (nettest `--own p=host,q=guest`, host only) applied over the saved map and saved to the side file. Check: `# owners:` lines now `<id>=<host|guest>(<persona>)` in both logs, `# owners map:` on change. No in-game way to set it until stage 3 (`gop`).

**P5 stage 3 BUILT (Coop 2.20.0, stand not run yet): `gop` ops.** `netplay/24_gop.c` hooks EquipUtility `0x142f30`, vendor buy (`0x425518`, the prologue after the entry test of `0x425510`) and RemoveItem `0x13fca0`, only when called from the UI (caller RVAs `0x1b15f9`/`0x183ebf`, `0x1951b5`). Guest (map, digest seen, connected): swallows the call, sends `gop <seq> <op>` (ops: `equipu <persona> <slot> <item>`, `buy <type> <name> <price> <count> <extra>`, `sell <id>`; own persona only, else `# gop refused`). Host (`GopHostPump`, each map frame, `NetTcpPollPrefix` in nettcp.c): runs it through the same functions (equip: `0x142f30`; buy: AddItem `0x13f410` with a synthesized vendor-layout entry + TakeMoney `0x141f50`; sell: `0x13fca0`), logs `op <n> <op>` + `# gop applied`; refused (persona not the guest's, money) = `gopfail <seq> <why>`. Guest applies each `op` line (FollowRead) through the same functions (`gopApplying` bypasses the hooks) and logs `# gop applied: op n`. Host UI commits run locally and log `op` too. Digest now `day= money= crew=n:h inv=n:h eq=h` (inventory entries 0x30 bytes at CrewState+0x260 -> +0x28/+0x30, ids left out; equipped ids at crew entry + 0x24). V: function signatures/callers (stage 1 probes), inventory vector layout (`0xdb280`), vendor entry/price at `+8`/`+0x38` (`0x425510` disasm). G: AddItem entry fields beyond type/name/count/extra, sell id equal on both games (counter `[inv+0x20]`), shop stock not updated for a guest buy; all calls under SEH. Test: `nettest net SLOT --stand --gop "equipu <persona> 0 <item>;sell <id>;buy <type> <name> <price> <count> <extra>"` (control-file lines `gop <op>` on the guest, sent 3 s apart once the digest is equal; also in `swh2_probe.txt`). Gate: `# gop applied` on both, `# map digest equal` after each, no `# DIFF`. Review fixes: buy names >= 16 chars use the game's `operator new` (not CRT malloc); host refuses buy price<0 / count<=0; buy names with whitespace stay local; sell = SellPrice `0x140920` (GiveMoney) + RemoveItem `0x13fca0` (2.20.10; the UI calls both); inventory digest hash now includes item ids; `NetTcpPoll` skips `gop ` lines (stay queued for the map's GopHostPump); guest skips `op <n>` <= last applied (`gopLastApplied`, reset when the replay file is rebased). 2.20.1: buy count 0 is valid (vendor utility entries); `op` lines arriving while the guest is off the map (shop/bar scene) are held and run on the next map frame (`GopGuestPump` from `DigestTick`); a money-only digest DIFF makes the guest SetMoney `0x1421d0` to the host's value instead of a rejoin (`DigestTakeHostMoney`).
**P5 stage 4 BUILT (stand not run yet): job / cog / personal upgrade.** Job change (`equipw`) and cog toggles (`cog`) were already stage 3's ops; stage 4 adds `persup <persona> <level>` in `netplay/24_gop_progress.c`: hook on the personal-upgrade UI commit `0x49f1d0` (selection getter `0x49fbc0(ui,&out)`: out[1] -> {owner ptr (persona string at +8), level at +0x10}). Guest: swallows it and sends `gop <seq> persup ...` (if it lacks fragments locally the UI's own refusal runs). Host (`GopPersUp`, check=1): refuses the host's persona, `fragments < cost` (`gopfail <seq> not enough fragments (a of b)`), a level already bought; else `TakeFragments 0x142680(campaign, cost)` + `[rec+0x88] = level+1` (`rec = 0x116800(CrewState+0x7e0, persona)`) + `0x55b790`, logs `op <n> persup ...`; the guest applies the line (check=0). Host UI commit on a guest-owned persona: `# gop refused: host UI persup on the guest's ...`, nothing runs. Host-first (no local run on the guest), so a refusal needs no rollback. V (disasm `0x49f217..0x49f2d1`): selection layout, cost = int at `[0xea19d0] + level*0x28 + 0xb88`, fragments = int at `CrewState+0x18c`, TakeFragments(campaign,cost), `[rec+0x88]`. G: level semantics (`[rec+0x88] == level` before the buy; we only refuse `> level`), UI refresh calls `0x151330`/`0x151760` not repeated (guest UI may show stale until reopened), `0x55b790` enough. Fragments are not in the digest (a missed fragment change is not repaired). NOT built: ship upgrade `0x150d90` (G args, simulator objects not reachable from the campaign) stays local. Offline test: net_test.c persup block. Stand: `nettest net SLOT --stand --gop "persup <guest persona> <level>"` (level = the persona's next upgrade; needs fragments on the host save), gate: `# gop applied` on both with the same fragments in both UIs, no `# DIFF`; also try with too few fragments (`gopfail`).
**P5 stands run by Claude (2026-12-09, Coop 2.30.0).** `--map-missions` needs `<instance8>\swh2_probe.txt` = `mission west_caribbea_04` (stand doesn't write it; file now left in place). With `--start nettest_starts/map_dive_endgame.dat` (crew 46=host(wesley) 47=guest(chimney)): `--map-missions 2` PASS 0 DIFF; `--own 47=guest` PASS (`# owners map: 47=2`); `--gop "equipu chimney 2 174"` applied both sides, money equal; sell of absent item -> `gopfail no item`; `persup chimney 1` refused `upgrade level is 2, not 1` (guard works; applied path + sell with real id untested; need level 2->3).

**P6 — Interiors together (bar, sub, shops).** Both enter the host's interior scene (same mechanism as P3 for roaming
encounters); each walks its own captain locally (no position sync; optional ghost of the other captain), guest may open
only whitelisted UIs (shop/job/upgrade); story NPCs/dialogues host-only, presented on both via conv sync. Gate: stand
enter bar → guest buys → leave → mission.

**P7 — Polish + late join on the map.** Late join / reconnect on the map = host save → guest → load on the map → snapshots
take over (no lockstep, so this is cheap). Loader texts, README (EN+RU), GUIDE, version bumps.

**P6 dialogues BUILT (Coop 2.22.0, `netplay/33_interior_conv.c`, untested):** hook on the one conversation start
`0x12a890(convSim, string_view *id)` (13 callers: Lua StartConversation `0x26e490`, NPC talk, quests). Host in its bar /
shop logs `iconv <interior> <id>` and `iconv <interior> <id> end` (sequence done flag `0x40000` or gone from the vector
`[0xd4090(convSim[+8])+0x10]`). Guest in the same interior (>= 3 s in, so its own script intro ran) starts the id unless
it already runs, and at `end` sets the skip byte `[seq+0x90]`. Guest's own dialogues stay local. G: NPC talk in bars goes
through `0x12a890`; the new sequence is the one not in the vector before the call. Log: `iconv` / `# iconv:` lines.

**P6 pickups BUILT (Coop 2.24.0, `netplay/34_interior_loot.c`, untested):** every interaction ends in
InteractableSimulator `0x444100(interactSim, comp)` (only caller `0x4427e7`, walk-to-interact sequence; return ignored,
then seq flag `0x40000`). comp = `0xcdc90(0x1332b0(world+0x1c48), id)`, `[comp]` = record (+0 id). Pickup branch = no
door `0x30aaa0` / talk `0x1251c0` component and `0x2fa390(record)`; removes the entity (`0x446cb0(state+0x668, ent)`),
then `0x3a7d90` -> `0x3ad900` (loot vector `[state+0x2060]`, stride 0x58, collected byte +0x50; random loot rolled) ->
GiveLoot `0x13f410` at `0x3adeea`. Exe string: plain pickups in roaming are NOT persistent ("You can loot again every
single time you enter the mission"); MasterLoot has SpawnIfLooted (persistence storage not found). Mission Lua only reacts
(`OnEntityPickedUp("masterloot")`). Sync: host logs `ipick <interior> <id> <def> <x> <y> <rng z w>` before its pickup;
guest in the same interior (>= 3 s) sets RNG, finds the same id/def/place, runs the real pickup. Guest's own pickup is
swallowed and sent as `gipick` (TCP; NetTcpPoll skips it, `IpickHostPump` drains it every host scene frame, dropped if the
host is not in that interior = lost for the guest). Already gone = nothing (first one counts). G: host pickup always
succeeds (logged before the call); entity ids equal on both games in the same interior.

**P8 (future) — a sub per player.** Host spawns a second player-ship entity for the guest on both maps; guest steering
sent as `gsteer` (target point), host simulates it; triggers/encounters by either sub, enemies host-only. Snapshot format
from P2 already carries a list of ships, so P2–P7 don't need rework.

## Order and size
P0 (RE, 1–2 sessions) → P1 (1) → P2 (2–3) → P3 (2) → P4 (2) → P5 (3+) → P6 (2) → P7. P1 can go in parallel with P0.
Human test points: after P1+P2+P3 (first "play together from the map"), after P5, after P6.
Biggest unknowns: mutator coverage (P0.5) — the digest check catches what's missed; mission generation determinism
(P3) — save-join fallback exists; real-time map mirroring of enemies (P2b) — can ship with "enemies hidden on the
guest" first.

## World map internals (known; RVA of the Steam exe)
| What | RVA | Note |
|---|---|---|
| `WorldMapSimulator::Update(sim, &dt)` | `0x6d3350` | every map frame (confirmed, `16_map_probe.c`); scene `[[sim+0x3e0]+0x10]`: `+0xe18` player entity id, `+0xc90` entity store (tables by component type id, `EntityComponentTable<T>`, entities in unordered_map `+0xd0`) — `Mods/MapCoop/native/swh2map.c` |
| Player ship fields (component = `EntityComponentTable` node + 0x18) | PositionComponent `+0x10/+0x14` x,y, `+0x18/+0x1c` heading unit vector, `+0x48..0x54` and `+0x6c..0x78` copies of the same 4 floats (prev/interpolated), `+0x58/+0x5c` = pos - 40; RigidPhysicsComponent `+0x40/+0x44` velocity x,y (units/s, up to ~300, decays to 0 when keys released), `+0x48` angular?; WorldMapActorComponent `+0x44/+0x48` pos copy; scene `+0xbcc/+0xbd0` camera target = pos, `+0xc18..0xc7c` camera bounds, `+0xed0` seconds since map entry (also on idle guest) | `17_map_watch.c`, 2.14.4 stand |
| Map physics (Box2D 2.4, 1 m = 240 units) | RigidPhysicsSimulator::Update `0x3e7b40(physSim=[mapSim+0x3c8], &dt)` called at `0x6d3538` near the end of the map update | order: rigid comps with `+0x59` dirty get PositionComponent copied into the body (pos/240, angle = atan2(hy,hx); velocity untouched) → b2World step `0x831520` → write-back via `0x5793e0`/`0x57ab40`, rigid `+0x40/+0x44` = vel*240, `+0x59` = 0. RigidPhysicsComponent (table `0x371160`) `+0x38` b2Body*. b2Body `+0x04` flags (2 awake), `+0x0c/+0x10` p (m), `+0x40/+0x44` linear velocity (m/s), `+0xac` sleep time |
| Teleport / heading (Lua SetEntityPosition `0x26cd10`) | `0x579540 PositionSimulator::SetEntityPosition(posSim, id, const vec2*)` → `0x5793e0 SetPosition(posSim, posComp, vec2*)` (grid cell, AABB, rigid `+0x59` = 1, children); heading `0x57ab40(posSim, posComp, const vec2* dir)`; snap `0x5797d0(posSim, id)` (posComp `+0x90` = -2, no interpolation) | `MoveWorldMapActorTo 0x6712d0`: WorldMapActorComponent target `+0x34/+0x38`, speed `+0x3c`, has-target `+0x40`, stopped `+0x50` (no physics) |
| Map scene (state) / load saved map data | `0x488bb0` / `0x6d63c0` (chunk `PWDT`, FOW) from `IngameSystemState::LoadSavedWorldMapData 0xc7f30` | |
| Map checkpoint save / load | `0xc75b0` / `0xc7800` | "WorldMap SaveCheckpoint doesn't work properly while saves are disabled" |
| Start encounter | `0x69e2d0(encounterSim, enc)` | caller WorldMapUI `0x6ef4b0` (bar/roaming → signal `0xcfb10([ui+0x10]+0x548, enc)` instead); current `0x69d190(sim)` = spatial query at the sub's pos/depth. enc `+0x10` mission name string, `[enc+8]+8` type (0 mission → push "loadout" state `0xef460`, future `0x6a4d70`; 2 loot), `+0x150` != 0 popup instead |
| Map loot pickup | `0x69e2d0` type 2 → `0x6a2870` (GiveLoot `0x13f410`; RNG roll `0x6a2500`), then lambda `0x6a54d0` destroys the entity | `0x69cf30(encSim, xy, depth)` = encounter at a place. Mirrored: `netplay/25_map_loot.c` ("maploot" line, guest sets RNG and repeats) |
| Mission start | loadout confirm lambda `0x6a52a0` → `0x13bc10(mapScene+0x488, MissionRequest*)` → only listener `0xd7d20` → `0xc97f0(IngameSystemState, req)` ("Starting mission '{}'") | req: string mission `+0`, string enc comp `+0x118` `+0x20`, int enc id `+0x40`, float threat `+0x44` (`0x6a03e0`), byte immediate `+0x48` (0 = queued at state `+0x300`, `+0x528`=1). mapScene = `[[mapSim+0x340]+0x10]` (IngameSystemState `+0xe8`). No RNG draw on the path |
| Loadout crew | CrewState `+0x368/+0x370` vector, 0x58-byte entries, persona name std::string `+0` | tactics: `[[scene+0x10]+0x1aa8]`; find by name `0xdab70`; assign `0x167fa0`→`0x168270`; LoadoutUI keeps it at `[ui+0xd8]`; map-side chain unknown |
| Mission info UI | `0x6e7180` | "No mission for encounter {}" |
| Player simulator / start position | `0x6c8240` → `0x6c90b0` | outset start, bar fallback |
| Map sub-simulators (members of WorldMapSimulator, ctor `0x6d1c50`; update fn called from `0x6d3350`) | `+0x308` Position, `+0x320` Camera (`0x5731b0`), `+0x328` Sequence (`0x57bb10`), `+0x330` BaseEntity (`0x743480`), `+0x338` WorldMapPlayer (`0x6c5ab0`), `+0x340` WorldMapEncounter (`0x69c3e0`), `+0x358` Day (`0x13a3d0`), `+0x360` Fow, `+0x370` WorldText (`0x5868a0`), `+0x378` Quest (`0x1475b0`), `+0x388` Audio (`0x569110`), `+0x398` Conversation (`0x12bab0`), `+0x3a0` TutorialPopUp (`0x152bd0`), `+0x3a8` WorldMapScript (`0x6cdc00`), `+0x3b0` Cordon (inline), `+0x3b8` WorldMapEnemy (`0x6a6ec0`), `+0x3c0` WorldMapMovement (`0x6bdc10`), `+0x3c8` RigidPhysics (`0x3e7b40`), `+0x3d8` WorldMapBehavior (`0x695620`), `+0x3e0` WorldMapDeath, `+0x3e8` ShipAudio (`0x6d0360`), `+0x3f0` Music (`0x6c3d70`), `+0x400` Tutorial (`0x6d3bb0`), `+0x408` Whirlpool (`0x6d3eb0`), `+0x410` Bark (`0x122490`) | `0x6a8240` (old "EnemySim") is NOT the enemy simulator update; `0x6c2060` is called inside the movement sim. Table getter for RigidPhysicsComponent `0x371160(store)` (same shape as Position `0xd2580`), generic find `0xcdc90(table, id)` |
| Map entity spawn / destroy (WorldMapEntitySimulator = `[mapSim+0x330]`) | `0x6bcec0(entSim, u32* outId, EntityDefinition*, vec2* pos, int depth, vec2* dir)` create + activate (`0x6bcdc0` create only → `0x570f80` → EntityStore::Create `0x742db0`, id = `++[scene+0xce8]`, never reused); destroy `0x5716b0(entSim, id)` deferred (flushed by `0x743480` at the start of the map update); exists `0x7433e0(store, id)` | spawners: map load `0x6bc4c0`, enemy respawn `0x6a8240` (Lua RespawnSpawned, day begin), SpawnOnDeath `0x6b1c30`, reputation `0x6b5190`, encounters `0x69f3b0`/`0x69fc90`/`0x6a1290`, cordon `0x697d90`, player `0x6c8240`, quest `0x1475b0` |
| Definition by name | `0xbad10(0xeb3560, string_view*)` → slot (== capacity `[map+0x18]` = none); index = int at `[map+0x28] + slot*0x28 + 0x20`; def = `*([0xeb3548] + index*16)` | global, filled at data load |
| Depth | WorldMapDepthComponent (table `0xd51f0`) `+0x10` int; set `0x6bcf10(entSim, id, depth)` (moves the body to that depth's Box2D world, children too); sub depth also scene `+0x1078` (player sim `0x6c5f40` on Q/E), then signal `0xcfb10(scene+0xae8)` → Lua OnPlayerDepthChanged | |
| Day | int GameState `+0x1fc` (GameState = `[DaySim(mapSim+0x358) + 0x10]`, persistent); `0x13a3d0` increments when DaySim `+0x39` set; BeginDay `0x13bae0` (respawn `0x6a8240`, Lua OnDayBegan) | no time-of-day clock |
| Map Lua load | `0x6cd4e0` (`Lua/WorldMap/worldmap.lua`) | registrar `0x6735e0` (LUA_API.md) |
| Region entered | `0x6c5ab0` | `worldmap_enter_region`; runs every frame (check, not event) |
| Quest rewards | `0x149320(questSim, …)` → `0x14afe0` → GiveQuestRewards `0x14b220` | callers: map `0x6d31a8`, `0x4807af`, `0xcfc31`, quest sim `0x146e25`, master loot `0x3ae8bd` |
| Mission complete | victory popup `0x3aca30` (per frame from `0x3a603b`) → master loot UI `0x3ad030` + give `0x3ad900`, summary UI `0x49acf0` | |
| Rare buyback list (vendor stock) | `0x140bf0` (vendorsimulator `0x425980`) → `0x1419f0` per item | rolls on map/bar entry |
| Bounty | purchase `0x127450` (→ loot `0x13fbd0`), excess → money `0x127c70`; UI `0x6e3e10` | |
| Persistent load | `0x55b9b0` (persistent.cpp) → ship `0x11f920`, quest state `0x11cd50` | on save load |
| Money (per-campaign wallet) | `SetMoney 0x1421d0(owner, int)`, `GiveMoney 0x141d00(owner, int)`, `TakeMoney 0x141f50(owner, int)`, all `(owner, int)`; `0x1428d0`/`0x142430`/`0x142680` = siblings (same body, other wallet ops: 0x142430 takes no amount = reset?) | **value = `*(int*)*[owner+0x18]`**, written in place then signal `0xcfb10([owner+0x20])`; negative = warning + ignore; clamp `0x3473bc0` (54997056). GiveMoney adds, TakeMoney subtracts, SetMoney assigns |
| Game services object (`owner` above) | reached as `d4210(ctx, 0)` where the locator `0xd4210` = `rbx = rcx + 8; return [rbx + idx*8]` with `idx = [0xe9fb98]` (per-instance service index, guard `0xe9fba4`); `ctx` at callers = `[something+8]` | `+0x10` = CrewState (`+0x368/+0x370` roster vector), `+0x18` = wallet int*, `+0x20` = signal target for money changes. Callers of money writers: bounty buy `0x127e74` (`0x127c70`), GiveLoot `0x13f68f` (`0x13f410`, case 2), `0x13fea3`, loot roll `0x140988` (`0x140920`), `0x142eab`, `0x143444`. GiveLoot/GiveCrew take the same `owner` in `rcx` → **hook either to learn the pointer, then read money/crew from it** |
| Other mutator candidates | see P0.5 | GiveLoot/GiveMoney/GiveCrew not yet seen in a probe |
