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

// GameEngine.cpp /////////////////////////////////////////////////////////////////////////////////
// Implementation of the Game Engine singleton
// Author: Michael S. Booth, April 2001

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/ActionManager.h"
#include "Common/AudioAffect.h"
#include "Common/BuildAssistant.h"
#include "Common/CRCDebug.h"
#include "Common/FramePacer.h"
#include "Common/Radar.h"
#include "Common/PlayerTemplate.h"
// Retro42 test hook includes - REMOVE with GENERALS42_CHALLENGE
#include "GameClient/CampaignManager.h"
#include "GameClient/ChallengeGenerals.h"
#include "Common/Team.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/GameAudio.h"
#include "Common/GameEngine.h"
#include "Common/INI.h"
#include "Common/INIException.h"
#include "Common/MessageStream.h"
#include "Common/ThingFactory.h"
#include "Common/file.h"
#include "Common/FileSystem.h"
#include "Common/ArchiveFileSystem.h"
#include "Common/LocalFileSystem.h"
#include "Common/GlobalData.h"
#include "Common/PerfTimer.h"
#include "Common/RandomValue.h"
#include "Common/NameKeyGenerator.h"
#include "Common/ModuleFactory.h"
#include "Common/Debug.h"
#include "Common/GameState.h"
#include "Common/GameStateMap.h"
#include "Common/Science.h"
#include "Common/FunctionLexicon.h"
#include "Common/CommandLine.h"
#include "Common/DamageFX.h"
#include "Common/MultiplayerSettings.h"
#include "Common/Recorder.h"
#include "Common/SpecialPower.h"
#include "Common/TerrainTypes.h"
#include "Common/Upgrade.h"
#include "Common/OptionPreferences.h"
#include "Common/Xfer.h"
#include "Common/XferCRC.h"
#include "Common/GameLOD.h"
#include "Common/Registry.h"
#include "Common/GameCommon.h"	// FOR THE ALLOW_DEBUG_CHEATS_IN_RELEASE #define

#include "GameLogic/Armor.h"
#include "GameLogic/AI.h"
#include "GameLogic/CaveSystem.h"
#include "GameLogic/CrateSystem.h"
#include "GameLogic/Damage.h"
#include "GameLogic/VictoryConditions.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/RankInfo.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/ScriptActions.h"
#include "GameLogic/Scripts.h"
#include "GameLogic/SidesList.h"

#include "GameClient/ClientInstance.h"
#include "GameClient/FXList.h"
#include "GameClient/GameClient.h"
#include "GameClient/Keyboard.h"
#include "GameClient/Shell.h"
#include "GameClient/GameText.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/Water.h"
#include "GameClient/TerrainRoads.h"
#include "GameClient/MetaEvent.h"
#include "GameClient/MapUtil.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GlobalLanguage.h"
#include "GameClient/Drawable.h"
#include "GameClient/GUICallbacks.h"

#include "GameNetwork/GameInfo.h"
#include "GameNetwork/NetworkInterface.h"
#include "GameNetwork/WOLBrowser/WebBrowser.h"
#include "GameNetwork/LANAPI.h"
#include "GameNetwork/GameSpy/GameResultsThread.h"

#include "Common/version.h"


//-------------------------------------------------------------------------------------------------

#ifdef DEBUG_CRC
class DeepCRCSanityCheck : public SubsystemInterface
{
public:
	DeepCRCSanityCheck() {}
	virtual ~DeepCRCSanityCheck() {}

	virtual void init() {}
	virtual void reset();
	virtual void update() {}

protected:
};

DeepCRCSanityCheck *TheDeepCRCSanityCheck = nullptr;

void DeepCRCSanityCheck::reset()
{
	static Int timesThrough = 0;
	static UnsignedInt lastCRC = 0;

	AsciiString fname;
	fname.format("%sCRCAfter%dMaps.dat", TheGlobalData->getPath_UserData().str(), timesThrough);
	UnsignedInt thisCRC = TheGameLogic->getCRC( CRC_RECALC, fname );

	DEBUG_LOG(("DeepCRCSanityCheck: CRC is %X", thisCRC));
	DEBUG_ASSERTCRASH(timesThrough == 0 || thisCRC == lastCRC,
		("CRC after reset did not match beginning CRC!\nNetwork games won't work after this.\nOld: 0x%8.8X, New: 0x%8.8X",
		lastCRC, thisCRC));
	lastCRC = thisCRC;

	timesThrough++;
}
#endif // DEBUG_CRC

//-------------------------------------------------------------------------------------------------
/// The GameEngine singleton instance
GameEngine *TheGameEngine = nullptr;

//-------------------------------------------------------------------------------------------------
SubsystemInterfaceList* TheSubsystemList = nullptr;

//-------------------------------------------------------------------------------------------------
template<class SUBSYSTEM>
void initSubsystem(
	SUBSYSTEM*& sysref,
	AsciiString name,
	SUBSYSTEM* sys,
	Xfer *pXfer,
	const char* path1 = nullptr,
	const char* path2 = nullptr)
{
	sysref = sys;
	TheSubsystemList->initSubsystem(sys, path1, path2, pXfer, name);
}

//-------------------------------------------------------------------------------------------------
extern HINSTANCE ApplicationHInstance;  ///< our application instance
// TheSuperHackers @build fighter19 11/02/2026 COM module (Windows-only)
// Retro42 19/08/2026 Retail Windows only: _Module lives in the WOL browser (WebBrowser.cpp), which the
// SDL3 build compiles as a stub on every platform -- so no ATL there.
#if defined(_WIN32) && !defined(SAGE_USE_SDL3)
extern CComModule _Module;
#endif

//-------------------------------------------------------------------------------------------------
static void updateTGAtoDDS();

//-------------------------------------------------------------------------------------------------
static void updateWindowTitle()
{
	// TheSuperHackers @tweak Now prints product and version information in the Window title.

	DEBUG_ASSERTCRASH(TheVersion != nullptr, ("TheVersion is null"));
	DEBUG_ASSERTCRASH(TheGameText != nullptr, ("TheGameText is null"));

	UnicodeString title;

	if (rts::ClientInstance::getInstanceId() > 1u)
	{
		UnicodeString str;
		str.format(L"Instance:%.2u", rts::ClientInstance::getInstanceId());
		title.concat(str);
	}

	UnicodeString productString = TheVersion->getUnicodeProductString();

	if (!productString.isEmpty())
	{
		if (!title.isEmpty())
			title.concat(L" ");
		title.concat(productString);
	}

#if RTS_GENERALS
	const WideChar* defaultGameTitle = L"Command and Conquer Generals";
#elif RTS_ZEROHOUR
	const WideChar* defaultGameTitle = L"Command and Conquer Generals Zero Hour";
#endif
	UnicodeString gameTitle = TheGameText->FETCH_OR_SUBSTITUTE("GUI:Command&ConquerGenerals", defaultGameTitle);

	if (!gameTitle.isEmpty())
	{
		UnicodeString gameTitleFinal;
		UnicodeString gameVersion = TheVersion->getUnicodeVersion();

		if (productString.isEmpty())
		{
			gameTitleFinal = gameTitle;
		}
		else
		{
			UnicodeString gameTitleFormat = TheGameText->FETCH_OR_SUBSTITUTE("Version:GameTitle", L"for %ls");
			gameTitleFinal.format(gameTitleFormat.str(), gameTitle.str());
		}

		if (!title.isEmpty())
			title.concat(L" ");
		title.concat(gameTitleFinal.str());
		title.concat(L" ");
		title.concat(gameVersion.str());
	}

	if (!title.isEmpty())
	{
		AsciiString titleA;
		titleA.translate(title);	//get ASCII version for Win 9x

		extern HWND ApplicationHWnd;  ///< our application window handle
		if (ApplicationHWnd) {
// TheSuperHackers @build fighter19 11/02/2026 SetWindowText is Windows-only
// Retro42 16/08/2026 Retail Windows only: on the SDL3 build (every platform) ApplicationHWnd is the
// SDL_Window*, not an HWND, and SDL sets the title at window creation.
#if defined(_WIN32) && !defined(SAGE_USE_SDL3)
			//Set it twice because Win 9x does not support SetWindowTextW.
			::SetWindowText(ApplicationHWnd, titleA.str());
			::SetWindowTextW(ApplicationHWnd, title.str());
#else
			// SDL3: the window title is SDL's (set via SDL_SetWindowTitle if needed)
#endif
		}
	}
}

//-------------------------------------------------------------------------------------------------
GameEngine::GameEngine()
{
	// initialize to non garbage values
	m_logicTimeAccumulator = 0.0f;
	m_quitting = FALSE;
	m_isActive = FALSE;

// TheSuperHackers @build fighter19 11/02/2026 COM initialization (Windows-only)
#if defined(_WIN32) && !defined(SAGE_USE_SDL3)   // retail only, see the extern above
	_Module.Init(nullptr, ApplicationHInstance, nullptr);
#endif
}

//-------------------------------------------------------------------------------------------------
GameEngine::~GameEngine()
{
	//extern std::vector<std::string>	preloadTextureNamesGlobalHack;
	//preloadTextureNamesGlobalHack.clear();

	delete TheMapCache;
	TheMapCache = nullptr;

//	delete TheShell;
//	TheShell = nullptr;

	TheGameResultsQueue->endThreads();

	// TheSuperHackers @fix helmutbuhler 03/06/2025
	// Reset all subsystems before deletion to prevent crashing due to cross dependencies.
	reset();

	TheSubsystemList->shutdownAll();
	delete TheSubsystemList;
	TheSubsystemList = nullptr;

	delete TheSkirmishGameInfo;
	TheSkirmishGameInfo = nullptr;

	delete TheChallengeGameInfo;
	TheChallengeGameInfo = nullptr;

	delete TheNetwork;
	TheNetwork = nullptr;

	delete TheCommandList;
	TheCommandList = nullptr;

	delete TheNameKeyGenerator;
	TheNameKeyGenerator = nullptr;

	delete TheFileSystem;
	TheFileSystem = nullptr;

	delete TheGameLODManager;
	TheGameLODManager = nullptr;

	Drawable::killStaticImages();

// TheSuperHackers @build fighter19 11/02/2026 COM termination (Windows-only)
#if defined(_WIN32) && !defined(SAGE_USE_SDL3)   // retail only, see the extern above
	_Module.Term();
#endif

#ifdef PERF_TIMERS
	PerfGather::termPerfDump();
#endif
}

