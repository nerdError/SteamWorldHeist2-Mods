# Multiplayer — log (human play tests, Coop versions, run results)

Moved out of [../MULTIPLAYER.md](../MULTIPLAYER.md) (design + reference there). Chronological, newest last. Find a section
by headings (`grep -n "^##"`), don't read it whole. Statuses are as of each entry; "unverified" = not tested by people in game.

## Polish before Steam (2026-11-27)
- **Double turn end on the guest.** If the host AI ordered nothing in the enemy turn (enemies "asleep"), the guest closes
  the turn itself (`FinishFaction`), and the guest's turn manager (`0x484179` ← `0x480f72`) closed the crew turn too in the
  same frame. The host didn't → guest skipped its turn and lagged (`--late`: 8/77). Now a second turn end within 3 frames
  after `FinishFaction` is refused (`# second turn end … refused`) unless the host record has two ends in one frame.
  After: `--late` 76/76.
- **Status counters from someone else's save.** Manual counters are saved with the mission, so a guest entering from the
  host save showed the host's line. The first status update in battle removes all `coop_net_*` (`coop.lua`, `NET_COUNTERS`).
- **Hard correction.** The same shot (same RNG and angle) killed an enemy on the guest but not the host (`--guest-plays`,
  36/80). Soft correction can't revive. Now Lua answers `<state> <missing>` (`swh2_net_synced.txt`); if `missing > 0`
  (alive on host, gone on guest) the guest dll (`Resync`) quits to the menu and rejoins the host battle from its last save
  (the `--rejoin` path), then catches up via the log. Max once a minute. Test `--guest-plays --desync 40` (cheat `kill` to
  the guest only) → `# DIFF: 2 actors … rejoining` → menu → "Continue" → 93/93. Alive on guest, dead on host — still soft
  correction (`KillObject`).
- **Owner visibility**: HUD "whose turn" and status visible on screenshots. Bot labels are ~1 s barks at turn start, missed
  by 15 s shots. The portrait panel shows only with a bot selected; the test doesn't select by mouse.
- **Checkpoint load** (2026-11-28). "Load restore point" (pause menu, fail popup) = `GameState::LoadRestorePoint
  0xc7410(GameState)`: new `GameState` in mode 3 (`+0xb0`, ctor `0xc1390`), the battle reloads from the in-memory save
  (`0xc64e0`), scene recreated; nothing written to disk. The host (hook `0xc7410`) logs `checkpoint` and, once the battle
  runs again, sets `[GameState+0xb4] = 1` — deferred save (`GameState::Update`: `0xc2124` → `0xcc360` "allowed?" →
  `0xccc00`). The guest, reaching the host's new scene after `checkpoint`, goes to the menu and joins only from a host save
  written after that line (`needFrom`). If the guest itself loads a restore point, the load is skipped — it rejoins the host
  battle. `GameState::Update` hook is now installed on the host too. Test `--guest-plays --checkpoint 90`. First hook
  version didn't install (lost REX `0x40` of `push rdi`) — fixed. The save is requested only after the new scene and its
  first ticks (`saveAfterCheckpoint` 1 → 2 in `HookSceneCreate`). **Verified on the stand**: guest took the host save from
  byte 25302 (rollback line at 24974), then 31/31, 0 DIFF.
- **Enemy turn end on a live guest waits 45 frames again** (`IDLE_FRAMES`, both `FinishFaction` and turn end issue): with
  `LIVE_IDLE` (4 frames) the guest closed the enemy turn before it began (`turn navy` after the end), scripted
  reinforcements never came, correction saw missing actors and rejoined needlessly.
- **Tests protect the player's slots**: `NetTest.Prepare` banks each non-test slot as `nettest guard slot N <file time>`
  (new bank only if changed). Steam Cloud once asked "cloud or local", restored `settings.xml` with last slot 3 — the
  autopilot's "Continue" loaded the player's slot and saved over it.
- **Guest's shot ends differently — analysis (2026-11-28).**
  - Unit facing is now in `state` (`id@x,y#hp>L|R`, Lua `GetEntityDirection`), correction sets it (`SetEntityDirection`,
    `fix … turned=N`), the test compares it. Facing matched before the diverging shot.
  - **RNG always diverged during bullet flight** (from the first world step after a shot). Measured (guard page on the RNG
    state, writer per step — debug, removed): RNG is consumed by particles (`0x797a00`, `0x7a0530`, `0x7934d0`…), sound
    (`audiocues 0x6f46b0`, `oalsoundplayer 0x80c0a0`), music, HUD (`0x564bc0`, `0x61…`), effect entities (`0x122800`) —
    differently per PC. Gameplay there: crit rolls (`damagesimulator` → `0x3e89c0`). **Fixed**: `CosmeticRng` redirects 22
    RNG pointer loads in those functions to its own cell (second RNG state), net game only. Then world steps consume the
    shared RNG identically (crit 27/27). The world RNG has its own state on fixed steps, set at sync points (`RngMark`).
  - Aim angles (`+0xe0`/`+0xe4`) equal before the shot.
  - Same shot (RNG, angle, position, facing, aim equal) took 1 HP on the guest, 0 on the host. **Cause — poses** (Coop
    2.3.0). Hits are per body part (`bodyparts.xml`: head — crits, shield — 0 damage, legs — limp; hat flies off), part
    polygons are where skeletal animation put them. Found:
    - Skeletons move **once per frame by frame time, outside the world**: method `0xc3ad0` (vtable `0xb7ea78`, next to
      Update `0xc2080` → `0xc26a0` → world) calls `0x37c100(world+0x3f8, dt, x)` and skeleton sim
      `0x57c4d0(world+0x388, dt, x)` (`skinnedcharactersimulator.cpp`; dt = frame × time scale, x = `[frame+0x50]`).
      The outcome preview calls both after each of its world steps (`0x4551e0`/`0x4551f7`, x = 1.0).
      `AnimationSimulator` (`0x564530`, transition logic) runs inside the world, on steps.
    - `0x57c4d0` **skips characters outside the camera** (rect `world+0x1c34`: x, y, w, h): their pose freezes until on
      screen — each PC has its own camera. Character keeps its last update time (`+0xd0`), sim time `+0x250` (double).
    - A new animation starts at a **random point of its cycle**: `0x56529d` (random × length), and a new animation
      component gets a random seed (`0x563630`, at `0x563700`). Both used the cosmetic RNG — per PC.
    - The world gets `{ float dt; double time; }`, not `float *dt` (preview passes the copy's time `+0x26a8`) and hands it
      to its simulators. The step hook passed a bare float — `time` was stack garbage.
    - Main: even on fixed steps a **different number of steps** passed between two commands on host and guest (waiting,
      network, loading) — idle animation phases and all timers diverged.
    **Done** (`netplay.c`): poses after every fixed world step (dt × time scale, x = last of the frame), the frame's calls get
    dt 0 (return addresses `0xc3dec`/`0xc3e02`); camera = "whole world" during our calls. dt struct copied, `time` = steps ×
    1/60. Third RNG state (`animRng`) for `0x56529d` and `0x563700`, set with the world one (`RngMark`). **Lockstep**: world
    steps counted from the scene (`worldSteps`), host writes it in `cmd`/`end` (`w=`) and `k <steps>` lines every 6 steps;
    the guest world holds (dt-0 updates, like pause) at the step of the host's next entry (or last known host step), `Pump`
    issues an entry exactly at its step. Behind > 20 steps — ×3, > 600 — count from the host step. No hold during actions
    or dialogue/camera, and after 1200 frames of waiting; ahead — count continues from the next entry (`# world steps: …
    counted from here`). Joining from a host save — count from the host's first step after the save. Records without `w=`
    replay as before. Residual risk: a host command could arrive mid-step; the guest issues it from
    `ActorSimulator::Update` — subsystem order inside a step may shift by a step.
- **Status from a net save in single-player**: such a save carried `coop_net_*` lines; now without network
  `C.netClearStatus` removes them once per battle.

## First human game: laptop + PC (2026-11-28) → Coop 2.1.0
Guest logs came as an archive, host — `%APPDATA%\…\swh2_net_record.log` (before `nettest net` it gets overwritten from
`swh2_net_record_user_run6.log`). Found and done:
- **Mod check refused identical sources**: `swh2coop.dll` hash differs between MSVC versions. Now `build.cmd` embeds a
  source id (`srcid.ps1`: SHA-256 of sources with LF; `SWH2COOP_SRC=` in the dll, export `Swh2CoopSource`), the loader
  compares `dll=src:<id>` (`NetSession.DllId`; old dll — `file:<hash>`), `data=` per pak (`Game.pak:<hash>,
  Game2.pak:original`), the error says what differs. Window profile saved immediately and on close.
- **Hang #1 — guest "wait"**: the button doesn't go through `RequestAction`, but `PTS 0x45bb20` → `0x390a90` (one action) /
  `0x390930(sim, actor, -1)` → `EndActor`. The guest's unit ended its turn only locally, the host waited forever. Now hook
  `0x45bb20`: guest sends `gcmd … i=-2` (target = selected action index), host and guest replay do what the button does
  (`RunWait`), logged `cmd … i=-2 n=@wait t=2:<index>`.
- **Hang #2 — both moved, turn didn't end**: auto turn end is done by `PlayerTurnSimulator`, but net commands aren't its; if
  the last was a guest command and the guest game didn't end the turn either — both waited. The host (`TurnWatch`) ends the
  turn itself if the crew acted this turn, the world is quiet 120 frames and nobody in the faction has AP.
- **Checkpoint load hook didn't install** (`ERROR: checkpoint hooks not installed` on both): lost REX `0x40` of `push rdi`
  in the expected bytes at `0xc7410`.
- **Guest lag** (action visible after 2–5 s): file-replay waits (45 idle frames, correction, 45 more; 150 before
  auto-action; 90 after each camera) — for a live guest 4 / 40 / 20 frames.
- **Two units in one cell**: the host remembers the destination node of each own unit's last move (first path node); a
  guest move into such a node is refused with `refused ao=<n> cell` (guest clears its wait, text `coop_net_refused_cell`
  over the unit). Other host refusals now reach the guest too (it used to wait 600 frames).
- **Notifications**: an event (`Notify`) rides the status line (`… <seq> <name> <actor>`), Lua shows the game window
  `TutorialPopup("coop_net_<name>", true)` (force = every time; tutorials `coop_net_*` added to `tutorials_popup.xml`,
  texts with nicknames via templates). Host: guest left (`left` — quit to menu), link lost (5 s) → guest units under host
  control (`guestAway`, a new battle doesn't wait for it), guest back. Guest: host left the battle (`hostleft` from the
  host's `HookQuit`) or no link for 15 s → popup, after 6 s to the menu; the host's next battle is picked up by itself. A
  guest who quit to the menu manually doesn't press "Continue" itself.
- **Camera**: the dll writes `swh2_net_focus.txt` (`<seq> <id>`) on another's command when own units have no AP (on the
  guest also on host AI commands), Lua `CameraPanToEntity` at the start and after the action; not counted as a cutscene.
- **Labels**: world text `coop_tag_1/2` (`entities.worldtexts.xml`: attached, no drift, owner colour, fades after 12 s),
  Lua respawns every 11 s (setting `labelAlways`, default on; short barks then not shown).
- **Catch-up after joining from a save**: lagging ≥ 3 entries → guest world ×3 (more fixed steps per frame).
- **The other player's aim** (Coop 2.2.0, offline test `net_test.c`): their unit raises the weapon and shows the sight line.
  Found in the exe:
  - Aiming = mode `TacticsTargetUI` (`tacticstargetui.cpp`, object `[game + 0x960]`): enter `0x5fd760(ui, actor, action
    index, shot callback 0x4595c0)`, mode variant `ui+0xf0` (2 = aim); every UI frame (`0x4a1db0`) calls `0x608da0(ui,
    float *dt, AimState *s = ui+0x20)`: `ui+0xfc` actor id, `ui+0x100` action index, `s+0x6d` angle valid, `s+0xc8` line shown.
  - The angle lives in the actor: `+0xe4` where mouse/stick points, `+0xe0` shown (with sway), relative to facing
    (`0x39e160` gives the world angle; Lua `GetActorAimDirection` reads `+0xe0`).
  - The line = trace projectile, `shared_ptr` at `actor+0xf8`: `0x376e30(body, actor, weapon, action, 0.0f)` creates it if
    absent (else returns it), `0x377290(body, actor, trace, 0.0f, angle valid)` points it by `+0xe0`, remove
    `0x18d8f0(actor+0xf8)`. `body = 0xcdc90(0xd2580(world+0x1c48), id)`, weapon `0x11ba20(-, std::string *)` by name
    `actor+0x288` (or `+0x268` if empty), action by name from map `0xeb07c0` (`0xbad10`). The UI does this for the selected
    unit; modifier `ShowActorProjectileTrace` (charging enemies, `0x3ba750` on apply, `0x3bf450` on removal) for an
    unselected one. Animation: enter `aim` = `0x565890(-, anim, string_view*, bool)`, `anim = 0xcdc90(0x27ee00(world+0x1c48), id)`.
  - Dll: hook `0x608da0` — own aim sent ~15×/s on change (host: line `aim ao= i= a= b= s= v=` in the log; guest: `gaim …`
    to the host, applied immediately, not logged), `aim ao=<n> off` 200 ms after leaving aim mode. The other game sets the
    angles, `aim` entry and line only while the world is free (and the guest has played everything earlier), and removes it
    all when any command of that actor starts. Unit facing isn't sent.

## Second human game (2026-11-28, laptop guest) → Coop 2.3.1
- **Guest hang at turn start.** On the host after the player turn: two auto-reloads of one unit in one frame (`fl=1`), then
  `end o=other`; the guest game gave one, its turn end "wasn't found in the record" (script head = second reload) → guest
  fell off the step, correction took the wrong `state` and killed a reinforcement (`actor 680 … killed`, host id 668,
  ordinal 14) while it was spawning → guest game stuck, host "client not responding". Now: player auto-commands (`fl=1`)
  before a recorded turn end are credited if the game ended the turn (`HookFactionDone`); Lua correction never kills an
  actor born on the host after that `state` (`rec.born`).
- **Camera**: instead of panning to every action of the other player — at crew turn start pan to own first unit with AP;
  when own AP is gone, after 75 frames `SetCameraTargetEntity` on the other player's unit (last actor, status fields 8–9
  `follow`/`own`), `ClearCameraTarget` at turn end. Enemy turn on guest — same follow of the AI command's actor.
  **Coop 2.4.3 (4th laptop test)**: `SetCameraTargetEntity` keeps `IsCameraSequenceActive` = true until `ClearCameraTarget`
  → the guest treated its follow as a cutscene (`# cutscene on (camera)` without `off`), `CutsceneHold` blocked replay: the
  host's "Wait" (and whole enemy turn) never happened on the guest → desync and "hang". Same blocked `TurnWatch` on the host.
  Now follow = own camera (`C.netFocus` → true), the cutscene file states the reason (`1 camera` / `1 conversation`), and a
  live guest held by camera > 480 frames moves on (`# DIFF: a camera sequence held replay …`). Also: reinforcement ids on
  the guest +2 vs host (731/732 vs 729/730) — commands use ordinals, harmless.
