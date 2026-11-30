# Campaign "The Broken Chain" (RebelCampaign)

Generator: `tools/mods/make_rebel_campaign.py` → mod `Mods\RebelCampaign\` (loose files). Own-campaign mechanics
(parking quests, own bar, intro) — as in TestCampaign, see `docs/MODDING.md`, "Own campaign".
All content = dicts at the top of the generator: `MISSIONS`, `ALLIES`, `BAR_NPCS`, `CONV`, `TALK`, `AFTER`, `LOC`.
Strings: Russian and English only (other languages get English).

Install: `swh2 disable TestCampaign NewMissionTest` → `swh2 enable RebelCampaign` (+ optionally `CheatMenu`) →
`swh2 install`. Needs a **new game**. Undo: `swh2 restore` or re-enable TestCampaign.

## Story
East Caribbea. Lord Admiral **Piston** (the original's East boss, mission "Piston's Palace") seized power: the East fleet
is his, dissenters go to the scrapyard. Steambot rebels are outnumbered and outgunned but hold on. Their HQ — bar
**"The Broken Chain"** (copy of "Royal Azure", same map spot). The captain answers their signal and fights with them.
Core theme: allies — you fight with them, rescue them, cover them.

Finale: palace assault with rebel leader **Vapora** — mid-battle she betrays the rebels and joins Piston ("he promised
me the East"). The captain orders Bolton to get everyone out and holds the enemy alone; he dies, every rebel escapes.
(Star Wars inspired.)

Between missions — HQ scenes (`AFTER`: cutscene on entering the bar while the next mission's quest is active): Vapora
and Bolton recap and set the next task. Vapora keeps glancing at the palace (betrayal hint).

### Characters
| Who | Where | Base |
|---|---|---|
| Vapora — rebel leader, traitor | bar (`reb_vapora`), finale (`reb_vapora_c`) | bar: Lady Smog model; combat: navy commander model + hat `fancy02` (Lady Smog has no combat animations) |
| Sergeant Bolton — veteran deserter, right hand | bar, missions 1, 3, 5, 6 | revolutionary from the original bar, beret, machine gun |
| Spark — mechanic | missions 1, 2 | revolutionary, sniper |
| Rusty, Lever — fighters | bar, missions 3, 5 (Lever also 1) | sailors in berets |
| Gauge — signaller | bar | revolutionary |
| Old Valve — barkeeper | bar (end of day) | barkeeper Carnelian |
| Rebels, captives | missions 4–6 | `reb_rebel_rifle/shotgun/sniper` |

## Missions
Original layouts and levels, new objectives, own scripts. **Locked doors, gather zones and consoles replicate the
original mission's script** (without that objectives sit in closed rooms — that broke missions 1–2 in v1).
Quest chain `reb_q1 → … → reb_q6`; the next mission is hidden and locked until the previous one is done.

| # | Mission | Layout | How it works |
|---|---|---|---|
| 1 | Spark (intro) | `east_caribbea_02` (docks) | Bolton and Lever with you from the start. Spark hides in the far arena `arena_22` (own marker `reb_spark_spot`; the `masterloot` marker is behind locked door `7`, which made the mission unbeatable) as an invulnerable NPC stand-in `reb_spark_hiding`: within 5 tiles → scene, stand-in replaced by combat Spark. Then as original: gather zone in the arena → doors `7`/`8` open, officers come out → kill the lieutenant → evacuate. No alarm |
| 2 | Ciphers (escort) | `east_caribbea_06` ("Braziers", no locked rooms) | Spark is an AI ally (not your unit), her death = defeat; take the cipher machine (main loot) and evacuate. No alarm, more initial enemies |
| 3 | Shoulder to shoulder | `east_caribbea_03` ("Ball") | Bolton's squad (3 AI) from turn one. As original: gather zone below → hall doors open. No alarm/reinforcements, more initial enemies. "Kill all" counted by script over living navy (the stock objective counted our allies too — they are built from enemy entities) |
| 4 | Broken chains | `east_caribbea_05` ("Bank raid") | captives locked in vaults; the original's 6 consoles: 4 open the first vault, 6 the second; captives join; then the security chief |
| 5 | Last stand | `east_caribbea_04` (defence) | allies hold the square; open the door → 5 turns of waves (`TriggerReinforcements`), retreat to the dock gather zone, 3 more turns, evacuate |
| 6 | Betrayal (finale) | `east_caribbea_boss_01` | fight Piston with Vapora and the squad; at 40% Piston HP (or his death) Vapora `SetActorFaction(..., "navy")`, Piston invulnerable, survive 4 turns, captain dies (`KillObject`), epilogue, `EndCredits()` |

A "from scratch" mission is for now a new scenario on an existing layout. Own room layout is the next step (needs a
layout editor, see MODDING.md).

## Mechanics the campaign relies on
- **AI allies:** faction `townsfolk` is friendly to the player (`factions.xml`) and acts on its own. Combat allies =
  copies of navy sailors (`ALLIES`, in `entities.enemies.navy.xml` after own templates) with `Faction townsfolk`, their
  template's model (plain steambot sailor; the revolutionary model has no walk/weapon animations), own weapon and AI.
  They start like enemies "unalerted" → script wakes them with `SetActorAlert(a, true)`.
- **Ally damage:** `ShootDamage/EnemyAmount` (and AI `AimRandomness … x`) scale with the player's difficulty settings
  "enemy damage/accuracy" (`x` = 0–5) → on easy settings allies built from enemy entities barely hurt and missed, and East
  armor (1–2, +1 from edict) ate the rest. Own guns `reb_w_*` (`ALLY_WEAPONS`, in `weapons.navy.xml`) with fixed damage
  4–9 regardless of difficulty.
  **Main cause of zero damage:** damage has fields `Amount` (int), `AmountRandom`, `EnemyAmount` (difficulty formula) and
  `FriendlyFireAmount` (exe parser `0x1e7c80`). Enemy guns fill only `EnemyAmount`, and a player-friendly faction
  apparently uses `Amount` = 0. So allies get both fields (and `BaseMeleeDamage` for melee).
- **Ally AI:** `reb_ai_ally` (`ai.xml`) = copy of `ai_basic_range` + precise aim (`AimRandomness 0`, 12 tries, up to 3
  ricochets, respects cover/guardian shields, won't shoot invulnerable-shielded targets) + sight 6000 + "too far" penalty
  + `Approach Linear 1.5` + intent `advance` (`Move` + `FarFromStart`) instead of idling. `MoveDistance 11` (sailors 5).
  All allies wear revolution berets (except Vapora).
- **Start and follow (Lua, `LUA_COMMON`):** `RebDeployAllies` in `OnCrewDeployed` (M1–M3) puts allies at the frontmost
  unit and walks them 1, 2, 3… tiles forward (`MoveActorRelative`). `RebFollow` at the end of the player turn (M1–M4,
  `rebFollow = true`): an ally farther than 4300 (~20 tiles) from all crew is moved to the nearest unit and steps back
  (where the unit came from — standable).
- **Navy barks:** `OnActorAlerted` — a navy unit spotting the squad shouts one of `reb_bark_1..8` (max once per turn).
- **NPC → combat ally swap:** `DestroyEntity(stand-in)` + `SpawnEntity(combat, stand-in position)` — no fist icon (a
  faction-less captive gave it), no odd interactions.
- **Captives:** `SetActorFaction(a, "")` + modifier `reb_captive` (`invulnerable, harmless, immaterial`, like
  `cutscene_imprisoned_crewmate` from `prisonbreak.lua`); release — back to `townsfolk`. They stand in locked vaults.
- **Betrayal:** same `SetActorFaction` — an ally turns enemy mid-battle.
- **Alarm off** (missions 1–4): `AlarmActive False`, empty `<Alarm>`/`<Reinforcements>` (navy template has them on →
  endless reinforcements); higher `InitialSpawnsPointMultiplier` instead.
- **East start ("new game +"):** own outset `reb_new_game` = template of the original `east_caribbea_a` (whole crew,
  levels, items, ship, fog, cordons — as on arriving East). `--fresh-crew` — 4 level-2 units. Captain is the original:
  the `RoamingEntity` line "after `get_new_arm` — captain with new arm" removed from `game_constants.xml`.
- **Bar:** level = copy of `east_caribbea_a_bar.le`; NPCs kept from layer `npcs_post_piston` (always visible, replaced
  by ours), other story layers' NPCs removed, the mission copy has no `ToggleLayers`. Bolton moved from the closed lower
  room to Vapora (`BAR["moves"]`). The finale icon no longer gives the detector effect (`GeigerCounterLevel` removed
  from the Piston palace copy).

## Steambot crew (`--crew-skins`, off by default)
Tested in game (2026-11-22): navy sailor models on the crew look odd with most weapons (different attach points/poses).
So the crew stays original; sailor and revolutionary models are for allies and NPCs. With the flag: models, names,
taglines (`persona_<name>_tagline` — else "Missing line" under the name), own lines and sailor radio portrait
(`Radio/seabot`); crew portraits (`textures-ui` atlases) unchanged — would need own images.

## Test history
- v1 (2026-11-22): bar and intro work. Problems: steambot crew with odd weapons; captain with new arm; Bolton talking
  from a dark room; detector effect at HQ; missions 1–2 unbeatable (objectives in closed rooms); allies barely move or
  hurt; mission 3 endless reinforcements and not counted; captives mid-room; Spark with fist icon and idle. → all fixed in v2.
- v2: revolutionary model can't walk/hold weapons → allies are sailors again. M1 unbeatable (Spark behind a locked door);
  ally lags from start and barely moves. → fixed in v3.
- v3: allies move better but barely hurt armored enemies and miss; one ally in M1 too few. → v4: damage/accuracy
  difficulty-independent, ricochets, Lever in M1.
- v4: damage still 0 → v5: `Amount` on ally weapons (see "Ally damage").

## Next
- Once everything works — harder missions for "new game +" (new challenges not in the original).
- Own ally visuals (paint) — needs model texture work; for now plain sailor models.

## Check in game (v5)
1. Captain original again, crew original with East progression.
2. Intro: Bolton next to Vapora; a scene on entering the bar after each mission.
3. Allies: steambot sailors in berets; start ahead of the crew, keep up (don't get stuck in walls?), move farther, hit and
   pierce armor (damage 4–9), weapons look fine, advance.
4. M1: Spark in the far upper-left arena, reachable; appears in combat after the scene; arena gather zone releases officers; beatable.
5. M2: Spark is AI, cipher machine reachable, no reinforcements.
6. M3: gather zone opens the hall, "kill all" counts, no reinforcements.
7. M4: consoles open vaults, captives come out and fight.
8. M5, M6 — as before (not yet tested).
9. Navy barks on spotting the squad (bubble over the enemy).
