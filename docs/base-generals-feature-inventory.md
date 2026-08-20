# Base Generals feature inventory — what is LIVE, INERT, or ABSENT

Measured 2026-08-16 against `dev-local` at `bc8ad7bc3`. Zero Hour (`GeneralsMD/`) is the reference;
base Generals (`Generals/`) is the subject.

## Why this document exists

The unit-AI backport reached base Generals as a **permission layer without the machinery it governs**.
Stances shipped, the badges drew, the hotkey worked — and Engage did nothing, because Zero Hour's only
consumer of `Stance::mayReturnFire` is the retaliation path, which base did not have. That was found by
a play-test, not by us.

The failure was not the porting. The commits were accurate: `8c4aa15b8` states plainly that
"ActiveBody's retaliation gate" was "deliberately not ported". The failure was the **summary** written
the same day, which called it a *"PLAYER-VISIBLE PARITY RUN — stances all LANDED"*. A summary that
contradicts its own commit is what survives into the next session, and it is what made "we ported
stances" read as "the stance features work".

So this table records **reachability, not presence**. Three verdicts:

| Verdict | Meaning |
|---|---|
| **LIVE** | Present in base, and something actually calls it. Verified by finding the caller. |
| **INERT** | The symbol exists but nothing can reach it, or it is a hardcoded stub with live callers. **This is the dangerous class** — it looks ported and does nothing. |
| **ABSENT** | Not in base at all. Honest and harmless, as long as it is written down. |

> ⚠️ **Never grade a feature by grepping its name.** Every INERT row below would pass a symbol grep.
> Find the caller, then check the caller can be reached.

---

## 1. Live in base

| Feature | Evidence |
|---|---|
| **Per-unit stances** | `UnitStance.cpp` 375 lines, `isEnabled()` TRUE, badge art + INI deployed, `;` bound by default in shared `MetaEvent.cpp`. One of its gates is dead — see §3. |
| **Retaliation** | Backported `bc8ad7bc3`. `mayReturnFire` 1 call site, same as ZH. Preference bridge confirmed live at runtime; **combat firing confirmed headless 2026-08-16** (§4 step 2: `[RETAL] CALL ... answered=5` + 5 `ENTER`, then kills in the census). |
| **Repeat production** | Right-click trigger (`ControlBar.cpp`), shared dispatch, `ProductionUpdate::markProductionRepeating` override, re-queue at `ProductionUpdate.cpp:890`, save v3. Never seen to run. |
| **Production overview strip** | `MSG_CANCEL_UNIT_CREATE_AT_FACTORY` 6 refs both games (shared Core). |
| **Cameo greying** | Decision in shared `W3DGameWindow.cpp` off `WIN_STATUS_ENABLED`; `Set_Grayscale` chain entirely in Core. |
| **HD cameos** | Data, generated at deploy by `tools/assetpatch/apply.py`. |
| **Building multiselect** | `Object::isMassSelectable` + `controlGroupMixingAllowed`, both with real call sites. |
| **Camera Settings screen** | `ExtrasMenu.cpp` shared in Core; base has the per-game half and `ExtrasMenu.wnd` deploys to `Window/Menus/`. |
| **Camera preferences applied** | `GlobalData.cpp` copies the option prefs into `m_max/minCameraHeight` at startup. |
| **Frame pacing / screenshots** | 9/9 and 5/5 refs — shared Core. |

## 2. Absent from base

### The unit-AI chapter — 2,727 lines, 32 call sites across 10 files

Neither `AISmartBehavior.{h,cpp}` (203 + 936) nor `AITargetScoring.{h,cpp}` (297 + 1291) exists in base.

