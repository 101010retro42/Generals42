/*
**  Unit-stance badges on the unit cameo (stances chapter).
**  Part of Generals42, a GPL source port of Command & Conquer: Generals — Zero Hour.
**  Copyright 2026 Retro42
**
**  This program is free software: you can redistribute it and/or modify
**  it under the terms of the GNU General Public License as published by
**  the Free Software Foundation, either version 3 of the License, or
**  (at your option) any later version.
**
**  This program is distributed in the hope that it will be useful,
**  but WITHOUT ANY WARRANTY; without even the implied warranty of
**  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**  GNU General Public License for more details.
**
**  You should have received a copy of the GNU General Public License
**  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
**	Three badges along the BOTTOM edge of the 91x69 CameoWindow: the active rung lit, the other two
**	dimmed. Bottom rather than down the left side, because the cameo is landscape -- a bottom strip
**	lands on ground and foreground, where a left column cut straight into the vehicle, and three
**	badges sharing 91px of width come out bigger than three sharing 69px of height. Click one to set that rung directly (not a cycle -- all three are on screen, so making
**	the player press through the ladder to reach the far rung would be pointless). The `;` hotkey
**	stays as the fast path and still cycles.
**
**	⭐ No ControlBar.wnd edits. The cameo is authored as a plain USER window with
**	INPUTCALLBACK = "[None]", so it never saw a click; we install a draw func (chained in FRONT of
**	the authored W3DGadgetPushButtonImageDraw, so the portrait still paints) and an input func at
**	runtime, in ControlBar::init. That keeps the whole feature in code and out of the shipped data.
**
**	⚠️ Art must have WHITE rgb: Display::drawImage MULTIPLIES by the colour argument, so black
**	glyphs stay black whatever tint you pass and vanish on a dark portrait. See
**	tools/assetpatch/stance/gen_stance_icons.py, which does the conversion.
*/

#include "PreRTS.h"

#include "GameClient/ControlBar.h"

#include "Common/Player.h"
#include "GameClient/Display.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/Image.h"
#include "GameClient/InGameUI.h"
#include "GameLogic/Object.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/UnitStance.h"
#include "Common/MessageStream.h"

// Geometry, as fractions of the cameo rect so it survives the control-bar resolutions.
static const Real STRIP_HEIGHT_FRAC = 0.36f;  // ~25 of 69 px, along the bottom edge. The strip
                                              // height, not the cell width, is what caps badge size.
static const Real BADGE_FILL_FRAC   = 0.80f;  // badge vs its cell -- leaves a gap so the three read
                                              // as three buttons instead of one striped block

static GameWinDrawFunc s_baseCameoDraw = nullptr;

// ------------------------------------------------------------------------------------------------
/**	What the badges should show for the CURRENT SELECTION.

	Deliberately a survey of the whole selection rather than a look at the cameo's own object. The
	cameo shows the FIRST selected drawable, which depends on the order the engine happened to list
	them in -- fine for a portrait, but reading STATE off an arbitrary member is not: box-select
	twenty tanks and a dozer and the badges would flip between combat and economy art on nothing the
	player did, and a group whose stances disagree would silently show whichever member came first.

	So: the art follows the MOST NUMEROUS class, and a group that does not agree on a rung lights
	NONE of them -- "these units disagree", with the obvious fix being to click one.
*/
// ------------------------------------------------------------------------------------------------
struct StanceSelection
{
	Bool       valid;     ///< FALSE => draw nothing (no selection, structures only, not ours)
	Bool       economy;   ///< which art set: the majority class
	Bool       mixed;     ///< the selected units are NOT all on the same rung
	UnitStance common;    ///< meaningful only when !mixed
};

static StanceSelection surveySelection()
{
	StanceSelection sel;
	sel.valid = FALSE;
	sel.economy = FALSE;
	sel.mixed = FALSE;
	sel.common = STANCE_ENGAGE;

	if (!Stance::isEnabled() || TheInGameUI == nullptr)
		return sel;

	const DrawableList* selected = TheInGameUI->getAllSelectedDrawables();
	if (selected == nullptr)
		return sel;

	Int nEconomy = 0, nCombat = 0;
	Bool haveStance = FALSE;

	for (DrawableListCIt it = selected->begin(); it != selected->end(); ++it)
	{
		const Object* obj = (*it)->getObject();
		if (obj == nullptr || obj->getAIUpdateInterface() == nullptr || !obj->isLocallyControlled())
			continue;

		if (obj->isKindOf( KINDOF_DOZER ) || obj->isKindOf( KINDOF_HARVESTER ))
			++nEconomy;
		else
			++nCombat;

		const UnitStance s = Stance::stanceOf( obj );
		if (!haveStance)
		{
			sel.common = s;
			haveStance = TRUE;
		}
		else if (s != sel.common)
		{
			sel.mixed = TRUE;
		}
	}

	if (!haveStance)
		return sel;

	sel.valid = TRUE;
	sel.economy = (nEconomy > nCombat);   // ties go to combat art: the commoner case by far
	return sel;
}

