---
applyTo: 'scripts/build/macos/**'
---

## macOS Architecture

- SDL3 for windowing/input.
- Native Vulkan through MoltenVK: Vulkan → Metal.
- SDL3_mixer for audio. Untested on macOS: the preset selects it, but nobody here has a Mac.
- Target: **ARM64 (Apple Silicon)**, macOS 15.0+.
- Universal binary (arm64 + x86_64) planned.

## Key Considerations

- Vulkan SDK **must** be from LunarG — provides MoltenVK ICD JSON. Not from Homebrew.
- Vulkan SDK path: `~/VulkanSDK/<version>/macOS/` — must contain `libvulkan.dylib` and `libMoltenVK.dylib`.

## Build Workflow

```bash
# Prerequisites (once)
brew install cmake ninja meson
# + LunarG Vulkan SDK: https://vulkan.lunarg.com/sdk/home#mac

./scripts/build/macos/build-macos-zh.sh      # configure + build
./scripts/build/macos/deploy-macos-zh.sh     # copy to ~/Generals42/GeneralsMD/
./scripts/build/macos/run-macos-zh.sh -win   # launch windowed
```

## macOS-Specific Notes

- **SDL3**: fetched via CMake FetchContent — no system package needed.
- **No Cocoa/Metal calls in game code**: all platform access through the SDL3 and Vulkan layers.
