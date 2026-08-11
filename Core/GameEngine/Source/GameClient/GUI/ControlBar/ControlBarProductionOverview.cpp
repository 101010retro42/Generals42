/*
**  Production overview strip — per-factory production tiles pinned to the top of the screen.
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

// FILE: ControlBarProductionOverview.cpp /////////////////////////////////////////////////////////
// Retro42: production overview strip — a thin content-sized bar centered flush against the
// top of the screen, one tile per producing factory (cameo of the unit in production, progress
// clock, queue count, "R" repeat marker) and one tile per structure under construction
// (completion %).  Left-click a tile selects the building and jumps the camera to it;
// right-click cancels the factory's most recently queued entry — unit or upgrade — WITHOUT
// touching the current selection (via MSG_CANCEL_UNIT_CREATE_AT_FACTORY).
// GENERALS42_NOPRODSTRIP=1 hides the strip.
///////////////////////////////////////////////////////////////////////////////////////////////////

// USER INCLUDES //////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/ThingTemplate.h"
#include "Common/Upgrade.h"

#include "GameClient/ControlBar.h"
#include "GameClient/Display.h"
#include "GameClient/Drawable.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GlobalLanguage.h"
#include "GameClient/InGameUI.h"
#include "GameClient/View.h"

#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Object.h"

// PRIVATE DATA ///////////////////////////////////////////////////////////////////////////////////
static Color ProdOverviewBarColor       = GameMakeColor( 0, 0, 0, 110 );
static Color ProdOverviewBarBorderColor = GameMakeColor( 70, 90, 100, 160 );
static Color ProdOverviewClockColor     = GameMakeColor( 0, 0, 0, 100 );
// full-face shade when every entry in a factory's queue is waiting for funds (repeat-production)
static Color ProdOverviewWaitingColor   = GameMakeColor( 200, 140, 0, 120 );

/// everything the strip needs to stamp one tile
struct ProdOverviewEntry
{
	ObjectID id;
	const Image *image;
	Real percent;				///< active build progress (or construction percent)
	UnsignedInt count;	///< queue depth (0 for construction sites)
	Bool repeating;			///< any repeating entry in the queue
	Bool waiting;				///< nothing funded — whole queue is waiting for money
};

//-------------------------------------------------------------------------------------------------
/** Player::iterateObjects callback: collect producing factories and construction sites */
//-------------------------------------------------------------------------------------------------
static void collectProductionEntries( Object *obj, void *userData )
{
	std::vector<ProdOverviewEntry> *entries = (std::vector<ProdOverviewEntry> *)userData;

	if( obj == nullptr )
		return;

	ProductionUpdateInterface *pu = obj->getProductionUpdateInterface();
	if( pu && pu->getProductionCount() > 0 )
	{
		ProdOverviewEntry e;
		e.id = obj->getID();
		e.count = pu->getProductionCount();
		e.repeating = FALSE;
		e.waiting = FALSE;
		e.image = nullptr;
		e.percent = 0.0f;

		// active entry = first PAID one; unpaid (waiting-for-funds) entries never build
		const ProductionEntry *active = nullptr;
		for( const ProductionEntry *p = pu->firstProduction(); p; p = pu->nextProduction( p ) )
		{
			if( p->isRepeating() )
				e.repeating = TRUE;
			if( active == nullptr && p->isPaid() )
				active = p;
		}

		const ProductionEntry *display = active ? active : pu->firstProduction();
		if( display->getProductionType() == PRODUCTION_UNIT )
			e.image = display->getProductionObject()->getButtonImage();
		else if( display->getProductionUpgrade() )
			e.image = display->getProductionUpgrade()->getButtonImage();

		if( active )
			e.percent = active->getPercentComplete();
		else
			e.waiting = TRUE;

		entries->push_back( e );
		return;
	}

	// dozer-built structure still going up
	if( obj->getStatusBits().test( OBJECT_STATUS_UNDER_CONSTRUCTION ) )
	{
		ProdOverviewEntry e;
		e.id = obj->getID();
		e.image = obj->getTemplate()->getButtonImage();
		e.percent = obj->getConstructionPercent();
		e.count = 0;
		e.repeating = FALSE;
		e.waiting = FALSE;
		entries->push_back( e );
	}

}

