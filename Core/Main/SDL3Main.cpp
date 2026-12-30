/*
**	Command & Conquer Generals(tm) / Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** SDL3Main.cpp
**
** Entry point for Linux builds using SDL3 windowing and native Vulkan graphics.
**
** TheSuperHackers @feature CnC_Generals_Linux 07/02/2026
** Entry point replaces WinMain() for Linux builds.
** Instantiates SDL3GameEngine and calls GameMain().
*/

// Retro42 16/08/2026 SAGE_USE_SDL3, not !_WIN32: this file is the SDL3 platform layer and
// builds on Windows too (windows-vulkan preset). It is only ever compiled when the option is ON.
#ifdef SAGE_USE_SDL3

// SYSTEM INCLUDES
#include <SDL3/SDL.h>
#ifdef SAGE_HAS_VULKAN
#include <vulkan/vulkan.h>   // before SDL_vulkan.h so VkInstance/VkSurfaceKHR/VK_NULL_HANDLE resolve
#endif
#include <SDL3/SDL_vulkan.h>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <cstdio>
#ifdef _WIN32
// Retro42 16/08/2026 Windows: SDL_main.h supplies the WinMain shim that calls our main() (the exe is
// a GUI-subsystem app), and _exit() lives in stdlib.h. The Vulkan ICD filter below is Linux-only.
#include <SDL3/SDL_main.h>
#include <stdlib.h>   // _exit()
#else
#include <unistd.h>   // _exit()
#endif
#ifdef __linux__
#include <glob.h>     // glob() for Vulkan ICD discovery
#endif

#ifdef _WIN32
// Retro42 @build 19/08/2026 HWND (ApplicationHWnd below) and CRITICAL_SECTION (CriticalSection.h,
// pulled in by the engine headers) need the real Windows headers; this TU does not use PreRTS.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

// USER INCLUDES (match WinMain.cpp pattern)
#include "Lib/BaseType.h"
#include "Common/CommandLine.h"
#include "Common/CriticalSection.h"
#include "Common/GlobalData.h"
#include "Common/GameEngine.h"
#include "Common/GameMemory.h"
#include "Common/Debug.h"
#include "Common/version.h"  // GeneralsX @bugfix BenderAI 14/02/2026 Version class + TheVersion extern
#include "SDL3GameEngine.h"

// CRITICAL SECTIONS (Linux needs these too)
static CriticalSection critSec1;
static CriticalSection critSec2;
static CriticalSection critSec3;
static CriticalSection critSec4;
static CriticalSection critSec5;

// GLOBAL COMMAND LINE ARGUMENTS
// TheSuperHackers @build felipebraz 13/02/2026
// Store argc/argv from main() for use by CommandLine.cpp parseCommandLine() on Linux
// Windows provides these automatically; Linux needs explicit globals
// Retro42 16/08/2026 On Windows the CRT owns them (they are macros over __p___argc()/__p___argv()
// there, so defining them is a compile error), and CommandLine.cpp reads GetCommandLineA() instead.
#ifndef _WIN32
int __argc = 0;          ///< global argument count
char** __argv = nullptr; ///< global argument vector
#endif

// GLOBAL WINDOW HANDLE
// TheSuperHackers @build felipebraz 13/02/2026
// ApplicationHWnd is declared extern in each game's Main/WinMain.h
// On Linux, we cast SDL_Window* to HWND type for compatibility
HWND ApplicationHWnd = nullptr;  ///< our application window handle

// Retro42 13/08/2026: this entry point is SHARED by both games — it used to be duplicated as
// Generals/Code/Main/SDL3Main.cpp and GeneralsMD/Code/Main/SDL3Main.cpp, and the base Generals copy
// silently fell behind until it no longer linked (it was missing the Vulkan surface thunks). The
// only thing that genuinely differs between the two is the name on the window, below.
#if RTS_ZEROHOUR
#define GENERALS42_GAME_TITLE "Command & Conquer Generals: Zero Hour"
#else
#define GENERALS42_GAME_TITLE "Command & Conquer Generals"
#endif

