/*
**	Command & Conquer Generals Zero Hour(tm)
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

// FILE: ControlBarMultiSelect.cpp ////////////////////////////////////////////////////////////////
// Author: Colin Day, March 2002
// Desc:   Context-sensitive GUI for when you select multiple objects.  What we do is show
//				 the commands that you can use between them all
///////////////////////////////////////////////////////////////////////////////////////////////////

// USER INCLUDES //////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/MessageStream.h"
#include "Common/ThingTemplate.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Display.h"
#include "GameClient/Gadget.h"
#include "GameClient/GameFont.h"
#include "GameClient/GlobalLanguage.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/InGameUI.h"
#include "GameLogic/Object.h"




//-------------------------------------------------------------------------------------------------
/** Reset the common command data */
//-------------------------------------------------------------------------------------------------
void ControlBar::resetCommonCommandData()
{
	Int i;

	for( i = 0; i < MAX_COMMANDS_PER_SET; i++ )
	{
		m_commonCommands[ i ] = nullptr;
		//Clear out any remnant overlays.
		GadgetButtonDrawOverlayImage( m_commandWindows[ i ], nullptr );
	}

}

//-------------------------------------------------------------------------------------------------
/** add the common commands of this drawable to the common command set */
//-------------------------------------------------------------------------------------------------
void ControlBar::addCommonCommands( Drawable *draw, Bool firstDrawable )
{
	Int i;
	const CommandButton *command;

	// sanity
	if( draw == nullptr )
		return;

	Object* obj = draw->getObject();
	if (!obj)
		return;

	if (obj->isKindOf(KINDOF_IGNORED_IN_GUI)) // ignore these guys
		return;

	// get the command set of this drawable
	const CommandSet *commandSet = findCommandSet( obj->getCommandSetString() );
	if( commandSet == nullptr )
	{

		//
		// if there is no command set for this drawable, none of the selected drawables
		// can possibly have matching commands so we'll get rid of them all
		//
		for( i = 0; i < MAX_COMMANDS_PER_SET; i++ )
		{

			m_commonCommands[ i ] = nullptr;
			if (m_commandWindows[ i ])
			{
				m_commandWindows[ i ]->winHide( TRUE );
			}
			// After Every change to the m_commandWIndows, we need to show fill in the missing blanks with the images
	// removed from multiplayer branch
			//showCommandMarkers();

		}

		return;

	}


	//
	// easy case, if we're adding the first drawable we simply just add any of the commands
	// in its set that can be multi-select commands to the common command set
	//
	if( firstDrawable == TRUE )
	{

		// just add each command that is classified as a common command
		for( i = 0; i < MAX_COMMANDS_PER_SET; i++ )
		{
			// our implementation doesn't necessarily make use of the max possible command buttons
			if (! m_commandWindows[ i ]) continue;

			// get command
			command = commandSet->getCommandButton(i);

			// add if present and can be used in a multi select
			if( command && BitIsSet( command->getOptions(), OK_FOR_MULTI_SELECT ) == TRUE )
			{

				// put it in the common command set
				m_commonCommands[ i ] = command;

				// show and enable this control
				m_commandWindows[ i ]->winHide( FALSE );
				m_commandWindows[ i ]->winEnable( TRUE );

				// set the command into the control
				setControlCommand( m_commandWindows[ i ], command );

			}

		}

	}
	else
	{

		// go through each command one by one
		for( i = 0; i < MAX_COMMANDS_PER_SET; i++ )
		{

			// our implementation doesn't necessarily make use of the max possible command buttons
			if (! m_commandWindows[ i ]) continue;

			// get the command
			command = commandSet->getCommandButton(i);

			Bool attackMove = (command && command->getCommandType() == GUI_COMMAND_ATTACK_MOVE) ||
												(m_commonCommands[ i ] && m_commonCommands[ i ]->getCommandType() == GUI_COMMAND_ATTACK_MOVE);

			// Kris: When any units have attack move, they all get it. This is to allow
			// combat units to be selected with the odd dozer or pilot and still retain that ability.
			if( attackMove && !m_commonCommands[ i ] )
			{
				// put it in the common command set
				m_commonCommands[ i ] = command;

				// show and enable this control
				m_commandWindows[ i ]->winHide( FALSE );
				m_commandWindows[ i ]->winEnable( TRUE );

				// set the command into the control
				setControlCommand( m_commandWindows[ i ], command );
			}
			else if( command != m_commonCommands[ i ] && !attackMove )
			{
				//
				// if this command does not match the command that is in the common command set then
				// *neither* this command OR the command in the common command set are really common
				// commands, so we will remove the one that has been stored in the common set
				//

				// remove the common command
				m_commonCommands[ i ] = nullptr;

				//
				// hide the window control cause it should have been made visible from a command
				// that was placed in this common 'slot' earlier
				//
				m_commandWindows[ i ]->winHide( TRUE );
			}

		}

	}

	// After Every change to the m_commandWIndows, we need to show fill in the missing blanks with the images
	// removed from multiplayer branch
	//showCommandMarkers();

}

