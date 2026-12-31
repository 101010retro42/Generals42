# Generals42

Vibe-coding fun upgrades to **Command & Conquer: Generals — Zero Hour**.

Built on the community source release maintained by
[TheSuperHackers](https://github.com/TheSuperHackers/GeneralsGameCode) and on
[GeneralsX](https://github.com/fbraz3/GeneralsX), which did a lot of the cross-platform
groundwork this fork stands on — we expect to keep syncing from it.

## Goals

- One and the same backend on Windows and Linux, and on mobile devices in the future: Vulkan
  for graphics, SDL3 for window and input, SDL3_mixer for sound. No separate version of the
  game for each system.
- Cleaning out everything non-Vulkan that remains from the porting era.
- Fun quality-of-life upgrades.
- Unit AI upgrades — judged by play-testing: a behavior has to feel right in a real match.

This project is single-player focused; online play is not the focus right now. No new art
or assets planned either — this is code work relying on what the game already has.

![A Generals42 armoured push](docs/images/showcase/army-assault.jpg)

Native Vulkan, at your monitor's resolution and refresh rate — with the simulation still
locked to the speed the game was authored for.

![The production overview strip](docs/images/showcase/overview-zoom.jpg)

Every factory's queue and every building under construction in one strip. Click a tile to jump
to it, right-click to cancel its last order.

![Build icons drawn from 60x48 art and from 120x96 art](docs/images/showcase/hd-cameos.jpg)

Build icons repointed at the larger art already sitting in your own game files.

**[Features in detail →](docs/showcase.md)** — stances, patrol routes, multi-building selection,
selection splitting, the camera page, and the rest, with screenshots of each.

## What we have so far

Rendering and platform:
- Full native Vulkan backend (the old D3D8/DXVK and GLES paths are retired). All shaders ship
  as precompiled SPIR-V — no shader compiler at runtime.
- Runs at your monitor's resolution and refresh rate, with the simulation locked to the
  authored game speed.
- GPU-instanced unit skinning and parallel animation updates.
- First run just works: highest quality preset, native resolution, no 2003 hardware quiz.
- Stutter-free screenshots (background-encoded PNG).

Audio:
- SDL3_mixer is the sound backend, with 3D sound placement reimplemented to match what the
  game rendered before. Decoding moved off the game thread, and a batch of speech and
  scripted-audio fixes came with it.

Units and AI:
- Group movement rework: an army moves as a wide column instead of a single file, at one
  speed, and large armies actually reach their destination.
- Combat and movement fixes: an army sent at a distant target drives there and attacks
  together, soldiers that step aside for a tank carry on with their order, and the computer
  player's area guards no longer chase you across the map.
- Per-unit stances (Engage, Hold, Avoid) with badges on the unit cameo.
- Retaliation upgrades: units guarding an area actually answer artillery fire that lands
  inside it, instead of watching their post get shelled from just outside their vision.
- Patrolling: give Defend a route and units attack-follow it forever, ping-ponging between
  the waypoints.
- Defenders that leave their post to fight return and then turn to face where the attack came
  from, instead of keeping whatever heading the walk back left them with.
- Self-preservation: harvesters and dozers flee attackers that would kill them, infantry
  sidesteps incoming crushers, vehicles crush weak infantry on their own.
- Smarter target picking: units coordinate targets instead of overkilling one, value enemy
  economy and specialists properly, and avoid shots that would hit their own side.
- Siege discipline: attack-moving artillery stops at weapon range instead of driving into
  the base defenses, the Nuke Cannon sets up and holds like a real emplacement, and deploy
  units no longer flap between packing and unpacking.

Interface:
- Global production overview: one strip showing every factory's queue and every building
  under construction — click to jump, right-click to cancel.
- Continuous recruitment: set a factory to repeat its queue.
- Select multiple factories at once and distribute unit orders and upgrades between them.
- Split a mixed selection apart by unit type from the command bar.
- Captured enemy superweapons and base powers fire from your own shortcut bar.
- HD build icons for units and buildings, generated from your own game files
  (`tools/assetpatch/`).
- A camera settings page (zoom limits, scroll speed, middle-mouse pitch).

The simulation differs from the original game on purpose: replays recorded with the original
game or another build do not play back correctly, and network games need the same build on
every machine.

## Maintenance — ongoing work

- Keep syncing from upstream (GeneralsX / TheSuperHackers) for as long as possible.
- Make sure the campaigns still play through cleanly.
- Finish the non-Vulkan cleanup: the remaining D3D8-era compatibility scaffolding goes away
  once nothing needs it.
- Prepare for mobile: the same backend should run on an Android tablet some day, so the code
  should not care what processor it runs on. Touch controls would come with that.
- Localization for the new interface pages.

## Longer term — where we're going

- Enemy AI, in a big way: not just tweaking the scripted skirmish AI, but analyzing how it
  actually fights and rebuilding what falls short — up to an AI director shaping the whole
  opposition.
- Working on the Generals' Challenge system: making it more fun and more challenging, and
  maybe growing the number of challenges.

## Platforms

Developed and tested on Linux. Windows x64 builds and runs with the same SDL3 + Vulkan
stack (`windows-vulkan` preset, see [docs/BUILD/WINDOWS.md](docs/BUILD/WINDOWS.md)) — early, but real. Other
platforms have not been tried yet.

Both games are in: Zero Hour, and base Generals — rebuilt on the same shared engine.
Base Generals has part of the features in the [showcase](docs/showcase.md); the group movement
and most of the smarter unit behavior are in Zero Hour only.

## What you need

The game's original files (the `.big` archives of Zero Hour and base Generals). It is tested
with the Steam version, other releases may work: see
[Getting the game files](docs/HOWTO/GETTING_THE_GAME_FILES.md). This repository contains no game content.

## Building

```
cmake --preset linux64-deploy
cmake --build build/linux64-deploy --target Generals42ZH
scripts/build/linux/deploy-linux-zh.sh
```

These are the last steps on Linux. The packages to install first and the vcpkg setup are in
[docs/BUILD/LINUX.md](docs/BUILD/LINUX.md); for Windows see
[docs/BUILD/WINDOWS.md](docs/BUILD/WINDOWS.md). The game needs a graphics card with Vulkan.

## License and legal

All code is GPLv3 (see [LICENSE.md](LICENSE.md)). This project builds on EA's 2025 source
release, TheSuperHackers' restoration of it, and fbraz3's GeneralsX cross-platform port —
files record their origin in headers and tagged comments. Vendored third-party components
keep their own licenses.

EA has not endorsed and does not support this product. All trademarks are the property of
their respective owners.
