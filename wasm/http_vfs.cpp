#include "http_vfs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <unistd.h>
#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct PrefetchedPart
{
	std::string file;
	uint32_t from, size;	// a size of 0 stands for a whole file that lands in the file system
	uint8_t *pData;
	enum { LOADING, READY, FAILED } state;
	bool bDropped;
	uint32_t nRead;
};

static std::mutex s_PrefetchMutex;
static std::vector<PrefetchedPart *> s_Prefetched;

static void FreePart( PrefetchedPart *pPart )
{
	free( pPart->pData );
	delete pPart;
}

extern "C"
{
EMSCRIPTEN_KEEPALIVE PrefetchedPart *WasmPrefetch_Begin( const char *pszFile, uint32_t from, uint32_t size )
{
	uint8_t *pData = size ? (uint8_t *)malloc( size ) : NULL;
	if ( size && !pData )
		return NULL;
	PrefetchedPart *pPart = new PrefetchedPart{ pszFile, from, size, pData, PrefetchedPart::LOADING, false, 0 };
	std::lock_guard<std::mutex> lock( s_PrefetchMutex );
	s_Prefetched.push_back( pPart );
	return pPart;
}

EMSCRIPTEN_KEEPALIVE uint8_t *WasmPrefetch_Data( PrefetchedPart *pPart )
{
	return pPart->pData;
}

EMSCRIPTEN_KEEPALIVE void WasmPrefetch_End( PrefetchedPart *pPart, int bOk )
{
	std::lock_guard<std::mutex> lock( s_PrefetchMutex );
	pPart->state = bOk ? PrefetchedPart::READY : PrefetchedPart::FAILED;
	if ( pPart->bDropped )
		FreePart( pPart );
}

EMSCRIPTEN_KEEPALIVE void WasmPrefetch_Clear()
{
	std::lock_guard<std::mutex> lock( s_PrefetchMutex );
	for ( PrefetchedPart *pPart : s_Prefetched )
	{
		if ( pPart->state == PrefetchedPart::LOADING )
			pPart->bDropped = true;
		else
			FreePart( pPart );
	}
	s_Prefetched.clear();
}
}

static uint32_t ReadPrefetched( const char *pszFile, uint32_t from, uint32_t size, uint8_t *pOut )
{
	uint32_t copied = 0;
	for ( int nWaits = 0; copied < size; )
	{
		{
			std::lock_guard<std::mutex> lock( s_PrefetchMutex );
			const uint32_t at = from + copied;
			auto it = std::find_if( s_Prefetched.begin(), s_Prefetched.end(), [&]( PrefetchedPart *p )
				{ return p->state != PrefetchedPart::FAILED && at >= p->from && at - p->from < p->size && strcasecmp( p->file.c_str(), pszFile ) == 0; } );
			if ( it == s_Prefetched.end() )
				break;
			if ( ( *it )->state == PrefetchedPart::READY )
			{
				const uint32_t skip = at - ( *it )->from, count = std::min( size - copied, ( *it )->size - skip );
				memcpy( pOut + copied, ( *it )->pData + skip, count );
				copied += count;
				// what was read is not asked for again, the engine needs the room
				if ( ( ( *it )->nRead += count ) >= ( *it )->size )
				{
					FreePart( *it );
					s_Prefetched.erase( it );
				}
				continue;
			}
		}
		if ( ++nWaits > 10000 )
			break;
		usleep( 1000 );
	}
	return copied;
}

static void WaitForPrefetchedFile( const char *pszFile )
{
	for ( int nWaits = 0; nWaits < 10000; ++nWaits )
	{
		{
			std::lock_guard<std::mutex> lock( s_PrefetchMutex );
			if ( std::none_of( s_Prefetched.begin(), s_Prefetched.end(), [&]( PrefetchedPart *p )
				{ return !p->size && p->state == PrefetchedPart::LOADING && strcasecmp( p->file.c_str(), pszFile ) == 0; } ) )
				return;
		}
		usleep( 1000 );
	}
}

static void EnsureParentDirs( const char *path )
{
	char tmp[1024];
	size_t len = strlen( path );
	if ( len == 0 || len >= sizeof( tmp ) )
		return;
	memcpy( tmp, path, len + 1 );
	for ( char *p = tmp + 1; *p; ++p )
	{
		if ( *p == '/' )
		{
			*p = '\0';
			mkdir( tmp, 0777 );
			*p = '/';
		}
	}
}

