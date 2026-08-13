---
applyTo: '**/*.{cpp,h,hpp,c}'
---

## Code Quality & Maintainability

- **Scope discipline**: Focus on cross-platform port (SDL3, Vulkan, SDL3_mixer). Avoid unrelated refactors.
- **Root cause**: Fix underlying issues, not symptoms. No lazy workarounds.
- **Isolation**: Platform-specific code stays in platform layers (`Core/GameEngineDevice/`, `Core/Libraries/Source/Platform/`)
- **Fallback paths**: Keep legacy Windows paths (DX8, Miles) intact behind `#ifdef` guards for VC6 baseline.
- **Determinism**: Never break gameplay determinism. Rendering/audio changes must not affect logic.
- **One audio backend**: SDL3_mixer is the only audio backend (OpenAL and MiniAudio were removed on 13/08/2026), so there is nothing to backport. Its spatialization is ours and is measured against openal-soft — see `harness/sdl3mixer-spike/README.md` before changing it.
- **Generals Backporting**: All general bugfixes and improvements must be backported to the Generals base game.

## Code Style & Conventions

- **English only**: All code, comments, identifiers in English.
- **No lazy solutions**: No empty stubs, empty `catch` blocks, or commented-out code.
- **C++ heritage**: Maintain consistency with surrounding legacy code patterns.
- **Change annotation**: Every user-facing code change needs `// Retro42 @keyword DD/MM/YYYY Description` above it.
  - Keywords: `@bugfix` / `@feature` / `@performance` / `@refactor` / `@tweak` / `@build`
  - `Retro42` is this fork's marker. Inherited `TheSuperHackers @` and `GeneralsX @` markers are
    attribution for other people's work — keep them, never retag them.
- **File headers follow provenance**: EA-derived files keep the EA header; files written here use the
  `Copyright 2026 Retro42` header (see `GameLogic/UnitStance.h`); files reimplemented from a third
  party name that party and its licence in the header. See CONTRIBUTING.md.
- **Upstream PR attribution**: When implementing work derived from a specific upstream PR, add an adjacent comment:
  - `// Upstream reference: <author>, PR #<id>` and the full GitHub URL.

## Platform Isolation Patterns

**Good** — Platform-specific code isolated in device/platform layers:
```cpp
// Core/GameEngineDevice/Include/w3dgraphicsdevice.h
#ifdef _WIN32
    #include <windows.h>
#else
    #include "CompatLib/Include/windows_compat.h"
#endif
```

**Bad** — Platform code leaking into game logic:
```cpp
// GeneralsMD/Code/GameEngine/GameLogic/object.cpp -- WRONG
#ifdef __linux__
    // Linux-specific hack in gameplay code
#endif
```

SDL3 is the unified platform layer — no native POSIX (`pthread_*`, `open()`), Win32, or Cocoa calls in game code.