| Feature | Notes |
|---|---|
| **Smart target picking** (`FEATURE_SMART_TARGET`) | Ranks candidates in priority points instead of taking the nearest. Also gates the splash self-harm veto. |
| **Auto-crush** (`FEATURE_AUTO_CRUSH`) | **The one that prompted this inventory.** In base, `wantToSquishTarget` only returned true for `PLAYER_COMPUTER` — the enemy AI crushes you, your tanks never crush back. That is retail behaviour. **Backported 2026-08-16 (§4 step 3), verified headless**; loses `isCrushClaimedByOther`. The crush-guard followed the same evening (`196788bf1`, both games), plus a passability check so a crush is never chosen against infantry on ground the tank cannot drive on. Known limit written in the code: a crusher parked next to unreachable infantry can die to friendly scatter. |
| **Crush dodge** (`FEATURE_CRUSH_DODGE`) | Infantry sidestep an incoming crusher. |
| **Harvester flee / dozer flee** | `FEATURE_HARVESTER_FLEE`, `FEATURE_DOZER_FLEE`. Hooks in Worker/Dozer/SupplyTruck AI updates. |
| **Self-harm veto** | **Backported 2026-08-16 standalone** (`99c1d5922`, `PartitionFilterSplashSelfHarm`): acquisition filter in `getNextMoodTarget` + fire gate, radius ≥ 15, 1 allied unit or any structure vetoes. Verified: Nuke Cannon holds with a friendly tank in the blast, fires without. `GENERALS42_SELFHARM=0` off. |
| **`maySelfPreserve`** | Avoid's "flee" half. Its only consumer is `AISmartBehavior.cpp:932`. |

### Other absent gameplay work

| Feature | Notes |
|---|---|
| **Counter-battery** (`AIGuard.cpp`) | **Backported 2026-08-16, verified headless** (§4 step 6). Note base retail had no leash at all; the chapter introduces ZH's bounded one. |
| **Settle-facing** | **Backported 2026-08-16, not measured** (§4 step 6). |
| **Static siege** | Guard scan + guard radius done 2026-08-16 (§4 step 6). The `DeployStyleAIUpdate` behaviour half is **BLOCKED**: base's module is a different retail implementation. |
| **Group arrival / FAR-FILL** | `m_groupArrival` 0 refs in base. See §3. |
| **Attack-move standoff** | **Backported 2026-08-16** (`AIStates.cpp` approach early-out re-armed for weapons ≥250 range, `AIUpdate.cpp` A-move poll every 6 frames for moving long-range units; `GENERALS42_NOSTANDOFF=1` / `GENERALS42_NOAMOVESTANDOFF=1` revert). Measured with `basefight.sh human-standoff`: 3 human Tomahawks A-moving onto 3 Battlemasters stop 18wu shorter (centroid x 1410 vs 1428), first kill 227 frames earlier (f445 vs f672), no Tomahawk lost vs one lost. Modest, in line with ZH's numbers. |
| **Patrol** | **Backported 2026-08-16** (`170ba9bc1`): `AI_ATTACK_FOLLOW_PATH` state, command, `groupAttackFollowPath` body, stance override case, yellow route + pending preview in `W3dWaypointBuffer`. Verified with `basefight.sh human-patrol GENERALS42_AILOG=1` (legs cycle 0 1 2 1 0, ENGAGE inside the guard radius, Rangers killed, loop resumes). ⚠️ The memory-pool table (`GameMemoryInitPools_Generals.inl`) needs a line per new state class — the game exits during shell-map load without it. |
| **Group fan / corridor fix** | 9 refs ZH, 0 base. |
| **Bump fix, kill-tech, tooltip work, idle backoff** | Small, all 0 in base. |

### Test harness (blocks verifying anything else)

