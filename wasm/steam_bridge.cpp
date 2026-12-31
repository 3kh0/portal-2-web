#include "steam_bridge.h"
#include <emscripten.h>
#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <stdlib.h>
#include <string.h>

EM_JS_DEPS( steam_bridge, "$stringToNewUTF8,$UTF8ToString" );

static std::mutex s_Mutex;
static std::deque<SteamReply_t> s_Replies;

extern "C" EMSCRIPTEN_KEEPALIVE void p2wasm_steam_reply( int call, int status, char *data, int size, int total )
{
	std::lock_guard<std::mutex> lock( s_Mutex );
	s_Replies.push_back( { call, status, data, size, total } );
}

static std::mutex s_PacketMutex;
static std::deque<std::pair<char *, int>> s_Packets;

extern "C" EMSCRIPTEN_KEEPALIVE void p2wasm_net_packet( char *data, int size )
{
	std::lock_guard<std::mutex> lock( s_PacketMutex );
	// nobody reads while a level loads
	if ( s_Packets.size() >= 4096 )
	{
		free( s_Packets.front().first );
		s_Packets.pop_front();
	}
	s_Packets.push_back( { data, size } );
}

extern "C" char *NetBridge_Receive( int *pSize )
{
	std::lock_guard<std::mutex> lock( s_PacketMutex );
	if ( s_Packets.empty() )
		return NULL;
	char *pData = s_Packets.front().first;
	*pSize = s_Packets.front().second;
	s_Packets.pop_front();
	return pData;
}

extern "C" void NetBridge_Send( const NetPacketHeader_t *pHeader, const void *pData, int size )
{
	const int total = sizeof( *pHeader ) + size;
	char *pPacket = (char *)malloc( total );
	memcpy( pPacket, pHeader, sizeof( *pHeader ) );
	memcpy( pPacket + sizeof( *pHeader ), pData, size );
	MAIN_THREAD_ASYNC_EM_ASM( {
		const packet = new Uint8Array( wasmMemory.buffer, $0, $1 ).slice();
		_free( $0 );
		if ( Module.netSend ) Module.netSend( packet );
	}, pPacket, total );
}

extern "C" void NetBridge_KeepRunning( bool bKeep )
{
	EM_ASM( { self.p2KeepRunning = !!$0; }, bKeep );
}

extern "C" char *SteamBridge_Player()
{
	return (char *)MAIN_THREAD_EM_ASM_PTR( { return stringToNewUTF8( Module.steamPlayer ? Module.steamPlayer() : "" ); } );
}

static std::atomic<bool> s_Fullscreen;

extern "C" EMSCRIPTEN_KEEPALIVE void p2wasm_fullscreen( int on )
{
	s_Fullscreen = on != 0;
}

extern "C" bool PageBridge_IsFullscreen()
{
	return s_Fullscreen;
}

static PageLobby_t s_Lobby;
static std::string s_Paste;

static void Copy( char *pDest, const char *pszText, size_t size )
{
	strncpy( pDest, pszText, size - 1 );
	pDest[size - 1] = 0;
}

extern "C" EMSCRIPTEN_KEEPALIVE void p2wasm_lobby( const char *pszName, const char *pszLink, const char *pszCode, const char *pszMessage )
{
	std::lock_guard<std::mutex> lock( s_Mutex );
	Copy( s_Lobby.name, pszName, sizeof( s_Lobby.name ) );
	Copy( s_Lobby.link, pszLink, sizeof( s_Lobby.link ) );
	Copy( s_Lobby.code, pszCode, sizeof( s_Lobby.code ) );
	Copy( s_Lobby.message, pszMessage, sizeof( s_Lobby.message ) );
	s_Lobby.version++;
}

extern "C" void PageBridge_GetLobby( PageLobby_t *pLobby )
{
	std::lock_guard<std::mutex> lock( s_Mutex );
	*pLobby = s_Lobby;
}

extern "C" EMSCRIPTEN_KEEPALIVE void p2wasm_paste( const char *pszText )
{
	std::lock_guard<std::mutex> lock( s_Mutex );
	s_Paste = pszText;
}

extern "C" bool PageBridge_Paste( char *pszText, int size )
{
	std::lock_guard<std::mutex> lock( s_Mutex );
	if ( s_Paste.empty() )
		return false;
	Copy( pszText, s_Paste.c_str(), size );
	s_Paste.clear();
	return true;
}

extern "C" void SteamBridge_Init()
{
	MAIN_THREAD_ASYNC_EM_ASM( {
		Module.steamReply = ( call, status, bytes, total ) => {
			let data = 0;
			if ( bytes ) {
				data = _malloc( bytes.length + 1 );
				const heap = new Uint8Array( wasmMemory.buffer, data, bytes.length + 1 );
				heap.set( bytes );
				heap[ bytes.length ] = 0;
			}
			_p2wasm_steam_reply( call, status, data, bytes ? bytes.length : 0, total || 0 );
		};
		Module.netPacket = ( bytes ) => {
			const data = _malloc( bytes.length );
			new Uint8Array( wasmMemory.buffer, data, bytes.length ).set( bytes );
			_p2wasm_net_packet( data, bytes.length );
		};
		Module.steamProgress = ( call, got, total ) => _p2wasm_steam_reply( call, 2, 0, got, total );
	} );
}

extern "C" void SteamBridge_Request( int call, const char *verb, const char *arg )
{
	MAIN_THREAD_ASYNC_EM_ASM( {
		const verb = UTF8ToString( $1 );
		const arg = UTF8ToString( $2 );
		_free( $1 );
		_free( $2 );
		if ( Module.steamRequest ) Module.steamRequest( $0, verb, arg );
		else if ( $0 ) _p2wasm_steam_reply( $0, 0, 0, 0, 0 );
	}, call, strdup( verb ), strdup( arg ) );
}

extern "C" bool SteamBridge_Poll( SteamReply_t *pReply )
{
	std::lock_guard<std::mutex> lock( s_Mutex );
	if ( s_Replies.empty() )
		return false;
	*pReply = s_Replies.front();
	s_Replies.pop_front();
	return true;
}