//-------------------------------------------------------------------------------------------------
Bool GameEngine::isTimeFrozen()
{
	// TheSuperHackers @fix The time can no longer be frozen in Network games. It would disconnect the player.
	if (TheNetwork != nullptr)
		return false;

	if (TheTacticalView != nullptr)
	{
		if (TheTacticalView->isTimeFrozen() && !TheTacticalView->isCameraMovementFinished())
			return true;
	}

	if (TheScriptEngine != nullptr)
	{
		if (TheScriptEngine->isTimeFrozenDebug() || TheScriptEngine->isTimeFrozenScript())
			return true;
	}

	return false;
}

//-------------------------------------------------------------------------------------------------
Bool GameEngine::isGameHalted()
{
	if (TheNetwork != nullptr)
	{
		if (TheNetwork->isStalling())
			return true;
	}
	else
	{
		if (TheGameLogic != nullptr && TheGameLogic->isGamePaused())
			return true;
	}

	return false;
}

/** -----------------------------------------------------------------------------------------------
 * Initialize the game engine by initializing the GameLogic and GameClient.
 */
void GameEngine::init()
{
	try {
		//create an INI object to use for loading stuff
		INI ini;

#ifdef DEBUG_LOGGING
		if (TheVersion)
		{
			DEBUG_LOG(("================================================================================"));
			DEBUG_LOG(("Generals version %s", TheVersion->getAsciiVersion().str()));
			DEBUG_LOG(("Build date: %s", TheVersion->getAsciiBuildTime().str()));
			DEBUG_LOG(("Build location: %s", TheVersion->getAsciiBuildLocation().str()));
			DEBUG_LOG(("Build user: %s", TheVersion->getAsciiBuildUser().str()));
			DEBUG_LOG(("Build git revision: %s", TheVersion->getAsciiGitCommitCount().str()));
			DEBUG_LOG(("Build git version: %s", TheVersion->getAsciiGitTagOrHash().str()));
			DEBUG_LOG(("Build git commit time: %s", TheVersion->getAsciiGitCommitTime().str()));
			DEBUG_LOG(("Build git commit author: %s", Version::getGitCommitAuthorName()));
			DEBUG_LOG(("================================================================================"));
		}
#endif

	#if defined(PERF_TIMERS) || defined(DUMP_PERF_STATS)
		DEBUG_LOG(("Calculating CPU frequency for performance timers."));
		InitPrecisionTimer();
	#endif
	#ifdef PERF_TIMERS
		PerfGather::initPerfDump("AAAPerfStats", PerfGather::PERF_NETTIME);
	#endif




	#ifdef DUMP_PERF_STATS////////////////////////////////////////////////////////////
	__int64 startTime64;//////////////////////////////////////////////////////////////
	__int64 endTime64,freq64;///////////////////////////////////////////////////////////
	GetPrecisionTimerTicksPerSec(&freq64);///////////////////////////////////////////////
	GetPrecisionTimer(&startTime64);////////////////////////////////////////////////////
  char Buf[256];//////////////////////////////////////////////////////////////////////
	#endif//////////////////////////////////////////////////////////////////////////////


		TheSubsystemList = MSGNEW("GameEngineSubsystem") SubsystemInterfaceList;

		TheSubsystemList->addSubsystem(this);

		// initialize the random number system
		InitRandom();

		// Create the low-level file system interface
		TheFileSystem = createFileSystem();

		// not part of the subsystem list, because it should normally never be reset!
		TheNameKeyGenerator = MSGNEW("GameEngineSubsystem") NameKeyGenerator;
		TheNameKeyGenerator->init();


    	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheNameKeyGenerator  = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


		// not part of the subsystem list, because it should normally never be reset!
		TheCommandList = MSGNEW("GameEngineSubsystem") CommandList;
		TheCommandList->init();

    	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheCommandList  = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


		XferCRC xferCRC;
		xferCRC.open("lightCRC");


		initSubsystem(TheLocalFileSystem, "TheLocalFileSystem", createLocalFileSystem(), nullptr);


    	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheLocalFileSystem  = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


		initSubsystem(TheArchiveFileSystem, "TheArchiveFileSystem", createArchiveFileSystem(), nullptr); // this MUST come after TheLocalFileSystem creation

    	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheArchiveFileSystem  = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


		DEBUG_ASSERTCRASH(TheWritableGlobalData,("TheWritableGlobalData expected to be created"));
	initSubsystem(TheWritableGlobalData, "TheWritableGlobalData", TheWritableGlobalData, &xferCRC, "Data\\INI\\Default\\GameData", "Data\\INI\\GameData");
	TheWritableGlobalData->parseCustomDefinition();

	// GeneralsX @feature felipebraz 08/06/2026 Auto-create SagePatch.ini in user data dir with defaults.
	// This replaces the run.sh copy approach with engine-managed defaults.
	{
		AsciiString sagePatchPath = TheWritableGlobalData->getPath_UserData();
		sagePatchPath.concat("SagePatch.ini");

		if (!TheLocalFileSystem->doesFileExist(sagePatchPath.str()))
		{
			FILE *f = fopen(sagePatchPath.str(), "w");
			if (f)
			{
				fprintf(f,
				"; -----------------------------------------------------------------------------\n"
				"; SagePatch - Casual QoL overrides for GeneralsX\n"
				";\n"
				"; Loaded by the engine after the BIG-archived Data/INI/GameData.ini, so values\n"
				"; here override (not append to) the originals.\n"
				"; -----------------------------------------------------------------------------\n"
				"\n"
				"GameData\n"
				"  ; Slightly higher than vanilla (310); further out without seeing past the map border.\n"
				"  MaxCameraHeight = 350.0\n"
				"  ; Slightly lower than vanilla (120) so casual zoom-in feels useful.\n"
				"  MinCameraHeight = 100.0\n"
					"  ; Still soft-disabled so the user can push past max without a hard clamp.\n"
					"  EnforceMaxCameraHeight = No\n"
					"  ; Keyboard scroll - vanilla 0.5 is sluggish, double it.\n"
					"  KeyboardScrollSpeedFactor = 1.0\n"
					"  ; ~5% more terrain drawn at max zoom to fix terrain pop-in.\n"
					"  TerrainDrawDistanceScale = 1.05\n"
					// GeneralsX @tweak felipebraz 20/06/2026 Default render FPS limit to 60 FPS in SagePatch.ini
					"  UseFPSLimit = Yes\n"
					"  FramesPerSecondLimit = 60\n"
					"End\n"
				);
				fclose(f);
			}
		}

		if (TheLocalFileSystem->doesFileExist(sagePatchPath.str()))
		{
			// Check and migrate existing SagePatch.ini for 60 FPS
			FILE *f = fopen(sagePatchPath.str(), "rb");
			if (f)
			{
				fseek(f, 0, SEEK_END);
				long size = ftell(f);
				fseek(f, 0, SEEK_SET);
				char *buffer = new char[size + 1];
				fread(buffer, 1, size, f);
				buffer[size] = 0;
				fclose(f);

				if (!strstr(buffer, "FramesPerSecondLimit"))
				{
					char *endPos = strstr(buffer, "End");
					if (endPos != nullptr)
					{
						*endPos = '\0';
						FILE *fw = fopen(sagePatchPath.str(), "wb");
						if (fw)
						{
							fprintf(fw, "%s  ; Migrated 60 FPS defaults\n  UseFPSLimit = Yes\n  FramesPerSecondLimit = 60\nEnd\n", buffer);
							fclose(fw);
						}
					}
				}
				delete[] buffer;
			}

			ini.load(sagePatchPath, INI_LOAD_OVERWRITE, nullptr);
		}
	}

	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After  TheWritableGlobalData = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////



	#if defined(RTS_DEBUG)
		// If we're in Debug, load the Debug settings as well.
		ini.loadFileDirectory( "Data\\INI\\GameDataDebug", INI_LOAD_OVERWRITE, nullptr );
	#endif

		// special-case: parse command-line parameters after loading global data
		CommandLine::parseCommandLineForEngineInit();

		TheArchiveFileSystem->loadMods();

		// doesn't require resets so just create a single instance here.
		TheGameLODManager = MSGNEW("GameEngineSubsystem") GameLODManager;
		TheGameLODManager->init();

		// after parsing the command line, we may want to perform dds stuff. Do that here.
		if (TheGlobalData->m_shouldUpdateTGAToDDS) {
			// update any out of date targas here.
			updateTGAtoDDS();
		}

		// read the water settings from INI (must do prior to initing GameClient, apparently)
		ini.loadFileDirectory( "Data\\INI\\Default\\Water", INI_LOAD_OVERWRITE, &xferCRC );
		ini.loadFileDirectory( "Data\\INI\\Water", INI_LOAD_OVERWRITE, &xferCRC );
		ini.loadFileDirectory( "Data\\INI\\Default\\Weather", INI_LOAD_OVERWRITE, &xferCRC );
		ini.loadFileDirectory( "Data\\INI\\Weather", INI_LOAD_OVERWRITE, &xferCRC );



	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After water INI's = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


#ifdef DEBUG_CRC
		initSubsystem(TheDeepCRCSanityCheck, "TheDeepCRCSanityCheck", MSGNEW("GameEngineSubystem") DeepCRCSanityCheck, nullptr);
#endif // DEBUG_CRC
		initSubsystem(TheGameText, "TheGameText", CreateGameTextInterface(), nullptr);
		updateWindowTitle();

	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheGameText = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


#if RETAIL_COMPATIBLE_CRC
		if (xferCRC.getCRC() == 0xA1E7F8E6)
			TheNameKeyGenerator->verifyNameKeyID(1);
#endif

		initSubsystem(TheScienceStore,"TheScienceStore", MSGNEW("GameEngineSubsystem") ScienceStore(), &xferCRC, "Data\\INI\\Default\\Science", "Data\\INI\\Science");
		initSubsystem(TheMultiplayerSettings,"TheMultiplayerSettings", MSGNEW("GameEngineSubsystem") MultiplayerSettings(), &xferCRC, "Data\\INI\\Default\\Multiplayer", "Data\\INI\\Multiplayer");
		initSubsystem(TheTerrainTypes,"TheTerrainTypes", MSGNEW("GameEngineSubsystem") TerrainTypeCollection(), &xferCRC, "Data\\INI\\Default\\Terrain", "Data\\INI\\Terrain");
		initSubsystem(TheTerrainRoads,"TheTerrainRoads", MSGNEW("GameEngineSubsystem") TerrainRoadCollection(), &xferCRC, "Data\\INI\\Default\\Roads", "Data\\INI\\Roads");
		initSubsystem(TheGlobalLanguageData,"TheGlobalLanguageData",MSGNEW("GameEngineSubsystem") GlobalLanguage, nullptr); // must be before the game text
		TheGlobalLanguageData->parseCustomDefinition();
	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheGlobalLanguageData = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////
		initSubsystem(TheAudio,"TheAudio", createAudioManager(TheGlobalData->m_headless), nullptr);
		if (!TheAudio->isMusicAlreadyLoaded())
			setQuitting(TRUE);

#if RTS_ZEROHOUR && RETAIL_COMPATIBLE_CRC
		TheNameKeyGenerator->syncNameKeyID();
#endif

	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheAudio = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


		initSubsystem(TheFunctionLexicon,"TheFunctionLexicon", createFunctionLexicon(), nullptr);
		initSubsystem(TheModuleFactory,"TheModuleFactory", createModuleFactory(), nullptr);
		initSubsystem(TheMessageStream,"TheMessageStream", createMessageStream(), nullptr);
		initSubsystem(TheSidesList,"TheSidesList", MSGNEW("GameEngineSubsystem") SidesList(), nullptr);
		initSubsystem(TheCaveSystem,"TheCaveSystem", MSGNEW("GameEngineSubsystem") CaveSystem(), nullptr);
		initSubsystem(TheRankInfoStore,"TheRankInfoStore", MSGNEW("GameEngineSubsystem") RankInfoStore(), &xferCRC, nullptr, "Data\\INI\\Rank");
		initSubsystem(ThePlayerTemplateStore,"ThePlayerTemplateStore", MSGNEW("GameEngineSubsystem") PlayerTemplateStore(), &xferCRC, "Data\\INI\\Default\\PlayerTemplate", "Data\\INI\\PlayerTemplate");
		initSubsystem(TheParticleSystemManager,"TheParticleSystemManager", createParticleSystemManager(TheGlobalData->m_headless), nullptr);

	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheParticleSystemManager = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


		initSubsystem(TheFXListStore,"TheFXListStore", MSGNEW("GameEngineSubsystem") FXListStore(), &xferCRC, "Data\\INI\\Default\\FXList", "Data\\INI\\FXList");
		initSubsystem(TheWeaponStore,"TheWeaponStore", MSGNEW("GameEngineSubsystem") WeaponStore(), &xferCRC, nullptr, "Data\\INI\\Weapon");
		initSubsystem(TheObjectCreationListStore,"TheObjectCreationListStore", MSGNEW("GameEngineSubsystem") ObjectCreationListStore(), &xferCRC, "Data\\INI\\Default\\ObjectCreationList", "Data\\INI\\ObjectCreationList");
		initSubsystem(TheLocomotorStore,"TheLocomotorStore", MSGNEW("GameEngineSubsystem") LocomotorStore(), &xferCRC, nullptr, "Data\\INI\\Locomotor");
		initSubsystem(TheSpecialPowerStore,"TheSpecialPowerStore", MSGNEW("GameEngineSubsystem") SpecialPowerStore(), &xferCRC, "Data\\INI\\Default\\SpecialPower", "Data\\INI\\SpecialPower");
		initSubsystem(TheDamageFXStore,"TheDamageFXStore", MSGNEW("GameEngineSubsystem") DamageFXStore(), &xferCRC, nullptr, "Data\\INI\\DamageFX");
		initSubsystem(TheArmorStore,"TheArmorStore", MSGNEW("GameEngineSubsystem") ArmorStore(), &xferCRC, nullptr, "Data\\INI\\Armor");
		initSubsystem(TheBuildAssistant,"TheBuildAssistant", MSGNEW("GameEngineSubsystem") BuildAssistant, nullptr);


	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheBuildAssistant = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////



		initSubsystem(TheThingFactory,"TheThingFactory", createThingFactory(), &xferCRC, "Data\\INI\\Default\\Object", "Data\\INI\\Object");

	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheThingFactory = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


#if RETAIL_COMPATIBLE_CRC
		if (xferCRC.getCRC() == 0x6209AF6E)
			TheNameKeyGenerator->verifyNameKeyID(2265);
#endif

		initSubsystem(TheUpgradeCenter,"TheUpgradeCenter", MSGNEW("GameEngineSubsystem") UpgradeCenter, &xferCRC, "Data\\INI\\Default\\Upgrade", "Data\\INI\\Upgrade");
		// skipping the shell map + intro movie via GENERALS42_NO_SHELLMAP=1 — useful for capturing
		// clean menu reference shots.
		{
			const bool noShell = getenv("GENERALS42_NO_SHELLMAP") != nullptr;
			const bool noIntro = getenv("GENERALS42_NO_INTRO") != nullptr;
			if (noShell)
			{
				TheWritableGlobalData->m_playSizzle = FALSE;
				// Explicit opt-out: skip the 3D shell map + intro (clean menu, e.g. for reference shots).
				TheWritableGlobalData->m_shellMapOn = FALSE;
				TheWritableGlobalData->m_playIntro  = FALSE;
				TheWritableGlobalData->m_afterIntro = TRUE;
			}
			else if (noIntro)
			{
				// Retro42: upstream's Intro class plays the sizzle reel independently of
				// m_playIntro, so a true skip must clear both.
				TheWritableGlobalData->m_playSizzle = FALSE;
				// GENERALS42_NO_INTRO: skip the intro movie (shell map stays ON) for faster iteration and
				// so the shell-map beach is reached at the same early frame across runs, for consistent
				// capture comparison.
				TheWritableGlobalData->m_playIntro  = FALSE;
				TheWritableGlobalData->m_afterIntro = TRUE;
			}
		}

		initSubsystem(TheGameClient,"TheGameClient", createGameClient(), nullptr);


	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheGameClient = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


		initSubsystem(TheAI,"TheAI", MSGNEW("GameEngineSubsystem") AI(), &xferCRC,  "Data\\INI\\Default\\AIData", "Data\\INI\\AIData");
		initSubsystem(TheGameLogic,"TheGameLogic", createGameLogic(), nullptr);
		initSubsystem(TheTeamFactory,"TheTeamFactory", MSGNEW("GameEngineSubsystem") TeamFactory(), nullptr);
		initSubsystem(TheCrateSystem,"TheCrateSystem", MSGNEW("GameEngineSubsystem") CrateSystem(), &xferCRC, "Data\\INI\\Default\\Crate", "Data\\INI\\Crate");
		initSubsystem(ThePlayerList,"ThePlayerList", MSGNEW("GameEngineSubsystem") PlayerList(), nullptr);
		initSubsystem(TheRecorder,"TheRecorder", createRecorder(), nullptr);
		initSubsystem(TheRadar,"TheRadar", createRadar(TheGlobalData->m_headless), nullptr);
		initSubsystem(TheVictoryConditions,"TheVictoryConditions", createVictoryConditions(), nullptr);



	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheVictoryConditions = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


		AsciiString fname;
		fname.format("Data\\%s\\CommandMap", GetRegistryLanguage().str());
		initSubsystem(TheMetaMap,"TheMetaMap", MSGNEW("GameEngineSubsystem") MetaMap(), nullptr, fname.str(), "Data\\INI\\CommandMap");

#if defined(RTS_DEBUG)
		ini.loadFileDirectory("Data\\INI\\CommandMapDebug", INI_LOAD_MULTIFILE, nullptr);
#endif

#if defined(_ALLOW_DEBUG_CHEATS_IN_RELEASE)
		ini.loadFileDirectory("Data\\INI\\CommandMapDemo", INI_LOAD_MULTIFILE, nullptr);
#endif

		TheMetaMap->generateMetaMap();
		TheMetaMap->verifyMetaMap();


		initSubsystem(TheActionManager,"TheActionManager", MSGNEW("GameEngineSubsystem") ActionManager(), nullptr);
		//initSubsystem((CComObject<WebBrowser> *)TheWebBrowser,"(CComObject<WebBrowser> *)TheWebBrowser", (CComObject<WebBrowser> *)createWebBrowser(), nullptr);
		initSubsystem(TheGameStateMap,"TheGameStateMap", MSGNEW("GameEngineSubsystem") GameStateMap, nullptr );
		initSubsystem(TheGameState,"TheGameState", MSGNEW("GameEngineSubsystem") GameState, nullptr );

		// Create the interface for sending game results
		initSubsystem(TheGameResultsQueue,"TheGameResultsQueue", GameResultsInterface::createNewGameResultsInterface(), nullptr);


	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheGameResultsQueue = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


		xferCRC.close();
		TheWritableGlobalData->m_iniCRC = xferCRC.getCRC();
		DEBUG_LOG(("INI CRC is 0x%8.8X", TheGlobalData->m_iniCRC));

		TheSubsystemList->postProcessLoadAll();

		// Retro42 @feature 10/07/2026 Decouple the render frame rate from the game speed.
		// The original engine ran one logic frame per render frame, so the retail GameData.ini caps
		// the frame rate (FramesPerSecondLimit = 30) to get the authored game speed. The FramePacer's
		// logic time scale now holds the simulation at that rate independently, so the retail value
		// seeds the logic rate and rendering runs uncapped (vsync-paced on the RHI backends).
		// GENERALS42_MAXFPS=<n> restores an explicit render cap.
		{
			// The authored simulation rate is 30 (LOGICFRAMES_PER_SECOND). Upstream's fps rework
			// changed m_framesPerSecondLimit's default to 60 and feeds it from the render-fps
			// preset system, so it can no longer be trusted as the logic seed (it made the whole
			// game run at double speed after the merge).
			Int logicFps = LOGICFRAMES_PER_SECOND;
			TheWritableGlobalData->m_framesPerSecondLimit = logicFps;

			Int renderFps = RenderFpsPreset::UncappedFpsValue;
			Bool useFpsLimit = FALSE;
			const char* maxFpsEnv = getenv("GENERALS42_MAXFPS");
			if (maxFpsEnv != nullptr && atoi(maxFpsEnv) > 0)
			{
				renderFps = atoi(maxFpsEnv);
				useFpsLimit = TRUE;
			}
			TheFramePacer->setFramesPerSecondLimit(renderFps);
			TheWritableGlobalData->m_useFpsLimit = useFpsLimit;

			TheFramePacer->setLogicTimeScaleFps(logicFps);
			TheFramePacer->enableLogicTimeScale(logicFps < renderFps);
		}

		TheAudio->setOn(TheGlobalData->m_audioOn && TheGlobalData->m_musicOn, AudioAffect_Music);
		TheAudio->setOn(TheGlobalData->m_audioOn && TheGlobalData->m_soundsOn, AudioAffect_Sound);
		TheAudio->setOn(TheGlobalData->m_audioOn && TheGlobalData->m_sounds3DOn, AudioAffect_Sound3D);
		TheAudio->setOn(TheGlobalData->m_audioOn && TheGlobalData->m_speechOn, AudioAffect_Speech);

		// We're not in a network game yet, so set the network singleton to nullptr.
		TheNetwork = nullptr;

		//Create a default ini file for options if it doesn't already exist.
		//OptionPreferences prefs( TRUE );

		// If we turn m_quitting to FALSE here, then we throw away any requests to quit that
		// took place during loading. :-\ - jkmcd
		// If this really needs to take place, please make sure that pressing cancel on the audio
		// load music dialog will still cause the game to quit.
		// m_quitting = FALSE;

		// initialize the MapCache
		TheMapCache = MSGNEW("GameEngineSubsystem") MapCache;
		TheMapCache->updateCache();


	#ifdef DUMP_PERF_STATS///////////////////////////////////////////////////////////////////////////
	GetPrecisionTimer(&endTime64);//////////////////////////////////////////////////////////////////
	sprintf(Buf,"----------------------------------------------------------------------------After TheMapCache->updateCache = %f seconds",((double)(endTime64-startTime64)/(double)(freq64)));
  startTime64 = endTime64;//Reset the clock ////////////////////////////////////////////////////////
	DEBUG_LOG(("%s", Buf));////////////////////////////////////////////////////////////////////////////
	#endif/////////////////////////////////////////////////////////////////////////////////////////////


		if (TheGlobalData->m_buildMapCache)
		{
			// just quit, since the map cache has already updated
			//populateMapListbox(nullptr, true, true);
			m_quitting = TRUE;
		}

		// Retro42: when auto-loading a save for testing (GENERALS42_LOADSAVE), skip the menu, the intro
		// movie and the 3D shell map entirely so NOTHING renders before the game — we drop straight into
		// gameplay. The execute() loop performs the actual loadGame a few frames later.
		const bool autoLoadSave = (getenv("GENERALS42_LOADSAVE") != nullptr);

		// load the initial shell screen
		if (!autoLoadSave)
			TheShell->push( "Menus/MainMenu.wnd" );
		else
		{
			TheWritableGlobalData->m_shellMapOn = FALSE;
			TheWritableGlobalData->m_playIntro  = FALSE;
			TheWritableGlobalData->m_afterIntro = TRUE;
		}

		// This allows us to run a map from the command line
		if (TheGlobalData->m_initialFile.isEmpty() == FALSE)
		{
			AsciiString fname = TheGlobalData->m_initialFile;
			fname.toLower();

			if (fname.endsWithNoCase(".map"))
			{
				TheWritableGlobalData->m_shellMapOn = FALSE;
				TheWritableGlobalData->m_playIntro = FALSE;
				TheWritableGlobalData->m_pendingFile = TheGlobalData->m_initialFile;

				// shutdown the top, but do not pop it off the stack
	//			TheShell->hideShell();

				// send a message to the logic for a new game
				GameMessage *msg = TheMessageStream->appendMessage( GameMessage::MSG_NEW_GAME );
				msg->appendIntegerArgument(GAME_SINGLE_PLAYER);
				msg->appendIntegerArgument(DIFFICULTY_NORMAL);
				msg->appendIntegerArgument(0);
				InitRandom(0);
			}
		}

		if (TheMapCache && TheGlobalData->m_shellMapOn)
		{
			AsciiString lowerName = TheGlobalData->m_shellMapName;
			lowerName.toLower();

			MapCache::const_iterator it = TheMapCache->find(lowerName);
			if (it == TheMapCache->end())
			{
				TheWritableGlobalData->m_shellMapOn = FALSE;
			}
		}

	}
	catch (ErrorCode ec)
	{
		if (ec == ERROR_INVALID_D3D)
		{
			RELEASE_CRASHLOCALIZED("ERROR:D3DFailurePrompt", "ERROR:D3DFailureMessage");
		}
	}
	catch (INIException e)
	{
		if (e.mFailureMessage)
			RELEASE_CRASH((e.mFailureMessage));
		else
			RELEASE_CRASH(("Uncaught Exception during initialization."));

	}
	catch (...)
	{
		RELEASE_CRASH(("Uncaught Exception during initialization."));
	}

	resetSubsystems();

	HideControlBar();
}

