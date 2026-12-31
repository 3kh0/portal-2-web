#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string>
#include <vector>

#include "tier0/platform.h"
#include "tier0/dbg.h"
#include "tier0/icommandline.h"
#include "tier0/logging.h"
#include "tier0/threadtools.h"
#include "tier1/interface.h"
#include "tier1/strtools.h"
#include "tier1/convar.h"
#include "tier1/utlstring.h"
#include "vstdlib/cvar.h"
#include "appframework/appframework.h"
#include "appframework/iappsystemgroup.h"
#include "appframework/ilaunchermgr.h"
#include "filesystem.h"
#include "filesystem_init.h"
#include "engine_launcher_api.h"
#include "materialsystem/imaterialsystem.h"
#include "istudiorender.h"
#include "datacache/idatacache.h"
#include "datacache/imdlcache.h"
#include "soundemittersystem/isoundemittersystembase.h"
#include "scenefilecache/iscenefilecache.h"
#include "vscript/ivscript.h"
#include "vphysics_interface.h"
#include "inputsystem/iinputsystem.h"
#include "vgui/IVGui.h"
#include "vgui/ISurface.h"
#include "VGuiMatSurface/IMatSystemSurface.h"
#include "localize/ilocalize.h"
#include "http_vfs.h"
#include "avi/ibik.h"

extern "C" void js_prefetch_first( void );

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

extern void *CreateSDLMgr();

static IEngineAPI *g_pEngineAPI = NULL;
static CThreadMutex g_CmdQueueMutex;
static std::vector<std::string> g_PendingCommands;
static std::string g_SuggestText;
static volatile bool g_bClientReady = false;

extern "C" {

void WasmClient_Suggest( const char *pszText, CUtlString &rows );

EMSCRIPTEN_KEEPALIVE void p2wasm_exec( const char *pszCmd )
{
	if ( !pszCmd || !pszCmd[0] )
		return;
	g_CmdQueueMutex.Lock();
	g_PendingCommands.push_back( pszCmd );
	g_CmdQueueMutex.Unlock();
}

EMSCRIPTEN_KEEPALIVE void p2wasm_suggest( const char *pszText )
{
	g_CmdQueueMutex.Lock();
	g_SuggestText = pszText;
	g_CmdQueueMutex.Unlock();
}

EMSCRIPTEN_KEEPALIVE int p2wasm_is_ready()
{
	return g_bClientReady ? 1 : 0;
}

void WasmClient_PumpCommands()
{
	if ( !g_bClientReady )
	{
		g_bClientReady = true;
		printf( "\n" );
		printf( "PORTAL 2 CLIENT ENGINE IS ONLINE IN WASM! WOOOO!\n" );
		printf( "WebGL 2 + ToGL + StdShaderDX9 is active\n" );
		fflush( stdout );
		MAIN_THREAD_ASYNC_EM_ASM( { Module['onEngineOnline']?.(); } );
		js_prefetch_first();
	}

	if ( !g_pEngineAPI )
		return;

	std::vector<std::string> cmds;
	std::string suggest;
	g_CmdQueueMutex.Lock();
	cmds.swap( g_PendingCommands );
	suggest.swap( g_SuggestText );
	g_CmdQueueMutex.Unlock();

	if ( !suggest.empty() )
	{
		CUtlString rows;
		WasmClient_Suggest( suggest.c_str(), rows );
		MAIN_THREAD_ASYNC_EM_ASM( {
			Module['onSuggest']?.( UTF8ToString( $0 ), UTF8ToString( $1 ) );
			_free( $0 );
			_free( $1 );
		}, strdup( suggest.c_str() ), strdup( rows.Get() ) );
	}

	for ( size_t i = 0; i < cmds.size(); ++i )
	{
		std::string line = cmds[i] + "\n";
		g_pEngineAPI->PostConsoleCommand( line.c_str() );
	}
}

} // extern "C"

class CWasmClientLogListener : public ILoggingListener
{
public:
	virtual void Log( const LoggingContext_t *pContext, const tchar *pMessage )
	{
		if ( !pMessage || !pMessage[0] )
			return;
		if ( pContext->m_Severity == LS_ERROR )
		{
			fprintf( stderr, "[ENGINE ERROR] %s", pMessage );
			fflush( stderr );
		}
		else
		{
			fputs( pMessage, stdout );
			fflush( stdout );
		}
	}
};