| Hook | ZH | Base |
|---|---|---|
| `GENERALS42_AISCENARIO` (spawn hostile groups) | yes (+ `power=` since 2026-08-16) | **subset since 2026-08-16** — `atframe= radius= spawn= order= amove= hostile= guard= attack= power=` + `SCENARIO_KEEPRUNNING` (which keeps polling after DONE); output adds `[SCENARIO-GONE]` and `[SCENARIO-HP]`. Not ported: `gate= then= patrol= enter= stance= grab=`, `PASSDUMP`, `SCN_CAM`, the FROZEN trace. |
| `GENERALS42_CENSUS=<N>` (per-player census) | no (has `AISTATS`) | **yes** — the census this document keeps asking for, every N frames; the scenario prints it at order time and at `[SCENARIO-DONE]` |
| `GENERALS42_TRACKPLAYER`, `GENERALS42_AISTATS` | yes | **no** |
| `GENERALS42_SAVEAT` / `GENERALS42_LOADSAVE` | 16 refs | **0** |
| `GENERALS42_AIMATCH`, `_PLAYABLE`, `QUITAFTER`, `NO_INTRO` | yes | yes |

> ⚠️⚠️ **`GENERALS42_AIMATCH_PLAYABLE` gives a seat, not an army.** Measured with a ScoreKeeper census:
> the human seat sits at `built=0/0` forever while the AI reaches `built=73/6` and kills nothing,
> because there is no opponent on the map. Any feature that is human-only — retaliation, stances,
> auto-crush — **cannot fire in that match**. Two long runs (150k and 40k frames) were spent on a test
> incapable of passing before this was measured.
>
> **Census first, then trust a headless combat run.** As of 2026-08-16 base has both the census
> (`GENERALS42_CENSUS`) and the scenario subset, so this is no longer a play-test-only situation.

**Player layout in a base `AIMATCH`, measured with the census (Tournament Desert, 2 AIs):**
`p0` = neutral (empty side name), `p1` = Civilian, `p2` = the local seat, `p3` = ai1, `p4` = ai2.
Without `AIMATCH_PLAYABLE`, `p2` is the Observer and units spawned for it land on `p0` and never
fight. With `AIMATCH_PLAYABLE=<tmpl>`, `p2` is `type=human` — the only seat where human-only
features can fire. Player templates: 2 = America, 3 = China.

## 3. Inert in base — present, unreachable

These are the ones that will waste someone's afternoon.

| Symbol | Where | Why it does nothing |
|---|---|---|
| **`Stance::mayMoveToAttack` in `wantToSquishTarget`** | `AIStates.cpp:1165` | Counted as one of the "seven gates wired" in `8c4aa15b8`. But the only branch that returned true needed `PLAYER_COMPUTER`, and `Stance::stanceOf` returns `STANCE_ENGAGE` for every AI-owned unit by design. **The gate governed a path only AI units reach, and AI units never carry a stance.** Dead code until 2026-08-16 — §4 step 3 added the human branch (`shouldAutoCrush`, which also checks the stance itself), so it now governs a real decision. Not separately measured. |
| **`AIUpdateInterface::isSettled()`** | ~~`AIUpdate.h:343`, hardcoded `FALSE`~~ **removed 2026-08-16** | Was: live consumer in shared `AIPathfind.cpp:10350` (the arrival immovability fix), always false, so the fix never applied. Now: base has no symbol and the shared caller is `#if RTS_ZEROHOUR` (§4 step 4). ABSENT, honestly. |
| **`AIUpdateInterface::isStaticSiege()`** | ~~`AIUpdate.h:338`, hardcoded `false`~~ **overridden 2026-08-16** | Was: live consumer in `Stance::mayMoveToAttack`, base **has** `DeployStyleAIUpdate.cpp` (the Nuke Cannon) but did not recognise it. Now: `DeployStyleAIUpdate::isStaticSiege()` in base, verified `=1` for the Nuke Cannon at runtime (§4 step 4). LIVE. |
| **`AIGroup::groupAttackFollowPath`** | `AIGroup.cpp:2286`, empty body | Reached by shared client code; accepts the patrol order and drops it. Documented as deliberate. |
| **`Stance::mayAutoAcquire`** | `UnitStance.cpp` | No external caller in **either** game — reached only via `passengerMayFire`. Not a base defect; noted so nobody "fixes" it twice. |

## 4. The work plan