/** -----------------------------------------------------------------------------------------------
	* Reset all necessary parts of the game engine to be ready to accept new game data
	*/
void GameEngine::reset()
{

	WindowLayout *background = TheWindowManager->winCreateLayout("Menus/BlankWindow.wnd");
	DEBUG_ASSERTCRASH(background,("We Couldn't Load Menus/BlankWindow.wnd"));
	background->hide(FALSE);
	background->bringForward();
	background->getFirstWindow()->winClearStatus(WIN_STATUS_IMAGE);
	Bool deleteNetwork = false;
	if (TheGameLogic->isInMultiplayerGame())
		deleteNetwork = true;

	resetSubsystems();

	if (deleteNetwork)
	{
		DEBUG_ASSERTCRASH(TheNetwork, ("Deleting null TheNetwork!"));
		delete TheNetwork;
		TheNetwork = nullptr;
	}
	if(background)
	{
		background->destroyWindows();
		deleteInstance(background);
		background = nullptr;
	}
}

/// -----------------------------------------------------------------------------------------------
void GameEngine::resetSubsystems()
{
	// TheSuperHackers @fix xezon 09/06/2025 Reset GameLogic first to purge all world objects early.
	// This avoids potentially catastrophic issues when objects and subsystems have cross dependencies.
	TheGameLogic->reset();

	TheSubsystemList->resetAll();
}