- **Aim**: on the host the first attempt to show the guest's aim threw (`remote aim off`), which also disabled sending own
  aim. Now parts are separate: angles / pose / sight line; a failing part is disabled alone (log says which step), sending
  own aim doesn't depend on showing the other's.
- **Guest latency** (~20 frames click → action): host stream read every frame (was every 4), no second idle wait after a
  no-change correction (Lua writes the fix count as the 3rd number in `swh2_net_synced.txt`), `LIVE_IDLE` 4 → 2, host log
  poll 15 → 5 ms.
- **Turn without AP didn't end for ~2 s**: host `TurnWatch` waits 30 frames, not 120.
- **Steam transport** (Coop 2.4.0): `native/steamnet.c` — a pipe in front of `nettcp.c`, protocol unchanged. Host: friends
  lobby (data `swh2coop`=1, `name`, `info` = mod fingerprint), rich presence `connect` = `+connect_lobby <id>` ("Join" in the
  Steam friends list), P2P socket (virtual port 7); each incoming connection (accepted in callback
  `SetGlobalCallback_SteamNetConnectionStatusChanged`, lobby members only) gets its own TCP connection to `127.0.0.1:<host
  port>`. Guest: listens on `127.0.0.1:27016`, each local connection (guest thread, save request) gets its own P2P to the
  lobby owner. Reliable messages, 8 MB send buffer. Via Valve relays (SDR): no VPN/port forwarding. GOG has no Steam
  (`SteamNetAvailable` = 0).
  - Session: the host loader writes `steam host` (checkbox "Through Steam too", default on, profile `steam=1`). Guest without
    the loader: Steam starts the game with `+connect_lobby <id>` → dll (`SteamLaunchSession`) makes a guest session `join
    127.0.0.1:27016` + `steam join <id>`, nick from `name=` in `swh2_coop_profile.txt`, slot `guestslot=` (default 3rd) in
    the last saving account. No loader save (`loaderSave` = 0) → `NetIdle` takes the host save in the main menu, as on
    rejoin; before the first slot write the old file goes to bank `auto coop <time>` (`BankGuestSlot`, `SaveBanks.cs`
    format). "Join" / invite while the game runs (callbacks 333/337 — `CCallbackBase` in C, both overloaded `Run` in one
    function) → restart via `steam://run/2396240//+connect_lobby <id>/` (not in battle, not on the host).
  - Checked with `native/steam_probe.c` on live Steam (no game, under the game's app id): lobby, P2P accept, callback struct
    offsets, host and guest pipes in one process (`steam_probe <dll> <dir> both`: 4 MB round trip 93 ms, a line 2 ms). Steam
    connects a user to itself only within one process ("Cannot create P2P connection to local identity … not listening") —
    two processes of one account can't be tested; needs a second account.
  - Coop 2.4.1: a Steam guest compares `dll=src:<id>` from lobby data with its `SWH2COOP_SRC`; mismatch → `# ERROR` and game
    popup `coop_net_version` after 5 s of battle (`SteamVersionCheck`; pak data not compared). Guest nick without a loader
    profile = Steam name if Steam is up when the dll starts (`SteamNetPersona`).
- **Test verified (Coop 2.4.2)**: `swh2 nettest net 6 --menu-join [--guest-plays]` — guest without loader save or `from`
  line (as via Steam): dll in the main menu takes the host save, banks the old slot file `auto coop …`, writes the slot,
  presses "Continue", enters the host battle — 14/14, 13/13, 15/15.
- **Other player's aim — sight line** (verified on `--aim 35 --shots` screenshots: on the guest the host unit raises the
  weapon, line with ricochets and target highlight visible). The first arg of `0x376e30`/`0x377290` isn't an actor
  component: the aim UI passes `0x27ec60([ui + 0x18])` (system from a container next to the world `[ui + 0x10]`), whose
  `+0x10` is the world again (`0x3795d0` takes the entity manager from it; a wrong object crashed at `0x375c2f` /
  `0x377bf6`). The dll searches `aimUi`, simulator and world fields for a container whose system leads to the world: in game
  — **simulator + 0x8** (`TraceSystem`). In-game faults are logged with address (`FaultWhere`). Autopilot test command
  `aim <ordinal> <sec>`, test option `--aim SEC`.
- **Co-op slot in the main menu** (Coop 2.4.1): slot buttons are filled by `0x5f1610(menu, ProfileSlot *, i)` (tail of
  `0x5f12d0`): button `[[menu+0x40]+0x3c8][i]` (16-byte entries), label `name` (`0x7536b0` → `__RTDynamicCast 0xa08489`,
  Widget `0xe6cd90` → Label `0xe6cdb8`) gets "<captain> - <place>" via `Label::SetText 0x747ff0(label, string_view *)`;
  by string key `0x7481f0`; current text `std::string` at `[label+0x570]+0x28`; `[slot]` = 0 → empty. The guest dll writes
  `swh2_coop_slot.txt` (`<slot index> <host nick>`) when putting the host save in a slot and when the host nick arrives; the
  hook (always installed, also single-player) prepends "Co-op with <nick> - " (ASCII: menu font).

## Fifth human game (2026-11-28, laptop guest) → Coop 2.5.0
Logs: host `swh2_net_record_user_laptop3_20261128.log`, guest archive `swheist2 coop laptop logs 5.rar`.
- **Guest hung at mission end.** On the host a reinforcement (Lua commands) came after the player turn and immediately
  victory; on the guest mission Lua didn't grant victory, the game went to the enemy turn (`turn navy`) with guest AI off →
  nobody moves. The host moved to later scenes while the guest's old battle kept sending `ready` every 5 s → the host thought
  the guest was in the new battle. Now: host Lua in `OnMissionVictory` writes line `won`; the guest (`FollowVictory`), once
  everything before it is played and the world is quiet (or after 10 s, or at once if the host is already in another scene),
  writes `swh2_net_won.txt` = 1, guest Lua (`C.netWon`) calls `EndMissionInVictory(1.0)` — own reward screen, then map →
  host's next battle (as in `--win --next`). No `ready` from a battle the host left (`HostMovedOn`).
- **Cutscene letterbox on every camera pan.** `CameraPanToEntity` (Lua) builds `CameraPan` `0x120990(seq, pos *, float hold,
  bool cinematic, uint16 mode)` with cinematic = 1 → flags `0x13` (Letterbox `0x10`, skippable); new enemy intro —
  cinematic = 0 → flags `1`. Hook `0x120990`: a pan with hold = `0.3071` (`COOP_PAN_HOLD` / `PAN_HOLD` in coop.lua) gets no
  letterbox.
- **Camera (user decision)**: only the game's own camera + one pan to own first unit with AP at crew turn start. Following
  the other player's unit (`SetCameraTargetEntity`) removed: it jumped to the ally while own unit still had an action and
  couldn't be moved. Enemy turn on guest — pan (not follow) to each AI command's actor.
- **Skip button** (`0x1cfc20(ui)` picks mode `[ui+0x28]`: 0 none, 1 cutscene, 2–4 "skip actions" `ui_tactics_skip_actions` —
  move/shot jumps to the end, one game only) in a net game: modes 2–4 → 0. Cutscenes skippable (each has its own). Synced
  skip not done.
- **Jerky aim**: angles sent 25×/s (was 15), shown angle moves 30% per frame toward the received one (`AIM_GLIDE`).
- **Nicks over units**: live 4 s (was 12), Lua re-sets every ~2.5 s.
- **F8** on the host — Steam invite dialog for the lobby (`SteamNetInviteDialog`; needs the Steam overlay on — Shift+Tab).
- **Coop 2.6.0 — where the other player moves**: tactics UI `0x5fe970` every frame with a unit selected calls
  `0x5f9de0(cursor, node, -, -)` (`[ui+0x1b0]` = node under cursor, -1 none; cursor = `[ui+8]+0x330`, `[cursor]` = game):
  node i = entry i (0x48 bytes) of the node vector (see 2.6.2: pointer at `[game+0x1cc8]`), position (2 floats) `+0x24` (as
  path `0x35de50`, `tacticspathvisualizer.cpp`). The hook sends `move ao= x= y=` (host — log, guest — `gmove` to host,
  immediate, unlogged) on cell change, `move ao= off` after 250 ms without a cursor. Selected unit `0x459c40(pts)`, `pts`
  remembered in the `CanSelect` hook. The other game writes `swh2_net_move.txt`, Lua (`C.netMove`) does
  `SpawnEntity("coop_move_N", pos)` — world text "[ nick ]" in owner colour, no fade — and `DestroyEntity` on change/removal
  and on any command of that unit.
- **"Waiting for host" popup on the map** (2.6.0): guest Lua writes `swh2_net_mapwait.txt` on victory, hook `OnEnterMap` in
  `worldmap.lua` (`map_hook.lua`) shows `TutorialPopup("coop_net_wait_host", true)`.
- **Coop 2.6.1 — guest auto-load at start**: if the guest loader put the host save into a slot (session line `slot`),
  `HookMenuUpdate` on the first menu entry (before the first battle) presses Continue on that slot — same path
  `SetProfile 0x561d70` + `LoadingGame 0x5eebe0` as later battles. Steam "Join game" already worked (save taken in menu).

## Sixth human game (2026-11-28, laptop guest) → Coop 2.6.2
Host log `swh2_net_record_user_laptop4_20261128.log`. 2.6.1 auto-load worked. Found:
- **Move preview worked for nobody**: `[game+0x1cc8]` is a pointer TO the node vector (`0x5f9e33`: `r10 = [game+0x1cc8]`,
  `first = [r10]`, `last = [r10+8]`); 2.6.0 read it as the vector itself. Fixed; the game cursor offset
  `[[0xea19d0]+0xc44/0xc48]` added to the position.
- **Host "abandoned the mission" → guest hung**: leaving a mission to the map doesn't go through `0xcd030` (no `hostleft`).
  Now a new host scene without `won` = like `hostleft` (popup, menu after 6 s, then the host's next battle). One popup per scene.
- **Guest thrown into battle and out**: after quitting to the menu the host loaded the same save, whose log byte (9260) was
  before the old `hostleft`; the guest replayed `hostleft` again. Now after its own quit the host requests a save as soon as
  the next battle runs (`[GameState+0xb4]`, checkpoint path) → save byte after `hostleft`.
- Menu pause on auto-load: 0.3 s + 0.2 s instead of 1 + 1.5 s; player input (keys, mouse, gamepad) muted while the dll
  presses "Continue" (`NetBlockInput`, up to 40 s from start, released 0.5 s after the press).

## Record/replay run results (step 3, 2026-11-27)
**Run 1 (west_caribbea_23, 4 turns, BEFORE id counter sync):**
- Actor ids from the save match (41, 42, 157). **Ids of enemies spawned later don't** (209 → 208, 252 → 244, 299/300 →
  295/296): ids come from `0x742db0` = `++[entityManager+0x58]`, `entityManager = world+0x1c48`, and special effects
  (`SpawnSpecialEffect*`) use the same counter → cosmetics shift ids. Main divergence: a melee hit on `209` hit nothing in
  replay, enemy `208` survived and struck. Fix: sync the counter with the RNG (`e=` field).
- **Calling `RequestAction` directly works**: move, shot, door, melee, reload, wait — positions/health match; AP spent, turn ends.
- The game ends the player turn **itself** after the last AP (`end o=player` from `PlayerTurnSimulator`, ~0–90 frames
  after the action). The old replay also sent its own turn end → ended the enemy turn early. Fixed.
- A replayed shot calls `RequestAction(shoot)` **twice** (second from inside the first; manual play — once). Same result,
  ammo may be spent twice — logged with nesting depth `d=` and nested return addresses `bt=`.
- RNG at scripted reinforcements diverges — cosmetics; closed by sync at turn end.
- An enemy turn may be skipped entirely if the faction has no living actors (no `turn navy`) — normal.

**Run 2 (with id counter sync):** reinforcement ids match (123, 175–177). Player commands up to the first enemy turn
identical. **The first AI command diverged**: same actor/action (`enemy_aim`/`shoot`), different angle; RNG differed. AI
orders come from a state machine `aisimulator.cpp` — `RequestOrders` `0x449a30` sets `[ai+0x210] = 1`, step `0x4487b0` runs
every frame while state ≠ 0 (actor `[ai+0x214]`); cosmetics consume RNG between steps, sync was only at turn end. Fix: step
hook, lines `ai … s= a= r=`; replay sets the RNG at each step. **Game crash** ("unexpected exception") near the end: after a
divergence the replay set the id counter back (180 → 174) → new entities got ids of living ones → registry corruption. Now
the counter only grows (`# DIFF: entity counter … ahead`).

**Run 3 (RNG on AI steps):** player auto-action (reload after the last shot, `fl=1`, ~20 frames) was issued twice — now the
game's one is credited. **Id counter still runs ahead** (223 vs 200 next turn): effect counts differ between sync points →
ids are useless as names → **actors by appearance ordinal** (`actor <id> o=<n>`, fields `ao=`/`to=`). **AI diverged although
the RNG at its step matched** — the decision depends on more than RNG (world state/entity order) → **AI only on the "host"**:
replay executes the recorded AI command of this enemy turn, extra local ones dropped. This is the network scheme.