//-------------------------------------------------------------------------------------------------
static Bool prodOverviewEntryLess( const ProdOverviewEntry &a, const ProdOverviewEntry &b )
{
	return a.id < b.id;		// creation order — tiles keep their place as queues change
}

//-------------------------------------------------------------------------------------------------
/** System callback for the overview tiles.  They are top-level windows (their own owner),
	* so gadget messages come here instead of the ControlBar.wnd callback. */
//-------------------------------------------------------------------------------------------------
static WindowMsgHandledType ProductionOverviewTileSystem( GameWindow *window, UnsignedInt msg,
																													WindowMsgData mData1, WindowMsgData mData2 )
{
	switch( msg )
	{
		case GBM_SELECTED:
		case GBM_SELECTED_RIGHT:
		{
			GameWindow *control = (GameWindow *)mData1;
			if( TheControlBar )
				TheControlBar->processProductionOverviewClick( control, (GadgetGameMessage)msg );
			return MSG_HANDLED;
		}
		default:
			break;
	}
	return GadgetPushButtonSystem( window, msg, mData1, mData2 );
}

//-------------------------------------------------------------------------------------------------
/** One-time creation of the strip: a translucent NO_INPUT background bar plus a fixed pool
	* of tile pushbuttons (same recipe as the selection-composition icons: top-level windows,
	* stock command-button draw data cloned post-creation, right-click enabled on window AND
	* instance data). */
//-------------------------------------------------------------------------------------------------
void ControlBar::createProductionOverviewWindows()
{
	if( m_prodOverviewCreated )
		return;
	m_prodOverviewCreated = TRUE;

	Int screenW = TheDisplay ? (Int)TheDisplay->getWidth() : 800;
	Int screenH = TheDisplay ? (Int)TheDisplay->getHeight() : 600;

	// geometry in 800x600 creation units, like the .wnd files
	Int tileW = screenW * 25 / 800;
	Int tileH = screenH * 22 / 600;
	Int padX  = screenW * 2 / 800;
	Int padY  = screenH * 2 / 600;
	Int y0    = 0;	// flush to the top edge (edge-scroll hot zone is only the outer 3 px)

	// background bar: USER window, color fill (no IMAGE status), never takes input.
	// Positions are stamped every update (the strip is centered and grows symmetrically),
	// so creation only fixes the sizes.
	WinInstanceData barInst;
	barInst.init();
	BitSet( barInst.m_style, GWS_USER_WINDOW );
	m_prodOverviewBar = TheWindowManager->winCreate( nullptr,
			WIN_STATUS_ENABLED | WIN_STATUS_NO_INPUT | WIN_STATUS_NO_FOCUS,
			0, y0, padX * 2 + tileW, padY * 2 + tileH,
			TheWindowManager->getDefaultSystem() );
	if( m_prodOverviewBar )
	{
		m_prodOverviewBar->winSetInstanceData( &barInst );
		m_prodOverviewBar->winSetEnabledColor( 0, ProdOverviewBarColor );
		m_prodOverviewBar->winSetEnabledBorderColor( 0, ProdOverviewBarBorderColor );
		m_prodOverviewBar->winHide( TRUE );
	}

	GameFont *badgeFont = nullptr;
	if( TheFontLibrary )
	{
		Int pointSize = TheGlobalLanguageData ? TheGlobalLanguageData->adjustFontSize( 8 ) : 8;
		badgeFont = TheFontLibrary->getFont( "Arial", pointSize, TRUE );
	}

	for( Int i = 0; i < PROD_OVERVIEW_MAX_TILES; i++ )
	{
		WinInstanceData instData;
		instData.init();
		BitSet( instData.m_style, GWS_PUSH_BUTTON | GWS_MOUSE_TRACK );

		GameWindow *win = TheWindowManager->gogoGadgetPushButton( nullptr,
				WIN_STATUS_ENABLED | WIN_STATUS_IMAGE | WIN_STATUS_NO_FOCUS |
				WIN_STATUS_WRAP_CENTERED | WIN_STATUS_ON_MOUSE_DOWN | WIN_STATUS_RIGHT_CLICK,
				0, y0 + padY,
				tileW, tileH,
				&instData, nullptr, TRUE );
		if( win == nullptr )
			continue;

		// borrow the stock command-button look AFTER creation (images, text colors)
		if( m_commandWindows[ 0 ] )
		{
			WinInstanceData *dst = win->winGetInstanceData();
			WinInstanceData *src = m_commandWindows[ 0 ]->winGetInstanceData();
			if( dst && src )
			{
				for( Int d = 0; d < MAX_DRAW_DATA; ++d )
				{
					dst->m_enabledDrawData[ d ] = src->m_enabledDrawData[ d ];
					dst->m_disabledDrawData[ d ] = src->m_disabledDrawData[ d ];
					dst->m_hiliteDrawData[ d ] = src->m_hiliteDrawData[ d ];
				}
				dst->m_enabledText = src->m_enabledText;
				dst->m_disabledText = src->m_disabledText;
				dst->m_hiliteText = src->m_hiliteText;
			}
		}

		win->winSetSystemFunc( ProductionOverviewTileSystem );
		// the pushbutton gadget tests the INSTANCE-data status for right-click interest
		WinInstanceData *inst = win->winGetInstanceData();
		if( inst )
			BitSet( inst->m_status, WIN_STATUS_RIGHT_CLICK );
		if( badgeFont )
			win->winSetFont( badgeFont );
		GadgetButtonSetAltSound( win, "GUICommandBarClick" );
		win->winHide( TRUE );

		m_prodOverviewTiles[ i ] = win;
	}

}