/// -----------------------------------------------------------------------------------------------
Bool GameEngine::canUpdateGameLogic(UnsignedInt logicTimeQueryFlags)
{
	// This updates the paused game status of the game logic.
	TheGameLogic->preUpdate();

	TheFramePacer->setTimeFrozen(isTimeFrozen());
	TheFramePacer->setGameHalted(isGameHalted());

	if (TheNetwork != nullptr)
	{
		return canUpdateNetworkGameLogic();
	}
	else
	{
		return canUpdateRegularGameLogic(logicTimeQueryFlags);
	}
}

/// -----------------------------------------------------------------------------------------------
Bool GameEngine::canUpdateNetworkGameLogic()
{
	DEBUG_ASSERTCRASH(TheNetwork != nullptr, ("TheNetwork is null"));

	if (TheNetwork->isFrameDataReady())
	{
		// Important: The Network is definitely no longer stalling.
		TheFramePacer->setGameHalted(false);

		return true;
	}

	return false;
}

/// -----------------------------------------------------------------------------------------------
Bool GameEngine::canUpdateRegularGameLogic(UnsignedInt logicTimeQueryFlags)
{
	const Int logicTimeScaleFps = TheFramePacer->getActualLogicTimeScaleFps(logicTimeQueryFlags);

	if (logicTimeScaleFps <= 0)
	{
		return false;
	}

	const Bool enabled = TheFramePacer->isLogicTimeScaleEnabled();
	const Int maxRenderFps = TheFramePacer->getActualFramesPerSecondLimit();

#if defined(_ALLOW_DEBUG_CHEATS_IN_RELEASE)
	const Bool useFastMode = TheGlobalData->m_TiVOFastMode;
#else	//always allow this cheat key if we're in a replay game.
	const Bool useFastMode = TheGlobalData->m_TiVOFastMode && TheGameLogic->isInReplayGame();
#endif

	// Retro42: script fast-forward (camera time multiplier, fast time) must bypass the logic
	// time scale, otherwise cinematic fast-forwards would play out in real time.
	if (useFastMode || TheFramePacer->isFastForwardActive() || !enabled || logicTimeScaleFps >= maxRenderFps)
	{
		// Logic time scale is uncapped or larger equal Render FPS. Update straight away.
		return true;
	}
	else
	{
		// TheSuperHackers @tweak xezon 06/08/2025
		// The logic time step is now decoupled from the render update.
		const Real targetFrameTime = 1.0f / logicTimeScaleFps;
		m_logicTimeAccumulator += min(TheFramePacer->getUpdateTime(), targetFrameTime);

		if (m_logicTimeAccumulator >= targetFrameTime)
		{
			m_logicTimeAccumulator -= targetFrameTime;
			return true;
		}
	}

	return false;
}

/// -----------------------------------------------------------------------------------------------
DECLARE_PERF_TIMER(GameEngine_update)

/** -----------------------------------------------------------------------------------------------
 * Update the game engine by updating the GameClient and GameLogic singletons.
 */
void GameEngine::update()
{
	USE_PERF_TIMER(GameEngine_update)
	{
		{
			// VERIFY CRC needs to be in this code block.  Please to not pull TheGameLogic->update() inside this block.
			VERIFY_CRC

			TheRadar->UPDATE();

			/// @todo Move audio init, update, etc, into GameClient update

			TheAudio->UPDATE();
			TheGameClient->UPDATE();
			TheMessageStream->propagateMessages();

			if (TheNetwork != nullptr)
			{
				TheNetwork->UPDATE();
			}
		}

		// TheSuperHackers @info Ignores frozen time because the script engine needs updating in the logic update regardless.
		if (canUpdateGameLogic(FramePacer::IgnoreFrozenTime))
		{
			TheGameLogic->UPDATE();

			if (!TheFramePacer->isTimeFrozen())
			{
				TheGameClient->step();
			}
		}
	}
}

// Horrible reference, but we really, really need to know if we are windowed.
extern bool DX8Wrapper_IsWindowed;
extern HWND ApplicationHWnd;

#ifdef SAGE_TEST_HOOKS
// ============================================================================
// Retro42 test hook - GENERALS42_CHALLENGE
//
// Starts a General's Challenge match without going through the menus, so the
// challenge intro (versus screen, mission scripts, general speech) can be
// exercised headlessly. Mirrors ChallengeMenu.cpp: ChallengeMenuInit (~:329)
// for the game-info lifecycle, setGeneralCampaign (~:181) for slot 0, and the
// ButtonPlay handler (~:656) for the MSG_NEW_GAME post.
//
// In General's Challenge you pick your OWN general, and the campaign then walks
// you through the other generals one mission at a time. So "me" selects the
// campaign and "opponent" selects which mission inside it to jump to, found by
// matching the mission's map name.
//
// Spec: "GENERALS42_CHALLENGE=<opponent>" or
//       "GENERALS42_CHALLENGE=opponent=<name>;me=<name>;difficulty=<e|n|h>"
// Default me=infantry, which is the matchup the audio bug was reported on
// (infantry player, first mission against the air force general).
// ============================================================================

