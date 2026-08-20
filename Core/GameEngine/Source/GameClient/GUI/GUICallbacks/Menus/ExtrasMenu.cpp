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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
//////////////////////////////////////////////////////////////////////////////// 

// FILE: ExtrasMenu.cpp ////////////////////////////////////////////////////////////////////////////
// Desc:   Extras/QoL settings menu for SagePatch (camera, scroll, terrain, graphics)
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"

#include "GameClient/GameClient.h"
#include "Common/GlobalData.h"
#include "Common/OptionPreferences.h"
#include "Common/NameKeyGenerator.h"
#include "GameClient/Shell.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetSlider.h"
#include "GameClient/GadgetCheckBox.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/LookAtXlat.h"
#include "GameClient/WindowLayout.h"
#include "GameClient/Display.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#include "WWMath/wwmath.h"

// Widget IDs and pointers
static NameKeyType sliderMaxCameraHeightID = NAMEKEY_INVALID;
static NameKeyType sliderMinCameraHeightID = NAMEKEY_INVALID;
static NameKeyType sliderCameraPitchID = NAMEKEY_INVALID;
static NameKeyType sliderScrollSpeedID = NAMEKEY_INVALID;
static NameKeyType sliderDrawDistanceID = NAMEKEY_INVALID;

static GameWindow *sliderMaxCameraHeight = nullptr;
static GameWindow *sliderMinCameraHeight = nullptr;
static GameWindow *sliderCameraPitch = nullptr;
static GameWindow *sliderScrollSpeed = nullptr;
static GameWindow *sliderDrawDistance = nullptr;
static GameWindow *checkPitchDrag = nullptr;

static OptionPreferences *pref = nullptr;

// Slider ranges (matching .wnd definitions)
static const Int SLIDER_MAX_CAMERA_HEIGHT_MIN = 100;
static const Int SLIDER_MAX_CAMERA_HEIGHT_MAX = 1000;
static const Int SLIDER_MIN_CAMERA_HEIGHT_MIN = 50;
static const Int SLIDER_MIN_CAMERA_HEIGHT_MAX = 300;
static const Int SLIDER_CAMERA_PITCH_MIN = 20;
static const Int SLIDER_CAMERA_PITCH_MAX = 60;
static const Int SLIDER_SCROLL_SPEED_MIN = 1;
static const Int SLIDER_SCROLL_SPEED_MAX = 200;
static const Int SLIDER_DRAW_DISTANCE_MIN = 100;
static const Int SLIDER_DRAW_DISTANCE_MAX = 200;

