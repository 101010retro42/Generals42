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
** SDL3GameEngine.cpp
**
** Linux implementation of GameEngine using SDL3 for windowing/input.
**
** TheSuperHackers @feature CnC_Generals_Linux 07/02/2026
** Provides SDL3-based input and window management for Linux builds.
** Based on fighter19 reference implementation.
*/

// Retro42 16/08/2026 SAGE_USE_SDL3, not !_WIN32: this file is the SDL3 platform layer and
// builds on Windows too (windows-vulkan preset). It is only ever compiled when the option is ON.
#ifdef SAGE_USE_SDL3

#include "SDL3GameEngine.h"
// GeneralsX @build Mr. Meeseeks 16/06/2026 Make audio headers mutually exclusive to avoid redefinition conflicts
#ifdef SAGE_USE_SDL3MIXER
#include "SDL3MixerAudioDevice/SDL3MixerAudioManager.h"
#endif
#include "SDL3Device/GameClient/SDL3Mouse.h"
#include "SDL3Device/GameClient/SDL3Keyboard.h"
#include "GameClient/Mouse.h"
#include "GameClient/Keyboard.h"
#include "GameClient/Display.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/Gadget.h"
#include "W3DDevice/GameLogic/W3DGameLogic.h"
#include "W3DDevice/GameClient/W3DGameClient.h"
#include "W3DDevice/Common/W3DModuleFactory.h"
#include "W3DDevice/Common/W3DThingFactory.h"
#include "W3DDevice/Common/W3DFunctionLexicon.h"
#include "W3DDevice/Common/W3DRadar.h"
#include "W3DDevice/GameClient/W3DParticleSys.h"
#include "W3DDevice/GameClient/W3DWebBrowser.h"
#include "StdDevice/Common/StdLocalFileSystem.h"
#include "StdDevice/Common/StdBIGFileSystem.h"
#include "Common/GlobalData.h"
#include <SDL3/SDL.h>
#ifdef _MSC_VER
#define strtok_r strtok_s   // same signature; used by the SAGE_TEST_HOOKS input-injection parsers
#endif
#include <SDL3/SDL_vulkan.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Extern globals for input devices (set by GameClient)
extern Mouse *TheMouse;
extern Keyboard *TheKeyboard;
extern GameWindowManager *TheWindowManager;

namespace {

Bool DecodeNextUtf8Codepoint(const char* text, size_t length, size_t& offset, UnsignedInt& outCodepoint)
{
	outCodepoint = 0;
	if (!text || offset >= length) {
		return false;
	}

	const unsigned char first = static_cast<unsigned char>(text[offset]);
	if (first == 0) {
		return false;
	}

	if (first < 0x80) {
		outCodepoint = first;
		offset += 1;
		return true;
	}

	if ((first & 0xE0) == 0xC0 && offset + 1 < length) {
		const unsigned char second = static_cast<unsigned char>(text[offset + 1]);
		if ((second & 0xC0) == 0x80) {
			outCodepoint = ((first & 0x1F) << 6) | (second & 0x3F);
			offset += 2;
			return true;
		}
	}

	if ((first & 0xF0) == 0xE0 && offset + 2 < length) {
		const unsigned char second = static_cast<unsigned char>(text[offset + 1]);
		const unsigned char third = static_cast<unsigned char>(text[offset + 2]);
		if ((second & 0xC0) == 0x80 && (third & 0xC0) == 0x80) {
			outCodepoint = ((first & 0x0F) << 12) | ((second & 0x3F) << 6) | (third & 0x3F);
			offset += 3;
			return true;
		}
	}

	if ((first & 0xF8) == 0xF0 && offset + 3 < length) {
		const unsigned char second = static_cast<unsigned char>(text[offset + 1]);
		const unsigned char third = static_cast<unsigned char>(text[offset + 2]);
		const unsigned char fourth = static_cast<unsigned char>(text[offset + 3]);
		if ((second & 0xC0) == 0x80 && (third & 0xC0) == 0x80 && (fourth & 0xC0) == 0x80) {
			outCodepoint = ((first & 0x07) << 18) | ((second & 0x3F) << 12) | ((third & 0x3F) << 6) | (fourth & 0x3F);
			offset += 4;
			return true;
		}
	}

	// Invalid UTF-8 sequence: skip one byte and keep processing.
	offset += 1;
	return false;
}

}

/**
 * Constructor: Initialize SDL3 game engine state
 */
