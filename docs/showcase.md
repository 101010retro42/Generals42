# Features in detail

What each addition actually does, and how to use it. The [README](../README.md) has the
high-level list; this page is the detail behind it.

Screenshots are from a real skirmish on Linux at 2880x1920.

> The screenshots show Command & Conquer: Generals — Zero Hour running through this fork. All
> game art belongs to EA. Generals42 ships no game assets — it reads the ones you already own.

---

## Production and construction overview

![A base with the overview strip along the top](images/showcase/overview-full.jpg)

A strip across the top of the screen shows everything your base is currently making — in one
place, without cycling through buildings. It holds two kinds of tile:

![The strip close up: unit tiles and construction tiles side by side](images/showcase/overview-zoom.jpg)

- **A factory producing something** — the cameo of what is being built, a progress clock, and the
  queue depth. Above, that is 5 infantry, 2 Humvees and 2 aircraft on the way.
- **A building under construction** — its cameo with the completion percentage as a bare number,
  the same figure floating over the half-built structure itself.

What you can do with a tile:

- **Left-click** — selects that building and jumps the camera to it. Useful when a factory
  finishes and you want to re-queue without hunting for it.
- **Right-click** — cancels that factory's **most recently queued entry**, and it works the same
  whether that entry is a unit or an **upgrade**. Your current selection is left alone, so you can
  cancel a stray order without losing the army you had selected.
- **Right-click on a construction tile** does nothing — a building being built is not a queue, so
  there is nothing to take off the end. Cancel those at the building itself.

---

## Several buildings at once

Stock lets you select one building at a time. Here you can select many of the same kind and treat
them as one.

![Power plants selected, with the Control Rods upgrade in the command bar](images/showcase/multi-building-upgrade.jpg)

Every power plant in the base is selected, and because the selection is homogeneous the command
bar shows their shared options instead of going blank — including the **Control Rods** upgrade.
One click buys it for **all of them**.

![The overview strip showing every plant upgrading at once](images/showcase/multi-building-progress.jpg)

The strip then shows one tile per plant, all running the same upgrade, so you can watch the whole
batch complete. This is also where right-clicking a tile is worth knowing: it cancels an upgrade
just as it cancels a unit.

---

## Factories, queues and the gather point

![Seven war factories selected, their rally lines converging on one gather point](images/showcase/factories-gather-point.jpg)

The same works for production buildings. Seven war factories are selected here, and you get the
full build menu once rather than per building. An order is **distributed between them** rather
than piling onto one, so seven factories each start a tank instead of one factory queueing seven.

Each selected factory draws a line to its gather point, and setting one while they are all
selected sets it for the lot — so a batch built across seven buildings arrives in one place
instead of trickling out of seven doors.

---

## Continuous recruitment

![The strip with repeat markers](images/showcase/production-strip.jpg)

**Right-click a unit's build button** and that factory keeps rebuilding that unit instead of
stopping after one. In the strip a repeating factory is marked with **R** — above, seven war
factories, all seven looping.

How it behaves:

- The number is the queue depth and the **R** is the loop flag, so `4R` means four queued and
  looping. The count is only printed when it is above one, so a bare **R** is a factory looping
  with a single entry queued — still repeating, just nothing stacked behind it.
- When a repeating entry finishes it goes back onto the **tail** of that factory's queue.
- You can keep adding to a repeating factory. Queue three more of something else and they build
  in order; the repeating entry keeps coming back around behind them, so the loop survives
  whatever else you push through.
- It stops when you cancel it — right-click the strip tile, or the entry in the factory itself.
- If you run out of money the loop waits rather than dying, and picks up again once you can
  afford it.

---

## Stances — dozers, workers and supply units

![A dozer at work beside a barracks](images/showcase/stance-dozer-full.jpg)

Every unit carries a stance, shown as three badges under its cameo with the active one lit. Click
a badge to set it.