//-------------------------------------------------------------------------------------------------
/** Hide the whole strip and clear per-tile state (context resets, end of game) */
//-------------------------------------------------------------------------------------------------
void ControlBar::hideProductionOverview()
{
	if( m_prodOverviewBar )
		m_prodOverviewBar->winHide( TRUE );
	for( Int i = 0; i < PROD_OVERVIEW_MAX_TILES; i++ )
	{
		if( m_prodOverviewTiles[ i ] )
			m_prodOverviewTiles[ i ]->winHide( TRUE );
		m_prodOverviewObjectID[ i ] = INVALID_ID;
	}
}

//-------------------------------------------------------------------------------------------------
/** Per-frame update: rescan the local player's producers, stamp the tiles, re-arm the
	* one-shot progress clocks.  Cheap: bounded by the player's object list walk and
	* PROD_OVERVIEW_MAX_TILES stamped windows. */
//-------------------------------------------------------------------------------------------------
void ControlBar::updateProductionOverview()
{
	static const Bool s_disabled = (getenv("GENERALS42_NOPRODSTRIP") != nullptr);
	if( s_disabled )
		return;

	if( TheGameLogic == nullptr || !TheGameLogic->isInGame() || TheGameLogic->isInShellGame() ||
			m_isObserverCommandBar )
	{
		hideProductionOverview();
		return;
	}

	Player *player = ThePlayerList ? ThePlayerList->getLocalPlayer() : nullptr;
	if( player == nullptr )
	{
		hideProductionOverview();
		return;
	}

	createProductionOverviewWindows();

	std::vector<ProdOverviewEntry> entries;
	player->iterateObjects( collectProductionEntries, &entries );
	std::sort( entries.begin(), entries.end(), prodOverviewEntryLess );

	Int shown = (Int)entries.size();
	if( shown > PROD_OVERVIEW_MAX_TILES )
		shown = PROD_OVERVIEW_MAX_TILES;

	if( shown == 0 )
	{
		hideProductionOverview();
		return;
	}

	Int screenW = TheDisplay ? (Int)TheDisplay->getWidth() : 800;
	Int screenH = TheDisplay ? (Int)TheDisplay->getHeight() : 600;
	Int tileW = screenW * 25 / 800;
	Int tileH = screenH * 22 / 600;
	Int gap   = screenW * 3 / 800;
	Int padX  = screenW * 2 / 800;
	Int padY  = screenH * 2 / 600;
	Int y0    = 0;	// flush to the top edge (edge-scroll hot zone is only the outer 3 px)

	// content-sized background bar, centered at the top, growing symmetrically
	Int barW = padX * 2 + shown * tileW + ( shown - 1 ) * gap;
	Int barX = ( screenW - barW ) / 2;
	if( m_prodOverviewBar )
	{
		m_prodOverviewBar->winSetPosition( barX, y0 );
		m_prodOverviewBar->winSetSize( barW, padY * 2 + tileH );
		m_prodOverviewBar->winHide( FALSE );
	}

	UnicodeString text;
	for( Int i = 0; i < PROD_OVERVIEW_MAX_TILES; i++ )
	{
		GameWindow *win = m_prodOverviewTiles[ i ];
		if( win == nullptr )
			continue;

		if( i >= shown )
		{
			win->winHide( TRUE );
			m_prodOverviewObjectID[ i ] = INVALID_ID;
			continue;
		}

		const ProdOverviewEntry &e = entries[ i ];
		m_prodOverviewObjectID[ i ] = e.id;

		win->winSetPosition( barX + padX + i * ( tileW + gap ), y0 + padY );
		win->winHide( FALSE );
		GadgetButtonSetEnabledImage( win, e.image );
		// hover switches the button to its HILITE draw data (cloned from the stock command
		// button = just a highlight frame) — stamp the cameo there too or it vanishes on hover
		GadgetButtonSetHiliteImage( win, e.image );
		GadgetButtonSetHiliteSelectedImage( win, e.image );

		// factory tiles: count badge ("3") with an R suffix when the queue loops ("3R" / "R");
		// construction-site tiles (count 0): completion percent as a bare number
		text.clear();
		if( e.count == 0 )
			text.format( L"%d", (Int)e.percent );
		else if( e.count > 1 )
			text.format( L"%d", e.count );
		if( e.repeating )
			text.concat( L"R" );
		GadgetButtonSetText( win, text );

		// one-shot clock, re-armed every frame: amber full-face while the whole queue is
		// waiting for funds, normal progress shade otherwise
		if( e.waiting )
			GadgetButtonDrawInverseClock( win, 0, ProdOverviewWaitingColor );
		else
			GadgetButtonDrawInverseClock( win, (Int)e.percent, ProdOverviewClockColor );
	}

}