SDL3GameEngine::SDL3GameEngine()
	: GameEngine(),
	  m_SDLWindow(nullptr),
	  m_IsInitialized(false),
	  m_IsActive(false),
	  m_IsTextInputActive(false),
	  m_TextInputFocusWindow(nullptr)
{
	fprintf(stderr, "DEBUG: SDL3GameEngine::SDL3GameEngine() created\n");
}

/**
 * Destructor: Cleanup SDL3 resources
 */
SDL3GameEngine::~SDL3GameEngine()
{
	if (m_SDLWindow && m_IsTextInputActive) {
		SDL_StopTextInput(m_SDLWindow);
		m_IsTextInputActive = false;
		m_TextInputFocusWindow = nullptr;
	}

	if (m_IsInitialized) {
		// Window cleanup is done in reset/shutdown
	}
	fprintf(stderr, "DEBUG: SDL3GameEngine::~SDL3GameEngine() destroyed\n");
}

/**
 * From GameEngine: init() - initialize subsystems
 * 
 * GeneralsX @bugfix felipebraz 16/02/2026
 * Simplified to follow fighter19 pattern - SDL3/Vulkan initialized in SDL3Main.cpp
 * before GameEngine is created. This init() only delegates to parent GameEngine::init().
 * ApplicationHWnd and TheSDL3Window are already set by main() before this is called.
 */
void SDL3GameEngine::init(void)
{
	fprintf(stderr, "INFO: SDL3GameEngine::init() starting\n");

	if (TheGlobalData && TheGlobalData->m_headless) {
		// GeneralsX @bugfix Copilot 17/05/2026 Allow headless replay path to initialize engine subsystems without an SDL window.
		fprintf(stderr, "INFO: SDL3GameEngine::init() headless mode - skipping SDL window binding\n");
		m_SDLWindow = nullptr;
		m_IsInitialized = true;
		m_IsActive = true;
		GameEngine::init();
		return;
	}

	// Verify window was created by SDL3Main.cpp
	extern SDL_Window* TheSDL3Window;
	extern HWND ApplicationHWnd;
	
	if (!TheSDL3Window || !ApplicationHWnd) {
		fprintf(stderr, "FATAL: SDL3 window not initialized before GameEngine::init()\n");
		fprintf(stderr, "FATAL: TheSDL3Window=%p, ApplicationHWnd=%p\n", TheSDL3Window, ApplicationHWnd);
		return;
	}

	// Store window reference locally
	m_SDLWindow = TheSDL3Window;
	m_IsInitialized = true;
	m_IsActive = true;

	fprintf(stderr, "INFO: SDL3GameEngine using pre-initialized window\n");

	// Call parent init to initialize game subsystems
	GameEngine::init();
}

/**
 * From GameEngine: reset() - reset system to starting state
 */
void SDL3GameEngine::reset(void)
{
	fprintf(stderr, "DEBUG: SDL3GameEngine::reset()\n");
	if (m_SDLWindow && m_IsTextInputActive) {
		SDL_StopTextInput(m_SDLWindow);
		m_IsTextInputActive = false;
		m_TextInputFocusWindow = nullptr;
	}
	GameEngine::reset();
}

/**
 * From GameEngine: update() - per-frame update
 */
void SDL3GameEngine::update(void)
{
	pollSDL3Events();
	GameEngine::update();
}

/**
 * From GameEngine: execute() - main game loop
 */
void SDL3GameEngine::execute(void)
{
	fprintf(stderr, "INFO: SDL3GameEngine::execute() - entering main loop\n");
	GameEngine::execute();
	fprintf(stderr, "INFO: SDL3GameEngine::execute() - exited main loop\n");
}

/**
 * From GameEngine: serviceWindowsOS() - native OS service
 * On Linux, process SDL3 events
 */
void SDL3GameEngine::serviceWindowsOS(void)
{
	pollSDL3Events();
}

/**
 * Check if game has OS focus
 */
Bool SDL3GameEngine::isActive(void)
{
	return m_IsActive;
}

/**
 * Set OS focus status
 */
void SDL3GameEngine::setIsActive(Bool isActive)
{
	m_IsActive = isActive;
}

// RHI presented-frame mirror (written by the Vulkan backend at present time). Frame-numbered
// features read it so their frame numbers match GENERALS42_CAPTURE's clock.
volatile long long g_rhiPresentedFrames = 0;

