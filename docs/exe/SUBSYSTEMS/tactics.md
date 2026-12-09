# Tactics (combat) -- turn flow is in turns.md. (M)=inferred, rest read from decomp.
## Action pipeline
- Request: PtsShot/AiOrderExecutor -> RequestAction 0x38b9b0 -> queue -> ActorSimulator SimUpdate 0x3896d0 -> ActionExecute 0x391e30
  (logs "Pre-simulating outcome of action", runs OutcomeSimulatorRun 0x4548e0, SpendPoints, ActionStartedEmit 0x399ad0 -> Lua OnActionStarted).
- Action subclasses (imf::*Action, vtable slot1 = execute, slot4/5 = shared stub 0xc0e10; Move has done check 0x29d840):
  Fire 0xb95238 (exec 0x2936c0, begin 0x292610, damage 0x291900), Melee 0xb95190 (0x29a9a0), Move 0xb95058 (0x29caa0),
  Jetpack 0xb95090 (0x295e00), OpenDoor 0xb95020 (0x29d8c0), Damage 0xb94b88 (0x285c80), Heal 0xb951c8 (0x2946b0),
  AddModifier 0xb95100 / RemoveModifier 0xb95148 / SimpleTarget 0xb94b40 share exec 0x2a0ae0, MechRocket 0xb94df0 (0x297210),
  MechGrenade 0xb94bc0, Icicles 0xb94fb0, AIAim 0xb950c8 (0x27dec0), AimModifier 0xb94db8, Wait 0xb94fe8, Promote 0xb94e28,
  Teleport/PlaceTotem/SpawnEntity/ExplodeCover/IssueEdict/Suicide/TankCharge etc. (full list: vtables.tsv grep 'Action').
- Every damaging action ends in DamageSimulator_Resolve 0x42df90 (callers: Fire, Melee, Damage, Icicles, Sphere, Charge...).
## Damage / hit
- FireWeapon: weapon def via WeaponDef (+0x318..0x35c per-shot stat ranges, +0x3a0), shots = idx / perBurst; log strings
  "ShootDamage Total/Per Shot/Overflow/CanCrit", "CritChance/CritRoll/Crit". Crit roll = inline MWC RNG on Mission+0x2130/0x2134
  (same RNG as CritRoll 0x3e89c0). No hit-chance roll found: aim = geometric (ActorAimSimulator 0x377c90 + TraceAim/TraceMake).
- DamageSimulator: ApplyDamage 0x42f040 -> Resolve 0x42df90 -> CanDamage 0x42fc30 -> HealthApply 0x42fdd0 -> SetHealth 0x4325c0 (clamp).
  Modifier hook via 0x3c1380(type 6). Records an Outcome event (0x454610) -- preview world copy replays them (0x454710 -> Damage/Death).
- Melee: "MeleeDamage {}, CanCrit {}", rejects targets by HealthComponent/modifier settings.
## Modifiers (status/buffs/edicts)
- ModifierSimulator 0x3b9190(add) 0x3b95a0(remove) 0x3b9e40(update); Lua AddModifier/RemoveModifier/HasModifier call into it.
- Death: strings "CausedDeath", "Death", "CanTriggerKillShot", "ExplosiveDamageOnDeath"; Lua KillObject 0x31f7b0, RegisterHealthPointTrigger 0x320ac0. Death flow not traced.
## AI
- EnemyTurn 0x43ac30 -> AiStep 0x4487b0 (state at AiSim+0x210: 0 start, 2 run, 3 post, 4 done) -> AiRequestOrders 0x449a30 ->
  AiOrderExecutor 0x43be40 (order type 0 move via MoveRequest, 1 wait, 2 action via ActionFindByName+RequestAction; else "Unknown order type").
## WorldUpdate unknowns
- 0x4545f0 = OutcomeSim dt advance (adds dt to double at +0x18). 0x435eb0 = door "fake_open" timer update, not combat.
## Open questions
- Hit chance / cover / ricochet: no strings found ("Ricochet" absent; ricochet likely in ActorAimSimulator geometry or Lua data). Death path (who removes actor, DeathSlowMoCall 0x430600 caller).
- DamageSimulator_ComputeDamage 0x432c70 (called from FireWeapon with weapon stat table) not read.
## Coop hooks
- Combat RNG is ONE state at Mission+0x2130/0x2134 (+Lua RandomInt/Float); both games must consume it in identical order or crits diverge.
  OutcomeSimulator runs on a world COPY (preview) -- must not consume the real RNG (see Cosmetic RNG sites).
- Actions need a navigator/entities present: MoveAction/Jetpack abort if missing; guest must have same actors before replaying.
- Single choke point for HP changes: SetHealth 0x4325c0 (also Lua SetActorHealth) -- good hook to log/verify HP parity.
- ActionExecute 0x391e30 / ActionStartedEmit 0x399ad0 are the sync points for forwarding a player's action.