**Run 4:** a player command went into the enemy turn (replay didn't wait for scripted reinforcements) → waiting now counts
Lua commands too (`luaBefore`), timeout 900 frames; actors of one frame numbered by id; a dropped AI command made the AI
recompute forever → when the record has nothing for this turn/actor, the local AI command runs.

**Run 5: 29 checkpoints matched**, the whole first enemy turn = recorded AI commands. Divergence: after the 2nd enemy turn a
third non-Lua reinforcement (`o=other`) came in the record, not in replay. Cause: reinforcement decks
(`missionspawntabledecks.cpp`) are shuffled in the scene ctor `TacticsScene` `0x488bb0` (from `0xc4a92`, on mission
entry/load) with the time-seeded shared RNG. Fix: line `scene r=`, replay sets that RNG before creating the scene (network:
host sends it on mission entry). `o=other` commands now log `bt=`.

**Run 6: reinforcements matched.** New: **some AI moves missing from the record** — AI step present, actor moved, but no
`move` command (actor 47 in enemy turn 1, 123 in 2–3, 242 in 4). The replay's local AI issued `move` via `RequestAction`,
substitution "by command number" shifted (move→aim, aim→shoot, extra shoot) → HP divergence. So there's an AI move path
**bypassing** `RequestAction` (candidates `0x43fb20` → `0x38c2c0`, branches of `0x38c2c0` without `0x38b9b0`) — later solved
by guest AI off. Also: input lock was on during the test → mouse muted on "foreign" bots; now `netTest` disables the lock,
and menu mode persists 0.6 s after closing (UI buttons fire on release).

## Seventh human game (2026-11-28) → Coop 2.6.3 (stand only)
Host log `swh2_net_record_user_laptop5_20261128.log`; reproduced with `nettest net 6 --stand --guest-plays --start <save of
west_caribbea_04 start>` (new option `--start FILE`) — same 5 commands, same state.
- **Move preview**: coordinates correct since 2.6.2, but a WORLDTEXT spawned with `SpawnEntity` isn't drawn, nor
  `SpawnWorldText` on a non-actor. Now anchor `coop_move_anchor` (`<Position/>` + `PointOfInterest hunters_mark_inactive`) —
  pointer over the cell, **visible on stand screenshots**.
- **Camera to the other player's unit**: the game sets it itself — `0x575bc0(camera, kind, entity id, …)` (camera target; also
  Lua `SetCameraTargetEntity`, player turn `0x45a210`/`0x45b690`, AI). Hook: another player's unit id from the crew split →
  skipped (nobody reads the result — all 29 call sites checked). Enemies as before.
- **Guest rejoined — door closed again**: the host only had the mission start save. Now on the guest's `left` the host
  requests a save as soon as the battle runs (`[GameState+0xb4]`).
- **Hang after a cutscene**: not reproduced (after door `hatch1`: camera `fake_water_loot` + dialogue con_02, both units 2 AP,
  nothing holds the turn; new host diagnostic `# quiet 10 s:`). Phase without enemies: no turn end, whole team must go to the
  gather zone (`gather_01`).

## Eighth human game (2026-11-28) → Coop 2.6.4
Host log `swh2_net_record_user_laptop6_20261128.log`.
- **Turn didn't end (no-enemy phase, both 0 AP)**: AP (`[actor+0x90]`) is spent by the turn UI (PlayerTurnSimulator) on a
  player command; a net command goes straight to `RequestAction` and costs nothing. In each game the OTHER player's unit kept
  full AP → the game never ended the turn, and there's no end-turn button in that phase. Now `ApWatch`: the owner game sends
  its units' AP on each change (host — log line `ap ao= v=`, the guest applies it after preceding entries; guest — `gap ao=
  v=` to the host, applied at once), the other game writes `+0x90`. The stand does NOT test this (autoplay bypasses the turn UI).
- **Move marker**: entity sprite (`<Texture>`, parser `0x4bd2b0`) with the game's own move cursor textures — `cursor_target`
  (orange = host colour) / `cursor_target_run` (light blue = guest); `Tint` multiplies (blue on orange → green), not used.
  Stays 1.5 s after the cursor leaves (`MOVE_OFF_MS`). Atlas `Bundle/Core/Atlases/textures-ui-targeting_0.ktx` — BC7
  (glInternalFormat 0x8E8D), Pillow reads it via DDS DX10.

## Ninth human game (2026-11-28) → Coop 2.7.0 (stand: full battle 71/71, 0 DIFF)
Host log `swh2_net_record_user_laptop7_20261128.log`, guest archive `swheist2 coop laptop logs 9.rar`.
- **"Shot — see result" delays**: a live guest no longer waits for camera sequences (`CutsceneHold`): the turn-change camera
  didn't end on the guest without the host's next turn end → `LIVE_CAMERA_MAX` (8 s) 4× per battle, plus 20 frames after each
  camera. Only dialogue holds (Lua: from `StartConversation` while the camera runs — reason `conversation`), max
  `LIVE_TALK_MAX` (30 s).
- **Jerks**: lockstep no longer stops at the last known host step — guest world pace by `lag` (×0.8 at the step, ×1.15 > 12
  steps, ×1.5 > 40, ×3 only > 120 — rejoin); `k` every 3 steps (was 6).
- **Reaper: second shot after a kill lost** — `kill_shot` grants a recast (`GrantActionRecast` 0x390f00: `[action entry +
  0x28]` += n), AP 0 → host `TurnWatch` ended the turn. `HasPoints` = AP > 0 or `0x2bd030(actor) >= 0` (how the game decides
  "actor done", 0x390dd0). Recasts synced in AP lines (`rc=<index>:<n>,…`).
- **AP flickering**: AP lines carry a turn number (`n=` = host log turn ends: host `endsLogged`, guest `EndsPlayed()`); the host
  ignores a previous turn's `gap`.
- **Bar / sub / shops** are tactics scenes (missions with `StartingMode Roaming`); the host "entered a new battle": the guest
  got kicked to the menu and into the bar, was late and missed the real mission. Now a combat mission's Lua `C.Enter` writes
  `swh2_net_combat.txt` (deleted in `HookSceneCreate`); `combatScene` (-1/0/1, "non-combat" after 180 frames). "battle"
  saves, `HELD()`, guest `ready`, "guest out of battle" (`NetIdle`), host save requests — combat scenes only (`battleTick`,
  `NetBattleTick` for nettcp).
- **Self-repair of hangs**: guest replay stuck 60 s with entries ahead (`StuckWatch`) → `Rejoin`: line `wantsave` to the host
  (it saves), the guest takes only a save newer than what it read (`needFrom`), menu → host battle. Hard correction
  (`Resync`) uses the same path.
- **No unit selected at turn start**: `SelectWatch` — own faction's turn, own unit has AP, nothing selected, world quiet 40
  frames → `0x45a770(pts)` (select first available, as the game does at turn start).
- **Phantom pointer**: move marker only for the unit whose turn it is, with AP, quiet world (`MayMove`).
- **Guest pause menu**: hook `0x1bd130` ("System" page) hides "Load checkpoint" `[menu+0xe8]` and "Abandon mission"
  `[menu+0xe0]` (flags +0x2c0 |= 6, `0x7535b0`).
- **Portrait frames**: guest — `party_slot_hover` (light blue; blue × orange `party_slot_selected` gave green). Nick — style
  `CoopOwnerLabelN` (`label_generic_small_drop`: the health bar font has digits only), above the slot
  (`Margins="auto -50 auto auto"`, order left top right bottom).
- **HUD flicker**: status/"whose turn" counters change only if two consecutive reads (0.5 s) agree; `shown` resets with a
  new battle.
- Not done: synced cutscene skip; desync on the wc_23 lift platform.

## Tenth human game (2026-11-29) → Coop 2.8.0
Host log `swh2_net_record_user_laptop10_20261129.log`, guest archive `swheist2 coop laptop logs 10.rar`.
- **Root cause of almost everything**: the paks of both games had Coop 2.6.x Lua while the dll was 2.7.0 (Mods\Coop updated
  by deploy, "Apply to game" not pressed). Old Lua doesn't write `swh2_net_combat.txt` → the host treated the mission as
  non-combat all battle (no `battleTick` → saves marked "map", `HELD`, `SelectWatch`, `StuckWatch` off; old ui.me). Now:
  `C.dllSrc` in coop.lua = dll id at install (`CoopInstall.CoopLua(dllSrc)`), Lua writes it as the 2nd line of the combat
  file; dll compares with `SWH2COOP_SRC` → `# ERROR` + popup `version`. No file but a `# mission script` line after scene
  creation (`NetLogHasFrom(sceneLogAt)`) → combat anyway + same error. The loader (`NetSession.Start`) checks `C.dllSrc` in
  Game.pak against Mods\Coop\swh2coop.dll (`LuaStale`) and Applies itself (`Pipeline.Install` with profile.json) on mismatch.
- **Guest kicked to the menu again and again**: desync after a host shot (an extra enemy 55 died on the guest) → hard
  correction → rejoin. The host save was "map" → `rejoinPending` not set → `ResetForJoin` not called → no host ordinal table
  (`ords`), the guest numbered actors itself (56 = 5 instead of 8) → every correction "actor 56 (ordinal 8) not here" → new
  rejoin. Now: rejoin takes the first save after `needFrom` even without "battle"; no `ords` within 2 s → `rejoin` again,
  table applied when it comes (`ScanActors`); a second desync within 3 min after rejoining → the guest gives up (`gaveUp`: no
  commands, `gend`, `ready`; doesn't select own; line `gaveup` to host; popup `desync_stop` — quit to menu and Continue).
- **Host softlock**: guest in the menu but connected — the host waited for its unit. Now guest units become the host's: at
  `wantsave` (popup `guest_desync`), on `gaveup`, if no `ready` from battle for 30 s (`guest_quiet`, `lastReadyAt`), and if a
  new battle waits for a connected guest > 2 min. HUD: `host_loading` ("{2} is loading the battle, their units are yours"),
  guest `guest_catchup` (> 6 entries ahead) and `guest_desync`.
- **Synced cutscene skip**: the HUD hold button (`0x1cfdb0(ui, dt)`, mode `[ui+0x28]` = 1) sets the "skip requested" byte
  `+0x18` of the sequence simulator state (`[0xd4090([ui+8]) + 0x10]`; `+0x19` = unskippable, `Sequence*` vector at
  `+0/+8`) if the first non-Done (`+0xc` bit 18) sequence is CutsceneSkippable (bit 1). Hook: own skip → host logs `skipcut`,
  guest sends `gskipcut` (host applies at once); the other game sets the same byte while it has a skippable cutscene, within
  10 s. Either skips → both skip. Old `skipcut` lines (guest catch-up) ignored.
- **Logo on auto-load**: input was blocked 40 s from start → logo unskippable. Now on auto-load the dll patches `0x279894`
  itself (like QuickStart), input unblocked once the battle world runs. The host from the Network game window also loads its
  shared slot itself (session line `continue`, `ContinueSlot()`; menu hook installed on the host too).
- **Cell/door highlight flicker at turn start**: the Lua pan to own unit (camera sequence hides HUD and highlight) ran after
  the game's own turn start — removed; unit selection by the game or `SelectWatch`.
- **Diagnostics** (user request: catch any oddity and delay): `# timing:` — frame stall > 250 ms, guest command returned > 700
  ms / not in 3 s, dialogue held replay > 120 frames with host entries queued, rejoin (ms from leaving to battle), catch-up
  after joining, > 1.5 s "own unit ready but nothing selected"; `# stats 60 s:` — fps, longest frame, stall count, guest
  world lag (avg/max steps), command round trip (avg/max ms), replay queue, pending commands, net state.
- **Net game info in the main menu** (bottom left, like the mod list on the right): labels `coop_menu_1..4` in
  `main_menu_start` (`CoopMod.AddMenuInfo`, a space in single-player), the dll writes them from templates `coop_menu_tpl_*`
  ({1} host, {2} guest, {3} slot): title, role and nick, link, shared slot (`MenuInfo` from `NetIdle` and the menu hook; the
  label takes its text when the menu is built).
- **Stand**: in plain `--guest-plays` the host served no save (no `save` line) — guest rejoin hung in the menu. Now `save`
  always; a guest with no known host save (`hostSaveSeen`, `loaderSave`) doesn't go to the menu but gives up at once.
- Not done: waiting point "only by the Wait button" — unclear how the engine counts a gather zone (`OnZoneGathered`) for a
  unit with 0 AP without "Wait" in single-player; risky to change blind.

## Eleventh human game (2026-11-29) → Coop 2.9.0
Host log `swh2_net_record_user_laptop11_20261129.log`, guest archive `swheist2 coop laptop logs 11.rar` (guest log covers the
whole session; the guest just writes fewer lines).
- **"Evacuate now?" on the guest.** Crew turn end: PlayerTurnSimulator update `0x456580` with `[pts+0x34]` = 0 and "turn
  done" `0x484c60` calls `0x45bee0(pts)`: crew at the evac point (`0x3a2ba0(0x4166e0(pts))` and counters `0x3a2c90`: a > 0,
  b >= a) → window `ui_tactics_evacnow` (Yes = evacuate = victory, No = end turn), else `FactionDone`. Hook `0x45bee0`: the
  guest gets no window — popup `coop_net_evac_host` ("host decides"), then the host's `won` or turn end. On the host a net
  turn end (`gend`, `TurnWatch`) at the evac point bypassed the window — now `0x45bee0` itself is called (`EvacInstead`);
  while anyone has AP — nothing.
- **"Guest not responding" on the reward screen**: both games idle there (no `ready`), the host declared the guest gone after
  30 s. Now silent after `won` in this scene's log.
- **Guest stuck in the "old" mission / dropped right after joining.** (1) The host restarted the mission while the guest
  loaded its save: `scene` lines after the save were taken as the guest's scene. (2) Entering from the map gives two `scene`
  lines in a row on the host: the guest took the first and treated the second as "host moved on". Now when joining from a save
  only the scene lines right at the save byte count (the last of them); later ones are the host's next scenes. The "joined
  inside a battle" branch only for the join itself.
- **Kicked during dialogue, then "desync" and the guest alone.** The `ords` table on rejoin was sent only if the host world
  ticked in the last 2 s — it stops in dialogue; plus the player pressed "Continue" before the dll put the new save in the
  slot, an old save loaded without log rebase → corrections "killed" enemies, guest gave up. Now `ords` always in battle;
  during rejoin menu input is muted until the dll's "Continue" (up to 90 s); the guest gives up after the 4th desync in 5 min.