/**
 * Poll and process SDL3 events
 * Handles keyboard, mouse, window, and quit events
 */
void SDL3GameEngine::pollSDL3Events(void)
{
	if (!m_SDLWindow) {
		return;
	}

	updateTextInputState();

	// Retro42: headless test hooks, compiled in only with -DSAGE_TEST_HOOKS=ON. Both blocks below
	// are driven by an environment variable and do nothing when that variable is unset.
#ifdef SAGE_TEST_HOOKS
	// Retro42 test hook (GENERALS42_CLICK="frame:x,y[;frame:x,y...]"): inject synthetic left
	// clicks through the real SDL path — headless UI testing (menus can't be reached without a
	// pointer in offscreen captures). Frame numbers are RHI PRESENTED frames, the same clock
	// GENERALS42_CAPTURE uses. Motion at N (hover), down at N+2, up at N+4.
	{
		static const char* s_clicks = getenv("GENERALS42_CLICK");
		extern volatile long long g_rhiPresentedFrames;
		const unsigned s_frame = (unsigned)g_rhiPresentedFrames;
		static unsigned s_lastFrame = (unsigned)-1;
		if (s_clicks && *s_clicks && s_frame != s_lastFrame) {
			s_lastFrame = s_frame;
			static char s_buf[512]; static bool s_init = false;
			if (!s_init) { strncpy(s_buf, s_clicks, sizeof(s_buf) - 1); s_init = true; }
			char *saveptr = nullptr;
			for (char *tok = strtok_r(s_buf, ";", &saveptr); tok; tok = strtok_r(nullptr, ";", &saveptr)) {
				// Token forms:
				//   f:x,y            left click   — motion@f, down@f+2, up@f+4
				//   f:x,y,r          right click  — same schedule, right button
				//   f:x,y,m          motion only  — hover without pressing (park the cursor)
				//   f:x1,y1>x2,y2    left drag    — motion@f(start), down@f+2(start),
				//                                    motion@f+4(end), up@f+6(end)
				// Hover-first: the press must land a frame AFTER the motion — the window manager
				// suppresses GWM_MOUSE_ENTERING while the button-grab is held (GameWindowManager.cpp
				// m_grabWindow), and hover-gated gadgets (CHECKBOX rejects LEFT_UP without
				// WIN_STATE_HILITED) never toggle if the cursor teleports and presses in the same
				// frame. Real mice hover before pressing.
				unsigned f = 0; float cx = 0, cy = 0, ex = 0, ey = 0; char flag = 0;
				bool isDrag = false, isRight = false, isMotionOnly = false;
				if (sscanf(tok, "%u:%f,%f>%f,%f", &f, &cx, &cy, &ex, &ey) == 5)
					isDrag = true;
				else if (sscanf(tok, "%u:%f,%f,%c", &f, &cx, &cy, &flag) == 4 && (flag == 'r' || flag == 'R'))
					isRight = true;
				else if (sscanf(tok, "%u:%f,%f,%c", &f, &cx, &cy, &flag) == 4 && (flag == 'm' || flag == 'M'))
					isMotionOnly = true;
				else if (sscanf(tok, "%u:%f,%f", &f, &cx, &cy) != 3)
					continue;
				const unsigned lastStep = isMotionOnly ? 0u : isDrag ? 6u : 4u;
				if (s_frame < f || s_frame > f + lastStep || ((s_frame - f) & 1))
					continue;
				const unsigned step = s_frame - f;
				// drag: cursor sits at the start point through the press, then at the end point
				float px = (isDrag && step >= 4) ? ex : cx;
				float py = (isDrag && step >= 4) ? ey : cy;
				// coords are GAME (internal display) pixels; inverse of
				// SDL3Mouse::scaleMouseCoordinates so hit-testing lands where asked
				if (TheDisplay && TheDisplay->getWidth() > 0) {
					int pbX, pbY, pbW, pbH;
					if (TheDisplay->getViewportRect(pbX, pbY, pbW, pbH) && pbW > 0 && pbH > 0) {
						px = px * (float)pbW / (float)TheDisplay->getWidth() + pbX;
						py = py * (float)pbH / (float)TheDisplay->getHeight() + pbY;
					} else {
						int ww = 0, wh = 0;
						SDL_GetWindowSize(m_SDLWindow, &ww, &wh);
						if (ww > 0 && wh > 0) {
							px = px * (float)ww / (float)TheDisplay->getWidth();
							py = py * (float)wh / (float)TheDisplay->getHeight();
						}
					}
				}
				SDL_Event ev;
				SDL_zero(ev);
				ev.type = SDL_EVENT_MOUSE_MOTION;
				ev.motion.windowID = SDL_GetWindowID(m_SDLWindow);
				ev.motion.x = px; ev.motion.y = py;
				SDL_PushEvent(&ev);
				const bool isDown = !isMotionOnly && (step == 2);
				const bool isUp = !isMotionOnly && (step == lastStep);
				if (isDown || isUp) {
					SDL_zero(ev);
					ev.type = isDown ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
					ev.button.windowID = SDL_GetWindowID(m_SDLWindow);
					ev.button.button = isRight ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
					ev.button.down = isDown;
					ev.button.clicks = 1;
					ev.button.x = px; ev.button.y = py;
					SDL_PushEvent(&ev);
				}
				fprintf(stderr, "CLICK: injected %s%s at %.0f,%.0f (frame %u)\n",
					isDown ? "DOWN" : isUp ? "UP" : "MOVE", isRight ? "-R" : "", px, py, s_frame);
			}
			// strtok_r destroyed the buffer — rebuild for the next frame
			strncpy(s_buf, s_clicks, sizeof(s_buf) - 1);
		}
	}

	// Retro42 test hook (GENERALS42_WHEEL="frame:delta[;frame:delta...]"): inject synthetic mouse
	// WHEEL events through the real SDL path. The wheel is how the player zooms the tactical camera,
	// and there was no way to exercise it headlessly — which is what left "does zoom behave the same
	// in both games" unanswerable. Pair with GENERALS42_CAMLOG=1 to see the resulting camera height.
	{
		static const char* s_wheel = getenv("GENERALS42_WHEEL");
		extern volatile long long g_rhiPresentedFrames;
		const unsigned s_frame = (unsigned)g_rhiPresentedFrames;
		static unsigned s_lastWheelFrame = (unsigned)-1;
		if (s_wheel && *s_wheel && s_frame != s_lastWheelFrame) {
			s_lastWheelFrame = s_frame;
			static char s_buf[512]; static bool s_init = false;
			if (!s_init) { strncpy(s_buf, s_wheel, sizeof(s_buf) - 1); s_init = true; }
			char *saveptr = nullptr;
			int idx = 0;
			for (char *tok = strtok_r(s_buf, ";", &saveptr); tok; tok = strtok_r(nullptr, ";", &saveptr)) {
				unsigned f = 0; float delta = 0;
				if (sscanf(tok, "%u:%f", &f, &delta) != 2)
					continue;
				// One-shot per token, keyed on "frame reached" rather than an exact match: the
				// presented-frame counter skips values between polls, so equality almost never hits.
				static bool s_fired[32] = { false };
				if (idx >= 32 || s_fired[idx] || s_frame < f)
					{ ++idx; continue; }
				s_fired[idx] = true;
				++idx;
				SDL_Event wev;
				SDL_zero(wev);
				wev.type = SDL_EVENT_MOUSE_WHEEL;
				wev.wheel.windowID = SDL_GetWindowID(m_SDLWindow);
				wev.wheel.y = delta;
				SDL_PushEvent(&wev);
				fprintf(stderr, "WHEEL: injected y=%.1f (frame %u)\n", delta, s_frame);
			}
			strncpy(s_buf, s_wheel, sizeof(s_buf) - 1);
		}
	}

	// Retro42 test hook (GENERALS42_KEY="frame:key[:d|u][;...]"): inject synthetic key events
	// through the real SDL path — pairs with GENERALS42_CLICK for headless UI testing that needs
	// hotkeys or held modifiers (e.g. guard 'g', Alt for the patrol gesture). Same RHI-presented
	// frame clock as CLICK. Without :d/:u the key taps (down@f, up@f+2); :d holds it down, :u
	// releases. key = single character (a-z, 0-9) or "alt"/"ctrl"/"shift"/"semicolon".
	{
		static const char* s_keys = getenv("GENERALS42_KEY");
		extern volatile long long g_rhiPresentedFrames;
		const unsigned s_frame = (unsigned)g_rhiPresentedFrames;
		static unsigned s_lastKeyFrame = (unsigned)-1;
		if (s_keys && *s_keys && s_frame != s_lastKeyFrame) {
			s_lastKeyFrame = s_frame;
			static char s_buf[512]; static bool s_init = false;
			if (!s_init) { strncpy(s_buf, s_keys, sizeof(s_buf) - 1); s_init = true; }
			char *saveptr = nullptr;
			for (char *tok = strtok_r(s_buf, ";", &saveptr); tok; tok = strtok_r(nullptr, ";", &saveptr)) {
				unsigned f = 0; char name[16] = {0}; char mode = 0;
				int n = sscanf(tok, "%u:%15[^:]:%c", &f, name, &mode);
				if (n < 2)
					continue;
				SDL_Keycode key = SDLK_UNKNOWN; SDL_Scancode scan = SDL_SCANCODE_UNKNOWN;
				if (strcmp(name, "alt") == 0)        { key = SDLK_LALT;   scan = SDL_SCANCODE_LALT; }
				else if (strcmp(name, "ctrl") == 0)  { key = SDLK_LCTRL;  scan = SDL_SCANCODE_LCTRL; }
				else if (strcmp(name, "shift") == 0) { key = SDLK_LSHIFT; scan = SDL_SCANCODE_LSHIFT; }
				// ';' cannot be spelled as a single character here -- it is the spec's own separator.
				else if (strcmp(name, "semicolon") == 0) { key = SDLK_SEMICOLON; scan = SDL_GetScancodeFromKey(key, nullptr); }
				// f1..f12 -- needed to drive CommandMap bindings that live on function keys
				// (TAKE_SCREENSHOT is KEY_F12).
				else if ((name[0] == 'f' || name[0] == 'F') && name[1] >= '1' && name[1] <= '9') {
					const int fn = atoi(name + 1);
					if (fn >= 1 && fn <= 12) { key = SDLK_F1 + (fn - 1); scan = SDL_GetScancodeFromKey(key, nullptr); }
				}
				else if (name[0] && name[1] == 0)    { key = (SDL_Keycode)SDL_tolower(name[0]); scan = SDL_GetScancodeFromKey(key, nullptr); }
				if (key == SDLK_UNKNOWN)
					continue;
				bool wantDown, fire;
				if (mode == 'd')      { wantDown = true;  fire = (s_frame == f); }
				else if (mode == 'u') { wantDown = false; fire = (s_frame == f); }
				else                  { wantDown = (s_frame == f); fire = (s_frame == f || s_frame == f + 2); }
				if (!fire)
					continue;
				SDL_Event kev;
				SDL_zero(kev);
				kev.type = wantDown ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
				kev.key.windowID = SDL_GetWindowID(m_SDLWindow);
				kev.key.key = key;
				kev.key.scancode = scan;
				kev.key.down = wantDown;
				kev.key.repeat = false;
				SDL_PushEvent(&kev);
				fprintf(stderr, "KEY: injected %s '%s' (frame %u)\n", wantDown ? "DOWN" : "UP", name, s_frame);
			}
			strncpy(s_buf, s_keys, sizeof(s_buf) - 1);
		}
	}
#endif // SAGE_TEST_HOOKS

	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		switch (event.type) {
			case SDL_EVENT_QUIT:
				m_quitting = true;
				break;

			case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
				m_quitting = true;
				break;

			case SDL_EVENT_WINDOW_FOCUS_GAINED:
				m_IsActive = true;
				if (TheMouse) {
					TheMouse->regainFocus();
					TheMouse->refreshCursorCapture();
				}
				break;

			case SDL_EVENT_WINDOW_FOCUS_LOST:
				m_IsActive = false;
				if (m_IsTextInputActive) {
					SDL_StopTextInput(m_SDLWindow);
					m_IsTextInputActive = false;
					m_TextInputFocusWindow = nullptr;
				}
				if (TheMouse) {
					TheMouse->loseFocus();
				}
				break;

			case SDL_EVENT_WINDOW_MOUSE_ENTER:
				if (TheMouse) {
					TheMouse->onCursorMovedInside();
				}
				break;

			case SDL_EVENT_WINDOW_MOUSE_LEAVE:
				if (TheMouse) {
					TheMouse->onCursorMovedOutside();
				}
				break;

			case SDL_EVENT_KEY_DOWN:
			case SDL_EVENT_KEY_UP:
				// Retro42 diagnostic hotkeys, active only with GENERALS42_DBG_HOTKEYS=1 so a normal
				// player can never trip them (any other value, including 0, leaves them off):
				//   F9  = live frame dump (RHI writes livecap_<frame>.bmp to the game dir and, with
				//         GENERALS42_DRAWDUMP=1, logs that frame's draw fingerprints — for catching
				//         transient corruption the moment the user sees it).
				//   F10 = cycle hiding a render-object class (0=off, 1=terrain chunks, 2=trees,
				//         3=props) — live attribution of transient draw corruption.
				{
					static const char* s_dbgHotkeysEnv = getenv("GENERALS42_DBG_HOTKEYS");
					static const bool s_dbgHotkeys = (s_dbgHotkeysEnv != nullptr) && (atoi(s_dbgHotkeysEnv) != 0);
					if (s_dbgHotkeys && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
						if (event.key.key == SDLK_F9) {
							extern volatile int g_rhiLiveCapture;
							g_rhiLiveCapture = 1;
						}
						else if (event.key.key == SDLK_F10) {
							extern volatile int g_dbgHideClass;
							g_dbgHideClass = (g_dbgHideClass + 1) & 3;
							static const char* const kHideNames[4] = { "off", "TERRAIN CHUNKS", "TREES", "PROPS" };
							fprintf(stderr, "DBGHIDE: now hiding %s\n", kHideNames[g_dbgHideClass]);
						}
					}
				}
				// Fighter19 pattern: direct addSDLEvent() call
				// GeneralsX @refactor felipebraz 16/02/2026 Simplified event routing
				if (TheKeyboard) {
					SDL3Keyboard* keyboard = dynamic_cast<SDL3Keyboard*>(TheKeyboard);
					if (keyboard) {
						keyboard->addSDLEvent(&event);
					}
				}
				break;

			case SDL_EVENT_TEXT_INPUT:
				forwardTextInputEvent(event.text.text);
				break;

			case SDL_EVENT_MOUSE_MOTION:
			case SDL_EVENT_MOUSE_BUTTON_DOWN:
			case SDL_EVENT_MOUSE_BUTTON_UP:
			case SDL_EVENT_MOUSE_WHEEL:
				// Fighter19 pattern: direct addSDLEvent() call with raw SDL_Event
				// GeneralsX @refactor felipebraz 16/02/2026 Simplified event routing
				if (TheMouse) {
					SDL3Mouse* mouse = dynamic_cast<SDL3Mouse*>(TheMouse);
					if (mouse) {
						mouse->addSDLEvent(&event);
					}
				}
				break;

			case SDL_EVENT_WINDOW_RESIZED:
				handleWindowEvent(event.window);
				break;

			default:
				// Ignore other events for now
				break;
		}

		updateTextInputState();
	}
}