EM_JS( int, js_http_is_available, (), {
	return (typeof XMLHttpRequest !== "undefined" && typeof self !== "undefined" && self.location && self.location.origin && self.location.origin !== "null") ? 1 : 0;
} );

static const char *AssetsBase()
{
	static const std::string s_Base = []
	{
		char *pszBase = (char *)MAIN_THREAD_EM_ASM_PTR( { return stringToNewUTF8( Module.assetsBase || "/game/" ); } );
		std::string base = pszBase;
		free( pszBase );
		return base;
	}();
	return s_Base.c_str();
}

// -1 when the game has no such file, it asks for many of those
EM_JS( int, js_http_size, ( const char *pathPtr, const char *basePtr ), {
	if ( !self._p2Sizes ) {
		for ( let tries = 0; tries < 3 && !self._p2Sizes; tries++ ) {
			const xhr = new XMLHttpRequest();
			xhr.open( "GET", UTF8ToString( basePtr ) + "files.json", false );
			xhr.withCredentials = true;
			try { xhr.send(); } catch ( e ) { continue; }
			if ( xhr.status === 200 ) self._p2Sizes = JSON.parse( xhr.responseText );
		}
		if ( !self._p2Sizes ) return -1;
	}
	return self._p2Sizes[UTF8ToString( pathPtr ).toLowerCase()] ?? -1;
} );

// files are cut into pieces of 1 MB server/assets.go do the same
EM_JS( int, js_http_read, ( const char *pathPtr, const char *basePtr, uint32_t offset, uint32_t numBytes, uint8_t *outPtr ), {
	const pieceSize = 1048576;
	const maxPieces = 16;
	const url = UTF8ToString( basePtr ) + UTF8ToString( pathPtr ).toLowerCase().split( "/" ).map( encodeURIComponent ).join( "/" ) + "/";
	const pieces = self._p2Pieces ??= new Map();
	let copied = 0;
	while ( copied < numBytes ) {
		const at = offset + copied;
		const skip = at % pieceSize;
		const key = url + ( at - skip ) / pieceSize;
		let piece = pieces.get( key );
		pieces.delete( key );
		for ( let tries = 0; !piece; tries++ ) {
			const xhr = new XMLHttpRequest();
			xhr.open( "GET", key, false );
			xhr.withCredentials = true;
			xhr.responseType = "arraybuffer";
			try { xhr.send(); } catch ( e ) {}
			if ( xhr.status === 200 ) piece = new Uint8Array( xhr.response );
			else if ( tries === 2 || xhr.status === 404 ) return -1;
		}
		const part = piece.subarray( skip, skip + numBytes - copied );
		if ( part.length < piece.length ) {
			if ( pieces.size >= maxPieces ) pieces.delete( pieces.keys().next().value );
			pieces.set( key, piece );
		}
		if ( !part.length ) return -1;
		HEAPU8.set( part, outPtr + copied );
		copied += part.length;
	}
	return copied;
} );

int WasmHttp_IsAvailable( void )
{
	return js_http_is_available();
}

int WasmHttp_ReadRange( const char *pszVfsPath, uint32_t offset, uint32_t numBytes, void *pOutBuf )
{
	if ( !pszVfsPath || !pOutBuf || numBytes == 0 )
		return 0;
	const char *pszFile = pszVfsPath + strspn( pszVfsPath, "/" );
	const uint32_t nReady = ReadPrefetched( pszFile, offset, numBytes, (uint8_t *)pOutBuf );
	if ( nReady == numBytes )
		return (int)numBytes;
	const int nSize = js_http_size( pszFile, AssetsBase() );
	if ( nSize < 0 || offset >= (uint32_t)nSize )
		return -1;
	return js_http_read( pszFile, AssetsBase(), offset, std::min( numBytes, (uint32_t)nSize - offset ), (uint8_t *)pOutBuf );
}