// Persona index in ChallengeMode.ini, used for "me" (which campaign to play).
static Int retro42ChallengeGeneralIndex(const char* name)
{
	struct { const char* alias; Int index; } table[] = {
		{ "airforce", 0 }, { "air", 0 }, { "granger", 0 },
		{ "toxin", 1 }, { "chem", 1 }, { "thrax", 1 },
		{ "nuke", 2 }, { "tao", 2 },
		{ "superweapon", 3 }, { "sw", 3 }, { "alexander", 3 },
		{ "tank", 4 }, { "kwai", 4 },
		{ "laser", 5 }, { "townes", 5 },
		{ "stealth", 6 }, { "kassad", 6 },
		{ "infantry", 7 }, { "fai", 7 },
		{ "demo", 8 }, { "demolition", 8 }, { "juhziz", 8 },
		{ "boss", 9 },
	};
	for (size_t i = 0; i < sizeof(table)/sizeof(table[0]); ++i)
		if (stricmp(name, table[i].alias) == 0)
			return table[i].index;
	// also accept a bare number
	if (name[0] >= '0' && name[0] <= '9')
		return atoi(name);
	return -1;
}

// Map-name fragment that identifies the mission fought against a given general.
static const char* retro42ChallengeMapToken(const char* name)
{
	struct { const char* alias; const char* token; } table[] = {
		{ "airforce", "GC_AirGeneral" }, { "air", "GC_AirGeneral" }, { "granger", "GC_AirGeneral" },
		{ "toxin", "GC_ChemGeneral" }, { "chem", "GC_ChemGeneral" }, { "thrax", "GC_ChemGeneral" },
		{ "nuke", "GC_NukeGeneral" }, { "tao", "GC_NukeGeneral" },
		{ "superweapon", "GC_SuperWeaponsGeneral" }, { "sw", "GC_SuperWeaponsGeneral" },
		{ "alexander", "GC_SuperWeaponsGeneral" },
		{ "tank", "GC_TankGeneral" }, { "kwai", "GC_TankGeneral" },
		{ "laser", "GC_LaserGeneral" }, { "townes", "GC_LaserGeneral" },
		{ "stealth", "GC_Stealth" }, { "kassad", "GC_Stealth" },
		{ "boss", "GC_ChinaBoss" },
	};
	for (size_t i = 0; i < sizeof(table)/sizeof(table[0]); ++i)
		if (stricmp(name, table[i].alias) == 0)
			return table[i].token;
	return nullptr;
}

static void startChallengeFromEnv(const char* spec)
{
	char opponent[64] = "airforce";
	char me[64] = "infantry";
	GameDifficulty difficulty = DIFFICULTY_NORMAL;

	if (strchr(spec, '=') == nullptr)
	{
		strncpy(opponent, spec, sizeof(opponent) - 1);
		opponent[sizeof(opponent) - 1] = 0;
	}
	else
	{
		const char* p = spec;
		while (*p)
		{
			const char* end = strchr(p, ';');
			size_t len = end ? (size_t)(end - p) : strlen(p);
			char buf[128];
			if (len >= sizeof(buf)) len = sizeof(buf) - 1;
			memcpy(buf, p, len);
			buf[len] = 0;
			char* eq = strchr(buf, '=');
			if (eq)
			{
				*eq = 0;
				const char* val = eq + 1;
				if (stricmp(buf, "opponent") == 0) { strncpy(opponent, val, sizeof(opponent)-1); opponent[sizeof(opponent)-1] = 0; }
				else if (stricmp(buf, "me") == 0) { strncpy(me, val, sizeof(me)-1); me[sizeof(me)-1] = 0; }
				else if (stricmp(buf, "difficulty") == 0)
					difficulty = (val[0] == 'e') ? DIFFICULTY_EASY : (val[0] == 'h') ? DIFFICULTY_HARD : DIFFICULTY_NORMAL;
			}
			if (!end) break;
			p = end + 1;
		}
	}

	const Int meIndex = retro42ChallengeGeneralIndex(me);
	const char* mapToken = retro42ChallengeMapToken(opponent);
	if (meIndex < 0 || meIndex >= NUM_GENERALS || mapToken == nullptr)
	{
		fprintf(stderr, "GENERALS42_CHALLENGE: bad spec '%s' (me='%s' opponent='%s')\n", spec, me, opponent);
		return;
	}
	if (TheChallengeGenerals == nullptr || TheCampaignManager == nullptr || ThePlayerTemplateStore == nullptr)
	{
		fprintf(stderr, "GENERALS42_CHALLENGE: challenge subsystems not ready\n");
		return;
	}

	// --- ChallengeMenuInit: game-info lifecycle ---
	if (!TheChallengeGameInfo)
		TheChallengeGameInfo = NEW SkirmishGameInfo;
	TheChallengeGameInfo->init();
	TheChallengeGameInfo->clearSlotList();
	TheChallengeGameInfo->reset();
	TheChallengeGameInfo->enterGame();

	// --- setGeneralCampaign: pick our own general, put it in slot 0 ---
	const GeneralPersona* generals = TheChallengeGenerals->getChallengeGenerals();
	const AsciiString campaign = generals[meIndex].getCampaign();
	TheCampaignManager->setCampaign(campaign);
	const Int templateNum = ThePlayerTemplateStore->getTemplateNumByName(generals[meIndex].getPlayerTemplateName());
	TheChallengeGenerals->setCurrentPlayerTemplateNum(templateNum);
	const PlayerTemplate* playerTemplate = ThePlayerTemplateStore->getNthPlayerTemplate(templateNum);
	if (playerTemplate == nullptr)
	{
		fprintf(stderr, "GENERALS42_CHALLENGE: no player template for '%s'\n", generals[meIndex].getPlayerTemplateName().str());
		return;
	}
	GameSlot slot;
	slot.setState(SLOT_PLAYER, playerTemplate->getDisplayName());
	slot.setPlayerTemplate(templateNum);
	TheChallengeGameInfo->setSlot(0, slot);

	// --- walk the campaign to the mission fought against the requested general ---
	Bool found = FALSE;
	for (Int missionNum = 1; missionNum <= NUM_GENERALS && !found; ++missionNum)
	{
		// Campaign::newMission lowercases the mission name before storing it and Campaign::getMission
		// compares exactly, so the lookup key has to be lower case.
		AsciiString missionName;
		missionName.format("mission%02d", missionNum);
		TheCampaignManager->setCampaignAndMission(campaign, missionName);
		if (TheCampaignManager->getCurrentMission() == nullptr)
			break;
		if (strstr(TheCampaignManager->getCurrentMap().str(), mapToken) != nullptr)
			found = TRUE;
	}
	if (!found)
	{
		fprintf(stderr, "GENERALS42_CHALLENGE: campaign '%s' has no mission on map '%s'\n", campaign.str(), mapToken);
		return;
	}

	TheWritableGlobalData->m_pendingFile = TheCampaignManager->getCurrentMap();
	TheChallengeGameInfo->setMap(TheCampaignManager->getCurrentMap());

	if (TheGameLogic && TheGameLogic->isInGame())
		TheGameLogic->clearGameData();

	TheCampaignManager->setGameDifficulty(difficulty);
	if (TheScriptEngine)
		TheScriptEngine->setGlobalDifficulty(difficulty);

	fprintf(stderr, "GENERALS42_CHALLENGE: me=%s(%d) campaign=%s opponent=%s map='%s' difficulty=%d\n",
		me, meIndex, campaign.str(), opponent, TheCampaignManager->getCurrentMap().str(), (Int)difficulty);

	GameMessage* msg = TheMessageStream->appendMessage(GameMessage::MSG_NEW_GAME);
	msg->appendIntegerArgument(GAME_SINGLE_PLAYER);
	msg->appendIntegerArgument(TheCampaignManager->getGameDifficulty());
	msg->appendIntegerArgument(TheCampaignManager->getRankPoints());
	msg->appendIntegerArgument(LOGICFRAMES_PER_SECOND);

	InitRandom(0);
}
// ============================================================================
// end Retro42 test hook
// ============================================================================

// Retro42 test hook: GENERALS42_CHALLENGE_NEXT=<frame> - General's Challenge "win, then Continue".
// Pairs with GENERALS42_CHALLENGE. At logic frame <frame> of the running mission it executes the
// VICTORY script action (same as the map's own victory script), which ends the game and pushes the
// score screen. 90 render frames after the score screen is on top it calls startNextCampaignGame(),
// which is what the score screen's Continue button calls. Once the next mission is running it prints
// the state the bug report was about: game mode, whether the shell is active, whether the challenge
// menu layout is visible, and the local player's building count. Prints again every 300 logic frames.
// Usage: GENERALS42_CHALLENGE=opponent=tank;me=toxin GENERALS42_CHALLENGE_NEXT=600 (with a capture
// frame late enough to land in the second mission).
extern void startNextCampaignGame();
static void retro42ChallengeNextTick(int winFrame)
{
	static int phase = 0;          // 0 wait for mission, 1 wait for score screen, 2 wait for next mission, 3 report
	static int scoreFrames = 0;
	static UnsignedInt lastReportFrame = 0;
	if (!TheGameLogic || !TheShell)
		return;
	switch (phase)
	{
		case 0:
			if (TheGameLogic->isInGame() && !TheGameLogic->isInShellGame() && (int)TheGameLogic->getFrame() >= winFrame
					&& TheScriptActions)
			{
				ScriptAction *action = newInstance(ScriptAction)(ScriptAction::VICTORY);
				TheScriptActions->executeAction(action);
				deleteInstance(action);
				fprintf(stderr, "GENERALS42_CHALLENGE_NEXT: VICTORY executed at frame %u on map '%s'\n",
					TheGameLogic->getFrame(), TheGlobalData->m_mapName.str());
				phase = 1;
			}
			break;
		case 1:
			if (!TheGameLogic->isInGame() && TheShell->top()
					&& TheShell->top()->getFilename().compareNoCase("Menus/ScoreScreen.wnd") == 0)
			{
				if (++scoreFrames == 90)
				{
					fprintf(stderr, "GENERALS42_CHALLENGE_NEXT: score screen up, Continue -> next map '%s'\n",
						TheCampaignManager ? TheCampaignManager->getCurrentMap().str() : "?");
					startNextCampaignGame();
					phase = 2;
				}
			}
			break;
		case 2:
			if (TheGameLogic->isInGame() && TheGameLogic->getFrame() >= 60)
			{
				phase = 3;
				lastReportFrame = 0;
			}
			break;
		case 3:
			if (TheGameLogic->isInGame() && (lastReportFrame == 0 || TheGameLogic->getFrame() >= lastReportFrame + 300))
			{
				lastReportFrame = TheGameLogic->getFrame();
				WindowLayout *challengeMenu = TheShell->findScreenByFilename("Menus/ChallengeMenu.wnd");
				Player *local = ThePlayerList ? ThePlayerList->getLocalPlayer() : nullptr;
				fprintf(stderr, "GENERALS42_CHALLENGE_NEXT: frame %u map '%s' mode=%d shellActive=%d top='%s' challengeMenuVisible=%d localBuildings=%d\n",
					TheGameLogic->getFrame(), TheGlobalData->m_mapName.str(), (int)TheGameLogic->getGameMode(),
					TheShell->isShellActive() ? 1 : 0,
					TheShell->top() ? TheShell->top()->getFilename().str() : "(none)",
					(challengeMenu && !challengeMenu->isHidden()) ? 1 : 0,
					local ? local->countBuildings() : -1);
			}
			break;
	}
}

