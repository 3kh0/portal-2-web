#include <stdlib.h>
#include "tier1/strtools.h"
#include "tier1/interface.h"
#include "tier0/icommandline.h"
#include "vphysics_interface.h"

extern "C" void *vphysics_CreateInterface( const char *pName, int *pReturnCode );

CreateInterfaceFn WasmFindModuleFactory( const char *pModuleName )
{
	char szBase[MAX_PATH];
	V_FileBase( pModuleName, szBase, sizeof( szBase ) );
	if ( V_stricmp( szBase, "vphysics" ) )
		return NULL;
	CreateInterfaceFn factory = (CreateInterfaceFn)vphysics_CreateInterface;
	static bool s_bConnected = ( (IPhysics *)factory( VPHYSICS_INTERFACE_VERSION, NULL ) )->Connect( factory );
	return s_bConnected ? factory : NULL;
}

// the material system wants a window otherwise
__attribute__(( constructor )) static void AllowNoWindow()
{
	setenv( "PORTAL2_NO_LAUNCHERMGR_REQUIRED_IN_MATERIAL_SYSTEM", "1", 1 );
}

#ifdef MAP_TOOL_VRAD
int VRAD_Main( int argc, char **argv );

int main( int argc, char **argv )
{
	CommandLine()->CreateCmdLine( argc, argv );
	return VRAD_Main( argc, argv );
}
#endif