// GeneralsX @bugfix felipebraz 01/04/2026 Enable SDL text input only while an entry gadget owns focus.
void SDL3GameEngine::updateTextInputState(void)
{
	if (!m_SDLWindow || !TheWindowManager) {
		return;
	}

	GameWindow* focusedWindow = TheWindowManager->winGetFocus();
	const Bool wantsTextInput =
		focusedWindow != nullptr && BitIsSet(focusedWindow->winGetStyle(), GWS_ENTRY_FIELD);

	if (wantsTextInput) {
		if (!m_IsTextInputActive) {
			if (SDL_StartTextInput(m_SDLWindow)) {
				m_IsTextInputActive = true;
			}
		}
		m_TextInputFocusWindow = focusedWindow;
	} else {
		if (m_IsTextInputActive) {
			SDL_StopTextInput(m_SDLWindow);
			m_IsTextInputActive = false;
		}
		m_TextInputFocusWindow = nullptr;
	}
}

// GeneralsX @bugfix felipebraz 01/04/2026 Forward SDL UTF-8 text input through existing GWM_IME_CHAR path.
void SDL3GameEngine::forwardTextInputEvent(const char* utf8Text)
{
	if (!utf8Text || !TheWindowManager) {
		return;
	}

	// GeneralsX @bugfix felipebraz 01/04/2026 Use tracked text-input focus window to keep SDL text delivery stable.
	GameWindow* targetWindow = m_TextInputFocusWindow;
	if (!targetWindow || !BitIsSet(targetWindow->winGetStyle(), GWS_ENTRY_FIELD)) {
		return;
	}

	const size_t textLength = strlen(utf8Text);
	size_t offset = 0;
	while (offset < textLength) {
		UnsignedInt codepoint = 0;
		if (!DecodeNextUtf8Codepoint(utf8Text, textLength, offset, codepoint)) {
			continue;
		}

		// GeneralsX @bugfix felipebraz 01/04/2026 Clamp IME char forwarding to BMP and reject UTF-16 surrogate range.
		if (codepoint == 0 || codepoint > 0x10FFFFU) {
			continue;
		}

		if (codepoint >= 0xD800U && codepoint <= 0xDFFFU) {
			continue;
		}

		if (codepoint > 0xFFFFU) {
			continue;
		}

		const WideChar wideCharacter = static_cast<WideChar>(codepoint);
		TheWindowManager->winSendInputMsg(targetWindow, GWM_IME_CHAR, static_cast<WindowMsgData>(wideCharacter), 0);
	}
}