static CNonFatalLoggingResponsePolicy s_LogPolicy;
static CWasmClientLogListener s_LogListener;

class CWasmClientAppGroup : public CSteamAppSystemGroup
{
public:
	CWasmClientAppGroup() : CSteamAppSystemGroup( NULL ) {}

	virtual bool Create()
	{
		ILauncherMgr *pLauncher = (ILauncherMgr *)CreateSDLMgr();
		if ( !pLauncher )
		{
			printf( "[FAIL] CreateSDLMgr() returned NULL\n" );
			return false;
		}
		g_pLauncherMgr = pLauncher;
		AddSystem( pLauncher, "SDLMgrInterface001" );

		AppSystemInfo_t appSystems[] =
		{
			{ "vstdlib", CVAR_INTERFACE_VERSION },
			{ "inputsystem", INPUTSYSTEM_INTERFACE_VERSION },
			{ "materialsystem", MATERIAL_SYSTEM_INTERFACE_VERSION },
			{ "studiorender", STUDIO_RENDER_INTERFACE_VERSION },
			{ "datacache", DATACACHE_INTERFACE_VERSION },
			{ "datacache", MDLCACHE_INTERFACE_VERSION },
			{ "datacache", STUDIO_DATA_CACHE_INTERFACE_VERSION },
			{ "soundemittersystem", SOUNDEMITTERSYSTEM_INTERFACE_VERSION },
			{ "scenefilecache", SCENE_FILE_CACHE_INTERFACE_VERSION },
			{ "vscript", VSCRIPT_INTERFACE_VERSION },
			{ "vphysics", VPHYSICS_INTERFACE_VERSION },
			{ "valve_avi", BIK_INTERFACE_VERSION },
			{ "localize", LOCALIZE_INTERFACE_VERSION },
			{ "vgui2", VGUI_IVGUI_INTERFACE_VERSION },
			{ "vguimatsurface", VGUI_SURFACE_INTERFACE_VERSION },
			{ "engine", VENGINE_LAUNCHER_API_VERSION },
			{ "", "" }
		};

		if ( !AddSystems( appSystems ) )
			return false;

		IMaterialSystem *pMatSys = (IMaterialSystem *)FindSystem( MATERIAL_SYSTEM_INTERFACE_VERSION );
		if ( pMatSys )
		{
			pMatSys->SetShaderAPI( "shaderapidx9" );
		}

		g_pEngineAPI = (IEngineAPI *)FindSystem( VENGINE_LAUNCHER_API_VERSION );
		return g_pEngineAPI != NULL;
	}

	virtual bool PreInit()
	{
		CreateInterfaceFn factory = GetFactory();
		ConnectTier1Libraries( &factory, 1 );
		ConnectTier2Libraries( &factory, 1 );
		ConnectTier3Libraries( &factory, 1 );

		ConVar_Register( 0 );

		if ( !g_pFullFileSystem )
		{
			printf( "[FAIL] g_pFullFileSystem is null in PreInit\n" );
			return false;
		}

		CFSMountContentInfo fsInfo;
		fsInfo.m_pFileSystem = g_pFullFileSystem;
		fsInfo.m_bToolsMode = false;
		fsInfo.m_pDirectoryName = "/portal2";
		FileSystem_MountContent( fsInfo );

		g_pFullFileSystem->AddSearchPath( "/portal2", "GAME", PATH_ADD_TO_TAIL );
		g_pFullFileSystem->AddSearchPath( "/portal2", "MOD", PATH_ADD_TO_TAIL );
		g_pFullFileSystem->AddSearchPath( "/platform", "PLATFORM", PATH_ADD_TO_HEAD );
		g_pFullFileSystem->AddSearchPath( "/platform", "GAME", PATH_ADD_TO_TAIL );
		return true;
	}

	virtual int Main()
	{
		StartupInfo_t info;
		memset( &info, 0, sizeof( info ) );
		info.m_pInstance = NULL;
		info.m_pBaseDirectory = "/";
		info.m_pInitialMod = "portal2";
		info.m_pInitialGame = "portal2";
		info.m_pParentAppSystemGroup = this;
		info.m_bTextMode = false;

		if ( !g_pEngineAPI->SetStartupInfo( info ) )
		{
			printf( "[FAIL] g_pEngineAPI->SetStartupInfo failed\n" );
			return 1;
		}

		return g_pEngineAPI->Run();
	}