- **Guest sub/bar "freezes", not pulled into the host battle.** Guest's own scene (map, bar, sub, shop — `soloScene`): the
  world held at the host step up to 20 s (`HOLD_MAX`), guest commands went to the host, replay played the host log into it,
  "read" went past the byte of the host's new battle save. Now in an own scene all hooks pass calls through and the host log
  isn't read. A guest can't start its own combat mission: the dll sees the combat file in its own scene → popup
  `coop_net_guest_solo`, menu after 6 s. On the guest's map the day shows "Day N · <host> picks missions", the button "(only
  <host>)" (game texts `ui_worldmap_gameday` / `ui_worldmap_start_encounter`, templates `coop_gtpl_*`, guest only).
- **Host quit the game between missions — guest got nothing.** `WatchOther` works only in tactics; now `NetIdle` out of
  battle: no link 15 s → guest to the main menu ("link lost"), the host's next battle by itself.
- **One-unit missions**: the host gets popup `coop_net_solo_pick`, **F7** before the crew's first action gives the unit to
  the guest (again — back). `ownerSwap` flips the split (`SLOT_OWNER`), line `swap N` in the host log (repeated on `rejoin`),
  guest popup `coop_net_solo_you`; Lua reads `swh2_net_swap.txt` (host: "<mission> N", guest: "* N"). The game's yes/no
  window (`YesNoPopup`) is unusable: the binding queues the window (`0x473c00`) and returns 0 at once.
- **Camera during the other player's attacks**: while the other player's unit command runs (`otherActing`), camera target
  `0x575bc0` is set only on own units (shot/melee pointed the camera at target and bullet).
- **Guest lost the HUD in enemy turns, camera lagged**: the Lua pan (`CameraPanToEntity`) is a camera sequence that hides the
  HUD; on the host the AI sets the camera target. Now the guest does what the order executor `0x43c218` does:
  `0x575bc0(0x134440([pts+8]), 2, id, &0, 0, 0, -1.0f)` (`CameraToActor`; Lua pan as fallback).
- **Facing in aim display**: direction = `(x, y)` at `+0x18` of the body component (storage `0xd2580`, as
  `GetEntityDirection` reads); aim lines carry `d=1/-1`, the other game turns the unit before setting angles.
- **Sight line disabled for the rest of the game** after one fault (`0x124add`, address 0x80) — now only for that aim, fully
  after 12 faults.
- **Synced cutscene skip didn't fire**: the other's skip was set only inside the skip button update (`0x1cfdb0`) and within 10
  s of the host line. Now on the guest `skipcut` is tied to its log position (skip when replay reaches that line — dialogue
  holds replay, so it's the same cutscene; 15 s for it to appear) and applied every game frame (`SkipWatch` from
  `HookGameUpdate`, HUD from `HookSkipMode`).
- **Cell highlight flicker at turn start and when a host unit ends its turn**: coincides with the "whose turn" counter change.
  Now the counter changes at once on faction change and stays the whole crew turn (cause unconfirmed; alternative — `ap` lines).
- **Doors**: after a net door/lever command, once quiet, the selected own unit in move mode (`[pts+0x30]` < 0) gets the same
  reset as on selection, `0x458e20(pts, -1, 0)` (`PathRefresh`) — so the move zone recomputes with the door open (a guess).
- **Click → move latency**: when the next entry is the guest's own command returned from the host, the guest world runs to
  its step at catch-up speed (×3).
- Not done: Reaper after a kill (recast without "cancel", 1-AP move visible) — PTS picks the recast itself (`0x456580`:
  `RecastIndex` → `0x45ad80`), but not after a net command; broken walk animation on the guest; host crash "near the end of
  the second mission" not in the logs; `CrashDumps` 02:49 and 07:34 — game exit, fault in unloaded Steam `crashhandler64.dll`.

## Game with a friend over the net (2026-11-29) → Coop 2.10.0
Host log `swh2_net_record_user_friend1_20261129.log`; no guest log (friend couldn't send it) — hence half the changes.
- **Host and guest controlled the guest's unit at once.** The guest dropped (`the connection to the guest is gone`), the
  host played its units; the guest came back (`guest is back`) but the host still had the guest's unit selected. Now the
  host's `SelectWatch` with a guest unit selected (not `Mine`) selects its own (`0x45a770`), and host player commands for a
  returned guest's units (`fl=0`) are dropped in `HookRequestAction` (auto `fl=1` aren't).
- **Guest didn't return after a defeat.** Host: `mission over: crew lost` → "Restart" → two `scene` lines, the new battle
  waits for the guest. The guest sent `rejoin` twice, `gap` from battle, but never `ready`. Analysis (from code): a restart
  writes no save, and a guest in the menu after leaving a battle (`leftMid`) takes ANY host save — the lost battle's last
  autosave; it played up to the restart's `scene` lines, then `HostMovedOn` → "host left without victory" → menu again.
  Now: (1) the host in `HookSceneCreate` after a battle without `won` requests a save once the new battle runs
  (`saveAfterCheckpoint`); (2) the guest in the "host left without victory" branch sets `needFrom` = byte after that scene's
  line (`sceneByte[]`) and `rejoinAskedAt` (menu input waits for the dll's "Continue"); (3) a guest whose battle was lost
  (`# mission over: crew lost` in its log for this scene) won't take older saves either. Also: `NetLogHasFrom("\nwon\n")`
  never matched — Lua writes in text mode (CRLF); now `"\nwon\r\n"`.
- **Guest log at the host.** The guest game reads its log (`swh2_net_replayed.log`) several times a second and sends `# …`
  (and Lua) and `scene …` lines to the host: `glog <guest time> <line>`; queued while offline (file offset), sent after
  reconnect. The host net thread (`nettcp.c Queue`) writes them to `swh2_net_guest.log` (previous —
  `swh2_net_guest.prev.log`), not into the host log. At the start — guest loader lines (`swh2_coop_join.log` if < 30 min:
  `# loader: …`). Guest state `gstate <battle|catchup|desync|menu|rejoin|map|base|loading>` — on change and after each
  reconnect; the host logs `# the guest's game: …` and shows HUD `host_menu` ("guest in main menu, their units are yours")
  and `host_lost`. The guest logs failed connects (`# net: can't reach the host … socket error N`).
- **`getstatus`** (nettcp.c, like `getinfo`): `status place=<menu|map|battle|base|loading> guest=<none|on|in>
  mission=<script> name=<nick>`, filled by `StateWatch` twice a second. The guest loader asks `getinfo` first (an old dll
  would take an unknown first line for a guest and drop the real one), `getstatus` only with the same dll.
- **Loader:** host state line under the address (poll every 3 s: unreachable / menu / map / battle — can join / another
  player present); guest join — `JoinForm` window with steps and auto-retry every 5 s while the host is unreachable
  (`HostUnreachableException`), after launch waits for `guest=on|in` at the host up to 3 min; button **Collect logs**
  (`LogCollector`: `swh2_*.log|txt` of the data folder and `instance*`, except `*_user_*`, + loader profile/state + summary)
  → zip on the desktop, Explorer with the file selected.
- **"Guest" instead of the nick above portraits.** Label `coop_owner_label_N` (`#coop_owner_N`) text is read when the
  portrait is built — at battle start, often before the guest's `hello`. Now `PaintSlot` sets the nick via `Label::SetText
  0x747ff0`, `ApplyNames` in battle repaints slots; the slot list resets with each scene.
- **Guest doesn't sit in the menu** (user: "keep trying to connect; if the host closed the game — close"). Connect retries
  every 0.5 s anyway. A host whose game restarted now answers `resume` past its log end with `newlog` (used to close
  silently); the guest (`GuestHostWatch`) writes session `join <addr>` + `guestslot <slot>` + `name` and restarts its game —
  new guest, save taken in the menu (as via Steam). Steam guest: popup "join again from Steam friends" and exit (host lobby
  is new). Nothing from the host for 3 min (5 if never) — no bytes, no `getsave` answer, no connection lasting > 5 s
  (`NetTcpHostHeard`; the Steam bridge accepts locally without a host) — popup "host's game closed" for 12 s and exit.

## Coop 2.10.1 (2026-11-29): dialogue line by line, guest camera
First session where the guest log reached the host by itself (`swh2_net_guest.log`).
- **"Synced cutscene skip doesn't work".** In a session with dialogue (33 s on the guest) neither game logged `skipcut` /
  `gskipcut`: players clicked through lines instead of holding skip — each game went at its player's pace. Exe: HUD button
  `0x1cf520` (mode 1 — hold → byte `+0x18` of the sequence state; mode 2 — `RequestSkip 0x57bf60(seq)`: `seq+0x44` = 1 if
  flags & 0xa). Dialogue: `SequenceConversation` (vtable `0xb802b0`, GetName = vtable[1]; first non-Done sequence,
  `0x12ca50`), ConversationSimulator update `0x12bab0`: byte `+0x18` or `seq+0x44` → `seq+0x90` = 1 ("next") and close; line
  state machine `0x12d000`: `+0x68` state (2 = line shown, waiting; 3 → 4 → `+0x88`++ → 1), `+0x88` line number, `+0x80`
  dialogue (nodes vector `[+0xa0, +0xa8)`). Now `ConvWatch` (every frame, `HookGameUpdate`): a line this game passed goes to
  the other — `conv <n> <lines> <number>` in the host log / `gconv` from the guest (n = n-th dialogue of the scene, 9999 =
  ended); the other sets `+0x90` on the waiting line until it catches up. Anyone clicks — both advance. Holding skip — `skipcut`.
- **Guest camera jerks when its own unit moves.** The turn code points the camera at the unit on click (`0x575bc0` from
  `0x45b690` / `0x456580`), but the unit moves only when the command returns from the host: camera jumped to a standing unit,
  then again. Now on the guest a turn-code (`OriginOf` = player) camera target on own unit while a command is in flight
  (`pending`) is deferred and run in the frame the returned command (`by=guest`) starts (`CamDeferRun`; after 3 s anyway).

## Coop 2.11.0 (2026-11-29): internet connection without manual setup
- `Connectivity.cs`: UPnP IGD without libraries — SSDP M-SEARCH from each IPv4 interface with a gateway (and directly to the
  gateway), device description → WANIPConnection/WANPPPConnection service, SOAP `GetExternalIPAddress` / `AddPortMapping`
  (12 h lease; 725 → permanent; 718 → whose mapping via `GetSpecificPortMappingEntry`, own — delete and re-add) /
  `DeletePortMapping` (714 = nothing to close). Router external address private/100.64/10 → CGNAT or double router: forwarding
  is useless, the window suggests Steam/VPN. No third-party IP services.
- Firewall: `HNetCfg.FwPolicy2` (read without admin) — inbound rules for the game exe (TCP/any, current profile); "Allow in
  firewall…" — `netsh` via UAC: delete inbound rules for the exe (a block from "Cancel" in the Windows prompt) and add an allow
  rule for all profiles. Third-party firewalls/AV invisible.
- `NetPlayForm` (host): UPnP checkbox (profile `upnp=1`), port state + "Copy address", firewall state; the port opens when the
  window shows, on port change and before start. CLI: `swh2 nettest port [PORT] [--close | --force]`.
- Verified on the user's PC (TP-Link Archer C64): open/repeat/close work; router WAN 10.162.74.218 — CGNAT, so direct TCP to
  the user's host is impossible — Steam or VPN only. Firewall UAC branch untested (user's firewall is off).

## Coop 2.12.0 (2026-11-29): guest world pace, camera, jerk and animation diagnostics
Complaints after the friend game (guest log 11:57–12:09, guest lag 6–9 steps avg): camera jerk at the start of own movement
and again right after; grenade — camera jerks toward it and stops; own attack — camera jerks to the enemy; enemy jumps to
its final cell at the end of a move; own unit's animation sometimes breaks on the guest (after an attack).
- **Pace** (`HookWorldUpdate`): a frame of 0.85–1.15 steps = exactly one step (60 Hz frame time jitter gave 0 or 2 steps).
  While an action runs (`Busy`) the guest world goes ×1 (×1.25 only if behind by more than cushion + 40); lag is absorbed
  while the world idles (×1.5 / ×0.5 around cushion `lagWant`). Cushion: 6 steps, +2 (up to 18) each time the world stopped
  at the host step, −1 after a minute without (`# pace:`). ×3 to own returned command only when nothing moves.
- **World time** (`WorldDt.time`) — own counter `worldClock`, never backwards: `Pump` on "world steps: … counted from here"
  rewinds the lockstep count (up to 178 steps = 3 s), and world time rewound with it (suspected cause of broken animations).
- **Own command camera**: the deferred camera target (`camDefer`) is now set BEFORE the returned command starts (as in the
  game: click, then action); it used to be after, overriding the action's own targets (grenade, shot enemy).
- **Diagnostics** (both games, `#` lines reach the host in `swh2_net_guest.log`):
  - `# cam f= w= <target|pan|target(host AI)|target(deferred)> k= id= own= from=<call RVA> … -> pass|defer|other|acting|deferred-run`;
  - `# motion f=a-b: an action, N frames: x of 0 steps, y of 2+, held, off x1; camera jerks …; lag …, cushion` per action;
    `# jerk f= …: camera <view width fraction> …; frames: <steps>:<dx>,<dy> …` — camera speed jump (world view
    `world+0x1c34`, the one `0x57c4d0` culls by), with the last 12 frames;
  - `swh2_net_motion.log` — per frame (steps, hold, pace, lag, action, camera), local only (in "Collect logs");
  - `# anim f= w= id= own= L<layer> <old> -> <new>` — crew animation state changes: hook `0x564bc0(sim, component)`
    (component update in AnimationSimulator 0x564530): `[component]` → `{int entity id}`, layers = vector
    `[component+0x98, +0xa0)` of 0x18, `[layer]` = machine, `[machine+8]` = current state; state strings at `+0x48`, `+0x88`,
    `+0xa8` (MSVC std::string; only some have names: `Idle`, `Talk`, `MeleeIdle|HitIdle`, `BehindCover`), `@<offset>` from
    `[machine]` to tell unnamed ones apart. Compare host and guest lines per unit.
- Stand (`--ai --guest-plays`): DIFF "the turn the host ended never began here" and spawn waits occur with the old dll too —
  an AI-crew mode quirk, the guest lags 1000+ steps there, so smoothness can't be judged on the stand.

## Twelfth human game (2026-11-30, laptop guest) → Coop 2.13.0
Host log `swh2_net_record_user_laptop12_20261130.log`, guest log (arrived by itself) `swh2_net_guest_laptop12_20261130.log`,
host per-frame log `swh2_net_motion_host_laptop12.log` (all in the host data folder).
- **Guest camera jerks at the start and end of movement.** Camera update (camerasimulator.cpp, `0x5731b0(camera =
  [world+0x330], WorldDt*)`: targets at `camera+0xa4`, scripted pans) is called inside the world update `0x480a10` with the
  step's unscaled dt — the camera moved as many times per frame as the world stepped. The guest world does 0/2/3 steps to
  follow the host: ×3 before its own returned command (move start), ×1.5 after an action (end) — `# jerk … pace 3.00 …
  3:-6,5 3:-18,15`. Now (both games, net battle) hook `0x5731b0` does nothing inside netplay steps (remembers the camera), and
  after the frame's steps the camera updates once with frame time. Units still move in steps; camera smoothing hides it.
  Unverified: scripted pan timing now by frame time, not steps (same for the host at 60 Hz).
- **Guest hung, then "desync"** (wc_23): after the crew turn end the host triggered reinforcements (`OnCounterChanged` of
  timer `survive` → `TriggerReinforcements`, actors 508/509, Lua moves), the guest had none: replay waited for Lua commands
  (`script 6/12`) 900 frames, then "2 actors gone" → rejoin (worked). This time the guest's `o=other` turn end was done by
  `FinishFaction`. Cause not found — the guest sent only `#` lines. Now the guest also sends `cmd`/`end`/`turn`/`spawn`/`actor`,
  and the live guest's Lua command wait is 5 s instead of 15.
- **The other player's sight line disappeared.** `TraceSystem` was looked up once per game — after a rejoin/next mission the
  trace was built with the old world: faults `0x124add`/`0x28f8cd`, after 12 — lines off for good. Now it, `aimUi`, aims and
  the fault counter reset on every scene.
- **Synced cutscene skip.** The guest logged nothing about skips all session: `SkipWatch` and `ConvWatch` are silent without
  `skipUi`, set only by the HUD skip button update; a guest joining from a save straight into the mission's opening dialogue
  didn't have it yet. The HUD world (`[ui+8]`) is the same system container as `[sim+8]` (`0xd4090` and `FactionDoneObject`
  index one table) — now without HUD this scene's battle is used (`mainSimScene`). The host skip "gate": was only
  `scriptPos >= skipPendingAt`, now also when a cutscene runs and only Lua/game entries remain before `skipcut` (the game gives
  those itself, the cutscene holds replay). After 2.5 s without skipping the guest logs `# the host's cutscene skip waits: …`.