/**
 * Handle keyboard event -dispatch to Keyboard manager
 * TheSuperHackers @build 10/02/2026 BenderAI - Phase 1.5 event wiring
 */
void SDL3GameEngine::handleKeyboardEvent(const SDL_KeyboardEvent& event)
{
	// Dispatch to SDL3Keyboard if available
	if (TheKeyboard) {
		SDL3Keyboard* sdlKeyboard = dynamic_cast<SDL3Keyboard*>(TheKeyboard);
		if (sdlKeyboard) {
			sdlKeyboard->addSDL3KeyEvent(event);
		}
	}
}

/**
 * Handle mouse motion event - dispatch to Mouse manager
 * TheSuperHackers @build 10/02/2026 BenderAI - Phase 1.5 event wiring
 */
void SDL3GameEngine::handleMouseMotionEvent(const SDL_MouseMotionEvent& event)
{
	// Dispatch to SDL3Mouse if available
	if (TheMouse) {
		SDL3Mouse* sdlMouse = dynamic_cast<SDL3Mouse*>(TheMouse);
		if (sdlMouse) {
			sdlMouse->addSDL3MouseMotionEvent(event);
		}
	}
}

/**
 * Handle mouse button event - dispatch to Mouse manager
 * TheSuperHackers @build 10/02/2026 BenderAI - Phase 1.5 event wiring
 */