	virtual void PostShutdown()
	{
		DisconnectTier3Libraries();
		DisconnectTier2Libraries();
		DisconnectTier1Libraries();
	}

	virtual void Destroy() {}
};

static void SeedClientFS()
{
	mkdir( "/portal2", 0777 );
	mkdir( "/portal2/cfg", 0777 );
	mkdir( "/portal2/maps", 0777 );
	mkdir( "/portal2/scripts", 0777 );
	mkdir( "/portal2/resource", 0777 );
	mkdir( "/portal2/bin", 0777 );
	mkdir( "/platform", 0777 );
	mkdir( "/platform/shaders", 0777 );
	mkdir( "/platform/shaders/fxc", 0777 );
	mkdir( "/platform/resource", 0777 );
	mkdir( "/platform/resource/linux_fonts", 0777 );
	mkdir( "/platform/vgui", 0777 );
	mkdir( "/platform/vgui/fonts", 0777 );
	mkdir( "/bin", 0777 );

	if ( WasmHttp_IsAvailable() )
	{
		printf( "[wasm-fs] Mounting Portal 2 pak01_dir.vpk...\n" );
		int nVpk = WasmHttp_FetchToFile( "portal2/pak01_dir.vpk", "/portal2/pak01_dir.vpk" );
		if ( nVpk > 0 )
			printf( "[wasm-fs] Mounted /portal2/pak01_dir.vpk (%d bytes) with HTTP Range streaming!\n", nVpk );
		for ( const char *pszLayer : { "update", "portal2_dlc1", "portal2_dlc2" } )
		{
			const std::string index = std::string( pszLayer ) + "/pak01_dir.vpk";
			if ( WasmHttp_FetchToFile( index.c_str(), ( "/" + index ).c_str() ) > 0 )
				printf( "[wasm-fs] Mounted /%s\n", index.c_str() );
		}
		WasmHttp_FetchToFile( "portal2/gameinfo.txt", "/portal2/gameinfo.txt" );
		WasmHttp_FetchToFile( "portal2/gameinfo.txt", "/portal2/GameInfo.txt" );
		WasmHttp_FetchToFile( "portal2/glbaseshaders.cfg", "/portal2/glbaseshaders.cfg" );
		WasmHttp_FetchToFile( "portal2/dxsupport_override.cfg", "/portal2/dxsupport_override.cfg" );
		WasmHttp_FetchToFile( "bin/dxsupport.cfg", "/bin/dxsupport.cfg" );
		WasmHttp_FetchToFile( "portal2/steam.inf", "/portal2/steam.inf" );
	}
	chdir( "/" );
}

int main( int argc, char **argv )
{
	setvbuf( stdout, NULL, _IONBF, 0 );
	setvbuf( stderr, NULL, _IONBF, 0 );
	DeclareCurrentThreadIsMainThread();

	puts( R"(   _____ __   __    ____               __
  |__  // /__/ /_  / __ \  ____  ___  / /_
   /_ </ //_/ __ \/ / / / / __ \/ _ \/ __/
 ___/ / ,< / / / / /_/ / / / / /  __/ /_
/____/_/|_/_/ /_/\____(_)_/ /_/\___/\__/

Project by 3kh0. All rights to Valve Corporation.

This code is distrbuted for free, if you paid for it, you were scammed.

http://github.com/3kh0/portal-2-web
)" );

	SeedClientFS();

	LoggingSystem_PushLoggingState( false, true );
	LoggingSystem_SetLoggingResponsePolicy( &s_LogPolicy );
	LoggingSystem_RegisterLoggingListener( &s_LogListener );

	std::string cmdLine = "-game portal2 -windowed -nomaster -insecure -shadersondemand +m_rawinput 1";
	for ( int i = 1; i < argc; ++i )
		cmdLine += std::string( " " ) + argv[i];
	if ( cmdLine.find( " -w " ) == std::string::npos )
		cmdLine += " -w 1280 -h 720";
	CommandLine()->CreateCmdLine( cmdLine.c_str() );

	CWasmClientAppGroup appGroup;
	CSteamApplication steamApp( &appGroup );
	int ret = steamApp.Run();
	fprintf( stderr, "The engine could not start (code %d).\n", ret );

	LoggingSystem_PopLoggingState();
	return ret;
}