// GLOBAL SDL3 WINDOW
// GeneralsX @feature felipebraz 16/02/2026
// SDL3 window created in main() before GameMain(), stored globally for engine access
SDL_Window* TheSDL3Window = nullptr;


#ifdef SAGE_HAS_VULKAN
// Vulkan surface/extensions plumbed back to the RHI Vulkan backend via DeviceConfig — the backend TU
// can't call SDL. GetInstanceExtensions returns the VK_KHR_*surface extensions the swapchain needs;
// CreateSurface builds a VkSurfaceKHR for the backend's VkInstance and returns it by value (0 = fail).
extern "C" const char* const* Generals42_Vulkan_GetInstanceExtensions(uint32_t* count)
{
	return SDL_Vulkan_GetInstanceExtensions(count);
}
extern "C" uint64_t Generals42_Vulkan_CreateSurface(void* instance, void* window)
{
	VkSurfaceKHR surface = VK_NULL_HANDLE;
	if (!SDL_Vulkan_CreateSurface((SDL_Window*)window, (VkInstance)instance, nullptr, &surface)) {
		fprintf(stderr, "FATAL: SDL_Vulkan_CreateSurface failed: %s\n", SDL_GetError());
		return 0;
	}
	uint64_t out = 0; memcpy(&out, &surface, sizeof(surface));   // handle-by-value (pointer or uint64_t)
	return out;
}
#endif

// Retro42 16/08/2026 Window resize thunk for DX8Wrapper::Resize_And_Position_Window (WW3D2 cannot
// call SDL, same rule as the Vulkan thunks above). It does exactly what CompatLib's SetWindowPos
// shim did for that caller on Linux -- move to (0,0), then resize -- so the SDL3 build behaves the
// same on every platform, and on Windows the call never reaches the real SetWindowPos with an
// SDL_Window* posing as an HWND.
extern "C" void Generals42_SDL_ResizeWindow(void* window, int width, int height)
{
	SDL_Window* win = (SDL_Window*)window;
	if (!win) return;
	SDL_SetWindowPosition(win, 0, 0);
	SDL_SetWindowSize(win, width, height);
}

// Actual drawable size in pixels. DX8Wrapper reads these to size the RHI device so the viewport
// scaling + screenshot capture match the real framebuffer.
extern "C" { int TheDrawableW = 0, TheDrawableH = 0; }

// GAME TEXT FILE PATHS
// TheSuperHackers @build felipebraz 13/02/2026
// GameText.cpp uses these paths to load CSF and STR files (game localization)
// Format %s is replaced with language code in GameTextManager::init()
// GeneralsX @bugfix BenderAI 13/02/2026 - Fix case-sensitivity on Linux (generals.csf vs Generals.csf)
const Char *g_csfFile = "data/%s/generals.csf";  ///< CSF file path (lowercase for Linux compatibility)
const Char *g_strFile = "data/Generals.str";     ///< STR file path

// Extern declarations (from GameMain.cpp)
extern Int GameMain();

/**
 * FilterSoftwareVulkanICDs
 *
 * Sets VK_DRIVER_FILES to only hardware Vulkan ICDs, excluding LLVMpipe/lavapipe.
 *
 * Workaround for Mesa/LLVM 20.x bug: libvulkan_lvp.so (LLVMpipe Vulkan ICD) crashes
 * during dlopen() static initialization with a null-ptr deref in llvm::Regex::Regex().
 * The Vulkan loader loads ALL ICDs found in the ICD directories when
 * vkEnumerateInstanceExtensionProperties() is called, which triggers the crash.
 * Filtering hardware-only ICDs via VK_DRIVER_FILES prevents loading libvulkan_lvp.so.
 *
 * Only applied when neither VK_DRIVER_FILES nor VK_ICD_FILENAMES is already set,
 * so the user can always override by setting those variables externally.
 *
 * GeneralsX @bugfix BenderAI 06/03/2026
 * Retro42 16/08/2026 Linux only: it globs the Linux ICD directories, and on Windows a software ICD
 * (lavapipe) may be the only Vulkan there is (a VM), so nothing is filtered there.
 */