void SDL3GameEngine::handleMouseButtonEvent(const SDL_MouseButtonEvent& event)
{
	// Dispatch to SDL3Mouse if available
	if (TheMouse) {
		SDL3Mouse* sdlMouse = dynamic_cast<SDL3Mouse*>(TheMouse);
		if (sdlMouse) {
			sdlMouse->addSDL3MouseButtonEvent(event);
		}
	}
}

/**
 * Handle mouse wheel event - dispatch to Mouse manager
 * TheSuperHackers @build 10/02/2026 BenderAI - Phase 1.5 event wiring
 */
void SDL3GameEngine::handleMouseWheelEvent(const SDL_MouseWheelEvent& event)
{
	// Dispatch to SDL3Mouse if available
	if (TheMouse) {
		SDL3Mouse* sdlMouse = dynamic_cast<SDL3Mouse*>(TheMouse);
		if (sdlMouse) {
			sdlMouse->addSDL3MouseWheelEvent(event);
		}
	}
}

/**
 * Handle window event (resize, etc.)
 */
// Retro42: implemented in the WW3D2 layer (dx8wrapper.cpp). Resizes the RHI device's framebuffer
// to the new window size.
extern "C" void Generals42_RHI_OnResize(int w, int h);

void SDL3GameEngine::handleWindowEvent(const SDL_WindowEvent& event)
{
	// On resize, hand the new drawable pixel size to the renderer so the viewport scales to fill
	// the window (the engine keeps rendering at its logical resolution).
	if (event.type == SDL_EVENT_WINDOW_RESIZED || event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
		extern SDL_Window* TheSDL3Window;
		int pw = 0, ph = 0;
		if (TheSDL3Window) SDL_GetWindowSizeInPixels(TheSDL3Window, &pw, &ph);
		if (pw > 0 && ph > 0) Generals42_RHI_OnResize(pw, ph);
	}
}