**This is the living plan. Update the status markers as work proceeds.**
Status: `TODO` · `IN PROGRESS` · `DONE` · `BLOCKED` · `SKIP`

State at the end of 2026-08-16: steps 1, 3, 4 `DONE`; 2 `IN PROGRESS` (retaliation verified,
two play-test asks left); 5 `DONE` (base verified, ZH same code unrun); 6 `DONE` for the guard half
and `BLOCKED` for the DeployStyle half; 7 `TODO` (its self-harm veto done standalone). Also landed
the same evening, outside the numbered steps: patrol, attack-move standoff, the crush-guard +
crush heartbeat + drive-through fix (both games), the gameplay-only rule
`Stance::behaviourChangesApply()` for every unit-AI change (never the shell map, never a scripted
cinematic), the bridge shroud fix and five other ZH-side fixes base's copies lacked, and one revert
(main-menu hide) after a play-test. Everything is on `dev-local`, nothing pushed.
Every "verified" below means a headless A/B in `harness/basefight.sh` read through the census — a
human play-test of base is still the honest confirmation that it *feels* right.

Ordered so that each step can be *verified* by the time it lands. That is why the harness comes
first: it ships nothing a player can see, and without it every gameplay item below is unverifiable
except by asking the user to play.

### Step 1 — `GENERALS42_AISCENARIO` spawn/hostile subset · `DONE` (2026-08-16, verified)
Backport the spawn + hostile + order half of Zero Hour's scenario harness into base. Not the whole
thing — `spawn=`, `hostile=`, `order=`/`amove=`, and `SCENARIO_KEEPRUNNING` are enough to stage two
groups and watch them fight.
- **What landed:** the subset above plus `GENERALS42_CENSUS=<N>` and a `[SCENARIO-GONE]` line
  (first frame a tracked unit is dead or missing, with its last damage type/amount/source), all in
  `Generals/.../GameLogic.cpp` under `SAGE_TEST_HOOKS`. Zero Hour untouched (relinked only).
  Not ported, on purpose: `gate= then= patrol= enter= stance= attack= guard= grab=`, `PASSDUMP`,
  `SCN_CAM`, the FROZEN trace, and the `KILLTECH`/`TRACKPLAYER`/`AISTATS`/`SAVEAT` hooks.
- **Verified:** `harness/basefight.sh ai-vs-ai` (dev-local only) — 6 America Crusaders attack-move
  into 4 China Battlemasters on Tournament Desert; census at `[SCENARIO-DONE]` f1022:
  America `lost=1 killed=4`, China `lost=4 killed=1`. Deterministic across two runs. The
  `human-amove` variant (Crusaders on the PLAYABLE human seat `p2`) also kills: `killed=3 lost=1`.
- ⚠️ **Alpine Assault has a train.** The first run there lost 4 of 6 Crusaders to
  `RailroadBehavior::onCollide` (`DAMAGE_UNRESISTABLE`, `source=0`); the ScoreKeeper does not
  count a death with no surviving killer as "lost", so the census alone would have hidden it. That
  is what the `[SCENARIO-GONE]` line is for. Bench on Tournament Desert.
- **Why first:** `AIMATCH_PLAYABLE` gives a seat with zero units (see §3), so no human-only feature
  can fire in a headless match today. This is the single thing blocking self-verification.
- **Constraints (checked 2026-08-16, nothing here is frozen):**
  - The hooks are engine code behind `#ifdef SAGE_TEST_HOOKS`, which **defaults OFF**
    (`cmake/config-build.cmake:53`) and is enabled only in our build dir. None of it reaches a
    public build. Keep the backport inside that guard.
  - Harness **scripts** stay local: `/harness/` is gitignored and the public `reshaped` history was
    rewritten to contain zero harness files. Tracked on `dev-local` only — never let one reach `main`.
  - ⚠️ `units-ai-test` is a frozen *branch* (archaeology from before the fork reshape, last commit
    2026-08-10). It is **not** the harness, and it does not restrict this work. An earlier draft of
    this plan said otherwise and was wrong.