// Retro42 test hook: launches a reproducible AI-vs-AI skirmish without going through the menus.
// Constructs TheSkirmishGameInfo from a GENERALS42_AIMATCH spec and posts MSG_NEW_GAME(GAME_SKIRMISH),
// mirroring the skirmish menu (SkirmishGameOptionsMenu.cpp init ~:1272, launch ~:432).
// Spec: "map=<Maps/.../x.map>;seed=<n>[;speed=<logicFps>];ai1=<e|m|b>,<templateIdx>,<startPos>[,<color>];ai2=..."
// Slot 0 = inert local observer; slots 1..N = the AIs. Faction/pos/color are EXPLICIT because the
// random-slot rolls consume logic RNG and would break seed reproducibility.
static void startAiMatchFromEnv(const char* spec)
{
	AsciiString map;
	Int seed = 0;
	Int speed = 1000; // "no limit" game-speed sentinel: run the sim as fast as the loop allows
	struct AiSlotSpec { SlotState state; Int tmpl; Int startPos; Int color; };
	std::vector<AiSlotSpec> ais;

	const char* p = spec;
	while (*p)
	{
		const char* end = strchr(p, ';');
		size_t len = end ? (size_t)(end - p) : strlen(p);
		char buf[256];
		if (len >= sizeof(buf)) len = sizeof(buf) - 1;
		memcpy(buf, p, len);
		buf[len] = 0;
		char* eq = strchr(buf, '=');
		if (eq)
		{
			*eq = 0;
			char* val = eq + 1;
			if (strcmp(buf, "map") == 0) map = val;
			else if (strcmp(buf, "seed") == 0) seed = atoi(val);
			else if (strcmp(buf, "speed") == 0) speed = atoi(val);
			else if (strncmp(buf, "ai", 2) == 0)
			{
				AiSlotSpec s;
				s.state = SLOT_MED_AI;
				s.tmpl = 0;
				s.startPos = (Int)ais.size() + 1;
				s.color = (Int)ais.size() + 1;
				char* tok = strtok(val, ",");
				if (tok) s.state = (tok[0] == 'e') ? SLOT_EASY_AI : (tok[0] == 'b') ? SLOT_BRUTAL_AI : SLOT_MED_AI;
				tok = strtok(nullptr, ",");
				if (tok) s.tmpl = atoi(tok);
				tok = strtok(nullptr, ",");
				if (tok) s.startPos = atoi(tok);
				tok = strtok(nullptr, ",");
				if (tok) s.color = atoi(tok);
				ais.push_back(s);
			}
		}
		p = end ? end + 1 : p + len;
	}

	// a PLAYABLE local slot + one AI is a valid 2-player skirmish (the sandbox launcher);
	// without a playable human, an AI match needs at least two AIs.
	size_t minAis = getenv("GENERALS42_AIMATCH_PLAYABLE") != nullptr ? 1 : 2;
	if (map.isEmpty() || ais.size() < minAis)
	{
		fprintf(stderr, "GENERALS42_AIMATCH: need map=... and at least %d ai slots\n", (Int)minAis);
		return;
	}

	if (TheGameLogic->isInGame())
		TheGameLogic->clearGameData(FALSE);

	if (!TheSkirmishGameInfo)
		TheSkirmishGameInfo = NEW SkirmishGameInfo;
	else if (TheSkirmishGameInfo->isInGame())
		TheSkirmishGameInfo->endGame();
	TheSkirmishGameInfo->init();
	TheSkirmishGameInfo->clearSlotList();
	TheSkirmishGameInfo->reset();
	TheSkirmishGameInfo->setLocalIP(TheSkirmishGameInfo->getSlot(0)->getIP());
	TheSkirmishGameInfo->enterGame();

	// slot 0: local player. Normally an inert observer (maps to FactionObserver in
	// GameLogic::startNewGame). GENERALS42_AIMATCH_PLAYABLE=<templateIdx> makes it a real playable
	// faction instead — exercises the real-player render path (base, command bar, shroud) that the
	// observer POV never touches, for reproducing player-only crashes headlessly.
	GameSlot localSlot;
	localSlot.setState(SLOT_PLAYER, UnicodeString(L"aimatch"));
	const char* playableEnv = getenv("GENERALS42_AIMATCH_PLAYABLE");
	if (playableEnv != nullptr)
	{
		localSlot.setPlayerTemplate(atoi(playableEnv));
		localSlot.setStartPos(0);
		localSlot.setColor(0);
		localSlot.setTeamNumber(-1);
		fprintf(stderr, "GENERALS42_AIMATCH: slot 0 PLAYABLE template=%d\n", atoi(playableEnv));
	}
	else
	{
		localSlot.setPlayerTemplate(PLAYERTEMPLATE_OBSERVER);
	}
	TheSkirmishGameInfo->setSlot(0, localSlot);

	for (size_t i = 0; i < ais.size(); ++i)
	{
		GameSlot s;
		s.setState(ais[i].state);
		s.setPlayerTemplate(ais[i].tmpl);
		s.setStartPos(ais[i].startPos);
		s.setColor(ais[i].color);
		s.setTeamNumber(-1);
		TheSkirmishGameInfo->setSlot((Int)i + 1, s);
		fprintf(stderr, "GENERALS42_AIMATCH: slot %d state=%d template=%d startPos=%d color=%d\n",
			(Int)i + 1, (Int)ais[i].state, ais[i].tmpl, ais[i].startPos, ais[i].color);
	}

	TheSkirmishGameInfo->setSeed(seed);
	const MapMetaData* md = TheMapCache ? TheMapCache->findMap(map) : nullptr;
	if (md == nullptr)
	{
		// starting with an unloadable map leaves a half-initialized skirmish that crashes later;
		// bail out to the shell instead.
		fprintf(stderr, "GENERALS42_AIMATCH: map '%s' not found in map cache, aborting\n", map.str());
		delete TheSkirmishGameInfo;
		TheSkirmishGameInfo = nullptr;
		return;
	}
	TheSkirmishGameInfo->setMap(map);
	TheSkirmishGameInfo->setMapCRC(md->m_CRC);
	TheSkirmishGameInfo->setMapSize(md->m_filesize);

	fprintf(stderr, "GENERALS42_AIMATCH: starting '%s' seed=%d speed=%d ais=%d\n",
		map.str(), seed, speed, (Int)ais.size());

	TheWritableGlobalData->m_mapName = TheSkirmishGameInfo->getMap();
	TheSkirmishGameInfo->startGame(0);
	InitRandom(seed);

	GameMessage* msg = TheMessageStream->appendMessage(GameMessage::MSG_NEW_GAME);
	msg->appendIntegerArgument(GAME_SKIRMISH);
	msg->appendIntegerArgument(DIFFICULTY_NORMAL);
	msg->appendIntegerArgument(0);
	msg->appendIntegerArgument(speed); // game speed (logic rate) under the render/logic decouple
	if (TheShell)
		TheShell->hideShell();
}
#endif // SAGE_TEST_HOOKS

/** -----------------------------------------------------------------------------------------------
 * The "main loop" of the game engine. It will not return until the game exits.
 */