static void FilterSoftwareVulkanICDs()
{
#ifdef __linux__
	if (getenv("VK_DRIVER_FILES") || getenv("VK_ICD_FILENAMES")) {
		return;
	}

	auto icd_is_software = [](const char *name) -> bool {
		char low[256] = "";
		for (int i = 0; name[i] && i < 255; ++i) {
			low[i] = (char)tolower((unsigned char)name[i]);
		}
		return strstr(low, "lvp") || strstr(low, "lavapipe") || strstr(low, "softpipe") || strstr(low, "llvmpipe");
	};

	static char hw_icds[4096] = "";
	const char *patterns[] = {
		"/usr/share/vulkan/icd.d/*.json",
		"/etc/vulkan/icd.d/*.json",
		nullptr
	};

	glob_t gl = {};
	int gflags = 0;
	for (int i = 0; patterns[i]; ++i) {
		if (glob(patterns[i], gflags, nullptr, &gl) == 0) {
			gflags = GLOB_APPEND;
		}
	}

	bool found_hw = false;
	for (size_t i = 0; i < gl.gl_pathc; ++i) {
		const char *path = gl.gl_pathv[i];
		const char *base = strrchr(path, '/');
		base = base ? base + 1 : path;
		if (icd_is_software(base)) {
			fprintf(stderr, "INFO: Vulkan ICD filter: skipping software ICD '%s'\n", base);
			continue;
		}
		if (found_hw) {
			strncat(hw_icds, ":", sizeof(hw_icds) - strlen(hw_icds) - 1);
		}
		strncat(hw_icds, path, sizeof(hw_icds) - strlen(hw_icds) - 1);
		found_hw = true;
	}
	globfree(&gl);

	if (found_hw) {
		setenv("VK_DRIVER_FILES", hw_icds, 1);
		fprintf(stderr, "INFO: Vulkan ICD filter: VK_DRIVER_FILES=%s\n", hw_icds);
	} else {
		fprintf(stderr, "WARNING: Vulkan ICD filter: no hardware ICDs found, LLVMpipe exclusion skipped\n");
		fprintf(stderr, "WARNING: If startup crashes in libvulkan_lvp.so, set VK_DRIVER_FILES manually\n");
	}
#endif // __linux__
}

/**
 * CreateGameEngine
 *
 * Factory function for SDL3GameEngine on Linux.
 * Called by GameMain() to instantiate platform-specific engine.
 *
 * @return SDL3GameEngine instance
 */
GameEngine *CreateGameEngine(void)
{
	fprintf(stderr, "INFO: CreateGameEngine() - Creating SDL3GameEngine for Linux\n");
	SDL3GameEngine *engine = NEW SDL3GameEngine();
	return engine;
}

/**
 * main
 *
 * Linux entry point (replaces WinMain on Windows).
 * Initializes subsystems and calls GameMain().
 *
 * @param argc Command line argument count
 * @param argv Command line arguments
 * @return Exit code (0 = success)
 */