// ------------------------------------------------------------------------------------------------
/** Per-class art: the same three rungs, drawn as the thing that rung MEANS for this kind of unit.
	A dozer is not "holding fire", it is "keeping working", so it gets gears rather than a bullet. */
// ------------------------------------------------------------------------------------------------
static const Image* badgeImage( Bool economy, UnitStance rung )
{
	static const char* const combat[STANCE_COUNT] =
		{ "GXStanceCombatEngage", "GXStanceCombatHold", "GXStanceCombatAvoid" };
	static const char* const eco[STANCE_COUNT] =
		{ "GXStanceEcoEngage", "GXStanceEcoHold", "GXStanceEcoAvoid" };

	if (rung < 0 || rung >= STANCE_COUNT)
		return nullptr;

	return TheMappedImageCollection
		? TheMappedImageCollection->findImageByName( AsciiString( economy ? eco[rung] : combat[rung] ) )
		: nullptr;
}

// ------------------------------------------------------------------------------------------------
/** Badge rects, in screen pixels. Returns FALSE if the badges should not be drawn. */
// ------------------------------------------------------------------------------------------------
static Bool badgeRects( GameWindow* win, ICoord2D out[STANCE_COUNT], Int* sizeOut )
{
	if (win == nullptr || win->winIsHidden())
		return FALSE;

	ICoord2D pos, size;
	win->winGetScreenPosition( &pos.x, &pos.y );
	win->winGetSize( &size.x, &size.y );
	if (size.x <= 0 || size.y <= 0)
		return FALSE;

	const Int stripH = REAL_TO_INT( size.y * STRIP_HEIGHT_FRAC );
	const Int stripY = pos.y + size.y - stripH;
	const Int cell   = size.x / STANCE_COUNT;
	const Int badge  = min( REAL_TO_INT( cell * BADGE_FILL_FRAC ),
													REAL_TO_INT( stripH * BADGE_FILL_FRAC ) );
	if (badge <= 2)
		return FALSE;

	for (Int i = 0; i < STANCE_COUNT; i++)
	{
		out[i].x = pos.x + i * cell + (cell - badge) / 2;
		out[i].y = stripY + (stripH - badge) / 2;
	}
	*sizeOut = badge;
	return TRUE;
}

// ------------------------------------------------------------------------------------------------
void ControlBar::drawStanceBadges( GameWindow* win, WinInstanceData* instData )
{
	// The authored draw paints the portrait; we go on top of it.
	if (s_baseCameoDraw != nullptr)
		s_baseCameoDraw( win, instData );

	const StanceSelection sel = surveySelection();
	if (!sel.valid || TheDisplay == nullptr)
		return;

	ICoord2D at[STANCE_COUNT];
	Int badge = 0;
	if (!badgeRects( win, at, &badge ))
		return;

	// A near-opaque strip behind the badges. The portraits are busy photographic artwork; white
	// glyphs laid straight on top of them are unreadable about half the time, and a faint wash is
	// not enough -- it has to read as a piece of UI sitting in front of the picture.
	ICoord2D pos, size;
	win->winGetScreenPosition( &pos.x, &pos.y );
	win->winGetSize( &size.x, &size.y );
	const Int stripH = REAL_TO_INT( size.y * STRIP_HEIGHT_FRAC );
	const Int stripY = pos.y + size.y - stripH;
	const Int cell   = size.x / STANCE_COUNT;

	TheDisplay->drawFillRect( pos.x, stripY, size.x, stripH, GameMakeColor( 8, 12, 16, 205 ) );

	for (Int i = 0; i < STANCE_COUNT; i++)
	{
		// A split group lights NOTHING: showing one member's rung would claim the group agrees when
		// it does not, and there is no rung that is honestly "the" current one.
		const Bool isActive = (!sel.mixed && i == (Int)sel.common);

		// The ACTIVE rung gets a lit cell behind it, like a selected tab. Relying on brightness alone
		// did not survive contact with the real portraits -- against a pale sky a dimmed glyph and a
		// lit one look much the same, whereas "which one is sitting on a lit panel" is unambiguous.
		const Image* img = badgeImage( sel.economy, (UnitStance)i );
		if (img == nullptr)
			continue;

		// Lit backing for the ACTIVE rung, hugging the badge rather than filling its whole third of
		// the strip -- a full-width block reads as a slab of colour sitting on the portrait, where a
		// tight one reads as "this button is pressed in".
		if (isActive)
		{
			// A square the height of the strip, centred on the badge. Sizing it off the BADGE instead
			// let it grow taller than the strip and poke out into the portrait.
			const Int hl = stripH - 2;
			TheDisplay->drawFillRect( at[i].x + badge / 2 - hl / 2, stripY + 1, hl, hl,
																GameMakeColor( 90, 130, 165, 225 ) );
		}

		const Color tint = isActive ? GameMakeColor( 255, 255, 255, 255 )
																: GameMakeColor( 255, 255, 255, 115 );

		TheDisplay->drawImage( img, at[i].x, at[i].y, at[i].x + badge, at[i].y + badge, tint );
	}
}