//-------------------------------------------------------------------------------------------------
void ExtrasMenuInit(WindowLayout *layout, void *userData)
{
	sliderMaxCameraHeightID = TheNameKeyGenerator->nameToKey("ExtrasMenu.wnd:SliderMaxCameraHeight");
	sliderMinCameraHeightID = TheNameKeyGenerator->nameToKey("ExtrasMenu.wnd:SliderMinCameraHeight");
	sliderCameraPitchID = TheNameKeyGenerator->nameToKey("ExtrasMenu.wnd:SliderCameraPitch");
	sliderScrollSpeedID = TheNameKeyGenerator->nameToKey("ExtrasMenu.wnd:SliderScrollSpeed");
	sliderDrawDistanceID = TheNameKeyGenerator->nameToKey("ExtrasMenu.wnd:SliderDrawDistance");

	sliderMaxCameraHeight = TheWindowManager->winGetWindowFromId(nullptr, sliderMaxCameraHeightID);
	sliderMinCameraHeight = TheWindowManager->winGetWindowFromId(nullptr, sliderMinCameraHeightID);
	sliderCameraPitch = TheWindowManager->winGetWindowFromId(nullptr, sliderCameraPitchID);
	sliderScrollSpeed = TheWindowManager->winGetWindowFromId(nullptr, sliderScrollSpeedID);
	sliderDrawDistance = TheWindowManager->winGetWindowFromId(nullptr, sliderDrawDistanceID);

	// The .wnd loader treats TEXT fields as localization keys (missing ones render as
	// "MISSING: ..."), so set our literal texts at runtime instead.
	static const struct { const char *name; const WideChar *text; } s_texts[] = {
		{ "ExtrasMenu.wnd:LabelTitle",            L"Camera Settings" },
		{ "ExtrasMenu.wnd:LabelMaxCameraHeight",  L"Max Camera Height:" },
		{ "ExtrasMenu.wnd:LabelMinCameraHeight",  L"Min Camera Height:" },
		{ "ExtrasMenu.wnd:LabelCameraPitch",      L"Camera Pitch:" },
		{ "ExtrasMenu.wnd:LabelScrollSpeed",      L"Scroll Speed:" },
		{ "ExtrasMenu.wnd:LabelDrawDistance",     L"Terrain Draw Distance:" },
		{ "ExtrasMenu.wnd:LabelPitchDrag",        L"MMB Pitch Drag:" },
		{ "ExtrasMenu.wnd:ButtonDefaults",        L"Defaults" },
		{ "ExtrasMenu.wnd:ButtonAccept",          L"Accept" },
		{ "ExtrasMenu.wnd:ButtonBack",            L"Back" },
	};
	for (size_t i = 0; i < sizeof(s_texts) / sizeof(s_texts[0]); ++i) {
		GameWindow *w = TheWindowManager->winGetWindowFromId(nullptr,
			TheNameKeyGenerator->nameToKey(s_texts[i].name));
		if (w) {
			UnicodeString t;
			t.set(s_texts[i].text);
			if (BitIsSet(w->winGetStyle(), GWS_STATIC_TEXT))
				GadgetStaticTextSetText(w, t);
			else
				w->winSetText(t);
		}
	}

	if (pref)
		delete pref;
	pref = NEW OptionPreferences;

	// Populate sliders from current settings
	if (sliderMaxCameraHeight) {
		Int val = (Int)pref->getMaxCameraHeight();
		GadgetSliderSetPosition(sliderMaxCameraHeight, val);
	}
	if (sliderMinCameraHeight) {
		Int val = (Int)pref->getMinCameraHeight();
		GadgetSliderSetPosition(sliderMinCameraHeight, val);
	}
	if (sliderCameraPitch) {
		Int val = (Int)pref->getCameraPitch();
		GadgetSliderSetPosition(sliderCameraPitch, val);
	}
	if (sliderScrollSpeed) {
		Int val = (Int)(pref->getScrollFactor() * 100.0f);
		GadgetSliderSetPosition(sliderScrollSpeed, val);
	}
	if (sliderDrawDistance) {
		Int val = (Int)(pref->getTerrainDrawDistanceScale() * 100.0f);
		GadgetSliderSetPosition(sliderDrawDistance, val);
	}

	checkPitchDrag = TheWindowManager->winGetWindowFromId(nullptr,
		TheNameKeyGenerator->nameToKey("ExtrasMenu.wnd:CheckPitchDrag"));
	if (checkPitchDrag)
		GadgetCheckBoxSetChecked(checkPitchDrag, pref->getMiddleMousePitchDrag());
}

//-------------------------------------------------------------------------------------------------
void ExtrasMenuUpdate(WindowLayout *layout, void *userData)
{
}

//-------------------------------------------------------------------------------------------------
void ExtrasMenuShutdown(WindowLayout *layout, void *userData)
{
	sliderMaxCameraHeight = nullptr;
	sliderMinCameraHeight = nullptr;
	sliderCameraPitch = nullptr;
	sliderScrollSpeed = nullptr;
	sliderDrawDistance = nullptr;
	checkPitchDrag = nullptr;

	if (pref) {
		delete pref;
		pref = nullptr;
	}

	// Opened as an overlay owned by the options screen (NOT a shell screen — pushing
	// onto the shell made the shell re-init the main menu on pop); the owner destroys us.
}