- **Done when:** a scripted base-Generals run produces a kill, proven by a ScoreKeeper census.

### Step 2 — Verify the two features already landed but never seen to run · `IN PROGRESS`
No new code. Uses Step 1.
- **Retaliation in combat** · `DONE` (2026-08-16, headless) — `harness/basefight.sh human-idle
  GENERALS42_RETALIATELOG=1`: 6 idle human Crusaders (seat `p2`, `type=human`) are attack-moved
  onto by 4 China Battlemasters. Log shows `[RETAL] f147 CALL victim=585 ... answered=5 declined=1`
  with five `[RETAL] ENTER` lines for the same frame; census at `[SCENARIO-DONE]` f660: America
  `lost=1 killed=4`. Later CALLs read `answered=0 declined=6` because the answerers are no longer
  idle — the retail rule, not a fault. So the §1 row "combat firing still unconfirmed" is closed.
- **Repeat production** · `TODO`, play-test — right-click a unit cameo, confirm the entry re-queues
  at the tail. Needs the control bar; no headless path.
- **Camera range** · `TODO`, play-test — `GENERALS42_CAMLOG=1` plus `GENERALS42_WHEEL` to confirm the
  option-pref clamps are the ones actually applied in a real game. Needs the mouse wheel; no
  headless path.

### Step 3 — Auto-crush · `DONE` (2026-08-16, verified headless; crush-guard + passability follow-up landed the same evening, `196788bf1`)
Roughly 60 lines: a standalone `shouldAutoCrush` plus two call sites (`wantToSquishTarget` and
`canPursue`). Base already has `getCrusherLevel`, `canCrushOrSquish` (identical signature) and
`KINDOF_DONT_AUTO_CRUSH_INFANTRY`.
- **User's scope call, 2026-08-16:** decision only. Drops `isCrushClaimedByOther` (needs
  `AITargetScoring`), so two tanks may charge the same infantryman. Accepted.
- **What landed:** `static Bool shouldAutoCrush(self, victim)` in `Generals/.../AIStates.cpp`, called
  from `wantToSquishTarget` and `canPursue` after the retail `PLAYER_COMPUTER` branches. Guards as
  in ZH: contained victim, `KINDOF_DONT_AUTO_CRUSH_INFANTRY`, `getCrusherLevel() == 0`,
  `Stance::mayMoveToAttack`, `canCrushOrSquish`. `GENERALS42_AUTOCRUSH=0` turns it off; the override is
  ignored in multiplayer and the feature is off in the shell game, as in ZH. No AIData flag needed.