- **Reaper: could move after a kill.** PTS `0x456580` picks the recast itself: unit selected and idle (`[a+0x1b4]<0`,
  `[a+0x1d8]=0`), no mode (`[pts+0x30]<0`), `RecastIndex>=0` → `0x459ec0` (allowed) → `0x38ee50` (`0xd50d0([pts+8])`, flag 1;
  yes = skip → `PtsWait`) → `0x45ad80(pts, index, 0)` (recast aim with "cancel"). With `RecastIndex<0` — move cursor
  `0x458680`. Via the guest's `gap` the recast (`rc=4:1`) appears only after AP 0. Now `RecastWatch`: own selected unit idle
  12 frames with a recast, no AP, wrong mode → same checks and `0x45ad80`; log `# recast: …` with PTS mode and flags.
- **Weapon lowers between attack click and shot (guest).** PTS leaves aim mode right after the click (`0x458e20(pts,-1,0)`
  after RequestAction), the shot starts when the command returns. Now for own `shoot`/`shot` with an angle the `aim` pose and
  angles (`+0xe0/+0xe4`) are held while in flight and released right after the returned command
  (`OwnAimHold`/`OwnAimWatch`/`OwnAimRelease`). Grenade untouched (own weapon).
- Not done: the other player's grenade shows with the main weapon (action weapon not sent); move start delay (cushion
  `lagWant` up to 18 steps + catch-up) — with the camera decoupled from steps the world could speed up more while idle.

## Coop 2.13.1 (2026-11-30): netplay.c split, no behaviour change
- `native/netplay.c` (6.2k lines) split by topic into `native/netplay/01_state.c` … `13_install.c` (177–662 lines each),
  `#include`d by netplay.c in the original order — still one translation unit, statics unchanged. Proof: `cl /EP` output
  of netplay.c before/after identical (53814 non-blank lines). `srcid.ps1` hashes the parts too (dll source id changed →
  version bump so host and guest builds match). Offline tests pass; stand `--guest-plays`: guest 0 DIFF / 0 errors
  (facing at #4 as before).

## Thirteenth human game (2026-11-30, laptop guest) → Coop 2.13.2
Host log `swh2_net_record_user_laptop13_20261130.log`, guest log `swh2_net_guest_laptop13_20261130.log`, host motion
`swh2_net_motion_host_laptop13.log` (host data folder). Camera jerks gone (user). Weapon still lowers before the guest's shot.
- **Dialogue lines could not be clicked on at all (both games), skip didn't work.** Skip button mode (`0x1cfc20`): 1 = hold
  skips a CutsceneSkippable (flags bit 1) sequence; **2 = press → `RequestSkip 0x57bf60` on the first not-done sequence
  with flags bit 3 — the dialogue "next line"** (`0x1cf520`); 3/4 = skip actions. `HookSkipMode` zeroed 2..4 since the
  first net version, so in a net game lines only went on by their own timers. Now mode 2 stays when the first sequence is
  `SequenceConversation` (`ConvWatch` syncs the line), still 0 for camera pans; 3/4 → 0. Mode-1 skips did sync this game
  (`the guest skipped the cutscene: skipped here too`).
- **"Guest crashed during an attack"** = automatic rejoin: guest's Reaper shot (host cmd 160, `by=guest`) killed actor 1541
  on the guest but 1425 (+ damage to 1542) on the host → `FIX 69: actor 1541 not here` → rejoin (10 s). Entity counter
  already differed before (warcry: host e=1567, guest e=1574). Cause of the different bullet path not found; suspect the
  guest-only aim pose/angle hold (`OwnAimWatch` writes `+0xe0/+0xe4` and the `aim` input on the guest's world only).
  Stand run 1 after the fix also had a guest divergence (actor 41 gone, FIX 18), run 2 guest 0 DIFF.

## Coop 2.13.3 (2026-11-30): own aim kept by the game, not by a pose hold
- `OwnAimHold`/`OwnAimWatch` (guest wrote `aim` input + `+0xe0/+0xe4` on its own world only) removed: didn't stop the
  weapon lowering and is the suspect for test 13's different bullet path. Now the guest's PTS stays in aim mode: hook on
  `0x458e20(pts, index, keep)` (PtsPickAction; called with -1 right after RequestAction in `0x4595c0`/`0x4597c0`/`0x459a10`)
  swallows that call in the frame an own type-3 command was sent, and runs it right after the returned command's
  RequestAction (as on one PC); dropped command / 600 frames → run anyway. Aim lines to the host paused meanwhile. World
  untouched. Stand `--guest-plays`: guest 0 DIFF (the AI guest doesn't use the PTS, so the hold itself is untested).

## Fourteenth human game (2026-11-30, laptop guest) → Coop 2.13.4: dialogue sync rebuilt
Host log 13:01 (opening dialogue of wc_23 stuck ~5 min on both, then 1/4/5/6/end within seconds).
- **Cause**: `ConvWatch` "followed" the other player by setting `seq+0x90` — that is the conversation SKIP flag (`0x12bab0`
  sets it from the skip button; any state ends the whole conversation), and only at state 2. Lines wait for input in
  state 3, so the follower never moved (or skipped everything). Conversation state machine (`0x12d000`): 1 next node,
  2 shown (`0x12de70` → 3 once typed / `+0x90`), 3 waiting: `0x12da30` ends a Say once `+0x98` is set and the UI is idle
  (`0x15a100`), 4 → `+0x88`++. A press in the dialogue box (Space/Return/A = `menu_accept`, left click = `mouse_primary`,
  ConversationUI `0x15a424`) calls `0x134d20(cb, &choice)`: -1 → `+0x94` = -1, `+0x98` = 1; -2 → `+0x90` (skip all).
- **Now**: each game counts presses that ended a waiting line (state 3 left with `+0x98`), tells when ahead
  (`conv <n> <presses>`, `gconv`; 9999 = ended); the other sets `+0x94=-1, +0x98=1` on its waiting line until even.
  `# conv state` diagnostic line per change. Stand with real PostMessage input (`--no-talk-keys`, `tools/nettest_keys.ps1`):
  host Space/click → guest follows line by line; guest Space → host follows; hold C on either → both skip (skipcut /
  `cutscene skipped: the other player skipped it`, or presses through on 9999).
- Stand findings: the autopilot drops all OS mouse events in test runs (so earlier stand clicks proved nothing).

## Fifteenth human game (2026-11-30, laptop guest) → Coop 2.13.5: presses counted at the source
Host log 13:35 (`swh2_net_record.log` of that time, not kept). "Lines reach the client late; the captain's lines never
showed on the client; the dialogue hung before them."
- The host missed one press: line 1/8 → Jump into the captain's 2-line sub-conversation clears `+0x98` before
  `ConvWatch` saw state 3 left, so 2.13.4's "state 3 left with `+0x98`" counted nothing — the guest stayed one press
  behind (late), and the next press made it skip the captain's line in 1 frame.
- Now own presses are counted in a hook on the UI's continue `0x134d20(cb, &choice)` (choice -1, current sequence via
  `0x12ca50([cb+8])` in state 3 on a ConversationSpeak node — RTTI name from vtable[-1] COL); the follower presses only
  Speak nodes (Wait nodes end by timer on both). Stand with real Space presses (`tools/nettest_keys.ps1`), both
  directions: 7 presses each side, captain's line shown on both, lines change within a few frames.

## Sixteenth human game (2026-11-30, laptop guest) → Coop 2.13.6: follower answers through the dialogue UI
"No delays now, but the captain's lines never showed on the guest; it stopped on the enemy's last line." Logs: the guest's
conversation state went through every line in step with the host — only its dialogue box stayed. The follower set
`+0x94/+0x98` directly; the UI's one-shot answer callback (ui+0xb8, `[ui+0xf0]` set) was never taken, so the next
speaker's box didn't open. Now the follower calls the UI's own answer `0x15cac0(ui, -1)` (ui = `[[world+0x468]+0x20]`,
world from `HookWorldUpdate`), which calls `0x134d20` (counted by the hook); direct flags only after 120 frames without
a callback (logged). Stand: host and guest boxes identical at the sub-conversation line and the last line; regular
`--guest-plays` run guest 0 DIFF.

## Seventeenth human game (2026-11-30, laptop guest) → Coop 2.13.7
Logs `swh2_net_record_user_laptop17_20261130.log`, `swh2_net_guest_laptop17_20261130.log`, motion `swh2_net_motion_host_laptop17.log`.
Camera fine (user). Mission 1 dialogue sync worked.
- **Mission 2: guest stuck on its first dialogue.** The guest joined from the host's save written at the first turn
  start (after the opening dialogue), so its conversation 1 was the host's 2 — it waited for "conv 1" presses for ever,
  the dialogue hold timed out after 1800 frames and the guest's turn count ran one ahead (`gap … n=35` ignored by the
  host at 34 → host saw 47:2 AP: the "wait at the wait point does nothing" report). Now the host logs
  `convbase <finished conversations>` on the guest's joined/rejoin; the guest counts from there (`ConvBase`).
- **Guest enters mission 2 only after the opening dialogue.** Not fixed: a battle save exists only from the first turn
  start. Needs the guest to start the host's mission from its own map (no RE yet) or a forced save before the intro.
- **Reaper: after the recast shot, aim mode with only "cancel".** `RecastWatch` re-picked the recast (still reads
  uses 1) — now once per crewmate and turn.
- **Weapon still lowered for a frame** (anim 103dc8 → 102948 → 103dc8 one frame after the send). Besides
  `0x458e20(-1)` the request functions reset 0x30 bytes at +0x104 of system `0x134440([pts+8])` (aim input?). Now those
  bytes are kept from before the send while the shot is in flight, the reset values put back at release; logged
  `# own aim: aim mode kept … (input reset undone / unchanged / system not found)`. Unverified guess.
- **Evacuation on the guest: no notice.** The guest's own turn end (gend) at an evac point bypassed `HookPlayerTurnOver`;
  now it shows `evac_host` too. Crouch/button visuals not addressed.
- Stand `--guest-plays`: guest 0 DIFF / 0 errors.

## Eighteenth human game (2026-11-30, laptop guest) → Coop 2.13.8: guest ends a turn only once that faction's is on
Logs `swh2_net_record_user_laptop18_20261130.log`, `swh2_net_guest_laptop18_20261130.log`. One desync (rejoin worked).
- Same as test 12: the guest's gend ended the crew turn, the host's enemy turn ended in the same frame (end 31/32,
  f=6467), then the host's Lua brought reinforcements (cmds 33–38). The guest replayed end 31, forced end 32 45 frames
  later (FinishFaction) — likely during its turn banner, before the enemy turn had begun — its next turn never began,
  no Lua spawn (`waited … script 6/12`), actors 364/365 missing → rejoin. The aicrew-only rule "a host turn end only
  once that faction's turn is on here" (`fa=` in the end line) now holds for every guest; the host always logs `fa=`.
  FinishFaction line shows both factions. Stand `--guest-plays`: guest 0 DIFF. Unverified that the banner was the cause.

## Coop 2.14.0 — P1 shared campaign save (2026-11-30, stand only)
- Guest copies every new host save into its co-op slot (`getsave 2`, `14_campaign.c`), own saving off (`0xea27f1`),
  side file `<slot>.coop.txt`. Stand `nettest_stand.sh 6 --guest-plays --win 20 --map-quit --after 40 --names Hosty,Guesty`:
  0 DIFF, host's post-mission map save (18:04:07) in the guest slot 4 s later, byte-identical, side files agree.