//-------------------------------------------------------------------------------------------------
/** Click handling for the overview tiles.  Left = select the building + jump the camera
	* (selection via the same deterministic group messages the selection icons use).
	* Right = cancel the factory's most recently queued UNIT — selection untouched, routed
	* to the factory by object ID via MSG_CANCEL_UNIT_CREATE_AT_FACTORY. */
//-------------------------------------------------------------------------------------------------
Bool ControlBar::processProductionOverviewClick( GameWindow *control, GadgetGameMessage gadgetMessage )
{
	Int slot = -1;
	for( Int i = 0; i < PROD_OVERVIEW_MAX_TILES; i++ )
	{
		if( m_prodOverviewTiles[ i ] == control )
		{
			slot = i;
			break;
		}
	}
	if( slot == -1 || m_prodOverviewObjectID[ slot ] == INVALID_ID )
		return FALSE;

	if( TheGameLogic == nullptr || TheInGameUI == nullptr || TheMessageStream == nullptr )
		return FALSE;

	Object *obj = TheGameLogic->findObjectByID( m_prodOverviewObjectID[ slot ] );
	if( obj == nullptr || !obj->isLocallyControlled() )
		return FALSE;

	static const bool s_uilog = getenv("GENERALS42_UILOG") != nullptr;

	if( gadgetMessage == GBM_SELECTED )
	{
		// select the building (deterministic group message + local visual list, the
		// selection-icons pattern) and jump the camera to it
		Drawable *draw = obj->getDrawable();
		if( draw )
		{
			TheInGameUI->deselectAllDrawables();
			GameMessage *teamMsg = TheMessageStream->appendMessage( GameMessage::MSG_CREATE_SELECTED_GROUP_NO_SOUND );
			teamMsg->appendBooleanArgument( TRUE );	// creating a new group
			teamMsg->appendObjectIDArgument( obj->getID() );
			TheInGameUI->selectDrawable( draw );
		}

		if( TheTacticalView )
			TheTacticalView->lookAt( obj->getPosition() );

		if( s_uilog )
			fprintf( stderr, "UILOG: prodstrip click slot=%d obj=%d select+jump\n",
							 slot, (int)m_prodOverviewObjectID[ slot ] );
	}
	else if( gadgetMessage == GBM_SELECTED_RIGHT )
	{
		// cancel the most recently queued entry (unit or upgrade) of this factory
		ProductionUpdateInterface *pu = obj->getProductionUpdateInterface();
		if( pu == nullptr )
			return TRUE;	// construction-site tile: nothing to cancel from here

		const ProductionEntry *last = nullptr;
		for( const ProductionEntry *p = pu->firstProduction(); p; p = pu->nextProduction( p ) )
			last = p;
		if( last == nullptr )
			return TRUE;

		GameMessage *msg = TheMessageStream->appendMessage( GameMessage::MSG_CANCEL_UNIT_CREATE_AT_FACTORY );
		msg->appendObjectIDArgument( obj->getID() );
		if( last->getProductionType() == PRODUCTION_UNIT )
		{
			msg->appendIntegerArgument( (Int)last->getProductionID() );
		}
		else
		{
			// upgrades have no production ID — send the upgrade name key instead
			msg->appendIntegerArgument( (Int)PRODUCTIONID_INVALID );
			msg->appendIntegerArgument( (Int)last->getProductionUpgrade()->getUpgradeNameKey() );
		}

		if( s_uilog )
			fprintf( stderr, "UILOG: prodstrip click slot=%d obj=%d cancel id=%d upgrade=%d\n",
							 slot, (int)m_prodOverviewObjectID[ slot ], (int)last->getProductionID(),
							 (int)( last->getProductionType() == PRODUCTION_UPGRADE ) );
	}

	return TRUE;
}