//-------------------------------------------------------------------------------------------------
/** Populate the visible command bar with commands that are common to all the objects
	* that are selected in the UI */
//-------------------------------------------------------------------------------------------------
void ControlBar::populateMultiSelect()
{
	Drawable *draw;
	Bool firstDrawable = TRUE;
	Bool portraitSet = FALSE;
	const Image *portrait = nullptr;
	Object *portraitObj = nullptr;

	// first reset the common command data
	resetCommonCommandData();

	// by default, hide all the controls in the command section
	for( Int i = 0; i < MAX_COMMANDS_PER_SET; i++ )
	{
		if (m_commandWindows[ i ])
		{
			m_commandWindows[ i ]->winHide( TRUE );
		}
	}

	// sanity
	DEBUG_ASSERTCRASH( TheInGameUI->getSelectCount() > 1,
										 ("populateMultiSelect: Can't populate multiselect context cause there are only '%d' things selected",
										  TheInGameUI->getSelectCount()) );

	// get the list of drawable IDs from the in game UI
	const DrawableList *selectedDrawables = TheInGameUI->getAllSelectedDrawables();

	// sanity
	DEBUG_ASSERTCRASH( selectedDrawables->empty() == FALSE, ("populateMultiSelect: Drawable list is empty") );

	// loop through all the selected drawables
	for( DrawableListCIt it = selectedDrawables->begin();
			 it != selectedDrawables->end(); ++it )
	{

		// get the drawable
		draw = *it;


		if (draw->getObject()->isKindOf(KINDOF_IGNORED_IN_GUI)) // ignore these guys
			continue;


		//
		// add command for this drawable, note that we also sanity check to make sure the
		// drawable has an object as all interesting drawables that we can select should
		// actually have an object underneath it so that we can do interesting things with
		// it ... otherwise we should have never selected it.
		// NOTE that we're not considering objects that are currently in the process of
		// being sold as those objects can't be issued anymore commands
		//
		if( draw && draw->getObject() &&
				!draw->getObject()->getStatusBits().test( OBJECT_STATUS_SOLD ) )
		{

			// add the common commands of this drawable to the common command set
			addCommonCommands( draw, firstDrawable );

			// not adding the first drawable anymore
			firstDrawable = FALSE;

			//
			// keep track of the portrait images, if all units selected have the same portrait
			// we will display it in the right HUD, otherwise we won't
			//
			if( portraitSet == FALSE )
			{

				portrait = draw->getTemplate()->getSelectedPortraitImage();
				portraitObj = draw->getObject();
				portraitSet = TRUE;

			}
			else if( draw->getTemplate()->getSelectedPortraitImage() != portrait )
				portrait = nullptr;

		}

	}

	// set the portrait image
	setPortraitByObject( portraitObj );

	// fill the unused command slots with per-type selection-composition icons
	populateSubSelectIcons();

}

//-------------------------------------------------------------------------------------------------
// Retro42 selection-composition icons
//-------------------------------------------------------------------------------------------------

// Category ladder for icon ordering: dozers/workers, infantry, ground vehicles, aircraft,
// everything else. Checked in this order because dozers and aircraft are also KINDOF_VEHICLE.
static Int subSelectCategoryRank( const ThingTemplate *tmpl )
{
	if( tmpl->isKindOf( KINDOF_DOZER ) || tmpl->isKindOf( KINDOF_HARVESTER ) )
		return 0;
	if( tmpl->isKindOf( KINDOF_INFANTRY ) )
		return 1;
	if( tmpl->isKindOf( KINDOF_AIRCRAFT ) )
		return 3;
	if( tmpl->isKindOf( KINDOF_VEHICLE ) )
		return 2;
	return 4;
}

struct SubSelectBucket
{
	const ThingTemplate *tmpl;
	Int count;
};