int WasmHttp_FetchToFile( const char *pszRelAssetPath, const char *pszVfsDestPath )
{
	if ( !pszRelAssetPath || !pszVfsDestPath )
		return -1;
	const char *pszFile = pszRelAssetPath + strspn( pszRelAssetPath, "/" );
	const int nSize = js_http_size( pszFile, AssetsBase() );
	if ( nSize < 0 )
		return -1;
	std::unique_ptr<uint8_t, decltype( &free )> buf( (uint8_t *)malloc( std::max( nSize, 1 ) ), &free );
	if ( !buf )
		return -1;
	const int nReady = ReadPrefetched( pszFile, 0, nSize, buf.get() );
	if ( nReady < nSize && js_http_read( pszFile, AssetsBase(), nReady, nSize - nReady, buf.get() + nReady ) != nSize - nReady )
		return -1;
	EnsureParentDirs( pszVfsDestPath );
	FILE *f = fopen( pszVfsDestPath, "wb" );
	if ( !f )
		return -1;
	const size_t written = fwrite( buf.get(), 1, (size_t)nSize, f );
	fclose( f );
	return (int)written;
}

static bool IsDigits3( const char *p )
{
	return p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9' && p[2] >= '0' && p[2] <= '9';
}

int WasmHttp_EnsureFile( const char *pszVfsPath )
{
	if ( !pszVfsPath || !pszVfsPath[0] || !WasmHttp_IsAvailable() )
		return 0;

	char norm[1024];
	size_t len = strlen( pszVfsPath );
	if ( len == 0 || len >= sizeof( norm ) - 2 )
		return 0;

	for ( size_t i = 0; i <= len; ++i )
	{
		char c = pszVfsPath[i];
		if ( c == '*' || c == '?' )
			return 0;
		norm[i] = ( c == '\\' ) ? '/' : c;
	}

	const char *rel = norm;
	while ( rel[0] == '/' ) ++rel;
	while ( rel[0] == '.' && rel[1] == '/' ) rel += 2;
	size_t rlen = strlen( rel );
	if ( rlen == 0 || rel[rlen - 1] == '/' )
		return 0;

	bool bAllowedRoot =
		strncmp( rel, "portal2/", 8 ) == 0 ||
		strncmp( rel, "platform/", 9 ) == 0 ||
		strncmp( rel, "portal2_dlc1/", 13 ) == 0 ||
		strncmp( rel, "portal2_dlc2/", 13 ) == 0 ||
		strncmp( rel, "update/", 7 ) == 0 ||
		strncmp( rel, "bin/", 4 ) == 0 ||
		strncmp( rel, "sdk_content/maps/instances/", 27 ) == 0;
	if ( !bAllowedRoot )
		return 0;

	if ( rlen > 3 && strcmp( rel + rlen - 3, ".so" ) == 0 ) return 0;
	if ( rlen > 4 && ( strcmp( rel + rlen - 4, ".dll" ) == 0 || strcmp( rel + rlen - 4, ".exe" ) == 0 ) ) return 0;
	if ( rlen > 6 && strcmp( rel + rlen - 6, ".dylib" ) == 0 ) return 0;
	// up to 245 MB, bink_player.cpp streams them
	if ( rlen > 4 && strcmp( rel + rlen - 4, ".bik" ) == 0 ) return 0;
	if ( rlen > 8 && strcmp( rel + rlen - 4, ".vpk" ) == 0 && rel[rlen - 8] == '_' && IsDigits3( rel + rlen - 7 ) )
		return 0;

	char dest[1024];
	if ( norm[0] == '/' )
		snprintf( dest, sizeof( dest ), "%s", norm );
	else
		snprintf( dest, sizeof( dest ), "/%s", rel );

	struct stat st;
	if ( stat( dest, &st ) == 0 )
		return 1;
	WaitForPrefetchedFile( rel );
	if ( stat( dest, &st ) == 0 )
		return 1;

	int nBytes = WasmHttp_FetchToFile( rel, dest );
	return ( nBytes >= 0 ) ? 1 : 0;
}

#else

int WasmHttp_IsAvailable( void ) { return 0; }
int WasmHttp_ReadRange( const char *, uint32_t, uint32_t, void * ) { return -1; }
int WasmHttp_FetchToFile( const char *, const char * ) { return -1; }
int WasmHttp_EnsureFile( const char * ) { return 0; }

#endif