- **Also NOT ported (cost written down here on purpose):** ZH's crush-guard
  `SmartAI::wouldFireHitFriendlyCrusher` (supporting tanks hold auto-fire while an allied crusher is
  mid-crush at the aim point; ZH's play-test note says supporting tanks "shelled their own crusher").
  It needs `splashRadiusOf` and a partition scan from `AISmartBehavior`. Base tanks will keep
  shooting at the infantryman a friendly is driving over. Whether that matters in base is a play-test
  question; nothing here measures it.
- **Verified:** `harness/basefight.sh human-crush` — 4 human Crusaders attack-move onto 6 China
  Redguards 200wu away. ON: 5 Redguards die to `DAMAGE_CRUSH` (`[SCENARIO-GONE] ... type=1`) between
  f244 and f314, all under one tank. OFF (`GENERALS42_AUTOCRUSH=0`): all 6 die to
  `DAMAGE_ARMOR_PIERCING` (`type=2`) between f387 and f1294 — shot, four times slower. Same seed.
- ⚠️ Fixing this **also** fixes the dead stance gate in §3 — the human branch now exists, so
  `Stance::mayMoveToAttack` in `wantToSquishTarget` governs something real. Not separately measured.
- **Done when:** a player-owned tank drives over crushable infantry instead of shooting it. ✔ headless;
  a human play-test is still the honest confirmation that it *feels* right.

### Step 4 — Resolve the inert stubs · `DONE` (2026-08-16)
`isSettled` and `isStaticSiege` must either get real implementations or lose their callers. A
hardcoded stub sitting behind a live caller in shared Core is the exact shape of this whole problem,
and leaving them is how the next inventory finds them again.
- **`isStaticSiege` — real implementation.** `DeployStyleAIUpdate::isStaticSiege()` overridden in base
  with ZH's reach test (`getLargestWeaponRange() >= 250`, not aircraft; `GENERALS42_NOSIEGE=1` off
  switch, `GENERALS42_SIEGE_MINRANGE` moves the bar). The only `DeployStyleAIUpdate` unit in base is
  the Nuke Cannon (`NukeCannonGun` range 350 / minimum 200), so it selects exactly that. **Verified
  live at runtime:** the scenario spawn line now prints `hasAI/crusher/staticSiege` per template —
  `ChinaVehicleNukeLauncher ... staticSiege=1`, `ChinaTankBattleMaster ... staticSiege=0`. Consumer
  `Stance::mayMoveToAttack` (5 call sites in base, all on the approach/acquire path of any AI unit)
  is reachable. Behavioural effect not measured, and small in base: the Nuke Cannon's `VisionRange`
  is 180 against a 350 range, so it never sees a target it would need to walk to. The value of the
  override is Step 6.
- **`isSettled` — caller lost, stub deleted.** Base's `AIUpdateInterface::isSettled()` is gone; the
  shared caller in `Core/.../AIPathfind.cpp` (arrival immovability) is now `#if RTS_ZEROHOUR`, with a
  comment saying why. Base compiles without the symbol, so nothing can quietly read a stub as a
  fix. Bringing it back means porting group arrival (§2), not re-adding a stub. ZH behaviour
  unchanged (rebuilt, `RTS_ZEROHOUR=1` keeps the block).

### Step 5 — Exclude capture targets from auto-acquire · `DONE` (2026-08-16, verified headless in base; ZH same code, compiled, not run)
**New feature, user-requested 2026-08-16.** Guarding planes and tanks destroy the building your
infantry is in the middle of capturing.
- **What landed (both games, identical diff):** `Object::noteBeingCaptured / getRecentCapturer`
  (capturer id + frame, not saved, 60-frame grace), stamped every frame of the capture preparation
  in `SpecialAbilityUpdate::continuePreparation` (infantry and Black Lotus captures);
  `PartitionFilterRejectBeingCaptured` with the one policy `mustSpare(self, other)` (structure + fresh
  capturer + capturer ALLIES with self); the filter added to `AI::findClosestEnemy` (whatever the
  qualifiers say about buildings), `AIGuardMachine::lookForInnerTarget` and
  `AIGuardRetaliateMachine::lookForInnerTarget`; **and** a drop in `AIAttackState::update` for a
  target already being shot when the capture starts — excepted: force-fire and a direct attack
  order from the player or a script (top state `AI_ATTACK_OBJECT` / `_AND_FOLLOW` / `_FORCE` with
  `CMD_FROM_PLAYER`/`CMD_FROM_SCRIPT`). `GENERALS42_SPARE_CAPTURE=0` turns it off (ignored in
  multiplayer).
- **Why the drop exists (found by the test, not the design):** the acquisition filter alone changed
  nothing, because guards near an enemy building are already shooting it before any capture
  begins, and a running `AIAttackState` never re-scans. The design note below still says "three
  call sites, all of which already carry the buildings filter" — that was wrong for
  `AIGuardMachine::lookForInnerTarget`, which carries no buildings filter in either game (guards
  attack any enemy structure in range; that is retail and it is the actual hole).