static Bool subSelectBucketLess( const SubSelectBucket &a, const SubSelectBucket &b )
{
	Int rankA = subSelectCategoryRank( a.tmpl );
	Int rankB = subSelectCategoryRank( b.tmpl );
	if( rankA != rankB )
		return rankA < rankB;
	if( a.tmpl->friend_getBuildCost() != b.tmpl->friend_getBuildCost() )
		return a.tmpl->friend_getBuildCost() > b.tmpl->friend_getBuildCost();
	return a.tmpl->getName().compare( b.tmpl->getName() ) < 0;
}

//-------------------------------------------------------------------------------------------------
/** System callback for the icon-row buttons.  They are top-level windows (their own
	* owner), so gadget messages come here instead of the ControlBar.wnd callback. */
//-------------------------------------------------------------------------------------------------
static WindowMsgHandledType SubSelectIconSystem( GameWindow *window, UnsignedInt msg,
																								 WindowMsgData mData1, WindowMsgData mData2 )
{
	switch( msg )
	{
		case GBM_SELECTED:
		case GBM_SELECTED_RIGHT:
		{
			GameWindow *control = (GameWindow *)mData1;
			if( TheControlBar )
				TheControlBar->processSubSelectIconClick( control, (GadgetGameMessage)msg );
			return MSG_HANDLED;
		}
		default:
			break;
	}
	return GadgetPushButtonSystem( window, msg, mData1, mData2 );
}

//-------------------------------------------------------------------------------------------------
/** One-time creation of the icon tiles: small pushbuttons overlaying the left five
	* columns of the command grid, filling bottom-left first, left→right, then wrapping
	* one row up (the right two columns stay reserved for the shared orders).  Top-level
	* windows, NOT parented to the bar, so the tiles survive collapsing the bar. */