// ------------------------------------------------------------------------------------------------
WindowMsgHandledType ControlBar::stanceBadgeInput( GameWindow* win, UnsignedInt msg,
																									 WindowMsgData mData1, WindowMsgData /*mData2*/ )
{
	// ⚠️ Act on the PRESS, not the release. Returning MSG_IGNORED from GWM_LEFT_DOWN means the window
	// manager never grabs this window, so the matching GWM_LEFT_UP is delivered somewhere else and
	// never arrives here at all (confirmed: the cameo sees MOUSE_POS and LEFT_DOWN, never LEFT_UP).
	// Firing on press is also what the engine's own pushbuttons do.
	if (msg != GWM_LEFT_DOWN)
		return MSG_IGNORED;

	if (!surveySelection().valid)
		return MSG_IGNORED;

	ICoord2D at[STANCE_COUNT];
	Int badge = 0;
	if (!badgeRects( win, at, &badge ))
		return MSG_IGNORED;

	// mData1 packs the mouse position as (y << 16) | x.
	const Int mx = (Int)(mData1 & 0xFFFF);
	const Int my = (Int)((mData1 >> 16) & 0xFFFF);

	for (Int i = 0; i < STANCE_COUNT; i++)
	{
		if (mx < at[i].x || mx >= at[i].x + badge || my < at[i].y || my >= at[i].y + badge)
			continue;

		// Set that rung DIRECTLY -- all three are on screen, so cycling to reach the far one would
		// just be slower. Absolute value, so every peer applies the same rung.
		GameMessage* m = TheMessageStream->appendMessage( GameMessage::MSG_SET_UNIT_STANCE );
		m->appendIntegerArgument( i );

		static const Bool s_log = (getenv("GENERALS42_STANCELOG") != nullptr);
		if (s_log)
			fprintf(stderr, "[STANCE] badge click -> %s\n", Stance::name( (UnitStance)i ));

		// Claim it, so the press does not fall through and disturb the selection.
		return MSG_HANDLED;
	}

	// Clicks elsewhere on the portrait are not ours; leave the rest of the cameo inert.
	return MSG_IGNORED;
}

// ------------------------------------------------------------------------------------------------
/** Called from ControlBar::init once the cameo window has been found. */
// ------------------------------------------------------------------------------------------------
void ControlBar::attachStanceBadges( GameWindow* cameoWin )
{
	if (cameoWin == nullptr || !Stance::isEnabled())
		return;

	s_baseCameoDraw = cameoWin->winGetDrawFunc();
	cameoWin->winSetDrawFunc( ControlBar::drawStanceBadges );
	cameoWin->winSetInputFunc( ControlBar::stanceBadgeInput );

	// A missing MappedImage draws nothing at all -- silently, and only for the unit class you did not
	// happen to test with. Say so once at startup instead.
	static const char* const kNames[] =
	{
		"GXStanceCombatEngage", "GXStanceCombatHold", "GXStanceCombatAvoid",
		"GXStanceEcoEngage",    "GXStanceEcoHold",    "GXStanceEcoAvoid",
	};
	for (Int i = 0; i < ARRAY_SIZE(kNames); i++)
	{
		const Bool found = TheMappedImageCollection != nullptr &&
											 TheMappedImageCollection->findImageByName( AsciiString(kNames[i]) ) != nullptr;
		if (!found)
			DEBUG_LOG(("stance badges: MappedImage '%s' is MISSING -- is "
								 "Data/INI/MappedImages/HandCreated/zz_generalsx_stance.ini deployed, with "
								 "Art/Textures/gx_stance.tga alongside it?", kNames[i]));
		if (getenv("GENERALS42_STANCELOG") != nullptr)
			fprintf(stderr, "[STANCE] image %-22s %s\n", kNames[i], found ? "ok" : "MISSING");
	}
}