//-------------------------------------------------------------------------------------------------
// Write a key into our pref AND the owning Options screen's live map. The options screen loaded
// its own Options.ini snapshot when it opened, and UserPreferences::write() dumps the whole map —
// without this sync its Accept would silently restore every value we just saved (user-visible as
// "unchecked the box, came back, it's checked again").
static void savePref(const char *key, const AsciiString &value)
{
	(*pref)[AsciiString(key)] = value;
	OptionsMenuSetPreference(key, value);
}

//-------------------------------------------------------------------------------------------------
static void saveExtras()
{
	if (!pref)
		return;

	Int val;

	val = GadgetSliderGetPosition(sliderMaxCameraHeight);
	if (val > 0) {
		TheWritableGlobalData->m_maxCameraHeight = (Real)val;
		AsciiString prefString;
		prefString.format("%d", val);
		savePref("MaxCameraHeight", prefString);
	}

	val = GadgetSliderGetPosition(sliderMinCameraHeight);
	if (val > 0) {
		TheWritableGlobalData->m_minCameraHeight = (Real)val;
		AsciiString prefString;
		prefString.format("%d", val);
		savePref("MinCameraHeight", prefString);
	}

	val = GadgetSliderGetPosition(sliderCameraPitch);
	if (val > 0) {
		TheWritableGlobalData->m_cameraPitch = (Real)val;
		AsciiString prefString;
		prefString.format("%d", val);
		savePref("CameraPitch", prefString);
	}

	val = GadgetSliderGetPosition(sliderScrollSpeed);
	if (val > 0) {
		TheWritableGlobalData->m_keyboardScrollFactor = val / 100.0f;
		AsciiString prefString;
		prefString.format("%d", val);
		savePref("ScrollFactor", prefString);
	}

	val = GadgetSliderGetPosition(sliderDrawDistance);
	if (val > 0) {
		// stored as a FLOAT scale (1.0-2.0) — getTerrainDrawDistanceScale() clamps to that
		// range, so storing the raw slider integer (100-200) would read back clamped to 2.0.
		Real scale = val / 100.0f;
		TheWritableGlobalData->m_terrainDrawDistanceScale = scale;
		AsciiString prefString;
		prefString.format("%.2f", scale);
		savePref("TerrainDrawDistanceScale", prefString);
	}

	if (checkPitchDrag) {
		Bool pitchDragEnabled = GadgetCheckBoxIsChecked(checkPitchDrag);
		{
			static const bool s_uilog = getenv("GENERALS42_UILOG") != nullptr;
			if (s_uilog)
				fprintf(stderr, "UILOG: saveExtras pitchDrag checked=%d\n", (int)pitchDragEnabled);
		}
		savePref("MiddleMousePitchDrag", AsciiString(pitchDragEnabled ? "yes" : "no"));
		// Live-apply to the input translator (it caches the pref at startup). Unlike the camera
		// pushes below this is safe at the shell too — it only gates future MMB drags.
		if (TheLookAtTranslator)
			TheLookAtTranslator->setMiddleMousePitchDrag(pitchDragEnabled);
	}

	// Push the new camera limits/pitch into the LIVE view so the change is felt without
	// starting a new match (the view caches these at init — View.cpp:99). The height-limit
	// reset re-reads m_maxCameraHeight/m_minCameraHeight from the global we just set.
	// ONLY in an actual game: at the main menu TheTacticalView is the SHELLMAP's scripted
	// intro camera — forcing pitch/height there mangles the animated background.
	if (TheTacticalView && TheGameLogic && TheGameLogic->isInGame()
			&& !TheGameLogic->isInShellGame()) {
		TheTacticalView->setCameraHeightAboveGroundLimitsToDefault();
		TheTacticalView->setDefaultPitch(DEG_TO_RADF(TheWritableGlobalData->m_cameraPitch));
		TheTacticalView->setPitchToDefault();
	}
}

