#ifndef PORTAL2_WASM_STEAM_BRIDGE_H
#define PORTAL2_WASM_STEAM_BRIDGE_H

struct SteamReply_t
{
	int call;		// 0 for events the page starts itself
	int status;		// 1 done, 0 failed, 2 download progress (data holds nothing, size and total are bytes)
	char *data;		// malloced and NUL terminated, owned by the receiver
	int size;
	int total;
};

extern "C" void SteamBridge_Init();
extern "C" bool PageBridge_IsFullscreen();
struct PageLobby_t
{
	int version;
	char name[128];
	char link[256];
	char code[16];
	char message[256];
};
extern "C" void PageBridge_GetLobby( PageLobby_t *pLobby );
extern "C" bool PageBridge_Paste( char *pszText, int size );
extern "C" void SteamBridge_Request( int call, const char *verb, const char *arg );
extern "C" bool SteamBridge_Poll( SteamReply_t *pReply );
// "id\x1fname" of the player, free it
extern "C" char *SteamBridge_Player();

// game packets start with this, the id is who it goes to when sending and who it comes from when receiving
#pragma pack( push, 1 )
struct NetPacketHeader_t
{
	unsigned long long id;
	unsigned char channel;
	unsigned char reliable;
};
#pragma pack( pop )
extern "C" void NetBridge_Send( const NetPacketHeader_t *pHeader, const void *pData, int size );
extern "C" char *NetBridge_Receive( int *pSize );	// malloced, NULL when there is nothing
extern "C" void NetBridge_KeepRunning( bool bKeep );

#endif