/**
 * Factory Methods for GameEngine subsystems
 * TheSuperHackers @build felipebraz 13/02/2026
 * Implementations in .cpp to provide complete type definitions and avoid circular includes
 */

LocalFileSystem *SDL3GameEngine::createLocalFileSystem(void)
{
	fprintf(stderr, "INFO: SDL3GameEngine::createLocalFileSystem() -> StdLocalFileSystem\n");
	return NEW StdLocalFileSystem;
}

ArchiveFileSystem *SDL3GameEngine::createArchiveFileSystem(void)
{
	fprintf(stderr, "INFO: SDL3GameEngine::createArchiveFileSystem() -> StdBIGFileSystem\n");
	return NEW StdBIGFileSystem;
}

GameLogic *SDL3GameEngine::createGameLogic(void)
{
	fprintf(stderr, "INFO: SDL3GameEngine::createGameLogic() -> W3DGameLogic\n");
	return NEW W3DGameLogic;
}

GameClient *SDL3GameEngine::createGameClient(void)
{
	fprintf(stderr, "INFO: SDL3GameEngine::createGameClient() -> W3DGameClient\n");
	return NEW W3DGameClient;
}

ModuleFactory *SDL3GameEngine::createModuleFactory(void)
{
	fprintf(stderr, "INFO: SDL3GameEngine::createModuleFactory() -> W3DModuleFactory\n");
	return NEW W3DModuleFactory;
}