//-------------------------------------------------------------------------------------------------
/** Per-render-frame companion to the logic-rate gate in ControlBar::update: the cooldown/progress
	* clock shade on push buttons is a ONE-SHOT the W3D draw consumes every render frame. The bars
	* updated only on sim ticks (special-power shortcut, production overview) re-arm their buttons'
	* last-known overlays here on the render frames in between — no object scans, just restoring a
	* per-button flag — so the shade doesn't flicker at 30Hz. */
//-------------------------------------------------------------------------------------------------
void ControlBar::reArmLogicRateClockOverlays()
{
	if( m_specialPowerShortcutParent && !m_specialPowerShortcutParent->winIsHidden()
			&& m_specialPowerShortcutButtons )
	{
		for( Int i = 0; i < m_currentlyUsedSpecialPowersButtons; i++ )
		{
			GameWindow *win = m_specialPowerShortcutButtons[ i ];
			if( win && !win->winIsHidden() )
				GadgetButtonReArmClock( win );
		}
	}

	if( m_prodOverviewCreated && m_prodOverviewBar && !m_prodOverviewBar->winIsHidden() )
	{
		for( Int i = 0; i < PROD_OVERVIEW_MAX_TILES; i++ )
		{
			GameWindow *win = m_prodOverviewTiles[ i ];
			if( win && !win->winIsHidden() )
				GadgetButtonReArmClock( win );
		}
	}
}
