# HOWTO: Investigating SyncCrashes (Desyncs) in LAN / Online Multiplayer

When playing Command & Conquer: Generals or Zero Hour over a network, all clients must maintain a perfectly synchronized game state. If the simulation diverges even slightly (a "desync" or "SyncCrash"), the game stops and drops players to prevent the match from breaking further.

This guide explains how determinism works in the SAGE engine, our modernization efforts, and how you can help us debug desyncs by providing Deep CRC telemetry.

## 1. The Theory of Determinism

RTS games like Generals do not send the positions of every unit over the network. Instead, they use a **deterministic lockstep model**. Only player inputs (clicks, commands, build orders) are sent across the network. Every computer runs the exact same simulation logic, math, and physics frame-by-frame. As long as the math is identical across all machines, the game states will remain perfectly in sync.

However, different CPU architectures (like x86_64 on Linux/Windows and ARM64 on Apple Silicon) handle floating-point math slightly differently at the hardware level. A function like `sin()`, `cos()`, or even a simple division can yield a result that is 0.0000001 off on a Mac compared to a Linux PC. Within a few frames, that microscopic difference cascades—a tank turns at a slightly different angle, a bullet misses instead of hitting, and the game crashes with a Sync error.

## 2. Our Solution: Mathematical Parity

To bridge the gap between platforms, Generals42 implements strict rules:
* **`WWMath` Wrappers:** We do not use the native OS math libraries (`libc` or `libm`) for simulation logic. All transcendental math passes through our own deterministic `WWMath` library, written so that ARM64 and x86_64 produce the same results.
* **FPU State Isolation:** Audio drivers often change the CPU's hardware rounding modes for performance. We heavily isolate these systems using `ScopedFPUGuard` to prevent audio threads from "leaking" their hardware settings into the main game thread.
* **FMA Contraction Disabled:** We strictly disable compiler optimizations like Fused Multiply-Add (FMA) that alter intermediate math precision.

So far this has only been used on x86_64; matches between different kinds of processors have not been
tried.

## 3. Deep CRC Telemetry

If you experience a SyncCrash, the game automatically dumps a "Deep CRC" memory snapshot containing the last 64 frames of state data right before the divergence occurred.

These binary files are saved in the game's `Debug` folder. You will find files named `deep_crc_<date and time>_f<frame>.bin`.

**Where to find the logs:**
* **macOS:** `~/Library/Application Support/Generals42/GeneralsZH/Debug/`
* **Linux:** `~/.local/share/Generals42/GeneralsZH/Debug/`

## 4. Reporting Desyncs

If you identify a desync and can reproduce it, we want to know! 

1. Gather the `deep_crc_*.bin` files from **all** players in the match. One file is not enough: a desync
   is a disagreement between computers.
2. If possible, zip the `Replays` folder for that match.
3. Open a **New Issue** on our GitHub repository with the label `bug` and `network`.
4. Attach the logs and explain what happened right before the crash (e.g. "happened when a specific unit fired a weapon" or "happened instantly on load").

If you're a developer and traced the divergence to a specific C++ class (e.g. `Weapon` or `Locomotor`), feel free to submit a Pull Request with a fix using the `WWMath` deterministic wrappers!