![The dozer's cameo showing the three economy stance badges](images/showcase/stance-dozer.jpg)

Economy units get their own icon set, and each rung means something different for them than it
does for a tank:

| Stance | What it does |
|---|---|
| **Crush** | Runs over a small crushable threat; if it cannot, it retreats instead. |
| **Keep working** | Never moves, takes the hits. For when you would rather lose the harvester than the harvest. |
| **Flee** | Retreats from anything that could kill it, and never charges. |

The icons say the same thing: a blade, a set of gears, a running figure.

**A builder part-way through a job never runs.** A dozer or worker that is building, repairing or
fortifying stays and finishes whatever its stance says — the job is treated as a commitment, not
something to abandon under fire. Fleeing only applies to one that is idle, hauling, or on its way
somewhere.

![A Chinook's cameo with the same badges](images/showcase/stance-badges.jpg)

**A quirk worth knowing:** crushing needs something to crush *with*. A Chinook or a GLA Worker
cannot crush anything, so for them **Crush and Flee come out the same** — both retreat.
That is deliberate rather than an oversight: there is no per-unit list of allowed stances, so a
rung that has nothing to do simply falls back to the next sensible behaviour.

---

## Stances — combat units

![A Paladin's cameo with the three combat stance badges](images/showcase/stance-tank.jpg)

Fighting units get shell icons instead: a shell for fire at will, a planted shell for stand your
ground, a crossed-out shell for hold fire. The same three rungs:

| Stance | What a combat unit does |
|---|---|
| **Engage** | Fires at will, and will move on what it spots — joining a nearby fight or pursuing. |
| **Hold** | Stands its ground. Fires at anything in range but never moves itself, including no dodging. |
| **Avoid** | Holds fire entirely. It still dodges, so it will get out of the way rather than die quietly. |

**A stance governs initiative, never an order.** While a unit is carrying out something you told
it to do — Attack, Defend, Patrol, **Attack-Move**, Hunt — the stance steps aside completely and
the unit behaves exactly as it always has. Attack-move means "stop and kill things on the way" and
is honoured in full whatever the stance says. The stance only decides what a unit does when it is
idle or simply moving: whether it goes looking for a fight, walks into one, or keeps quiet.

**The one place a stance meets an order** is defending. When a guarding unit is shelled from
beyond its guard radius, it always fires back — that is the Defend order's business. But whether
it may *leave its post* to close on the shooter is initiative, and the stance decides: **Engage**
goes after it, **Hold** stays and answers from where it stands.

---

## Defending a position

Two fixes to what a unit on Defend actually does.

**It answers fire it can reach.** In retail, a defender shelled from outside its guard circle just
dies without shooting back, so artillery parked at the edge works unpunished. That circle comes
from what the unit can *see*, and long-range units were never given the sight to match their
reach — a Tomahawk sees 180 and shoots 348. Now a defender answers anything its weapon can reach.
Whether it may leave its post to close the distance is what the stance decides.

Guarding an **area** also worked badly: those units would engage, then break off and walk home in
the middle of the fight. They now hold the area properly.

**It faces the right way afterwards.** A unit that leaves its post to fight and then walks back
used to keep whatever heading the return trip left it with — frequently rear-on to where the
enemy is coming from. Now, once it is back on post, it **turns in place** to face where the
attacker was when the fight started. Only units that can come to a full stop do this — an
aircraft that has to keep flying has no standing heading to correct, so it is skipped.

On a bridge or any single approach, that is the difference between a line that is already
pointing at the next attack and one that has to rotate first.

---

## Self-preservation

Retail units mostly stand still and take whatever is coming. Four behaviours let them look after
themselves, each one separately switchable:

- **Harvesters flee.** A hauler under attack estimates the incoming damage against its own armour
  and leaves if that will kill it. It is a threat assessment, not a panic reflex — a couple of
  rifles plinking at it is a nuisance, not a reason to abandon the run.
- **Dozers do too**, on their own switch. This is a deliberately separate feature because it is a
  much more visible change to ordinary play: retail dozers simply stand there.
- **Your infantry sidestep crushers.** A footsoldier about to be run over steps out of the path,
  with a cooldown afterwards so a determined tank still runs it down. Only your own infantry do
  this — it is deliberately off for AI-owned infantry, whose scripts already move them out of the
  way and were being fought by our version rather than helped.
- **Vehicles crush weak infantry on their own.** The engine already did this for the AI; here it
  is extended to your units. Kept deliberately modest: only real crushers against crushable,
  non-garrisoned targets, and never units flagged not to be auto-crushed.

That last one needed a companion fix. Tank shells splash, so supporting tanks were firing into the
spot an allied crusher was about to occupy and killing it. Auto-fire is now vetoed for the moment
of the crush — your own force-fire is still obeyed.

---

## Smarter target picking

Retail shoots whatever is closest. Units here weigh up what a target is worth killing — what it
costs, whether it is an economy or support unit, and how dangerous it is to the unit doing the
shooting.

- **They stop wasting shots.** Once a target has enough damage already heading its way to kill it,
  the rest of the group looks for something else. Concentrating fire is still correct play, so
  only genuinely wasted shots are discouraged, not the second and third shooter.
- **They refuse shots that would hit your own base.** Splash weapons no longer fire when the blast
  would land on your own buildings — which is why Inferno Cannons used to shell each other.

It only changes what a unit *prefers*, never what it is allowed to attack, so scripted campaign
priorities keep working.

---

## Siege discipline

Artillery used to drive into the base defences it was supposed to out-range. Now it **stops as
soon as its weapon bears** and fires from there, whether you ordered the attack directly or sent
it in on attack-move.

This applies to the genuinely long-ranged units — Scud Launcher, Rocket Buggy, Nuke Cannon,
Inferno Cannon, Tomahawk. Tanks and infantry still close in as they always did, and aircraft are
untouched.

**Deploying units also stop flapping.** A Nuke Cannon that has set up stays set up between shots
instead of packing and unpacking, and one that is travelling does not deploy at the first thing it
passes.

---

## Moving as a group

Order an army somewhere in stock and it tends to collapse into a single file — especially on a
curve or working its way around an obstacle, where everyone funnels onto the same line and the
back of the group arrives long after the front.

A group move here travels as **several lines** instead of one, and the group **settles much
faster** once it arrives rather than shuffling itself into place at the destination.

---

## Splitting a selection

![Per-type icons with counts on a mixed selection](images/showcase/selection-icons.jpg)

Select a mixed group and the command bar fills its spare slots with **one icon per unit type and
how many of them you have** — above, 73 Paladins and 4 Crusaders. The icons are ordered dozers
and harvesters first, then infantry, ground vehicles, aircraft.

- **Left-click** an icon — narrow the selection down to just that type.
- **Right-click** an icon — drop that type out of the selection and keep the rest.

So pulling the Comanches out of a ball of tanks, or dropping the dozer you accidentally boxed in
with the army, is one click. Stock gives you no way to take a selection apart once you have made
it.

---

## Sharper build icons

![The same Paladin cameo drawn from 60x48 art and from 120x96 art](images/showcase/hd-cameos.jpg)

Retail authored every unit and building **twice**: a 60x48 image for the build button, sized for
800x600 screens, and a 120x96 portrait for the selection panel. At today's resolutions the buttons
are drawn large and that 60x48 art goes soft — except the USA Ranger, whose button EA appears to
have pointed at its portrait region by accident, making it the one crisp icon on the panel.

This does the Ranger's trick for everyone: **182 build cameos** are repointed at the bigger art
that was already sitting in your game files. Above is the same Paladin button drawn both ways, at
the same size.

Nothing is shipped or modified — `tools/assetpatch/apply.py` reads your own `.big` archives and
writes a loose override into your game directory, which you can delete at any time. Because the
atlas coordinates come from your install, re-run it if you use a different localization.

**What it does not cover:** only units and buildings got the larger art, so upgrades, generals'
powers and unit commands like Stop or Guard keep their original icons — there is nothing bigger to
point them at. About half the buttons on the panel benefit.

---

## Captured enemy powers

Capture an enemy superweapon and stock makes you go and select the building to fire it. Here it
appears in your own right-hand shortcut bar alongside your superweapons and generals' powers, with
the owning faction's icon and variant, firing from whichever captured building is most ready.

It covers what you can actually use: the three superweapons, the Laser general's cannon variant,
and a captured USA base's **Spy Satellite scan** and **CIA intelligence** sweep — all of which
require no science and no upgrade. Powers locked behind a general's promotion stay hidden, because
the engine refuses to fire those for a player who never earned the science; showing the button
would just be a lie.

---

## Patrol routes

![Placing a patrol route with the Defend button](images/showcase/patrol-route.jpg)

This is the stock Defend order extended, not a new command. Press Defend and you get the usual
guard circle; then hold Alt and click a few points, and the route draws in yellow as you place
it. On release the units attack-follow that route forever, ping-ponging between the ends — and
they take the Defend radius with them, engaging what comes inside it and breaking off a chase
that drags them too far from the path.

Stock stops at the circle: units hold one spot and nothing more.

---

## Running natively

![A large armoured assault](images/showcase/army-assault.jpg)

The renderer is native Vulkan — the Direct3D 8 and translation layers are gone, and every shader
ships precompiled, so nothing is compiled while you play. The game starts at your monitor's
resolution on the highest detail preset, with the render rate uncapped and the simulation still
locked to the speed the game was authored for.

Unit animation is spread across cores and the skinning is done on the GPU, which is what keeps
armies this size moving.

---

## First run, and screenshots

**A fresh install just works.** Retail probed a 2003 hardware table here — its rows end at a
Radeon 9700 and a 3 GHz Pentium 4 — and anything that runs a Vulkan port outclasses every row of
it, so the quiz is gone: the recommendation is simply the highest detail level, and the game
starts at your monitor's resolution rather than 800x600.

**Screenshots are lossless and don't stall the game.** F12 writes a PNG into your Pictures folder,
encoded on a background thread so the frame it came from is not held up. The on-screen message
area and the cursor text are deliberately kept out of the shot.

---

## Camera settings

![The Camera Settings page](images/showcase/camera-settings.jpg)

Stock gives you a scroll-speed slider and nothing else — the zoom limits are fixed at values
chosen for 800x600 screens, and the one button that might have held more was removed upstream for
crashing. This page is built in its place:

- **Max / Min Camera Height** — how far out and in you can zoom.
- **Camera Pitch** — the default viewing angle.
- **Scroll Speed** — moved here from the main options screen.
- **Terrain Draw Distance**.
- **MMB Pitch Drag** — the toggle for the next part.

### Pitching the view

With **MMB Pitch Drag** on, holding the middle mouse button and moving up and down tilts the
camera as well as rotating it, the way a modern RTS does. You can go from almost overhead:

![A near-overhead view](images/showcase/camera-pitch-high.jpg)

down to nearly ground level, looking along the horizon:

![A low, near-horizon view](images/showcase/camera-pitch-low.jpg)

**To get back to normal, click the middle mouse button without dragging.** A middle-click that
does not move resets the pitch, the rotation and the zoom together, and re-centres the pivot on
the ground — so however far you have tumbled the view, one click puts it back.

---

## Turning any of it off

Every behaviour change on this page has its own switch, set through a `GENERALS42_*` environment
variable — so a change you dislike can be reverted on its own without giving up the rest, and a
regression can be bisected to one feature. The unit-AI ones are simulation-side and deterministic:
turning one off changes what the game computes, so replays recorded with different settings will
not line up. An in-game settings page for these is planned; today the environment variable is the
only control.