- **Verified:** `harness/basefight.sh human-capture` — human Black Lotus captures an America power
  plant (180-frame preparation) with 4 human Battlemasters guarding 100wu away. ON: guards had it
  at 500/800 before the capture started, stopped after; the capture completes at f560 and the
  human seat's census goes to `structures=2`. OFF (`GENERALS42_SPARE_CAPTURE=0`): plant destroyed at
  f408 (`[SCENARIO-GONE]`), capture aborted. Needed two new scenario keys, `guard=` and `power=`
  (the latter deferred two frames so the shroud is revealed before `canDoSpecialPowerAtObject`),
  and a `[SCENARIO-HP]` line for spawned structures.
- ⚠️ **Not verified at runtime in Zero Hour** — same code, both games build, no ZH run (ZH's
  scenario has `power=` now but not the census/HP/GONE lines this test reads).
- ⚠️ Not covered on purpose: a player right-click attack on the building keeps going (only the
  filters and auto-picked targets yield); attack-move targets in base cannot include buildings
  anyway (no unit but the Stinger Soldier has `ATTACK_BUILDINGS`).
- **Why it happens:** the capturer holds the target in its own `SpecialAbilityUpdate::m_targetID` and
  sets `OBJECT_STATUS_IS_USING_ABILITY` on *itself*. **The building carries no mark**, so nothing
  downstream can spare it. `PartitionFilterRejectBuildings` already rejects enemy structures for
  human players, but not `KINDOF_FS_BASE_DEFENSE` and not garrisoned-and-able-to-attack ones — that
  second exception is the hole.
- **Design:** a heartbeat registry. The capturer stamps "capturing X, frame N" while its ability
  runs; a new `PartitionFilter` treats X as protected only if the stamp is recent (~60 frames, same
  trick as the counter-battery ally scan). Nothing needs clearing, so it cannot leak, and there is no
  save-format change.
- **Three call sites, all of which already carry the buildings filter:** `AI::findClosestEnemy`
  (`AI.cpp:686`), `AIGuardMachine::lookForInnerTarget`, `AIGuardRetaliateMachine::lookForInnerTarget`.
- **Scope, project decision:** capture targets only — not hacker-disable or booby-trap targets.
- **Applies to both games.** Force-fire bypasses these filters, so deliberately levelling the
  building still works.
- ⚠️ Trade-off the user accepted: while capturing a garrisoned building that is shooting your guards,
  they will now ignore it.

### Step 6 — Static siege, then counter-battery + settle-facing · `DONE` for the guard half (2026-08-16); DeployStyle half `BLOCKED`
One coherent guard chapter, not three errands. Depends on Step 4 giving `isStaticSiege` a real
implementation.
- **What landed (base only, `AIGuard.{h,cpp}`, `AI.cpp`, `AIUpdate.h`):**
  - **Counter-battery**, ZH's design: the guard condition also fires when an ALLY inside the guard
    area is shot (`cbFindAreaAggressor`, freshest-damage pick, throttled to the scan rate); the
    validated aggressor is handed to the state (`m_pendingAggressorID`); ENGAGE may chase to
    guard radius + primary reach, HOLD answers only what it can hit and never steps, only
    `GUARDMODE_NORMAL` may leave the post, aircraft are never chased; area-guard centre/radius fix;
    `follow=false` bugfix in the aggressor attack. `GENERALS42_NOCOUNTERBATTERY=1` restores base
    retail. `GENERALS42_CBLOG=1` traces it.
  - ⚠️ **Base retail differs from ZH retail here.** ZH retail leashes the aggressor answer to the guard
    radius (the "response thrown away before a shot" defect the ZH chapter fixes); **base retail has
    no radius at all** — a base guard chases whoever shot it until `GuardChaseUnitsDuration` runs
    out. So in base the chapter does not widen a leash, it *introduces* ZH's bounded one, so both
    games obey the same rule. Written at the top of `AIGuardAttackAggressorState::onEnter`.
  - **Static siege in the guard**: `PartitionFilterOutsideMinimumRange` on the guard scan for
    `isStaticSiege` units, and `AI::getAdjustedVisionRangeForObject` returns the largest weapon range
    for them (guard radius = reach: 348 for the Nuke Cannon instead of 180×1.8=324; chase 396 → 348).
  - **Settle-facing**: `m_lastEnemyPos` set at fight start in Inner/Outer/Aggressor, `guardSettleFacing`
    from guard idle (with the stale-ANGLE-goal release). `GENERALS42_NOGUARDFACE=1` off.
  - `AIGuardMachine::xfer` v2 → v4 (same fields and versions as ZH); `AIGuardOuterState::loadPostProcess`
    stray-token bugfix (same as ZH). Base's retail state wiring (RETURN first, aggressor → RETURN, no
    aggressor condition on INNER) is kept as is.