int main(int argc, char* argv[])
{
	int exitcode = 1;

	// TheSuperHackers @build felipebraz 13/02/2026
	// Store command line arguments in globals for CommandLine.cpp parser
#ifndef _WIN32
	__argc = argc;
	__argv = argv;
#endif

	fprintf(stderr, "=================================================\n");
	fprintf(stderr, " " GENERALS42_GAME_TITLE " (Linux)\n");
	fprintf(stderr, " SDL3 + Vulkan Build\n");
	fprintf(stderr, "=================================================\n\n");

	try {
		// Initialize critical sections (required by game engine)
		TheAsciiStringCriticalSection = &critSec1;
		TheUnicodeStringCriticalSection = &critSec2;
		TheDmaCriticalSection = &critSec3;
		TheMemoryPoolCriticalSection = &critSec4;
		TheDebugLogCriticalSection = &critSec5;

		// Initialize memory manager early (required by NEW operator)
		initMemoryManager();

		// GeneralsX @bugfix BenderAI 14/02/2026 Initialize Version singleton
		// GameEngine::init() calls updateWindowTitle() which uses TheVersion
		// Must be created before GameMain() to avoid nullptr dereference
		TheVersion = NEW Version;

		// Parse command line (CommandLine class handles argc/argv internally)
		// TheSuperHackers @build felipebraz 10/02/2026 Phase 1.5
		// Store argc/argv for CommandLine parser to access via _NSGetArgc/_NSGetArgv or /proc/self/cmdline
		// For now, let CommandLine::parseCommandLineForStartup() handle this
		CommandLine::parseCommandLineForStartup();

		// Retro42: Vulkan-only. The engine always runs the native Vulkan RHI backend; the old
		// GENERALS42_RHI_BACKEND backend selection was retired along with those backends.

		// GeneralsX @bugfix Copilot 17/05/2026 Skip SDL3 window bootstrap for CLI/headless replay execution.
		const bool isHeadlessMode = (TheGlobalData != nullptr && TheGlobalData->m_headless);
		if (isHeadlessMode) {
			fprintf(stderr, "INFO: Headless mode detected, skipping SDL3 video/Vulkan window initialization\n");
		} else {

		// GeneralsX @bugfix felipebraz 16/02/2026
		// Initialize SDL3 and Vulkan BEFORE creating GameEngine (fighter19 pattern)
		// This prevents LLVM SIGSEGV crash during Vulkan driver enumeration
		// Must be done here, not in SDL3GameEngine::init() which is too late
		fprintf(stderr, "INFO: Initializing SDL3 video subsystem...\n");
		if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
			fprintf(stderr, "FATAL: Failed to initialize SDL3: %s\n", SDL_GetError());
			return 1;
		}

		// GeneralsX @bugfix BenderAI 06/03/2026 - Exclude LLVMpipe Vulkan ICD before loading Vulkan.
		// libvulkan_lvp.so crashes during static initialization with LLVM 20.x when the Vulkan
		// loader enumerates all ICDs. Restrict to hardware ICDs first.
		FilterSoftwareVulkanICDs();

		// Load the Vulkan library (the native RHI backend resolves its entry points via SDL).
		fprintf(stderr, "INFO: Loading Vulkan library...\n");
		if (!SDL_Vulkan_LoadLibrary(nullptr)) {
			fprintf(stderr, "WARNING: Failed to load Vulkan: %s\n", SDL_GetError());
			fprintf(stderr, "WARNING: Continuing without Vulkan (may use software rendering)\n");
		}

		// Create the SDL3 Vulkan window. The native backend renders DIRECTLY into the swapchain and the
		// compositor shows it fullscreen. On Wayland the surface reports currentExtent=UINT32_MAX — WE
		// pick the swapchain size — and never gets a resize event to follow, so a small window = a small
		// swapchain the compositor UPSCALES to the screen (blurry/"scaled" menu with blobby thin lines).
		// Size the window to the FULL display and request HIGH-DPI pixels so the swapchain equals the
		// screen's native pixels and renders 1:1 (no upscale).
		fprintf(stderr, "INFO: Creating SDL3 Vulkan window...\n");
		Uint32 windowFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN   // Start hidden, show after render init
		                   | SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
		int winW = 1024, winH = 768;
		{
			// Retro42 @feature 26/08/2026 Size the window from the PRIMARY display's current desktop mode,
			// re-read on every launch, so attaching or detaching a screen changes the size the game
			// comes up at with no config edit. The window stays hidden until the renderer is up; showing
			// it earlier to measure where the compositor places it leaves GNOME with an unanswered ping
			// and a "not responding" prompt. A window the compositor puts on a non-primary screen is
			// the follow-up (react to SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED). GENERALS42_WINDOW forces the size.
			SDL_DisplayID display = SDL_GetPrimaryDisplay();
			int displayCount = 0;
			if (SDL_DisplayID* displays = SDL_GetDisplays(&displayCount)) SDL_free(displays);

			// The desktop mode is in POINTS. The window carries SDL_WINDOW_HIGH_PIXEL_DENSITY, so
			// requesting the point size gives us pixel_density times as many PIXELS to render into
			// (2x on a HiDPI panel) - which is exactly the native size the game must run at.
			const SDL_DisplayMode* dm = SDL_GetCurrentDisplayMode(display);   // owned by SDL, never freed
			if (dm && dm->w > 0 && dm->h > 0) { winW = dm->w; winH = dm->h; }
			// GENERALS42_WINDOW=WxH: force the window/swapchain size. Needed for HEADLESS captures
			// (SDL_VIDEODRIVER=offscreen reports a 1024x768 display) to match the on-screen 2880x1920.
			bool forcedByEnv = false;
			if (const char* ws = getenv("GENERALS42_WINDOW")) {
				int w = 0, h = 0;
				if (sscanf(ws, "%dx%d", &w, &h) == 2 && w > 0 && h > 0) { winW = w; winH = h; forcedByEnv = true; }
			}
			fprintf(stderr, "INFO: Vulkan window size = %dx%d (display %dx%d)\n",
				winW, winH, dm ? dm->w : 0, dm ? dm->h : 0);
			// GENERALS42_RESLOG=1 traces what was detected and what was chosen.
			if (getenv("GENERALS42_RESLOG") != nullptr) {
				fprintf(stderr, "[RESLOG] startup: %d display(s), first guess from primary display %u\n",
					displayCount, (unsigned)display);
				fprintf(stderr, "[RESLOG] startup: desktop mode %dx%d points, density %.2f -> window %dx%d points%s\n",
					dm ? dm->w : 0, dm ? dm->h : 0, dm ? dm->pixel_density : 0.0f,
					winW, winH, forcedByEnv ? " (GENERALS42_WINDOW)" : "");
			}
		}
		TheSDL3Window = SDL_CreateWindow(
			GENERALS42_GAME_TITLE,
			winW, winH,
			windowFlags
		);

		if (!TheSDL3Window) {
			fprintf(stderr, "FATAL: Failed to create SDL3 window: %s\n", SDL_GetError());
			SDL_Quit();
			return 1;
		}

		// Store window handle globally (cast SDL_Window* to HWND for compatibility)
		ApplicationHWnd = (HWND)TheSDL3Window;
		fprintf(stderr, "INFO: SDL3 window created successfully\n");

		// Hand the actual DRAWABLE PIXEL size (which HIGH_PIXEL_DENSITY may scale above the requested
		// point size) to the RHI via TheDrawableW/H, so DX8Wrapper sizes the Vulkan device/swapchain
		// to the screen's native pixels (currentExtent is UINT32_MAX on Wayland, so the backend falls
		// back to this cfg size). This is what makes the menu render 1:1 at native res, not upscaled.
		if (TheSDL3Window) {
			SDL_GetWindowSizeInPixels(TheSDL3Window, &TheDrawableW, &TheDrawableH);
			fprintf(stderr, "INFO: Vulkan drawable (pixels) = %dx%d\n", TheDrawableW, TheDrawableH);
		}
		}

		// Call cross-platform game entry point (runs through the native Vulkan RHI backend).
		exitcode = GameMain();

		fprintf(stderr, "INFO: GameMain() returned with code %d\n", exitcode);

	} catch (const std::exception& e) {
		fprintf(stderr, "FATAL: Unhandled exception in main(): %s\n", e.what());
		exitcode = 1;
	} catch (...) {
		fprintf(stderr, "FATAL: Unknown exception in main()\n");
		exitcode = 1;
	}

	// Cleanup SDL3 resources
	if (TheSDL3Window) {
		// Retro42 @bugfix 14/08/2026 Release the pointer BEFORE the window goes away, and before the
		// SDL_Quit() skip below. The game confines the cursor while it runs (SDL3Mouse::setCapture:
		// SDL_CaptureMouse + SDL_SetWindowMouseGrab), and SDL_Quit() is what normally undoes that —
		// but we deliberately do not call it, because it crashes in SDL_QuitMouse. The result was a
		// grab that outlived the process: after playing, the desktop kept routing clicks to a window
		// that no longer existed, and the user could not click inside their terminal.
		//
		// This is the half of that trade nobody had written down. Releasing explicitly costs nothing
		// and does not go anywhere near the crashing mouse-subsystem teardown.
		SDL_CaptureMouse(false);
		SDL_SetWindowMouseGrab(TheSDL3Window, false);
		SDL_SetWindowKeyboardGrab(TheSDL3Window, false);
		SDL_SetWindowRelativeMouseMode(TheSDL3Window, false);
		SDL_ShowCursor();

		SDL_DestroyWindow(TheSDL3Window);
		TheSDL3Window = nullptr;
		ApplicationHWnd = nullptr;
	}
	// Retro42 @bugfix 10/07/2026 Do NOT call SDL_Quit() here. It crashes in
	// SDL_QuitMouse (SDL_VideoQuit) on exit after a game session — the mouse/cursor subsystem
	// teardown dereferences state already freed during game shutdown, and it reproduces on every
	// clean exit (players see the game "crash" whenever they leave a skirmish). Since we _exit()
	// below, the OS reclaims the window, GPU resources and all memory anyway — same rationale as
	// the _exit() global-dtor skip. GENERALS42_SDL_QUIT=1 restores the call for debugging.
	if (getenv("GENERALS42_SDL_QUIT") != nullptr)
		SDL_Quit();

	// GeneralsX @bugfix BenderAI 14/02/2026 Cleanup Version singleton
	if (TheVersion) {
		delete TheVersion;
		TheVersion = nullptr;
	}

	// GeneralsX @bugfix BenderAI 19/02/2026 Shutdown memory manager BEFORE nulling critical
	// sections. Without this, global pool destructors (ObjectPoolClass) crash during atexit()
	// because they call ::operator delete after the memory manager is already gone (SIGSEGV).
	// Matches WinMain.cpp cleanup order: TheVersion -> shutdownMemoryManager -> null critSecs.
	shutdownMemoryManager();

	// Cleanup critical sections (after memory manager, which may use them during shutdown)
	TheAsciiStringCriticalSection = nullptr;
	TheUnicodeStringCriticalSection = nullptr;
	TheDmaCriticalSection = nullptr;
	TheMemoryPoolCriticalSection = nullptr;
	TheDebugLogCriticalSection = nullptr;

	fprintf(stderr, "\nExiting with code %d\n", exitcode);

	// GeneralsX @bugfix BenderAI 25/02/2026 — use _exit() to skip C++ global destructors.
	// On macOS, __cxa_finalize_ranges runs ObjectPoolClass<X,256> global dtors after main() returns.
	// Those dtors crash with a corrupted BlockListHead (SIGSEGV at 0x4ade32ec4ade0018) because
	// pool block memory was already reused/overwritten during game shutdown.
	// Windows never had this problem — ExitProcess() terminates without running C++ global dtors.
	// _exit() matches that behavior. Explicit cleanup already done above (SDL_Quit, shutdownMemoryManager).
	_exit(exitcode);
}

#endif // SAGE_USE_SDL3