//-------------------------------------------------------------------------------------------------
void ControlBar::createSubSelectIconWindows()
{
	if( m_subSelectWindowsCreated )
		return;
	m_subSelectWindowsCreated = TRUE;

	Int screenW = TheDisplay ? (Int)TheDisplay->getWidth() : 800;
	Int screenH = TheDisplay ? (Int)TheDisplay->getHeight() : 600;

	// half command-button size, in 800x600 creation units like the .wnd geometry: the
	// command grid spans x=223-603 / y=494-589; the icon tiles cover the columns-1-5
	// region (x<498) from the grid's bottom edge upward
	Int iconW = screenW * 25 / 800;
	Int iconH = screenH * 22 / 600;
	Int gapX  = screenW * 3 / 800;
	Int gapY  = screenH * 3 / 600;
	Int x0    = screenW * 223 / 800;
	Int yBot  = screenH * 589 / 600;
	const Int perRow = 9;

	GameFont *countFont = nullptr;
	if( TheFontLibrary )
	{
		Int pointSize = TheGlobalLanguageData ? TheGlobalLanguageData->adjustFontSize( 8 ) : 8;
		countFont = TheFontLibrary->getFont( "Arial", pointSize, TRUE );
	}

	for( Int i = 0; i < SUBSEL_MAX_ICONS; i++ )
	{
		WinInstanceData instData;
		instData.init();
		BitSet( instData.m_style, GWS_PUSH_BUTTON | GWS_MOUSE_TRACK );

		Int col = i % perRow;
		Int row = i / perRow;
		GameWindow *win = TheWindowManager->gogoGadgetPushButton( nullptr,
				WIN_STATUS_ENABLED | WIN_STATUS_IMAGE | WIN_STATUS_NO_FOCUS |
				WIN_STATUS_WRAP_CENTERED | WIN_STATUS_ON_MOUSE_DOWN | WIN_STATUS_RIGHT_CLICK,
				x0 + col * ( iconW + gapX ), yBot - iconH - row * ( iconH + gapY ),
				iconW, iconH,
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

		win->winSetSystemFunc( SubSelectIconSystem );
		// the pushbutton gadget tests the INSTANCE-data status for right-click interest
		WinInstanceData *inst = win->winGetInstanceData();
		if( inst )
			BitSet( inst->m_status, WIN_STATUS_RIGHT_CLICK );
		if( countFont )
			win->winSetFont( countFont );
		GadgetButtonSetAltSound( win, "GUICommandBarClick" );
		win->winHide( TRUE );

		m_subSelectWindows[ i ] = win;
	}
}

//-------------------------------------------------------------------------------------------------
/** Hide the icon row and clear per-icon state.  Called whenever the context GUI is
	* rebuilt so the row can never go stale. */
//-------------------------------------------------------------------------------------------------
void ControlBar::clearSubSelectIcons()
{
	for( Int i = 0; i < SUBSEL_MAX_ICONS; i++ )
	{
		m_subSelectSlotTemplate[ i ] = nullptr;
		m_subSelectSlotIsOverflow[ i ] = FALSE;
		if( m_subSelectWindows[ i ] )
			m_subSelectWindows[ i ]->winHide( TRUE );
	}
	m_subSelectOverflowTemplates.clear();
}

//-------------------------------------------------------------------------------------------------
/** Bucket the current selection by type and stamp one cameo+count icon per type into
	* the command slots the multi-select intersection left empty.  Mixed groups only —
	* a same-type group keeps its retail special-attack layout untouched. */
//-------------------------------------------------------------------------------------------------
void ControlBar::populateSubSelectIcons()
{
	clearSubSelectIcons();

	// bucket the selection by object template (object, not drawable, so disguised
	// units bucket by their real identity — same rule as selectMatchingAcrossRegion)
	std::vector<SubSelectBucket> buckets;
	const DrawableList *selectedDrawables = TheInGameUI->getAllSelectedDrawables();
	for( DrawableListCIt it = selectedDrawables->begin(); it != selectedDrawables->end(); ++it )
	{
		Drawable *draw = *it;
		Object *obj = draw ? draw->getObject() : nullptr;
		if( obj == nullptr || obj->isKindOf( KINDOF_IGNORED_IN_GUI ) ||
				obj->getStatusBits().test( OBJECT_STATUS_SOLD ) )
			continue;

		const ThingTemplate *tmpl = obj->getTemplate();
		if( tmpl == nullptr )
			continue;

		Bool found = FALSE;
		for( size_t b = 0; b < buckets.size(); b++ )
		{
			if( tmpl->isEquivalentTo( buckets[ b ].tmpl ) )
			{
				buckets[ b ].count++;
				found = TRUE;
				break;
			}
		}
		if( !found )
		{
			SubSelectBucket bucket;
			bucket.tmpl = tmpl;
			bucket.count = 1;
			buckets.push_back( bucket );
		}
	}

	static const bool s_uilog = getenv("GENERALS42_UILOG") != nullptr;
	if( s_uilog )
	{
		Int totalUnits = 0;
		for( size_t b = 0; b < buckets.size(); b++ )
			totalUnits += buckets[ b ].count;
		fprintf( stderr, "UILOG: subselect populate types=%d units=%d\n",
						 (int)buckets.size(), totalUnits );
	}

	// mixed groups only
	if( buckets.size() < 2 )
		return;

	// While the icon tiles are showing, the grid keeps only the shared-order columns on
	// the right (AttackMove/Guard/Stop live in slots 11-14 by retail INI convention).
	// Rare shared specials that survive the intersection in the LEFT columns (e.g. drone
	// construction on a Crusader+Humvee mix) are hidden so tiles and commands never
	// interleave — narrowing to the type brings its full command set back.
	for( Int i = 0; i < 10 && i < MAX_COMMANDS_PER_SET; i++ )
	{
		if( m_commonCommands[ i ] && m_commandWindows[ i ] )
		{
			m_commandWindows[ i ]->winHide( TRUE );
			m_commonCommands[ i ] = nullptr;
		}
	}

	std::sort( buckets.begin(), buckets.end(), subSelectBucketLess );

	createSubSelectIconWindows();

	// the last icon becomes a "+N" bucket for whatever doesn't fit (12+ distinct types)
	size_t numDirect = buckets.size() <= (size_t)SUBSEL_MAX_ICONS ? buckets.size()
																																: (size_t)SUBSEL_MAX_ICONS - 1;

	for( size_t b = 0; b < buckets.size(); b++ )
	{
		Bool overflow = b >= numDirect;
		Int slot = overflow ? (Int)numDirect : (Int)b;
		GameWindow *win = m_subSelectWindows[ slot ];
		if( win == nullptr )
			continue;

		if( overflow )
		{
			m_subSelectOverflowTemplates.push_back( buckets[ b ].tmpl );
			m_subSelectSlotIsOverflow[ slot ] = TRUE;
		}
		else
			m_subSelectSlotTemplate[ slot ] = buckets[ b ].tmpl;

		// the overflow icon keeps the first overflow type's cameo and shows the count
		// of hidden types instead of a unit count
		UnicodeString text;
		if( overflow )
			text.format( L"+%d", (Int)( buckets.size() - numDirect ) );
		else
			text.format( L"%d", buckets[ b ].count );

		win->winHide( FALSE );
		win->winEnable( TRUE );
		if( !overflow || m_subSelectOverflowTemplates.size() == 1 )
			GadgetButtonSetEnabledImage( win, buckets[ b ].tmpl->getButtonImage() );
		GadgetButtonSetText( win, text );

		if( s_uilog && ( !overflow || m_subSelectOverflowTemplates.size() == 1 ) )
			fprintf( stderr, "UILOG: subselect icon slot=%d type=%s count=%d overflow=%d\n",
							 slot, buckets[ b ].tmpl->getName().str(), buckets[ b ].count, (int)overflow );
	}
}

//-------------------------------------------------------------------------------------------------
/** Handle a click on a selection-composition icon.  Left-click narrows the selection to
	* the icon's type, right-click removes the type from the selection.  Both mutate the
	* client drawable list AND append the matching network message with the same object
	* IDs, keeping the logic-side group (and replays) in sync.  Returns TRUE if the
	* click was consumed. */
//-------------------------------------------------------------------------------------------------
Bool ControlBar::processSubSelectIconClick( GameWindow *button, GadgetGameMessage gadgetMessage )
{
	// find the icon for this window, if any
	Int slot = -1;
	for( Int i = 0; i < SUBSEL_MAX_ICONS; i++ )
	{
		if( m_subSelectWindows[ i ] == button &&
				( m_subSelectSlotTemplate[ i ] != nullptr || m_subSelectSlotIsOverflow[ i ] ) )
		{
			slot = i;
			break;
		}
	}
	if( slot == -1 )
		return FALSE;

	if( TheInGameUI == nullptr || TheMessageStream == nullptr )
		return FALSE;

	if( gadgetMessage != GBM_SELECTED && gadgetMessage != GBM_SELECTED_RIGHT )
		return FALSE;

	// collect the matching drawables BEFORE mutating the selection list
	std::vector<Drawable *> matches;
	Int selectedCount = 0;
	const DrawableList *selectedDrawables = TheInGameUI->getAllSelectedDrawables();
	for( DrawableListCIt it = selectedDrawables->begin(); it != selectedDrawables->end(); ++it )
	{
		Drawable *draw = *it;
		Object *obj = draw ? draw->getObject() : nullptr;
		if( obj == nullptr )
			continue;
		selectedCount++;

		const ThingTemplate *tmpl = obj->getTemplate();
		if( tmpl == nullptr )
			continue;

		Bool match = FALSE;
		if( m_subSelectSlotTemplate[ slot ] != nullptr )
			match = tmpl->isEquivalentTo( m_subSelectSlotTemplate[ slot ] );
		else
		{
			for( size_t o = 0; o < m_subSelectOverflowTemplates.size(); o++ )
			{
				if( tmpl->isEquivalentTo( m_subSelectOverflowTemplates[ o ] ) )
				{
					match = TRUE;
					break;
				}
			}
		}
		if( match )
			matches.push_back( draw );
	}

	static const bool s_uilog = getenv("GENERALS42_UILOG") != nullptr;
	if( s_uilog )
		fprintf( stderr, "UILOG: subselect click slot=%d right=%d matches=%d selected=%d\n",
						 slot, (int)( gadgetMessage == GBM_SELECTED_RIGHT ), (int)matches.size(), selectedCount );

	if( matches.empty() )
		return TRUE;	// consumed, nothing to act on (selection changed under us)

	if( gadgetMessage == GBM_SELECTED )
	{
		// narrow to this type: already-pure selections are a no-op
		if( (Int)matches.size() == selectedCount )
			return TRUE;

		TheInGameUI->deselectAllDrawables();

		GameMessage *teamMsg = TheMessageStream->appendMessage( GameMessage::MSG_CREATE_SELECTED_GROUP_NO_SOUND );
		teamMsg->appendBooleanArgument( TRUE );	// creating a new group
		for( size_t m = 0; m < matches.size(); m++ )
		{
			teamMsg->appendObjectIDArgument( matches[ m ]->getObject()->getID() );
			TheInGameUI->selectDrawable( matches[ m ] );
		}
	}
	else
	{
		// remove this type from the selection (shift-click-deselect pattern)
		GameMessage *teamMsg = TheMessageStream->appendMessage( GameMessage::MSG_REMOVE_FROM_SELECTED_GROUP );
		for( size_t m = 0; m < matches.size(); m++ )
		{
			teamMsg->appendObjectIDArgument( matches[ m ]->getObject()->getID() );
			TheInGameUI->deselectDrawable( matches[ m ] );
		}
	}

	return TRUE;
}

//-------------------------------------------------------------------------------------------------
/** Update logic for the multi select context sensitive GUI */
//-------------------------------------------------------------------------------------------------
void ControlBar::updateContextMultiSelect()
{
	Drawable *draw;
	Object *obj;
	const CommandButton *command;
	GameWindow *win;
	Int objectsThatCanDoCommand[ MAX_COMMANDS_PER_SET ];
	Int i;

	// zero the array that counts how many objects can do each command
	memset( objectsThatCanDoCommand, 0, sizeof( objectsThatCanDoCommand ) );

	// sanity
	DEBUG_ASSERTCRASH( TheInGameUI->getSelectCount() > 1,
										 ("updateContextMultiSelect: TheInGameUI only has '%d' things selected",
										  TheInGameUI->getSelectCount()) );

	// get the list of drawable IDs from the in game UI
	const DrawableList *selectedDrawables = TheInGameUI->getAllSelectedDrawables();

	// sanity
	DEBUG_ASSERTCRASH( selectedDrawables->empty() == FALSE, ("populateMultiSelect: Drawable list is empty") );

	// loop through all the selected drawable IDs
	for( DrawableListCIt it = selectedDrawables->begin();
			 it != selectedDrawables->end(); ++it )
	{

		// get the drawable from the ID
		draw = *it;

		if (draw->getObject()->isKindOf(KINDOF_IGNORED_IN_GUI)) // ignore these guys
			continue;


		// get the object
		obj = draw->getObject();

		// sanity
		if( obj == nullptr )
			continue;

		// for each of the visible command windows make sure the object can execute the command
		for( i = 0; i < MAX_COMMANDS_PER_SET; i++ )
		{

			// get the control window
			win = m_commandWindows[ i ];

			// our implementation doesn't necessarily make use of the max possible command buttons
			if (!win) continue;

			// don't consider hidden windows
			if( win->winIsHidden() == TRUE )
				continue;

			// get the command
			command = (const CommandButton *)GadgetButtonGetData(win);
			if( command == nullptr )
				continue;

			// can we do the command
			CommandAvailability availability = getCommandAvailability( command, obj, win );

			win->winClearStatus( WIN_STATUS_NOT_READY );
			win->winClearStatus( WIN_STATUS_ALWAYS_COLOR );

			// enable/disable the window control
			switch( availability )
			{
				case COMMAND_HIDDEN:
					win->winHide( TRUE );
					break;
				case COMMAND_RESTRICTED:
					win->winEnable( FALSE );
					break;
				case COMMAND_NOT_READY:
					win->winEnable( FALSE );
					win->winSetStatus( WIN_STATUS_NOT_READY );
					break;
				case COMMAND_CANT_AFFORD:
					win->winEnable( FALSE );
					win->winSetStatus( WIN_STATUS_ALWAYS_COLOR );
					break;
				default:
					win->winEnable( TRUE );
					break;
			}

			//If button is a CHECK_LIKE, then update it's status now.
			if( BitIsSet( command->getOptions(), CHECK_LIKE ) )
			{
				GadgetCheckLikeButtonSetVisualCheck( win, availability == COMMAND_ACTIVE );
			}

			if( availability == COMMAND_AVAILABLE || availability == COMMAND_ACTIVE )
					objectsThatCanDoCommand[ i ]++;

		}

	}

	//
	// for each command, if any objects can do the command we enable the window, otherwise
	// we disable it
	//
	for( i = 0; i < MAX_COMMANDS_PER_SET; i++ )
	{
		// our implementation doesn't necessarily make use of the max possible command buttons
		if (! m_commandWindows[ i ]) continue;

		// don't consider hidden commands
		if( m_commandWindows[ i ]->winIsHidden() == TRUE )
			continue;

		// don't consider slots that don't have commands
		if( m_commonCommands[ i ] == nullptr )
			continue;

		// check the count of objects that can do the command and enable/disable the control,
		if( objectsThatCanDoCommand[ i ] > 0 )
			m_commandWindows[ i ]->winEnable( TRUE );
		else
			m_commandWindows[ i ]->winEnable( FALSE );

	}

	// After Every change to the m_commandWIndows, we need to show fill in the missing blanks with the images
	// removed from multiplayer branch
	//showCommandMarkers();


}