- Not tested: role swap (guest hosts its copy: same campaign id), 2 missions in a row, real players.

## Coop 2.14.1 — P0.5 call probe (2026-11-30, stand)
- `netplay/15_probe.c` + `tools/re/probe_list.py`: 33 functions hooked on GOG, all hooked. Run
  `nettest_stand.sh 6 --guest-plays --win 20 --map-quit --after 40`: host and guest logs have identical call counts
  (QuestRewards 7, master loot 1, vendor buyback 8, persistent load 2). Conclusion → MULTIPLAYER_MAP.md P0.5 / revised P4.

## Coop 2.14.2 — P0.1/P0.2 map state probe (2026-11-30, stand)
- `netplay/16_map_probe.c`; nettest `--map-quit --win` presses Return 6x (real loot added a screen: 4 left the host on it).
- Stand run 2: both on the map; dumps 1 and 2 (10 s apart) identical host vs guest and to each other (121 entities).
  Idle map: no movement, EnemySim/MoveSim 0 calls. Run 1 (map not reached): host called GiveLoot + GiveMoney once from
  master loot give — first real swag seen; run 2 did not (loot is random per run).

## Coop 2.15.0 — P2 map follow as a feature + guest sailing muted (2026-11-30, stand)
- Map hook always in (netplay on); guest follows `mapsnap`, its sailing input muted (`NetMapFollow` / `MapSailing`).
- Autopilot Return/Space/Esc now close the dll's popup state like real presses (were invisible to `PopupKey`, so the
  "waiting for host" popup kept the mute off). `nettest --sail`: guest closes that popup, then holds A, W, Shift.
- Stand `nettest_stand.sh 6 --guest-plays --win 20 --map-quit --sail --after 90`: runs 2-6, 0 DIFF; run 6 mute on, guest
  sub on the host's path despite its own keys (update moved ≈ |v|·dt as without input), final positions equal. Run 1:
  neither reached the map (stuck on reward screens; flake, not reproduced).

## Coop 2.17.0 — P2 step 3 map spawns/despawns + depth mirrored (2026-11-30, stand)
- `netplay/20_map_spawn.c`: guest maps host ids to own ids, spawns / adopts on `mapnew`, destroys on `mapgone`, orphan
  cleanup, depth via SetEntityDepth; `mapsnap` gets `d=` / `day=`. Host self-test spawn/depth/destroy with the probe on.
- Stand `nettest_stand.sh 6 --guest-plays --win 20 --map-quit --sail --after 90`: 0 DIFF; guest made 2, destroyed 2,
  depth set 1, 0 missing/nodef/failed, final actor sums equal. Autopilot E did not change the sub's depth (start area).

## Coop 2.18.0 — P3 step 1 mission start from the map together (2026-12-01, stand)
- Host `mapmission` at `0xc97f0`, guest emits the same request (`0x13bc10`) and takes the host's scene lines (mapJoin).
- 1st try: both games crashed (heap corruption 0xc0000374): request strings in a static buffer, the game moves/frees
  them -> strings from the game's operator new.
- `--map-missions 3`: map mission 1 clean (same scene RNG, conv sync from line 1); after `won` the host's base scene
  save counted as a battle save -> guest went to the menu + rejoin. Fixed (NetBattleTick 0 after `won`).
- `--map-missions 2`: both missions entered from the map, 0 DIFF, no menu trip. Deployed crew differs in mission 2
  (user saw it; checkpoint health 17 vs 20) — open, see MULTIPLAYER_MAP.md P3.

## Coop 2.18.1 (2026-12-01, human game west_caribbea_04)
Guest never fired `OnZoneGathered(gather_01)`: the game checks gather zones only at the tail of the crew turn-over
`0x45bee0` (`0x3a3000(0x4166e0(pts))`, after FactionDone); the guest ends the host's crew turn by FactionDone directly. Host went to the next room
(conv 3, crew teleported), guest stayed (DIFF "turn the host ended never began here", FIX teleports every turn, dialogues late).
Fix: `GuestGatherCheck` (09_watch.c) after a replayed crew-faction FactionDone outside `0x45bee0`. Untested in game; look for
`# gather zones checked` in the guest log right after the wait.

## Coop 2.18.2 (2026-12-01, stand --map-missions 2)
Guest deployed mission 1's crew on map mission 2: the selection vector `[state+0xa0]+0x5a0` persists and only the
loadout sets it. `mapmission` now carries the host's crew; guest assigns it before the start. Stand: both missions host
and guest `# crew deploy` equal (2nd: crow,adventure_boy), 0 DIFF. Not yet tested by humans.

## Coop 2.18.3 (2026-12-01, stand --map-missions 3) — P3 map gate passed
The autopilot's `over` matched mission 1's `# mission over` on every later visit (NetLogHas); now `NetLogTake` needs a new
occurrence, so the return screens of map missions 2 and 3 are skipped at the right time. `--map-missions` sent `win` as soon
as the guest was in a mission: the host could still be loading, and CheatMenu expires commands after 10 s, so mission 2 got
no win and the run idled. The win now waits for both the guest's `runs here` line and the host's `# mission script`, and is
resent every 8 s while that mission has no `# mission over`. Stand `--map-missions 3 --win 20 --start
map_dive_endgame.dat`: map → mission → map ×3 on both, 0 DIFF, 7 identical checkpoints, the guest's crew = the host's every
mission (3rd: empty → both filled from the roster), the conversation synced from line 1, no menu trip. Defeat / restart /
abandon from the map are not stand-tested yet.

## Coop 2.19.0 (2026-12-05, stand --map-missions 2) — P4 step 1 map digest
Host logs `mapdigest day= money= crew=` every 2 s on the map; guest compares. Crew names read with the wrong std::string
layout at first (pointer taken from +0x18 = capacity) — now `MissionStr`. A first version counted map actors: 420/421 on
the host from live spawns, dropped. Stand: both map visits `# map digest equal: day=5 money=2789 crew=10:05b539c3`, 0 DIFF,
5 checkpoints identical. No resync on DIFF yet.

## 2026-12-05 human play test (host+guest on the map, Coop ~2.20.0, user report; most is P2-P4 map sync, not P5)
- Guest connecting while host is in a mission: game crash.
- Host dives: guest screen flickers badly. Guest boat jerks while moving.
- Loot crate visible on guest; host picks it up, nothing happens on guest. Rocket turrets attack on host, nothing on guest.
- Guest dropped to main menu mid-map; manual rejoin loads onto the sub, movable, all animations frozen.
- Guest starts mission from map: loadout window opens, can't start; host sees nothing.
- Mission start: cutscene skip by host not applied on guest; host gets "guest back in battle" notice though guest never left.
- Melee dash ability and "word master" ability do not replay on guest (unseen abilities).
- Guest leaving mission to world map: dropped to main menu and stuck, "start" button unusable, no manual connect.
- Shop: guest purchases do nothing (money not taken); host purchases take money, guest not updated. After shop guest looks disconnected, frozen on sub; other shops/missions on host have no effect on it.

### Triage of the 2026-12-05 logs (host + guest zip) -> Coop 2.20.1
- Guest logs cover only the last run (replay/replayed/join overwritten on each game start); the first crash (bug "join while host in mission", dll restart 20:58:14 guest clock) left no text. Mid-mission join logs `# ERROR: joined inside the host's mission, but no actor table from the host yet: asked again` (recovered).
- Shop: every guest buy refused `gopfail n bad price/count` - vendor utility entries carry count 0 (host's own `op 1 buy 2 utility_knuckle_02 500 0 0` too). Fixed: host accepts count 0.
- Host ops (`op n`) reaching the guest while it is in a shop/bar scene were dropped ("arrived off the map") -> later DIFF -> rejoin via main menu. Fixed: held, run on the next map frame (dropped on a replay rebase).
- "Guest dropped to main menu mid-map" = P4 resync: money-only DIFF (host +20, likely map loot) -> `Rejoin`; it re-fired after the rejoin. Fixed: money-only DIFF -> guest SetMoney 0x1421d0 to the host's value, no rejoin (the `money <delta>` probe self-test no longer triggers a rejoin).
- "Host gets 'guest back in battle'" = guest was in rejoin state since that DIFF.
- "Guest leaves mission -> main menu" = host_left (host left its battle first) forces the guest to the menu by design.
- No log evidence for: dive flicker (mapsnap positions smooth, <= 76 units), turrets/crates on guest map, frozen sub animations (solo scene, netplay stands aside), guest-initiated map mission, host cutscene skip on guest, dash / word master (no such cmd lines in the last run).
- Bar mission entry: `# ERROR: conversation sync faulted: off for this scene` (both).

## Human game logs2 (2026-12-05, guest-side archives) → Coop 2.20.2
- Guest stuck in main menu after a battle the host left unwon (host back on the map): HostMovedOn sent the guest to the menu waiting for a save > its played byte, but the host never saves on the map unasked, and its "wantsave" sat in the TCP queue because HostPump runs only in battles. Fix: HostMovedOn sends "wantsave"; host map frame polls "wantsave" (MapSaveRequests, 22_map_digest.c) -> saveForGuest -> map save (HookGameUpdate). Also makes map-digest rejoins get their save.
- Old crash (2.20.0): guest log ends at "quit to the main menu from the battle" after 4x "quit waits: game state level 0" during map->battle load (NetQuitToMenu mid-load, 12_menu_session.c ~140). No dump. Unfixed; guard idea: no quit while level 0 / battle null.
- Dive flicker inverted (other layer flashes ~1/s when not diving, then stops): host mapsnap d= steady; guest depth writes were unlogged. 2.20.2 logs "# map depth: sub X -> Y (host's), component Z, N sets" (<= 1 per 2 s).
- Enemy ships killed by the host before the guest joined stay on the guest as static bodies: guest joined from the host's older on-disk map save (byte 0); mapgone lines before its join are skipped (FollowRead starts at file end); digest has no actor state. Unfixed; options: host forces a map save before serving the join save, or guest asks for a full actor-id list at map entry.
- N2: digest DIFF on inv after shop gop ops (host inv=267, guest 265) — not money-only, resync now goes through the map save.

## Human test 2026-12-05 evening (guest zip MotherFucker228-20261205-225523) -> Coop 2.20.3
- Loader "host place loading" while the host was in the submarine: Place() knew only map / combat heartbeat. Fixed: sceneTick (any scene) -> "base".
- Guest kicked while host in a shop = NOT the day-skip reward (both day=5): probe `# gop hooks: equip NOT in, buy in, sell NOT in` -> host refused 5 guest sells ("not hooked"), guest sold locally -> inv/money DIFF -> rejoin. Then an eq-only DIFF (host changed equipment) -> rejoin again (only money-only DIFF is exempt). Also `gop refused: daisy is not your crewmate`. UNFIXED: sell/equipU inline hooks don't install (prologue bytes? 24_gop.c ~272-281) [opus RE].
- "Joined again and played alone on the free map": no new join, an in-game rejoin; host's map mission east_caribbea_roaming_01 is non-combat -> guest stands aside by design (no map follow yet, MULTIPLAYER_MAP.md).
- Killed ships alive on joining guest: loader now sends "getsave 2 0 fresh"; host thread waits (<= 12 s) for the game thread to save on the map (12_menu_session.c HookGameUpdate, nettcp.c WaitFreshSave); log `# host: the joining guest got the fresh map save` / ERROR on timeout.
- Logging: every run's logs kept in `<data>\coop_logs\` (NetLogKeep: record/replayed/guest/probe, last 10 runs each; was 1 generation); `swh2_coop_history.log` = all # lines of all runs with date+ms+role (8 MB, then .old.log); unhandled-exception filter logs `# CRASH:` (code, address, exe RVAs on stack) + minidump `coop_logs\crash-*.dmp`. Collect logs adds coop_logs of the last 2 days + newest dump. Guest zip was small only because text compresses (657 lines = whole session, nothing lost).

## Coop 2.20.4 (2026-12-05, no human test yet)
- gop sell/equipU hooks not installed = call probe (15_probe.c, stale `swh2_probe.txt` listing `removeitem`/`equipu`) hooked those functions BEFORE GopInstall, so its prologue check failed. Fixed: probe file is read in ProbeInstall, its hooks go in last (`ProbeHooks`, end of NetInstall). Stand run: `# gop hooks: equip in, buy in, sell in` on both; host applied guest equipu/buy/sell, 0 DIFF. Eq-only DIFF after host equip had the same cause (host equipU unhooked -> no `op` line).
- Old crash on quit mid-load (guest quit to menu while the battle loaded): quit signal now waits until the battle ticks (battleTick) / the map runs (mapTick, moved to 01_state.c), or the scene object existed 5 s.

## Coop 2.20.5 (2026-12-06, after human test on 2.20.4)
- Guest joining on the map hung on the loading screen (both tries; 2nd try host in a bar): 2.20.3's fresh map save makes the
  replay start after the host's last scene line, but a loader join from a "map" save (joinedMid 0) still waited up to 180 s
  in HookSceneCreate for a host scene line for its first scene (the save's map/bar). 1st try loaded only when the host
  entered the bar (took that scene line). Fix (11_scene.c): a loader map-save join's scenes are its own (solo); host missions
  still come by "mapmission" (mapJoin). Same test: gop hooks all in on Steam (`equip in, buy in, sell in`).

## 2026-12-06 test (Coop 2.20.5, guest MotherFucker228) -> 2.20.6
- Worked: bar join, host leaving its battle -> guest back via map save, map money follow, guest equipU gop, map-started mission join.
- Runs 1-2 hung on loading: old dll 9935A820 (pre-2.20.5).
- Desync in east_caribbea_02: host daisy (95) action list differs from the guest's: host cmd 5 i=13 n=tank_charge_hammer_01_rare / cmd 6 i=15 shifty, guest replay i=13 = shifty, i=15 = '?' (list shorter). Guest replayed by index -> wrong ability -> "DIFF: 2 actors of the host's state gone here" after the guest's shot, rejoin loop. Same i=13 shifty on the guest in the 12-05 log. Map digest (crew items +0x24) was equal, so the extra abilities come from something the digest doesn't cover (job rank/skills? persona upgrades?) - unknown.
- 2.20.6: replay resolves the action by the host's name (`ReplayActionIndex`, 08_replay.c): "# FIX: replay N: actor A action X is i=.. here"; missing -> "# DIFF: replay N: actor A has no action X here ...; here: <list>" (next log names the missing abilities).

- 2026-12-06 Coop 2.20.7: guest test 12:06 (2.20.6) had no "replay .. has no action" DIFF; upgraded skill cyclop_relocate_upgraded replayed fine; host swh2_net_guest.log was complete. Open from it: after host_left the guest fetched the stale battle save (host byte 106006) and rejoined a finished battle (12.9 s); "conversation sync faulted" on both sides; gop buy utility_alloy_rare sent 3x. New: guest Collect logs also sends the zip to the host ("putlogs", nettcp.c ReceiveLogs) -> host coop_logs\from_guest\.

## 2026-12-06 test 10:05 (Coop 2.20.7) -> 2.20.8
- Dive flicker: guest wrote only scene+0x1078 + SetEntityDepth; the player sim (0x6c5f40) keeps its own target [psim+0x2c]
  and resyncs scene depth + component to it every frame (0x6c6156 -> 0x6c81d0): 132 sets in 47 s. Fix (20_map_spawn.c
  SpawnPlayerDepth): write target, scene depth, depth component, zero dive timer +0x30 / cooldown +0x34. psim =
  [mapSim+0x338] (or +0x3e0) with [psim+0x10] == scene. Log "# map depth: sub A (target T) -> D".
- Shop: east_caribbea_a_shop is a scene of its own (mapmission), but GopHostPump / op apply ran only on map frames: guest's
  9 sells + 3 identical buys (clicked again, nothing happened) never ran; the shop join's rebase (followOffset -1) made the
  guest jump past the host's shop ops too. Fix: gopCampaign cached from map frames (cleared in combat / main menu), host
  pumps and guest reads "op"/"gopfail" (FollowRead(0)) in non-combat scenes (GopSceneTick from HookSimUpdate); rebase at a
  mapmission line = followOffset -2 (off map: read on after that line). Guest drops an identical op still unanswered < 3 s.
  Apply lines log money before -> after.
- New logs: guest "# map new/gone: host H -> here L" (+ ERROR when never mapped / no def / spawn failed), own orphan destroy
  in the net log; host "# host place: X (the guest: Y)" and "# apart: host X, guest Y for 10 s" / "same place again after N s".
- Guest behind (10:07-10:09): guest went into a scene of its own 50 s before the host left its submarine; base scenes
  (sub, bar) are not followed except via mapmission. Open: needs the new "apart" lines from the next test.

## 2026-12-06 test 13:15 (Coop 2.20.8) -> 2.20.9
- Dive follow fixed (guest "# map depth: sub 0 (target 0) -> 1 (host's)").
- Shop: every op faulted in the shop scene on BOTH games (host "gop refused: guest's 1 sell 354: sell faulted", guest
  "gop op 5 (buy 4 ship_equipment_torpedo_02 ...) failed here: buy faulted"); run 1 the guest's game hung right after the
  faulted buy (no further log). Cause: 0xd4210(ctx) returns a 0x30-byte wrapper built per scene ctx (initializers 0x47e720 /
  0x6d1c50 -> ctor 0x13f360: +0x10 shared persistent data, +0x18 wallet, +0x20 scene+0x128); 2.20.8 kept the map's wrapper
  into the shop = dead. Fix (24_gop.c): hook both initializers, newest ctx = running scene; GopSceneTick takes
  0xd4210(that ctx). Log "# gop: scene campaign P (ctx C, money M)"; probe "# gop hooks: ... scene ctx in/in".
- Jerky guest sub: host mapsnap ~9 Hz (109 ms), guest extrapolated each new snapshot from its read time (read jitter,
  velocity changes 100-200/snap). Fix (18_map_follow.c FollowSample): ring of snapshots with host t, guest shows host
  time - 220 ms interpolated between the two around it (host clock offset = min(read - t)); past the newest: extrapolate.
- Guest leaving the bar alone sailed solo on the map. Fix: the last host snapshot is kept across scenes (forgotten at the
  main menu); NetMapFollow (sailing muted) = connected + snapshot known, so the guest's sub waits at the host's last place.
- Noise: fresh-save map join logs ~120 "# ERROR: map gone: host actor N has no actor here (never mapped)" at load.

## 2026-12-06 evening, Coop 2.20.9 human test -> 2.20.10
User: shop still weird; boat a bit better but jerky; host picked up map loot, guest's copy stayed (blown-up enemy sub did
vanish); guest "kicked", missed the host's mission, joined later via sub -> exit sub -> mission; mission start dialog not
skipped (guest stuck until host skipped); desyncs + "catching up" freeze; reaper teleport-kill did nothing.
- Shop sell: the UI credits through SellPrice 0x140920(campaign, inv entry) (GiveMoney 0x141d00) BEFORE RemoveItem
  0x13fca0 (callers 0x1951a4/0x1951b0 in 0x194f20, 0x1b3a39/0x1b3a51 in 0x1b3940); the 2.20.0 note "RemoveItem credits
  itself" was wrong. Guest credited itself locally (240 -> 2640), host's sell op credited nothing (768 -> 768); then the
  guest's buys were refused "not enough money". Fix (24_gop.c): SellPrice hooked (guest UI call swallowed while gop
  intercepts), sell op = SellPrice + RemoveItem on both games; second sell UI 0x1b3940 covered.
