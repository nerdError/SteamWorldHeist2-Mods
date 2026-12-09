/*
 * SWH2 netplay groundwork (docs/MULTIPLAYER.md, step 3): record and replay of tactics commands, to find out whether
 * replaying the same commands from the same mission save gives the same battle — before any network code.
 *
 * Every action in a mission goes through ActorSimulator::RequestAction (0x38b9b0):
 *     void RequestAction(ActorSimulator *sim, Actor *actor, int actionIndex, const Target *target, bool flag)
 * where actor->actions (vector at +0x50, 0x38-byte entries, std::string name first) is indexed by actionIndex and
 * Target is a std::variant (index byte at +0x20): 0 none, 1 position (2 floats), 2 actor/entity id, 3 aim angle
 * (float), 4 movement path (vector of 16-byte nodes + 8 bytes), 5 vector of 8-byte items.
 * The DLL hooks it (inline: 14-byte absolute jmp, trampoline with the copied prologue), plus
 *  - ActorSimulator::Update (0x3896d0, every frame of the tactics world): frame counter, replay pump;
 *  - FactionDone (0x484f60): end of a faction's turn.
 * The caller is found from the return addresses (RtlCaptureStackBackTrace): player (PlayerTurnSimulator), ai
 * (EnemyTurnSimulator), lua (mission scripts), projectile (consequences of a shot), preview (OutcomeSimulator, runs
 * on a copy of the world — counted, never logged or replayed).
 *
 * Modes (first word of %APPDATA%\Thunderful\SteamWorld Heist II\swh2_net.txt; enabled at install by the Coop
 * setting "netTest", see CoopMod.AddDllLoader):
 *   record (default) — log to swh2_net_record.log;
 *   replay           — the network guest: read the commands and turn ends of swh2_net_replay.log (a copy of a
 *                      record) and issue them in record order when the game is idle, log everything to
 *                      swh2_net_replayed.log. The guest's own AI is off (the enemy turn simulator 0x43ac30 and the AI
 *                      steps are not run): the host's AI commands and enemy turn ends come from the record like the
 *                      player's. Before every replayed command and turn end the RNG state and the entity id counter
 *                      are set to the recorded values (what a host would send its guests). Turn ends the game gives
 *                      itself (player after the last action point, scripts) are waited for, forced after END_WAIT.
 * The mission hook (Lua/mission_hook.lua) adds "state" lines (all actors: id, position, health) after every action;
 * The Coop "Netplay test…" loader window / swh2 nettest (NetTest.cs) runs the steps and compares a record with its replay.
 *
 * Log lines (one event each; f = tactics frame, ignored by the comparison):
 *   cmd <seq> o=<origin> a=<actor id> i=<action index> n=<action name> t=<type>:<hex> fl=<flag> r=<z>:<w>
 *       e=<entity id counter> d=<nesting depth> f=<frame> pv=<RequestActions on preview copies so far>
 *       [bt=<return addresses, nested calls only>]
 *   end <seq> o=<origin> r=<z>:<w> e=<entity id counter> f=<frame>
 * Entity ids come from ++[entity manager + 0x58] (0x742db0; manager = world + 0x1c48), shared with special effects,
 * so ids of actors spawned later differ between runs unless the counter is synchronized.
 */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>
#include <intrin.h>
#include "netplay.h"
#include "steamnet.h"
#pragma intrinsic(_ReturnAddress)

/* Steam-build RVAs (ExeRva translates them for GOG). */
#define RVA_RequestAction 0x38b9b0
#define RVA_SimUpdate 0x3896d0
#define RVA_FactionDone 0x484f60
#define RVA_IsActionsOngoing 0x38e1e0   /* bool (ActorSimulator *) — Lua IsActionsOngoing */
#define RVA_ActorStorage 0x123a00       /* (world + 0x1c48, out) -> out[0] = storage, actor list at storage + 0xd0 */
#define RVA_RngPtr 0xea1b98             /* -> { u32 z, u32 w } */
#define RVA_FactionDoneTypeId 0xea9068  /* simulator slot of the FactionDone object (Lua SetCurrentFactionDone) */

#define TARGET_SIZE 0x28
#define MAX_VEC_BYTES 4096
#define IDLE_FRAMES 45
#define END_WAIT 150
#define GATE_TIMEOUT 900   /* frames idle waiting for recorded enemy / script events before going on anyway */
#define LIVE_GATE_TIMEOUT 300

typedef void (*RequestAction_t)(void *sim, void *actor, int index, const void *target, unsigned char flag);
typedef ULONG_PTR (*SimUpdate_t)(void *sim, void *arg);
typedef ULONG_PTR (*FactionDone_t)(void *turn);
typedef unsigned char (*IsActionsOngoing_t)(void *sim);
typedef void *(*ActorStorage_t)(void *components, void *out);

/* The code is split by topic into netplay/*.c, included here in order as ONE translation unit (statics shared, the
 * order matters: later parts use earlier ones). Map: netplay/INDEX.md. New code goes into the fitting part. */
static int NetFault(const char *what, EXCEPTION_POINTERS *e); /* 03_log_sync.c */
#include "netplay/01_state.c"
#include "netplay/02_select_camera_skip.c"
#include "netplay/03_log_sync.c"
#include "netplay/04_aim.c"
#include "netplay/05_wait_move.c"
#include "netplay/06_request.c"
#include "netplay/07_names.c"
#include "netplay/08_replay.c"
#include "netplay/09_watch.c"
#include "netplay/10_world.c"
#include "netplay/11_scene.c"
#include "netplay/12_menu_session.c"
#include "netplay/13_install.c"
#include "netplay/14_campaign.c"
#include "netplay/15_probe.c"
#include "netplay/16_map_probe.c"
#include "netplay/17_map_watch.c"
#include "netplay/18_map_follow.c"
#include "netplay/19_map_enemies.c"
#include "netplay/20_map_spawn.c"
#include "netplay/21_map_mission.c"
#include "netplay/22_map_digest.c"
#include "netplay/23_owners.c"
#include "netplay/24_gop.c"
#include "netplay/24_gop_progress.c"
#include "netplay/25_map_loot.c"
#include "netplay/26_marks.c"
#include "netplay/27_battle_entry.c"
#include "netplay/28_map_status.c"
#include "netplay/29_interior.c"
#include "netplay/30_end_day.c"
#include "netplay/31_map_sequence.c"
#include "netplay/32_ghost.c"
#include "netplay/33_interior_conv.c"
#include "netplay/34_interior_loot.c"
#include "netplay/35_map_setup.c"
#include "netplay/36_ui_watch.c"