ThingFactory *SDL3GameEngine::createThingFactory(void)
{
	fprintf(stderr, "INFO: SDL3GameEngine::createThingFactory() -> W3DThingFactory\n");
	return NEW W3DThingFactory;
}

FunctionLexicon *SDL3GameEngine::createFunctionLexicon(void)
{
	fprintf(stderr, "INFO: SDL3GameEngine::createFunctionLexicon() -> W3DFunctionLexicon\n");
	return NEW W3DFunctionLexicon;
}

// GeneralsX @bugfix Copilot 15/04/2026 Match upstream GameEngine pure-virtual signature after sync.
Radar *SDL3GameEngine::createRadar(Bool dummy)
{
	// GeneralsX @bugfix fbraz 04/05/2026 Respect headless mode and create dummy radar.
	// Upstream reference: Win32GameEngine headless factory behavior, TheSuperHackers/GeneralsGameCode
	// https://github.com/TheSuperHackers/GeneralsGameCode
	if (dummy) {
		fprintf(stderr, "INFO: SDL3GameEngine::createRadar() -> RadarDummy (headless)\n");
		return NEW RadarDummy;
	}
	fprintf(stderr, "INFO: SDL3GameEngine::createRadar() -> W3DRadar\n");
	return NEW W3DRadar;
}

// GeneralsX @bugfix Copilot 24/03/2026 Match upstream GameEngine pure-virtual signature after sync.
ParticleSystemManager* SDL3GameEngine::createParticleSystemManager(Bool dummy)
{
	// GeneralsX @bugfix fbraz 04/05/2026 Respect headless mode and create dummy particle manager.
	if (dummy) {
		fprintf(stderr, "INFO: SDL3GameEngine::createParticleSystemManager() -> ParticleSystemManagerDummy (headless)\n");
		return NEW ParticleSystemManagerDummy;
	}
	fprintf(stderr, "INFO: SDL3GameEngine::createParticleSystemManager() -> W3DParticleSystemManager\n");
	return NEW W3DParticleSystemManager;
}

WebBrowser *SDL3GameEngine::createWebBrowser(void)
{
	// WebBrowser uses Windows COM (CComObject<W3DWebBrowser>)
	// Not available on Linux - return nullptr
	fprintf(stderr, "WARNING: WebBrowser not available on Linux platform\n");
	return nullptr;
}

/**
 * Factory method: AudioManager
 * Select audio backend based on compile flags
 * GeneralsX @bugfix Copilot 15/04/2026 Match upstream GameEngine pure-virtual signature after sync.
 */
AudioManager *SDL3GameEngine::createAudioManager(Bool dummy)
{
	(void)dummy;
	fprintf(stderr, "INFO: SDL3GameEngine::createAudioManager()\n");

#ifdef SAGE_USE_SDL3MIXER
	fprintf(stderr, "INFO: Creating SDL3_mixer audio backend\n");
	return new SDL3MixerAudioManager();
#else
	// Retro42 15/08/2026: SDL3_mixer is the only audio backend away from Windows -- OpenAL and
	// MiniAudio were deleted on 13/08/2026. The old fallback here called a createAudioManager()
	// overload that does not exist (the only one takes a Bool and is pure virtual), so building
	// with SAGE_USE_SDL3MIXER=OFF failed with a confusing overload-resolution error rather than
	// producing a silent game. Say so plainly instead.
	#error "SAGE_USE_SDL3MIXER=OFF is not a supported configuration: SDL3_mixer is the only audio backend on this platform."
#endif
}

#endif // SAGE_USE_SDL3