- "Kick" = guest followed the host into east_caribbea_a_shop (interior); the host leaving it looked like "left its battle"
  -> guest quit to the menu and rejoined 70 s later. Fix (21_map_mission.c): mapmission for *_bar / *_shop /
  *_roaming_NN is not followed; the guest stays on the map (P6 interiors not built).
- Reaper: gcmd carried only the index; guest i=10 grim_reaper = host i=10 perfect_aim (crew action lists differ). Fix:
  gcmd ends " n=<name>", host resolves by name (refuses "noaction" if missing). Same cause: first mission DIFF
  (replay 28 self_buff_loose_cannon_upgraded vs warcry_upgraded at i=8). OPEN: why the lists differ (skills/upgrades).
- Guest sub jerk: clock offset = min(read - t) over the ring jumped when the fastest line left it. Now followClock
  smoothed (down <= 3 ms, up 1 ms per snapshot).
- OPEN: map loot not mirrored (only enemy actors in mapen/mapnew/mapgone; probe additem from 0x6a2cac = map loot);
  guest on a fresh join lands in the sub (wants auto-exit to the map); start dialog waits for the host's skip
  (guest conv state 5, held 1250 frames); catchup 31 s = 20 s wait for host's spawn 1 after a turn-begin faction
  mismatch (navy vs cowbots, replay 47).

## Coop 2.20.11 (2026-12-06, no human test): map loot mirrored
- Map loot = encounter type 2 taken through StartEncounter 0x69e2d0 (WorldMapUI interact, not collision): GiveLoot
  0x13f410 in 0x6a2870, contents rolled from the game RNG at pickup (0x6a2500), entity destroyed by lambda 0x6a54d0
  (0x2a0660 on [[sim+8]+0x10]+0xa88, then 0x5716b0). New 25_map_loot.c: host logs "maploot id x y depth z w" (place,
  sub depth, RNG before the call); guest finds its encounter at that place (0x69cf30), sets RNG, runs the same
  StartEncounter. Guest's own loot pickups swallowed while following (MapQuiet). Check in logs: "# the host picked up
  map loot", "# ERROR: the host's map loot ... no loot here".

## 2026-12-06 guest logs 17:22 (Coop 2.20.11) -> 2.20.12
- Opening dialogue waited for the guest's own skip: the host's conversation 1 was followed directly by conversation 2,
  ConvEnter switched without telling "conv 1 9999" (ENDED was only told when a non-conversation came first). Fix:
  ConvEnter tells ENDED for the conversation it replaces.