void GameEngine::execute()
{
#if defined(RTS_DEBUG)
	DWORD startTime = timeGetTime() / 1000;
#endif

#ifdef SAGE_TEST_HOOKS
	// Retro42: headless test hooks, compiled in only with -DSAGE_TEST_HOOKS=ON. Each one is driven
	// by an environment variable and does nothing when that variable is unset.
	// Retro42: optional auto-load of a save game straight into gameplay, skipping the menu — set
	// GENERALS42_LOADSAVE=<leaf.sav> (a file in the user Save/ dir, e.g. 00000000.sav). Invaluable for
	// testing in-match rendering (fog-of-war/shroud, etc.) that the shell map can't exercise. Fires once,
	// after ~60 frames so the shell map has finished loading first. No effect if the env var is unset.
	const char* autoLoadName = getenv("GENERALS42_LOADSAVE");
	int         autoLoadCountdown = autoLoadName ? 60 : -1;

	// Retro42: optional headless in-game restart, mirroring the pause-menu "Restart" button
	// (QuitMenu.cpp restartMissionMenu) — reproduces map-reload-while-renderer-live bugs without
	// input. GENERALS42_RESTART_AT=<n> fires once, n frames after the auto-loaded save is in-game.
	const char* restartAtEnv = getenv("GENERALS42_RESTART_AT");
	int         restartCountdown = restartAtEnv ? atoi(restartAtEnv) : -1;
	// GENERALS42_RESTART_COUNT=<k> (default 1): re-arm the countdown after each restart completes,
	// for stress-testing repeated map reloads.
	const char* restartCountEnv = getenv("GENERALS42_RESTART_COUNT");
	int         restartsLeft = restartCountEnv ? atoi(restartCountEnv) : 1;
	// GENERALS42_STARTMAP=<Maps\...\x.map>: start a fresh single-player game on that map from the
	// shell (the same MSG_NEW_GAME the menus send) — mirrors "start challenge from menu" headlessly,
	// unlike GENERALS42_LOADSAVE which goes through the save-game path. Fires once, ~120 frames in.
	const char* startMapEnv = getenv("GENERALS42_STARTMAP");
	int         startMapCountdown = startMapEnv ? 120 : -1;
	// GENERALS42_AIMATCH: headless AI-vs-AI skirmish (see startAiMatchFromEnv above). Fires once,
	// ~120 frames in, like STARTMAP.
	const char* aiMatchEnv = getenv("GENERALS42_AIMATCH");
	int         aiMatchCountdown = aiMatchEnv ? 120 : -1;
	// Retro42 test hook: GENERALS42_CHALLENGE - headless General's Challenge start
	// (see startChallengeFromEnv above). Fires once, like AIMATCH.
	const char* challengeEnv = getenv("GENERALS42_CHALLENGE");
	int         challengeCountdown = challengeEnv ? 120 : -1;
	// Retro42 test hook: GENERALS42_CHALLENGE_NEXT=<frame> - win the challenge mission at <frame>,
	// then press Continue (see retro42ChallengeNextTick above).
	const char* challengeNextEnv = getenv("GENERALS42_CHALLENGE_NEXT");
	const int   challengeNextFrame = challengeNextEnv ? atoi(challengeNextEnv) : -1;
	// Retro42 test hook: GENERALS42_QUITAFTER=<n> ends the process n logic frames after
	// the match is running, so a bench run finishes on its own instead of waiting for a timeout.
	const char* quitAfterEnv = getenv("GENERALS42_QUITAFTER");
	const int   quitAfterFrame = quitAfterEnv ? atoi(quitAfterEnv) : -1;
	// Retro42 test hook: GENERALS42_PAUSEAT=<frame>[,<durationFrames>] pauses the running game at
	// <frame> and unpauses <duration> RENDER loops later (default 300). Built to verify the
	// pause-audio fix headlessly: with the old MIX_StopTrack pause, looping sounds restarted
	// through the completion callback DURING the pause -- visible in GENERALS42_AUDIOLOG.
	const char* pauseAtEnv = getenv("GENERALS42_PAUSEAT");
	int pauseAtFrame = -1, pauseDuration = 300;
	if (pauseAtEnv)
	{
		pauseAtFrame = atoi(pauseAtEnv);
		const char* comma = strchr(pauseAtEnv, ',');
		if (comma) pauseDuration = atoi(comma + 1);
	}
	int pauseLoopsLeft = -1;   // render loops remaining while paused
#endif // SAGE_TEST_HOOKS

	// pretty basic for now
	while( !m_quitting )
	{
#ifdef SAGE_TEST_HOOKS
		// Retro42: trigger the one-shot save-game auto-load once the engine has spun up. Wrapped in a
		// try/catch so a bad/incompatible save fails gracefully (back to the shell) instead of escaping
		// to main() and killing the process.
		if (autoLoadCountdown > 0 && --autoLoadCountdown == 0)
		{
			try
			{
				AsciiString fname(autoLoadName);
				if (TheGameState && TheGameState->doesSaveGameExist(fname))
				{
					fprintf(stderr, "GENERALS42_LOADSAVE: auto-loading save game '%s'\n", autoLoadName);
					AvailableGameInfo info;
					info.filename = fname;
					info.next = info.prev = nullptr;
					// getSaveGameInfoFromFile() opens the path relative to the CWD (the normal caller,
					// iterateSaveFiles, chdir's into the Save dir first), so hand it the FULL path. loadGame()
					// itself only needs the leaf in info.filename (it builds the path internally).
					TheGameState->getSaveGameInfoFromFile(TheGameState->getFilePathInSaveDirectory(fname), &info.saveGameInfo);
					SaveCode rc = TheGameState->loadGame(info);
					fprintf(stderr, "GENERALS42_LOADSAVE: loadGame('%s') returned %d, isInGame=%d\n",
						autoLoadName, (int)rc, (TheGameLogic && TheGameLogic->isInGame()) ? 1 : 0);
					if (rc == SC_OK)
					{
						// The shell (main menu) is still up over the just-loaded game; drop it so the live
						// gameplay is visible (mirrors the in-game load path, which has no shell showing).
						if (TheShell)
						{
							TheShell->hideShell();
							fprintf(stderr, "GENERALS42_LOADSAVE: hideShell() called, isShellActive=%d\n",
								TheShell->isShellActive() ? 1 : 0);
						}
					}
					else
					{
						if (TheGameLogic && TheGameLogic->isInGame())
							TheGameLogic->clearGameData( FALSE );
						TheGameEngine->reset();
						TheShell->showShell(TRUE);
					}
				}
				else
				{
					fprintf(stderr, "GENERALS42_LOADSAVE: save game '%s' not found in Save dir\n", autoLoadName);
				}
			}
			catch (...)
			{
				fprintf(stderr, "GENERALS42_LOADSAVE: exception while loading '%s'\n", autoLoadName);
			}
		}

		// Retro42 test hook (2026-08-20): a real client enables retaliation via the option message at
		// game start; the PLAYABLE hook player never gets one, so human-retaliation scenarios silently
		// tested nothing (holecheck2: 4 idle Crusaders died to one stinger without firing). Enable it
		// once the match is running, matching the shipped default of the client option.
		if ((getenv("GENERALS42_AIMATCH_PLAYABLE") || getenv("GENERALS42_AIMATCH_QUIET"))
				&& TheGameLogic && TheGameLogic->isInGame()
				&& !TheGameLogic->isInShellGame() && !TheGameLogic->isStartingNewGame()
				&& TheGameLogic->getFrame() >= 1 && ThePlayerList)
		{
			static Bool s_retaliationSet = FALSE;
			if (!s_retaliationSet)
			{
				s_retaliationSet = TRUE;
				// Retro42 2026-08-20: GENERALS42_AIMATCH_QUIET=1 -- the AI players keep their start
				// units but may not produce anything (the script-facing build switches). aiscn
				// scenarios run INSIDE a live skirmish, and both AI economies marched armies through
				// staged duels (holecheck2's 8-tank fight was decided by a wandering AI battalion).
				const Bool quiet = getenv("GENERALS42_AIMATCH_QUIET") != nullptr;
				// Retro42 2026-08-20: enable retaliation for every HUMAN player (a real client does it
				// via the option message), and print the roster once -- the playable-seat plumbing has
				// been wrong before (the local-player pointer stayed on neutral).
				for (Int pi = 0; pi < ThePlayerList->getPlayerCount(); ++pi)
				{
					Player* pl = ThePlayerList->getNthPlayer(pi);
					if (!pl) continue;
					if (pl->getPlayerType() == PLAYER_HUMAN)
						pl->setLogicalRetaliationModeEnabled(TRUE);
					if (quiet && pl->getPlayerType() == PLAYER_COMPUTER)
					{
						pl->setCanBuildUnits(FALSE);
						pl->setCanBuildBase(FALSE);
					}
					fprintf(stderr, "GENERALS42_AIMATCH: p%d type=%d(0=human) side='%s' local=%d retaliation=%d canBuild=%d\n",
						pi, (Int)pl->getPlayerType(), pl->getSide().str(),
						(pl == ThePlayerList->getLocalPlayer()) ? 1 : 0,
						pl->isLogicalRetaliationModeEnabled() ? 1 : 0,
						pl->getCanBuildUnits() ? 1 : 0);
				}
			}
		}

		// Retro42 test hook: GENERALS42_PAUSEAT (see above). The logic frame counter freezes while
		// paused, so the unpause countdown runs on RENDER loops.
		if (pauseAtFrame > 0 && TheGameLogic && TheGameLogic->isInGame() && !TheGameLogic->isInShellGame())
		{
			if (pauseLoopsLeft < 0 && (Int)TheGameLogic->getFrame() >= pauseAtFrame)
			{
				fprintf(stderr, "GENERALS42_PAUSEAT: pausing at frame %u for %d loops\n",
					TheGameLogic->getFrame(), pauseDuration);
				TheGameLogic->setGamePaused(TRUE, FALSE);
				pauseLoopsLeft = pauseDuration;
			}
			else if (pauseLoopsLeft > 0 && --pauseLoopsLeft == 0)
			{
				fprintf(stderr, "GENERALS42_PAUSEAT: unpausing at frame %u\n", TheGameLogic->getFrame());
				TheGameLogic->setGamePaused(FALSE, FALSE);
				pauseAtFrame = -1;   // one-shot
			}
		}

		// Retro42 test hook: deterministic end for bench runs.
		if (quitAfterFrame > 0 && TheGameLogic && TheGameLogic->isInGame() && !TheGameLogic->isInShellGame()
				&& (Int)TheGameLogic->getFrame() >= quitAfterFrame)
		{
			fprintf(stderr, "GENERALS42_QUITAFTER: reached frame %u, quitting\n", TheGameLogic->getFrame());
			setQuitting(TRUE);
		}

		// Retro42 test hook: one-shot General's Challenge start. Same gating as AIMATCH —
		// only once the shell map is actually running, so we do not race the loader.
		if (challengeCountdown > 0 && TheGameLogic && TheGameLogic->isInShellGame() && TheGameLogic->getFrame() > 30
				&& --challengeCountdown == 0)
		{
			try
			{
				startChallengeFromEnv(challengeEnv);
			}
			catch (...)
			{
				fprintf(stderr, "GENERALS42_CHALLENGE: exception during start\n");
			}
		}

		// Retro42 test hook: GENERALS42_CHALLENGE_NEXT (see retro42ChallengeNextTick above).
		if (challengeNextFrame > 0)
		{
			try { retro42ChallengeNextTick(challengeNextFrame); }
			catch (...) { fprintf(stderr, "GENERALS42_CHALLENGE_NEXT: exception\n"); }
		}

		// Retro42: one-shot AI-vs-AI skirmish start (see startAiMatchFromEnv above).
		// Only count down while the SHELL game is actually running (map loaded, logic ticking) —
		// firing during the initial shell-map load races the loader and can deadlock the engine.
		if (aiMatchCountdown > 0 && TheGameLogic && TheGameLogic->isInShellGame() && TheGameLogic->getFrame() > 30
				&& --aiMatchCountdown == 0)
		{
			try
			{
				startAiMatchFromEnv(aiMatchEnv);
			}
			catch (...)
			{
				fprintf(stderr, "GENERALS42_AIMATCH: exception during start\n");
			}
		}

		// Retro42: AI-match end detection — once the AIMATCH game concludes, emit one
		// machine-readable result line (winner + per-AI ScoreKeeper aggregates) and quit.
		if (aiMatchEnv != nullptr && TheGameLogic && TheGameLogic->isInGame() &&
				TheVictoryConditions != nullptr && TheVictoryConditions->getEndFrame() != 0)
		{
			fprintf(stderr, "[AIMATCH-RESULT] endFrame=%u seed=%d", TheVictoryConditions->getEndFrame(), GetGameLogicRandomSeed());
			for (Int pi = 0; pi < ThePlayerList->getPlayerCount(); ++pi)
			{
				Player* player = ThePlayerList->getNthPlayer(pi);
				// isSkirmishAIPlayer: the civilian/neutral players are PLAYER_COMPUTER too
				if (player == nullptr || !player->isSkirmishAIPlayer())
					continue;
				ScoreKeeper* sk = player->getScoreKeeper();
				const char* outcome = TheVictoryConditions->hasAchievedVictory(player) ? "win"
					: TheVictoryConditions->hasBeenDefeated(player) ? "loss" : "draw";
				fprintf(stderr, " | side=%s outcome=%s money=%d unitsBuilt=%d unitsLost=%d unitsKilled=%d bldgsBuilt=%d bldgsLost=%d bldgsKilled=%d score=%d",
					player->getSide().str(), outcome,
					sk->getTotalMoneyEarned(), sk->getTotalUnitsBuilt(), sk->getTotalUnitsLost(),
					sk->getTotalUnitsDestroyed(), sk->getTotalBuildingsBuilt(), sk->getTotalBuildingsLost(),
					sk->getTotalBuildingsDestroyed(), sk->calculateScore());
			}
			fprintf(stderr, "\n");
			m_quitting = TRUE;
		}

		// Retro42: one-shot fresh-map start (see above).
		if (startMapCountdown > 0 && --startMapCountdown == 0)
		{
			try
			{
				fprintf(stderr, "GENERALS42_STARTMAP: starting map '%s'\n", startMapEnv);
				TheWritableGlobalData->m_pendingFile = AsciiString(startMapEnv);
				GameMessage *msg = TheMessageStream->appendMessage( GameMessage::MSG_NEW_GAME );
				msg->appendIntegerArgument(GAME_SINGLE_PLAYER);
				msg->appendIntegerArgument(TheScriptEngine->getGlobalDifficulty());
				msg->appendIntegerArgument(0);
				// the 4th argument is the game speed (logic rate), not the render fps cap
				msg->appendIntegerArgument(TheFramePacer->isLogicTimeScaleEnabled() ? TheFramePacer->getLogicTimeScaleFps() : 1000);
				InitRandom(0);
				if (TheShell) TheShell->hideShell();
			}
			catch (...)
			{
				fprintf(stderr, "GENERALS42_STARTMAP: exception during start\n");
			}
		}

		// Retro42: one-shot headless restart (see above). Same body as restartMissionMenu minus the
		// quit-menu teardown: clear the running game, then queue MSG_NEW_GAME on the pristine map.
		if (restartCountdown > 0 && TheGameLogic && TheGameLogic->isInGame() && --restartCountdown == 0)
		{
			try
			{
				Int gameMode = TheGameLogic->getGameMode();
				AsciiString mapName = TheGlobalData->m_mapName;
				if (TheGameState->isInSaveDirectory(mapName))
					mapName = TheGameState->getPristineMapName();
				Int rankPointsStartedWith = TheGameLogic->getRankPointsToAddAtGameStart();
				GameDifficulty diff = TheScriptEngine->getGlobalDifficulty();
				// the 4th MSG_NEW_GAME argument is the game speed (logic rate), not the render fps cap
				Int fps = TheFramePacer->isLogicTimeScaleEnabled() ? TheFramePacer->getLogicTimeScaleFps() : 1000;
				fprintf(stderr, "GENERALS42_RESTART_AT: restarting map '%s' (mode %d)\n", mapName.str(), gameMode);
				TheGameLogic->clearGameData(FALSE);
				TheGameEngine->setQuitting(FALSE);
				TheWritableGlobalData->m_pendingFile = mapName;
				GameMessage *msg = TheMessageStream->appendMessage( GameMessage::MSG_NEW_GAME );
				msg->appendIntegerArgument(gameMode);
				msg->appendIntegerArgument(diff);
				msg->appendIntegerArgument(rankPointsStartedWith);
				msg->appendIntegerArgument(fps);
				InitRandom(0);
				TheInGameUI->setClientQuiet( TRUE );
				if (--restartsLeft > 0)
					restartCountdown = restartAtEnv ? atoi(restartAtEnv) : -1;   // re-arm once back in-game
			}
			catch (...)
			{
				fprintf(stderr, "GENERALS42_RESTART_AT: exception during restart\n");
			}
		}
#endif // SAGE_TEST_HOOKS


		//if (TheGlobalData->m_vTune)
		{
#ifdef PERF_TIMERS
			PerfGather::resetAll();
#endif
		}

		{

#if defined(RTS_DEBUG)
			{
				// enter only if in benchmark mode
				if (TheGlobalData->m_benchmarkTimer > 0)
				{
					DWORD currentTime = timeGetTime() / 1000;
					if (TheGlobalData->m_benchmarkTimer < currentTime - startTime)
					{
						if (TheGameLogic->isInGame())
						{
							if (TheRecorder->getMode() == RECORDERMODETYPE_RECORD)
							{
								TheRecorder->stopRecording();
							}
							TheGameLogic->clearGameData();
						}
						TheGameEngine->setQuitting(TRUE);
					}
				}
			}
#endif

			{
				try
				{
					// compute a frame
					update();
				}
				catch (INIException e)
				{
					// Release CRASH doesn't return, so don't worry about executing additional code.
					if (e.mFailureMessage)
						RELEASE_CRASH((e.mFailureMessage));
					else
						RELEASE_CRASH(("Uncaught Exception in GameEngine::update"));
				}
				catch (...)
				{
					// try to save info off
					try
					{
						if (TheRecorder && TheRecorder->getMode() == RECORDERMODETYPE_RECORD && TheRecorder->isMultiplayer())
							TheRecorder->cleanUpReplayFile();
					}
					catch (...)
					{
					}
					RELEASE_CRASH(("Uncaught Exception in GameEngine::update"));
				}
			}

			// TheFramePacer->update() sleeps here to hold the render FPS cap (RenderFpsPreset /
			// GlobalData::m_framesPerSecondLimit). Because input is serviced once per iteration of
			// this loop (SDL poll + GameClient::UPDATE message processing, above), this pacing wait
			// also throttles the input sampling rate. A low FPS cap therefore makes the mouse feel
			// laggy (hard to click moving units) even though the fixed 30 Hz simulation is unchanged.
			// See RenderFpsPreset::s_fpsValues in FrameRateLimit.cpp for the full explanation.
			TheFramePacer->update();

			// NOTE: TheDisplay->draw() is called via TheGameClient->UPDATE() above.
			// GameClient::update() dispatches TheDisplay->DRAW() each frame.
			// Do NOT add an extra draw() call here - it would double-present per frame.
			// (Automated capture harness lives in DX8Wrapper::End_Scene — it must run before
			//  Present, while the back buffer is still valid. See GENERALS42_CAPTURE.)
		}

#ifdef PERF_TIMERS
		if (!m_quitting && TheGameLogic->isInGame() && !TheGameLogic->isInShellGame() && !TheGameLogic->isGamePaused())
		{
			PerfGather::dumpAll(TheGameLogic->getFrame());
			PerfGather::displayGraph(TheGameLogic->getFrame());
			PerfGather::resetAll();
		}
#endif

	}
}

