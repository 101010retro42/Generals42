# Generals42 - Linux Build

Builds both games as native 64-bit programs: Vulkan for graphics, SDL3 for window and input,
SDL3_mixer for sound, FFmpeg for video. No Wine.

The steps below are the ones the compile check runs in an empty Ubuntu 26.04 on every push
(`.github/workflows/compile-check.yml`). On another distribution, install the same tools and
libraries under the names they have there.

## 1. Build tools and libraries

CMake 3.25 or newer, Ninja and a compiler with C++20 (GCC or Clang). On Ubuntu 26.04:

```bash
sudo apt install build-essential cmake ninja-build nasm git curl ca-certificates zip unzip tar pkg-config python3 \
  autoconf automake autoconf-archive libtool libltdl-dev gperf \
  libasound2-dev libpulse-dev libpipewire-0.3-dev libpng-dev zlib1g-dev \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev \
  libxkbcommon-dev libwayland-dev libdecor-0-dev libdrm-dev libgbm-dev libegl1-mesa-dev libgl1-mesa-dev \
  libdbus-1-dev libudev-dev libvulkan-dev
```

SDL3 is not in the list: the build downloads and compiles the version it needs.

## 2. vcpkg

vcpkg builds the remaining libraries, FFmpeg among them. Clone it completely (no `--depth`), and
set `VCPKG_ROOT` in every terminal you build from:

```bash
git clone https://github.com/microsoft/vcpkg.git ~/vcpkg
~/vcpkg/bootstrap-vcpkg.sh -disableMetrics
export VCPKG_ROOT=~/vcpkg
```

## 3. Build

```bash
git clone https://github.com/101010retro42/Generals42.git
cd Generals42
cmake --preset linux64-deploy
cmake --build build/linux64-deploy --target z_generals g_generals
```

The first `cmake --preset` takes several minutes because it builds the libraries; later runs reuse
them. The programs are:

| Game | Target | Program |
|---|---|---|
| Zero Hour | `z_generals` | `build/linux64-deploy/GeneralsMD/Generals42ZH` |
| Generals | `g_generals` | `build/linux64-deploy/Generals/Generals42` |

If the computer runs out of memory while compiling, use fewer jobs at once: add `-j 4`.

## 4. Install and start

Put your own game files in place first, see
[GETTING_THE_GAME_FILES.md](../HOWTO/GETTING_THE_GAME_FILES.md). Then:

```bash
scripts/build/linux/deploy-linux-zh.sh    # copies the program and its libraries to ~/Generals42/GeneralsZH
scripts/build/linux/run-linux-zh.sh
```

For Generals the scripts are `deploy-linux.sh` and `run-linux.sh`.

## When something goes wrong

- **CMake does not find vcpkg:** `VCPKG_ROOT` is not set in this terminal.
- **The build is in a strange state after an update:** delete `build/linux64-deploy` and start again
  at step 3. The libraries are kept by vcpkg.
- **The game does not start or reports no graphics device:** check the Vulkan driver with
  `vulkaninfo --summary` (package `vulkan-tools`). On Ubuntu, `mesa-vulkan-drivers` has the drivers
  for AMD and Intel.

Anything else: [open an issue](https://github.com/101010retro42/Generals42/issues).