- Crew action lists differ (host daisy warcry_upgraded, guest's has smoke_bomb/wheel_n_deal/sidestep/piercing): job /
  cog choices not synced. RE: 0x143790/0xe0310 refuted; candidate apply 0x55b790 from JobUI 0x1a7fe1/0x1a8235. Next:
  probe 0x55b790 + 0x1a7eae while changing job / toggling a cog (lines in MULTIPLAYER_MAP.md probe list).
- Turn-end faction mismatch at turn end 47 (guest 'navy', host 'cowbots') after replay FIX remaps involving
  douse_burning (status action in host's list) -> 20 s spawn wait. Not analysed.

### Coop 2.20.13 (2026-12-06, untested)
- Job change = weapon pick (0x197b70). New gop op `equipw <persona> <item>`: guest's pick goes to the host, the guest's
  UI call runs with the current weapon (no local change); host logs `op n equipw ..` for its own picks. Digest `eq=` now
  hashes the weapon (+0x20) too. Cogs still open (set owner unknown).

### Coop 2.20.14 (2026-12-06, untested)
- Host-only probe run: job changes + cog toggles hit refreshcrew from the expected UI callers. Cog set owner traced
  (docs/MULTIPLAYER_MAP.md "Cog toggle"). New gop op `cog <persona> <cog> <1|0>`: hooks on the generic string-set
  insert 0xdcc30 / erase 0xdf610, only for the cog UI's return addresses; guest swallows and sends, host logs `op n cog`.

## 2026-12-06 evening test (Coop 2.20.14) -> 2.20.15
User: guest joins often with frozen animations / no movement (rejoin fixes; nothing logged); guest sub ~2 s behind the
host since 2.20.9; cogs/weapon: host change reaches the guest only after reopening the menu, guest change never applies,
lists/skills sometimes stop scrolling until the menu is reopened; host quit on the map while the guest was paused ->
guest stuck on the map.
Logs: guest gop ops all "# gop refused: daisy is not your crewmate" (no owners map for this campaign -> MappedOwner 0);
host ops cog/equipw reached and were applied on the guest (UI not refreshed). No host-lost line on the guest: the
out-of-battle connection watch (12_menu_session.c) needed wasInBattle, false for a guest that joined on the map.
2.20.15: unmapped personas open to both (refuse only owner 1); host-lost watch keyed on "was connected"; map follow clock
offset jumps down to a line >150 ms faster (a late first line kept it seconds high, 3 ms/snapshot descent) + 30 s
"# map follow:" stats; sailing mute off while the map stands (dt 0, guess: menu over the map) + "# map: runs/stands"
lines to check that; "# world steps: held N s" / "ran again" for the frozen-join case. Not fixed: guest cog/loadout UI
refresh after an applied op (needs RE of the UI's refresh call).

### Coop 2.20.16 (2026-12-06, untested)
- Guest's own crewmate ops (equipu / equipw / cog) now run on the guest at once AND go to the host (idempotent; the
  host's op line repeats them) -> guest UI shows the change immediately. buy / sell stay host-first. Host refusal leaves
  the guest different until the digest resync.
- Map digest gains `cog=<hash>` (CrewState+0x7e0 std::map persona -> record, set at record+0x90; layout in
  22_map_digest.c DigestCogs, G: tree node offsets = MSVC std::map, unverified in game).
- Open: host's change on the guest's UI needs a menu reopen (data is applied; UI not refreshed).

### Coop 2.20.17 (2026-12-06, untested)
- Turn-end faction mismatch (17:22 guest logs, really 2.20.9): host had a cowbots turn after the crew turn, the guest's
  game went straight to navy; replay waited 600 frames for cowbots, then "ended anyway" = ended the guest's navy turn ->
  spawn wait 20 s, DIFFs. Now (08_replay.c): after 120 frames, if the turn here has begun and the host's NEXT end line is
  for the faction on here, the host end is skipped (`# DIFF: replay n: the host's 'x' turn never came here`). Root
  divergence there was crew action lists (perks/cogs, pre-2.20.13 sync). Crew UI refresh RE in MULTIPLAYER_MAP.md
  "Crew UI refresh" (not built; needs a probe run).

### Coop 2.20.18 (2026-12-06, untested)
2.20.17 human test (23:04-23:19 guest clock): first join from a sub save while host on map -> guest couldn't walk; guest
re-entered / entered a bar alone (its sub waited at the host's bar door 15 s, then its own game loaded the bar) -> frozen
poses; host bar buys (ops 63-73) never reached the guest; arrows in crew/cog menus over the map dead (map never stood,
dt > 0 -> mute stayed on; dpad up/down = depth). Kick at the end = host left the battle unwon (host_left, expected).
- Pose hooks zeroed the frame's dt whenever netplay was on, also in solo scenes (no PoseStep there) -> `LockstepWorld()`
  (10_world.c): solo scenes and a guest's non-combat scene go by the frame (world + poses), no step cap.
- Solo scene (guest) reads host ops too (`GopSceneTick` from the solo branch unless map frames are ticking).
- Map menu: GameState input pass 0xc1ca0 skips sailing step 0x6c5630 when `0x6ef420([[GS+0xf0]+0x420])` is true;
  `MapUiWatch` (12_menu_session.c) -> `mapUiOpen` -> NetMapFollow false (guest log `# map menu open/closed`).
- Not done: hat sync (no op), ship jerk (follow stats fine except 0.8 s stalls; needs probe drift line), floating
  "other player did X" text (user wish).

### Coop 2.20.19 (2026-12-06, stand)
- S2 battle-entry invariant (`netplay/27_battle_entry.c`): at the first crew turn the host logs `crewsig` (per crewmate
  action count + hash of action names); guest compares, DIFF -> Rejoin before any command. Stand: battle_win equal;
  probe `crewsig bad` -> DIFF, rejoin back in 14 s, victory, 3 checkpoints identical.
- Quit to menu cleared `skipUi`: ConvWatch read the freed battle HUD until the menu scene ("conversation sync faulted",
  SEH-caught, seen on a rejoin right after the opening dialogue).
- Correction to the line above: the conversation fault was older and broader (human logs 12-05/12-06, host too): any
  battle teardown (quit, next scene, Continue load) left `skipUi` on a freed/half-built HUD. HookGameUpdate now clears
  it when the battle object (`[GameState+0xc0]`) changes and runs Skip/ConvWatch only while the world updates
  (`worldTick` < 300 ms). Suite: 7/7 earlier scenarios + guest_rejoin x3 PASS, 0 errors.

## 2026-12-07 human test (Coop 2.20.19, 18 marks) -> 2.20.20
- Map rejoin (map digest DIFF) before the guest's first battle never fetched the host's save (GuestIdle skipped the
  fetch for `!wasInBattle && loaderSave`): the player's Continue loaded the guest's own old save (money 78 vs host 604).
  Now fetched while `rejoinAskedAt`; menu input blocked during any rejoin, not only a mid-battle one.
- Rejoin from a host MAP save was taken as a join of the host's battle ("joined inside the host's mission", actor
  table asked 6x, guest ended in the sub 52 s). The fetch's `battle` flag now goes with the slot (`rejoinBattle`):
  map save -> "back to the host's map from its save", scene treated as a map/bar/sub scene, no "rejoin" sent.
- Host quit to the main menu off a battle: guest told nothing, stayed on its map. Host logs `hostmenu`, guest
  (FollowRead) goes to its menu and waits for the host's next save (`needFrom`).
- Open (not fixed): host crash in steam_api64.dll+0x1ee3 right after its quit to menu (dump failed); bar
  "conversation sync faulted" on the host at scene teardown (convOff for that bar); map loot ERROR "no loot here
  (type -1)" 1x; day change not visible in logs (day=6 all session) — new-day spawn issue unconfirmed; hat change: no lines.
- Bar loot/purchases themselves were mirrored (gop ops applied on both); the guest's money reverted when it left the
  bar (its saving is off, scene change reloads its old state) -> the DIFF/rejoin above.

### Coop 2.20.21 (2026-12-07, logging only, untested)
- `# FAULT <what>: code at (exe rva) access` line for caught faults (`NetFault`, 03_log_sync.c; used by conversation
  sync first). `# CRASH:` also logs registers + thread; dbghelp preloaded at install, dump failure logs the error code
  (2.20.19 host crash steam_api64+0x1ee3: dump failed). `# day changed a -> b` from the map digest (new-day spawns).
- Hat change still has no log line (no hook known).

### Coop 2.20.22 (2026-12-07, from the first human test of 2.20.21, untested)
- Mission from the map: guest's turn numbers started at 0 (`ResetForJoin(0)`) while the host's `endsLogged` is cumulative
  → host dropped every guest `gend`/AP ("turn 0 ignored (this is turn 22)"), nobody could act. `mapmission` line now ends
  with the host's `endsLogged`; guest `mapJoinEnds` → `ResetForJoin`. (Host and guest need the same version.)
- Guest menu: a failed write of the host's save into the slot (Steam test: slot held, Continue loaded the old tutorial
  save, host's move replayed on another battle) now keeps the save and retries every 3 s; logs path + Win32 error
  (also in `14_campaign.c` WriteAtomic). Cause of the failed write still unknown — read the new log line.
- Not fixed: mission 1 desync (host-only spawn of actor 283 in the enemy turn never reached the guest; guest script 19/20 behind).

### Coop 2.20.23 (2026-12-07, from the same test, untested)
- Mission 1 rejoin (16:41, guest "FIX 12: actor 283 not here") and 16:49 "second turn end ... refused": after the guest's
  own replayed crew turn end, the host's following `o=other` end of the same faction (the turn manager's turn-over) was
  treated as an enemy end: after 45 idle frames the guest ran FinishFaction on its crew + forced the end. The turn order
  broke (navy turn never began here, mission `survive` counter didn't tick, reinforcements_1 never came). Now that end
  waits for the game (`TURN_OVER_WAIT` 600 frames, then plain end, logged), no FinishFaction (08_replay.c).
- `# FAULT` lines name the module (`CodeAt`, shared with `# CRASH`). Bar `conversation sync faulted` at 16:57 = caught
  read during scene teardown; harmless (off for that scene only).

## 2026-12-07 human test (Coop 2.20.21/23, 13 host + 9 guest marks) -> 2.20.24
- Host quit to the main menu, guest followed only the first time: guest `rejoinAskedAt` stayed set after its 90 s menu
  wait ended with its own Continue (cleared only by a battle join) -> later `hostmenu` ignored (FollowHostMenu returns),
  map digest resync off, a later battle entry logged as "rejoin ... 195891 ms". Now cleared when the guest leaves the
  menu into a map/bar/sub scene and on a map-save rejoin.
- `hostmenu` was not read while the guest was in a bar / the sub (FollowRead off-map took only ops): now it is.
- After `hostmenu` the guest's menu input was blocked 90 s (rejoin wait) -> end of session: buttons dead, alt+F4. The
  host-menu wait (`hostMenuWait`) no longer blocks input. Host now also asks for a save after `hostmenu`
  (`saveForGuest`): its Continue loaded an old save and the guest waited 90 s for nothing.
- Host "guest not in the battle after 2 minutes" + "guest back" popup when both entered a map mission together:
  `heldSince` ran on the map (HELD() true with combatScene -1). Now counted only in a battle, per scene.
- F9 mark beeps (MessageBeep): the user saw no sign of marks.
- Open: guest stuck "in cutscene mode" on the map after a won mission (G7; script=91/91 stays but no cause found;
  needs a description of what is stuck); host-only day-change loot/enemies (map follow mirrors only mapped actors);
  bar/shop follow not built (interiors not followed by design); hat not in gop; guest-destroyed cover not sent;
  periodic map-follow stalls 0.7-1 s > 220 ms buffer; host UI not refreshed after guest gop; full dialogue skip mirrored
  line by line; `# shown: host_left` popups logged on the guest in battle but the user saw none.

### Coop 2.20.25 (2026-12-07, batch from the open list, untested)
- World map partner status (user request): label `coop_map_status` added to ui.me `worldmap_ui` main_hud (bottom left,
  `CoopMod.AddMenuInfo`), filled by `28_map_status.c` (WorldMapUI ctor `0x6eb6a0` hook, main_hud = ui+0xc0, FindChild +
  SetChildLabel every 0.5 s on change). Texts `coop_mapst_<word>`: host shows the guest's gstate, guest the host's new
  `hplace <Place()>` line (on change + every 15 s). G: ui+0xc0 = main_hud (FindChild at 0x6ebb08); log `# map status:`.
- Map actors after the guest's absence: host on guest gstate -> map lists every map actor (`mapsync begin` / mapnew... /
  `mapsync end`); the guest claims its own actors by mapping or def+distance, spawns missing ones, destroys unclaimed
  (`# mapsync done: k of n kept, d destroyed`). Targets day-change spawns/loot the guest missed in a bar/battle.
- Hat in gop: EquipHat `0xdac10(CrewState+0x260, &persona view, &hat view)` hooked; UI callers G `0x183f87`/`0x1b16e3`
  (other callers logged once as `# gop: hat set from <rva>`); op `hat <persona> <hat>`; digest eq hash includes the hat
  string (roster entry +0x30).
- Map follow jitter buffer: delay adapts to late lines (target = lateness + 80 ms, max 1 s, back to 220 ms after 180 s
  without one, changes at 0.25 ms/ms), FOLLOW_STALE 0.5 -> 1.2 s (the 0.7-1 s stalls froze the sub). Ring 32.
- F9 snapshot: `block= dev= mmode=` (input block / allowed device / menu mode) for G7 "stuck in cutscene".
- RE (not built): bar/roaming entry = WorldMapUI 0x6ef58f..0x6ef5a9 tail-jumps signal 0xcfb10(scene+0x548, enc);
  listener thunk 0xd7d30 -> 0xcbdf0(IngameSystemState, 0). Exit: ExitMissionToWorldMap = 0x151760([[ctx]+0x68]+0xd88, 1),
  listener lambda 0xca680. Map HUD layout: ui.me worldmap_ui (heist_panel top-left; tutorial_instructions bottom).

### Coop 2.20.26 (2026-12-07, untested)
- Bar/shop follow (`netplay/29_interior.c`): host `mapmission` for `*_bar`/`*_shop` now starts the same interior on the
  guest (MissionTick signal path), taken as a solo scene (`InteriorSceneStart` from HookSceneCreate, no replay join).
  `_roaming_` scenes still not followed. Guest leaves when the host's `hplace` is `map` again (after a non-map hplace
  was seen, or 20 s in): `SignalEmitBool 0x151760(scene + 0xd88, 1)` = what Lua ExitMissionToWorldMap (0x316e90) does,
  scene = `[sim+0x10]` (RE: same object as SceneCreate's, offsets 0x1c48/0x1aa8 match; G: works in non-combat
  scenes). Still in the interior 10 s later -> `# ERROR: interior exit: still in ...`. Testplan rows 13-14.

### Coop 2.20.27 (2026-12-07, untested)
- World map "partner did X": a guest progression op (equipu/equipw/hat/cog/buy/sell) applied from the other player shows
  on the map status label for 6 s (`MapNotice`, 28_map_status.c; texts `coop_note_<op>`). Host: guest ops in `GopHostPump`;
  guest: host ops in `GopFromLine` (own pending op skipped). Only visible on the map (label lives in the map HUD).

## 2026-12-08 human test (Coop 2.20.27, checklist, host 01:57-02:32) + boat tests 02:39 (2.20.28) / 02:50 (2.20.29) -> 2.20.31
- Boat jerk: 2.20.28 `# jerk follow` step max = 2x avg every second (GetTickCount64 15.6 ms frame clock) -> 2.20.29 1 ms
  clock, which wrapped `now - at` (max 200-300 vs avg 30, 02:51) -> 2.20.30 fix (untested). Host `mapsnap t=` was also
  GetTickCount64 (snap gaps 109/110/125 ms: segment speed off by up to 15%) -> 2.20.31 host t from PreciseTickMs.
- Guest closed "host not responding" with "no word for 18446744073709551 s": `GuestHostWatch` now - heard wrapped (heard
  stamped after now) -> clamp.
- Dialogue skip: host skip of a conversation sends only `conv n 9999` (no `skipcut`); guest then pressed line by line ->
  2.20.31 sets the conversation's skip byte [+0x90] on "the other is past it".
- Guest could end the day: `netplay/30_end_day.c` hooks CanEndDay `0x13a520`, false on a live guest for the barkeeper
  condition (call 0x12c262) and UI try-end-day 0x13a6c0 (call 0x13a6ef). EndDay action handler (`imf::ConversationEndDay`,
  vtable 0xb8b328) not found; 0xca280 = day start ("start_new_day") guess.
- Hat: `op 3 hat` was the host's own; guest logged no hat call at all (no `gop sent`, no unknown-caller line) -> guest hat
  path unknown; 2.20.31 logs ui hat changes not sent + any missing gop hook as ERROR.
- Not fixed, open: rejoin lands on sub (host label "loading"), guest left in main menu after host quit (save only after host's
  next scene, 04:24-04:27 gap), cutscene mode stuck (guest MARK 2 script=43/43 off=86104), map enemy kill kick / day-end
  locks / loot, 3-5 s late lines after rejoin (freezes), host->guest hat UI refresh (needs Crew UI refresh RE).

## Coop 2.20.32 (2026-12-08, no human test): log triage of the 12-08 open items
- Rejoin on sub (02:28): host lost a battle; the game's save right after (< 3 s after the last battle frame, new scene
  already) went out as "battle" (`saveInBattle` = battleTick < 3 s). Guest (leftMid takes any) Continued it as the host's
  battle, landed in the submarine ("not a combat mission"), didn't follow the host's map (2.20.29/30 rejoin-scene exit
  untested then). Fix: `NetBattleTick` 0 unless `combatScene == 1 && !soloScene` (10_world.c).
- "Guest left in main menu" 02:24-02:27: not a host quit (no `hostmenu` in host log). Guest quit from the map by hand
  (02:26:35, no log line: HookQuit logs only in battle); its slot got the host's map save (02:26:44), it waited for the
  player's Continue = as designed. A real host-quit case is still unseen in logs.
- Cutscene mode stuck: guest MARK 2 02:15:35 on the map after a won battle; last Coop cutscene line `cutscene off`
  02:14:03 -> game-side cutscene state, not Coop's flag. Needs RE of the map's cutscene/UI-hidden state; open.

## Coop 2.20.33 (2026-12-08, no human test): stuck letterbox on the guest's map
- User symptom (12-07, 12-08): guest back from a won battle keeps black bars + hidden HUD on the map until a reload.
  RE: bars (0x6ed490) and HUD hide (0x612080) are recomputed each frame from the scene's first not-done sequence
  (Letterbox 0x10) in [scene+0xd08, +0xd10) -> a sequence stays alive in the guest's map scene. Digest:
  docs/history/coop_logs/2026-12-08_0157.md.
- netplay/31_map_sequence.c: both games log `# map sequence: <name> flags` on change (checks the G that the map scene
  has the same vector), host sends `mapseq <name|->`; guest ends a letterbox sequence held 15 s while the host has none
  for 5 s (conversation: [+0x90] skip, else Done flag): `# map: letterbox sequence ... ended here`.

## Coop 2.21.0 (2026-12-08, no human test): partner's captain in a shared bar / shop (P6 ghost)
- `Lua/interior_hook.lua` appended to every bar / shop script (`MissionScripts.InteriorScripts`, `CoopInstall.HookInteriors`;
  15 scripts) wraps OnUpdate -> `coop.lua C.ghost`: writes own captain (`FindEntityWithName("captain")`) to
  `swh2_ghost_out.txt` "<scene> <x> <y>"; reads `swh2_ghost_in.txt` "<owner> <scene> <x> <y>" and keeps an entity
  `crew_captain` named `coop_ghost` there (SpawnEntity / SetEntityPosition, owner tag text), destroyed when the file goes.
- dll `netplay/32_ghost.c` (NetIdle GhostTick, 150 ms): both games Place()=="base" and the other one there too (host:
  gstate, guest: hplace) -> host logs `ghost <text>` (guest FollowRead), guest sends `gghost <text>` (nettcp.c keeps the
  last, `NetTcpGuestGhost`). In-file removed 3 s after the last position. Logs `# ghost: the other captain is in ...` / `gone`.
- G: SpawnEntity of crew_captain in a roaming scene draws a standing captain (not verified); scene name match is the
  only check that both are in the same interior; sim_sandbox ran clean (stub can't spawn).
- Check in game: host + guest in the same bar -> each sees the other's captain moving (~150 ms steps); log lines above.