/** -----------------------------------------------------------------------------------------------
	* Factory for the message stream
	*/
MessageStream *GameEngine::createMessageStream()
{
	// if you change this update the tools that use the engine systems
	// like GUIEdit, it creates a message stream to run in "test" mode
	return MSGNEW("GameEngineSubsystem") MessageStream;
}

//-------------------------------------------------------------------------------------------------
FileSystem *GameEngine::createFileSystem()
{
	return MSGNEW("GameEngineSubsystem") FileSystem;
}

//-------------------------------------------------------------------------------------------------
Bool GameEngine::isMultiplayerSession()
{
	return TheRecorder->isMultiplayer();
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
#define CONVERT_EXEC1	"..\\Build\\nvdxt -list buildDDS.txt -dxt5 -full -outdir Art\\Textures > buildDDS.out"

void updateTGAtoDDS()
{
	// Here's the scoop. We're going to traverse through all of the files in the Art\Textures folder
	// and determine if there are any .tga files that are newer than associated .dds files. If there
	// are, then we will re-run the compression tool on them.

	File *fp = TheLocalFileSystem->openFile("buildDDS.txt", File::WRITE | File::CREATE | File::TRUNCATE | File::TEXT);
	if (!fp) {
		return;
	}

	FilenameList files;
	TheLocalFileSystem->getFileListInDirectory("Art\\Textures\\", "", "*.tga", files, TRUE);
	FilenameList::iterator it;
	for (it = files.begin(); it != files.end(); ++it) {
		AsciiString filenameTGA = *it;
		AsciiString filenameDDS = *it;
		FileInfo infoTGA;
		TheLocalFileSystem->getFileInfo(filenameTGA, &infoTGA);

		// skip the water textures, since they need to be NOT compressed
		filenameTGA.toLower();
		if (strstr(filenameTGA.str(), "caust"))
		{
			continue;
		}
		// and the recolored stuff.
		if (strstr(filenameTGA.str(), "zhca"))
		{
			continue;
		}

		// replace tga with dds
		filenameDDS.truncateBy(3); // tga
		filenameDDS.concat("dds");

		Bool needsToBeUpdated = FALSE;
		FileInfo infoDDS;
		if (TheFileSystem->doesFileExist(filenameDDS.str())) {
			TheFileSystem->getFileInfo(filenameDDS, &infoDDS);
			if (infoTGA.timestampHigh > infoDDS.timestampHigh ||
					(infoTGA.timestampHigh == infoDDS.timestampHigh &&
					 infoTGA.timestampLow > infoDDS.timestampLow)) {
				needsToBeUpdated = TRUE;
			}
		} else {
			needsToBeUpdated = TRUE;
		}

		if (!needsToBeUpdated) {
			continue;
		}

		filenameTGA.concat("\n");
		fp->write(filenameTGA.str(), filenameTGA.getLength());
	}

	fp->close();

// TheSuperHackers @build fighter19 11/02/2026 Windows-only texture conversion
#ifdef _WIN32
	system(CONVERT_EXEC1);
#else
	// Linux: TGA to DDS conversion not needed (or handle differently)
#endif
}

//-------------------------------------------------------------------------------------------------
// System things

// If we're using the Wide character version of MessageBox, then there's no additional
// processing necessary. Please note that this is a sleazy way to get this information,
// but pending a better one, this'll have to do.
// TheSuperHackers @build fighter19 11/02/2026 MessageBox detection (Windows-only)
#ifdef _WIN32
extern const Bool TheSystemIsUnicode = (((void*) (::MessageBox)) == ((void*) (::MessageBoxW)));
#else
extern const Bool TheSystemIsUnicode = true;  // Linux: Always Unicode (UTF-8)
#endif
