#include "tier1/strtools.h"
#include "tier1/interface.h"

extern "C"
{
void *server_CreateInterface( const char *pName, int *pReturnCode );
void *client_CreateInterface( const char *pName, int *pReturnCode );
void *vphysics_CreateInterface( const char *pName, int *pReturnCode );
void *matchmaking_CreateInterface( const char *pName, int *pReturnCode );
}

void *vaudio_CreateInterface( const char *pName, int *pReturnCode );

CreateInterfaceFn WasmFindModuleFactory( const char *pModuleName )
{
	static const struct { const char *pName; void *( *pFactory )( const char *, int * ); } s_Modules[] =
	{
		{ "server", server_CreateInterface },
		{ "client", client_CreateInterface },
		{ "vphysics", vphysics_CreateInterface },
		{ "matchmaking", matchmaking_CreateInterface },
		{ "vaudio_miles", vaudio_CreateInterface },
	};

	char szBase[MAX_PATH];
	V_FileBase( pModuleName, szBase, sizeof( szBase ) );
	for ( const auto &module : s_Modules )
	{
		if ( !V_stricmp( szBase, module.pName ) )
			return (CreateInterfaceFn)module.pFactory;
	}
	return NULL;
}
