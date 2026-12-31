// p2export chamber.p2c editoritems.txt out.vmf

#include <stdio.h>
#include "tier1/KeyValues.h"
#include "tier1/utlbuffer.h"
#include "chamber_export.h"

static KeyValues *ReadKeys( const char *pName )
{
	FILE *fp = fopen( pName, "rb" );
	if ( !fp )
		return NULL;
	CUtlBuffer buf( 0, 0, CUtlBuffer::TEXT_BUFFER );
	char sz[4096];
	while ( size_t n = fread( sz, 1, sizeof( sz ), fp ) )
		buf.Put( sz, n );
	fclose( fp );
	buf.PutChar( 0 );
	KeyValues *pKeys = new KeyValues( "" );
	return pKeys->LoadFromBuffer( pName, buf ) ? pKeys : NULL;
}

int main( int argc, char **argv )
{
	KeyValues *pChamber = argc == 4 ? ReadKeys( argv[1] ) : NULL, *pItems = argc == 4 ? ReadKeys( argv[2] ) : NULL;
	if ( !pChamber || !pItems )
	{
		printf( "p2export chamber.p2c editoritems.txt out.vmf\n" );
		return 1;
	}
	CUtlBuffer vmf;
	if ( !ExportChamber( pChamber, pItems, vmf ) )
	{
		printf( "%s\n", ChamberExportError() );
		return 2;
	}
	int nCounts[BUDGET_COUNT];
	ChamberBudget( pChamber, pItems, nCounts );
	printf( "%d entities, %d brushes, %d sides, %d overlays\n", nCounts[BUDGET_EDICTS], nCounts[BUDGET_BRUSHES], nCounts[BUDGET_SIDES], nCounts[BUDGET_OVERLAYS] );
	FILE *fp = fopen( argv[3], "wb" );
	fwrite( vmf.Base(), 1, vmf.TellPut(), fp );
	fclose( fp );
	return 0;
}