//-------------------------------------------------------------------------------------------------
static void setDefaults()
{
	if (sliderMaxCameraHeight)
		GadgetSliderSetPosition(sliderMaxCameraHeight, 500);
	if (sliderMinCameraHeight)
		GadgetSliderSetPosition(sliderMinCameraHeight, 80);
	if (sliderCameraPitch)
		GadgetSliderSetPosition(sliderCameraPitch, 37);
	if (sliderScrollSpeed)
		GadgetSliderSetPosition(sliderScrollSpeed, 100);
	if (sliderDrawDistance)
		GadgetSliderSetPosition(sliderDrawDistance, 105);
	if (checkPitchDrag)
		GadgetCheckBoxSetChecked(checkPitchDrag, TRUE);
}

//-------------------------------------------------------------------------------------------------
WindowMsgHandledType ExtrasMenuSystem(GameWindow *window, UnsignedInt msg,
																				WindowMsgData mData1, WindowMsgData mData2)
{
	static NameKeyType buttonBack = NAMEKEY_INVALID;
	static NameKeyType buttonDefaults = NAMEKEY_INVALID;
	static NameKeyType buttonAccept = NAMEKEY_INVALID;
	switch (msg) {

		case GWM_CREATE:
		{
			buttonBack = TheNameKeyGenerator->nameToKey("ExtrasMenu.wnd:ButtonBack");
			buttonDefaults = TheNameKeyGenerator->nameToKey("ExtrasMenu.wnd:ButtonDefaults");
			buttonAccept = TheNameKeyGenerator->nameToKey("ExtrasMenu.wnd:ButtonAccept");
			break;
		}

		case GWM_DESTROY:
			break;

		case GWM_INPUT_FOCUS:
		{
			if (mData1 == TRUE)
				*(Bool *)mData2 = TRUE;
			return MSG_HANDLED;
		}

		case GBM_SELECTED:
		{
			GameWindow *control = (GameWindow *)mData1;
			Int controlID = control->winGetWindowId();

			{
				static const bool s_uilog = getenv("GENERALS42_UILOG") != nullptr;
				if (s_uilog)
					fprintf(stderr, "UILOG: ExtrasMenuSystem GBM_SELECTED id=%d (back=%d defaults=%d accept=%d)\n",
						controlID, (int)buttonBack, (int)buttonDefaults, (int)buttonAccept);
			}

			if (controlID == buttonBack) {
				window->winHide(TRUE);
			}
			else if (controlID == buttonAccept) {
				saveExtras();
				if (pref) {
					pref->write();
				}
				window->winHide(TRUE);
			}
			else if (controlID == buttonDefaults) {
				setDefaults();
			}
			// the pitch-drag CHECKBOX toggles its own state; read at Accept
			break;
		}

		default:
			break;
	}

	return MSG_IGNORED;
}

//-------------------------------------------------------------------------------------------------
WindowMsgHandledType ExtrasMenuInput(GameWindow *window, UnsignedInt msg,
																				WindowMsgData mData1, WindowMsgData mData2)
{
	switch (msg) {

		// modal: clicks that miss the panel's controls land on the full-screen parent —
		// swallow them so they can't reach the options screen underneath
		case GWM_LEFT_DOWN:
		case GWM_LEFT_UP:
		{
			static const bool s_uilog = getenv("GENERALS42_UILOG") != nullptr;
			if (s_uilog)
				fprintf(stderr, "UILOG: ExtrasMenuInput swallow msg=%x pos=%d,%d\n", msg,
					(int)(mData1 & 0xffff), (int)((mData1 >> 16) & 0xffff));
		}
		case GWM_LEFT_DRAG:
		case GWM_LEFT_DOUBLE_CLICK:
		case GWM_RIGHT_DOWN:
		case GWM_RIGHT_UP:
			return MSG_HANDLED;

		case GWM_CHAR:
		{
			UnsignedByte key = mData1;
			UnsignedByte state = mData2;

			switch (key) {

				case KEY_ESC:
				{
					if (BitIsSet(state, KEY_STATE_UP)) {
						window->winHide(TRUE);
					}
					return MSG_HANDLED;
				}

			}
		}

	}

	return MSG_IGNORED;
}