- **Verified:** `harness/basefight.sh human-cb` — 4 human Battlemasters guarding, an allied power plant
  100wu inside the area shelled by 2 Tomahawks 380wu from the post. ON: `[CB] AREA … answers for
  ally`, `ANSWER … responseR=365..395 chase`, both Tomahawks dead by f822, plant at 750/1500. OFF
  (`GENERALS42_NOCOUNTERBATTERY=1`): guards never move, plant destroyed at f1130 and its blast kills two
  guards. `human-siege` — human Nuke Cannon guarding: with the rule it acquires Rangers at 330 (radius
  348) and kills all three by f283 while ignoring the two inside minimum range; with
  `GENERALS42_NOSIEGE=1` it acquires the near ones (radius 324, dist 110), never hits them, never
  reaches the far ones, and dies at f1075. Settle-facing: **landed, not measured** (no heading readout
  in the base harness).
- **BLOCKED — the DeployStyle half.** ZH's static-siege *behaviour* (dwell before folding, stay
  planted on a real target, patrol/attack-move handling, `isInAttackState`/`isInGuardIdleState`
  virtuals on the state machine) is written against ZH's `DeployStyleAIUpdate`, which is a **different
  retail implementation** from base's (`m_hasOutsideCommand`/`m_designatedTargetID` bookkeeping vs
  ZH's `isInAttackState`/`m_undeployWantedSince`). It is not a marker port; it needs either ZH's whole
  module brought over (a retail behaviour change for the base Nuke Cannon) or a fresh design against
  base's module. Not attempted. Base's Nuke Cannon keeps its retail deploy/undeploy cadence.
- Needed one more scenario key, `attack=` (the right-click attack order), so the enemy artillery
  actually shells the ally; base's `KEEPRUNNING` now keeps polling after `[SCENARIO-DONE]`.

### Step 7 — `AISmartBehavior` + `AITargetScoring` · `TODO` — its own chapter (self-harm veto already done standalone, see §2)
2,727 lines, 32 call sites, 10 files. **Its own chapter.** Do not attempt piecemeal — Step 3 exists
precisely so the one feature with a play-test behind it does not have to wait for this. Not started
on 2026-08-16 on purpose: steps 1–6 landed that day and this one deserves a fresh session, a
census-first harness plan (`basefight.sh` now has the pieces: `guard= attack= power=`, `[SCENARIO-GONE]`,
`[SCENARIO-HP]`), and a decision on which of the six behaviours are wanted in base at all.

### Not scheduled
- ~~**Patrol**~~ — done 2026-08-16 (`170ba9bc1`), see §2.
- ~~**Attack-move standoff**~~ — done 2026-08-16 (`5bf426534`), see §2.
- **Group fan / corridor fix, bump fix, kill-tech, tooltips, idle backoff** — small, no user report
  behind any of them.

## 5. Rules going forward

- A feature is **not** "ported" until a caller has been found and the caller has been shown to be
  reachable. Symbol presence proves nothing.
- If a commit says a gate was deliberately not ported, **the summary must say so too**. The summary is
  what the next session reads.
- Prefer "landed, unverified" over "landed". They are different claims.
- When a backport needs a stub, write down what the stub costs in this file, not only in the source.
