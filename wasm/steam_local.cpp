#include "steam/steam_api.h"
#include "steam/steam_gameserver.h"
#include "null_steam.h"
#include "steam_bridge.h"
#include <map>
#include <string>
#include <vector>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const AppId_t s_nAppID = 620;
static const int s_nAvatarSizes[] = { 32, 64, 184 };

typedef std::vector<std::string> Fields_t;

static Fields_t Split( const std::string &text, char separator )
{
	Fields_t fields;
	size_t start = 0, end;
	while ( ( end = text.find( separator, start ) ) != std::string::npos )
	{
		fields.push_back( text.substr( start, end - start ) );
		start = end + 1;
	}
	if ( start < text.size() || !fields.empty() )
		fields.push_back( text.substr( start ) );
	return fields;
}

static uint64 ToID( const std::string &text ) { return strtoull( text.c_str(), NULL, 10 ); }

static const uint64 s_nOfflineUser = CSteamID( 1, k_EUniversePublic, k_EAccountTypeIndividual ).ConvertToUint64();

static const Fields_t &LocalPlayer()
{
	static const Fields_t s_Player = []
	{
		char *pszPlayer = SteamBridge_Player();
		Fields_t fields = Split( pszPlayer, '\x1f' );
		free( pszPlayer );
		if ( fields.size() != 2 || !ToID( fields[0] ) )
			fields = { std::to_string( s_nOfflineUser ), "Test Subject" };
		return fields;
	}();
	return s_Player;
}

static CSteamID LocalUser()
{
	static const uint64 s_nID = ToID( LocalPlayer()[0] );
	return CSteamID( s_nID );
}

template< int N >
static void Copy( char ( &dest )[N], const std::string &src )
{
	strncpy( dest, src.c_str(), N - 1 );
	dest[N - 1] = 0;
}

class CCallbackMgr
{
public:
	typedef void ( *Handler_t )( SteamAPICall_t hCall, uint64 context, bool bOk, const SteamReply_t &reply );

	void Register( CCallbackBase *pCallback, int iCallback )
	{
		pCallback->m_iCallback = iCallback;
		pCallback->m_nCallbackFlags |= CCallbackBase::k_ECallbackFlagsRegistered;
		m_Callbacks.insert( std::make_pair( iCallback, pCallback ) );
	}

	void Unregister( CCallbackBase *pCallback )
	{
		pCallback->m_nCallbackFlags &= ~CCallbackBase::k_ECallbackFlagsRegistered;
		for ( auto it = m_Callbacks.begin(); it != m_Callbacks.end(); )
			it = it->second == pCallback ? m_Callbacks.erase( it ) : ++it;
	}

	void RegisterResult( CCallbackBase *pCallback, SteamAPICall_t hCall ) { m_Results[hCall] = pCallback; }
	void UnregisterResult( SteamAPICall_t hCall ) { m_Results.erase( hCall ); }

	SteamAPICall_t Request( const char *pszVerb, const std::string &arg, Handler_t handler, uint64 context = 0 )
	{
		const SteamAPICall_t hCall = m_hNextCall++;
		m_Handlers[hCall] = { handler, context };
		SteamBridge_Request( (int)hCall, pszVerb, arg.c_str() );
		return hCall;
	}

	template< class T >
	SteamAPICall_t Immediate( const T &result )
	{
		const SteamAPICall_t hCall = m_hNextCall++;
		Finish( hCall, result );
		return hCall;
	}

	template< class T >
	void Finish( SteamAPICall_t hCall, const T &result )
	{
		const char *pBytes = (const char *)&result;
		m_Pending.push_back( { hCall, T::k_iCallback, std::vector<char>( pBytes, pBytes + sizeof( T ) ) } );
	}

	template< class T >
	void Post( const T &event ) { Finish( k_uAPICallInvalid, event ); }

	void Run();

private:
	struct Request_t { Handler_t handler; uint64 context; };
	struct Pending_t { SteamAPICall_t hCall; int iCallback; std::vector<char> data; };

	SteamAPICall_t m_hNextCall = 1;
	std::multimap<int, CCallbackBase *> m_Callbacks;
	std::map<SteamAPICall_t, CCallbackBase *> m_Results;
	std::map<SteamAPICall_t, Request_t> m_Handlers;
	std::vector<Pending_t> m_Pending;
};

// callbacks register from static constructors
static CCallbackMgr &Mgr()
{
	static CCallbackMgr s_Mgr;
	return s_Mgr;
}

struct Profile_t
{
	std::string name;
	std::string pixels;
};
static std::map<uint64, Profile_t> s_Profiles;
static std::vector<uint64> s_ProfileOrder;

static void OnProfile( SteamAPICall_t, uint64 id, bool bOk, const SteamReply_t &reply )
{
	if ( !bOk )
		return;
	Profile_t &profile = s_Profiles[id];
	profile.name = reply.data;
	profile.pixels.assign( reply.data + profile.name.size() + 1, reply.size - profile.name.size() - 1 );

	PersonaStateChange_t change = {};
	change.m_ulSteamID = id;
	change.m_nChangeFlags = k_EPersonaChangeName | k_EPersonaChangeAvatar;
	Mgr().Post( change );
}

static const Profile_t &GetProfile( uint64 id )
{
	auto it = s_Profiles.find( id );
	if ( it == s_Profiles.end() )
	{
		it = s_Profiles.insert( std::make_pair( id, Profile_t() ) ).first;
		s_ProfileOrder.push_back( id );
		if ( id == LocalUser().ConvertToUint64() )
			it->second.name = LocalPlayer()[1];
		if ( id )
			Mgr().Request( "profile", std::to_string( id ), OnProfile, id );
	}
	return it->second;
}

class CLocalFriends : public CNullSteamFriends
{
public:
	const char *GetPersonaName() override { return GetFriendPersonaName( LocalUser() ); }
	const char *GetFriendPersonaName( CSteamID id ) override { return GetProfile( id.ConvertToUint64() ).name.c_str(); }
	int GetSmallFriendAvatar( CSteamID id ) override { return Avatar( id, 0 ); }
	int GetMediumFriendAvatar( CSteamID id ) override { return Avatar( id, 1 ); }
	int GetLargeFriendAvatar( CSteamID id ) override { return Avatar( id, 2 ); }
	bool RequestUserInformation( CSteamID id, bool ) override { return GetProfile( id.ConvertToUint64() ).name.empty(); }
	void ActivateGameOverlayToWebPage( const char *pchURL ) override { SteamBridge_Request( 0, "overlay", pchURL ); }
	void ActivateGameOverlay( const char * ) override { SteamBridge_Request( 0, "playerspanel", "" ); }
	void ActivateGameOverlayInviteDialog( CSteamID ) override { SteamBridge_Request( 0, "playerspanel", "" ); }

	EPersonaState GetPersonaState() override { return k_EPersonaStateOnline; }
	EPersonaState GetFriendPersonaState( CSteamID id ) override { return id == LocalUser() ? k_EPersonaStateOnline : k_EPersonaStateOffline; }

private:
	int Avatar( CSteamID steamID, int size )
	{
		const uint64 id = steamID.ConvertToUint64();
		if ( GetProfile( id ).pixels.empty() )
			return 0;
		for ( size_t i = 0; i < s_ProfileOrder.size(); i++ )
			if ( s_ProfileOrder[i] == id )
				return (int)i * 3 + size + 1;
		return 0;
	}
};

class CLocalUtils : public CNullSteamUtils
{
public:
	EUniverse GetConnectedUniverse() override { return k_EUniversePublic; }
	uint32 GetServerRealTime() override { return (uint32)time( NULL ); }
	uint32 GetAppID() override { return s_nAppID; }
	bool IsOverlayEnabled() override { return true; }

	bool GetImageSize( int iImage, uint32 *pnWidth, uint32 *pnHeight ) override
	{
		if ( iImage < 1 || iImage > (int)s_ProfileOrder.size() * 3 )
			return false;
		*pnWidth = *pnHeight = s_nAvatarSizes[( iImage - 1 ) % 3];
		return true;
	}

	bool GetImageRGBA( int iImage, uint8 *pubDest, int nDestBufferSize ) override
	{
		uint32 wide, tall;
		if ( !GetImageSize( iImage, &wide, &tall ) || nDestBufferSize < (int)( wide * tall * 4 ) )
			return false;
		size_t offset = 0;
		for ( int i = 0; i < ( iImage - 1 ) % 3; i++ )
			offset += s_nAvatarSizes[i] * s_nAvatarSizes[i] * 4;
		const std::string &pixels = s_Profiles[s_ProfileOrder[( iImage - 1 ) / 3]].pixels;
		if ( pixels.size() < offset + wide * tall * 4 )
			return false;
		memcpy( pubDest, pixels.data() + offset, wide * tall * 4 );
		return true;
	}
};

class CLocalUser : public CNullSteamUser
{
public:
	HSteamUser GetHSteamUser() override { return 1; }
	bool BLoggedOn() override { return true; }
	CSteamID GetSteamID() override { return LocalUser(); }
	// the ticket is only the id, the server checked who is in the lobby
	int InitiateGameConnection( void *pAuthBlob, int cbMaxAuthBlob, CSteamID, uint32, uint16, bool ) override
	{
		const uint64 id = LocalUser().ConvertToUint64();
		if ( cbMaxAuthBlob < (int)sizeof( id ) )
			return 0;
		memcpy( pAuthBlob, &id, sizeof( id ) );
		return sizeof( id );
	}
};

class CLocalGameServer : public CNullSteamGameServer
{
public:
	bool BLoggedOn() override { return true; }
	CSteamID GetSteamID() override { return CSteamID( LocalUser().GetAccountID(), k_EUniversePublic, k_EAccountTypeGameServer ); }
	void LogOnAnonymous() override { Mgr().Post( SteamServersConnected_t() ); }
	bool SendUserConnectAndAuthenticate( uint32, const void *pvAuthBlob, uint32 cubAuthBlobSize, CSteamID *pSteamIDUser ) override
	{
		uint64 id;
		if ( cubAuthBlobSize != sizeof( id ) )
			return false;
		memcpy( &id, pvAuthBlob, sizeof( id ) );
		pSteamIDUser->SetFromUint64( id );
		const GSClientApprove_t approve = { *pSteamIDUser, *pSteamIDUser };
		Mgr().Post( approve );
		return pSteamIDUser->BIndividualAccount();
	}
	CSteamID CreateUnauthenticatedUserConnection() override { return LocalUser(); }
};

struct Download_t
{
	std::string name;
	uint64 owner;
	char *data;
	int size;
	int got;
	int total;
};
static std::map<UGCHandle_t, Download_t> s_Downloads;
static std::map<SteamAPICall_t, UGCHandle_t> s_DownloadCalls;

static void OnDetails( SteamAPICall_t hCall, uint64 id, bool bOk, const SteamReply_t &reply )
{
	static RemoteStorageGetPublishedFileDetailsResult_t result;
	memset( &result, 0, sizeof( result ) );
	result.m_nPublishedFileId = id;
	result.m_eResult = k_EResultFail;

	const Fields_t f = bOk ? Split( reply.data, '\x1f' ) : Fields_t();
	if ( f.size() == 12 )
	{
		result.m_eResult = (EResult)atoi( f[0].c_str() );
		result.m_nCreatorAppID = result.m_nConsumerAppID = s_nAppID;
		Copy( result.m_rgchTitle, f[1] );
		Copy( result.m_rgchDescription, f[2] );
		result.m_hFile = ToID( f[3] );
		result.m_hPreviewFile = ToID( f[4] );
		result.m_ulSteamIDOwner = ToID( f[5] );
		result.m_rtimeCreated = (uint32)ToID( f[6] );
		result.m_rtimeUpdated = (uint32)ToID( f[7] );
		Copy( result.m_rgchTags, f[8] );
		Copy( result.m_pchFileName, f[9] );
		result.m_nFileSize = atoi( f[10].c_str() );
		result.m_nPreviewFileSize = atoi( f[11].c_str() );
		for ( UGCHandle_t hFile : { result.m_hFile, result.m_hPreviewFile } )
		{
			Download_t &download = s_Downloads[hFile];
			download.name = f[9];
			download.owner = result.m_ulSteamIDOwner;
		}
	}
	Mgr().Finish( hCall, result );
}

static void OnDownload( SteamAPICall_t hCall, uint64 hFile, bool bOk, const SteamReply_t &reply )
{
	s_DownloadCalls.erase( hCall );
	Download_t &download = s_Downloads[hFile];
	RemoteStorageDownloadUGCResult_t result = {};
	result.m_eResult = bOk ? k_EResultOK : k_EResultFail;
	result.m_hFile = hFile;
	result.m_nAppID = s_nAppID;
	result.m_ulSteamIDOwner = download.owner;
	Copy( result.m_pchFileName, download.name );
	if ( bOk )
	{
		free( download.data );
		download.data = (char *)malloc( reply.size );
		memcpy( download.data, reply.data, reply.size );
		result.m_nSizeInBytes = download.size = download.got = download.total = reply.size;
	}
	Mgr().Finish( hCall, result );
}

// "id:time,id:time" -> one page of ids and times
template< class T >
static void FillPage( T &result, uint32 *pTimes, const SteamReply_t &reply, bool bOk, uint64 start )
{
	const Fields_t entries = bOk ? Split( reply.data, ',' ) : Fields_t();
	result.m_eResult = bOk ? k_EResultOK : k_EResultFail;
	result.m_nTotalResultCount = (int32)entries.size();
	for ( size_t i = start; i < entries.size() && result.m_nResultsReturned < (int32)k_unEnumeratePublishedFilesMaxResults; i++ )
	{
		const Fields_t entry = Split( entries[i] + ":", ':' );
		pTimes[result.m_nResultsReturned] = (uint32)ToID( entry[1] );
		result.m_rgPublishedFileId[result.m_nResultsReturned++] = ToID( entry[0] );
	}
}

static void OnSubscriptions( SteamAPICall_t hCall, uint64 start, bool bOk, const SteamReply_t &reply )
{
	RemoteStorageEnumerateUserSubscribedFilesResult_t result = {};
	uint32 times[k_unEnumeratePublishedFilesMaxResults] = {};
	FillPage( result, times, reply, bOk, start );
	memcpy( result.m_rgRTimeSubscribed, times, sizeof( times ) );
	Mgr().Finish( hCall, result );
}

static void OnActions( SteamAPICall_t hCall, uint64 context, bool bOk, const SteamReply_t &reply )
{
	RemoteStorageEnumeratePublishedFilesByUserActionResult_t result = {};
	uint32 times[k_unEnumeratePublishedFilesMaxResults] = {};
	result.m_eAction = (EWorkshopFileAction)( context >> 32 );
	FillPage( result, times, reply, bOk, context & 0xffffffff );
	memcpy( result.m_rgRTimeUpdated, times, sizeof( times ) );
	Mgr().Finish( hCall, result );
}

static void OnBrowse( SteamAPICall_t hCall, uint64 start, bool bOk, const SteamReply_t &reply )
{
	RemoteStorageEnumerateWorkshopFilesResult_t result = {};
	uint32 times[k_unEnumeratePublishedFilesMaxResults] = {};
	FillPage( result, times, reply, bOk, 0 );
	result.m_nTotalResultCount = (int32)start + result.m_nResultsReturned;
	result.m_nAppId = s_nAppID;
	result.m_unStartIndex = (uint32)start;
	Mgr().Finish( hCall, result );
}

static void OnVotes( SteamAPICall_t hCall, uint64 id, bool bOk, const SteamReply_t &reply )
{
	const Fields_t f = bOk ? Split( reply.data, ',' ) : Fields_t();
	RemoteStorageGetPublishedItemVoteDetailsResult_t result = {};
	result.m_eResult = k_EResultOK;
	result.m_unPublishedFileId = id;
	if ( f.size() == 2 )
	{
		result.m_fScore = (float)atof( f[0].c_str() );
		result.m_nVotesFor = (int32)( atoi( f[1].c_str() ) * result.m_fScore );
		result.m_nVotesAgainst = atoi( f[1].c_str() ) - result.m_nVotesFor;
	}
	Mgr().Finish( hCall, result );
}

static void OnMyVote( SteamAPICall_t hCall, uint64 id, bool bOk, const SteamReply_t &reply )
{
	RemoteStorageUserVoteDetails_t result = {};
	result.m_eResult = k_EResultOK;
	result.m_nPublishedFileId = id;
	result.m_eVote = (EWorkshopVote)( bOk ? atoi( reply.data ) : 0 );
	Mgr().Finish( hCall, result );
}

class CLocalRemoteStorage : public CNullSteamRemoteStorage
{
public:
	SteamAPICall_t GetPublishedFileDetails( PublishedFileId_t id, uint32 ) override
	{
		return Mgr().Request( "details", std::to_string( id ), OnDetails, id );
	}

	SteamAPICall_t UGCDownload( UGCHandle_t hContent, uint32 ) override
	{
		const SteamAPICall_t hCall = Mgr().Request( "download", std::to_string( hContent ), OnDownload, hContent );
		s_DownloadCalls[hCall] = hContent;
		return hCall;
	}

	bool GetUGCDownloadProgress( UGCHandle_t hContent, int32 *pnBytesDownloaded, int32 *pnBytesExpected ) override
	{
		const Download_t &download = s_Downloads[hContent];
		*pnBytesDownloaded = download.got;
		*pnBytesExpected = download.total;
		return download.total != 0;
	}

	bool GetUGCDetails( UGCHandle_t hContent, AppId_t *pnAppID, char **ppchName, int32 *pnFileSizeInBytes, CSteamID *pSteamIDOwner ) override
	{
		Download_t &download = s_Downloads[hContent];
		if ( !download.data )
			return false;
		*pnAppID = s_nAppID;
		*ppchName = &download.name[0];
		*pnFileSizeInBytes = download.size;
		pSteamIDOwner->SetFromUint64( download.owner );
		return true;
	}

	int32 UGCRead( UGCHandle_t hContent, void *pvData, int32 cubDataToRead, uint32 cOffset, EUGCReadAction eAction ) override
	{
		Download_t &download = s_Downloads[hContent];
		if ( !download.data || cOffset > (uint32)download.size )
			return -1;
		const int32 count = cubDataToRead < download.size - (int32)cOffset ? cubDataToRead : download.size - (int32)cOffset;
		memcpy( pvData, download.data + cOffset, count );
		const bool bAtEnd = (int32)cOffset + count >= download.size;
		if ( eAction == k_EUGCRead_Close || ( eAction == k_EUGCRead_ContinueReadingUntilFinished && bAtEnd ) )
		{
			free( download.data );
			download.data = NULL;
		}
		return count;
	}

	SteamAPICall_t EnumerateUserSubscribedFiles( uint32 start ) override
	{
		return Mgr().Request( "subscriptions", "", OnSubscriptions, start );
	}

	SteamAPICall_t EnumerateUserPublishedFiles( uint32 ) override
	{
		RemoteStorageEnumerateUserPublishedFilesResult_t result = {};
		result.m_eResult = k_EResultOK;
		return Mgr().Immediate( result );
	}

	SteamAPICall_t SubscribePublishedFile( PublishedFileId_t id ) override
	{
		SteamBridge_Request( 0, "subscribe", std::to_string( id ).c_str() );
		RemoteStorageSubscribePublishedFileResult_t result = {};
		result.m_eResult = k_EResultOK;
		result.m_nPublishedFileId = id;
		return Mgr().Immediate( result );
	}

	SteamAPICall_t UnsubscribePublishedFile( PublishedFileId_t id ) override
	{
		SteamBridge_Request( 0, "unsubscribe", std::to_string( id ).c_str() );
		RemoteStorageUnsubscribePublishedFileResult_t result = {};
		result.m_eResult = k_EResultOK;
		result.m_nPublishedFileId = id;
		return Mgr().Immediate( result );
	}

	SteamAPICall_t SetUserPublishedFileAction( PublishedFileId_t id, EWorkshopFileAction eAction ) override
	{
		SteamBridge_Request( 0, "action", ( std::to_string( (int)eAction ) + "," + std::to_string( id ) ).c_str() );
		RemoteStorageSetUserPublishedFileActionResult_t result = {};
		result.m_eResult = k_EResultOK;
		result.m_nPublishedFileId = id;
		result.m_eAction = eAction;
		return Mgr().Immediate( result );
	}

	SteamAPICall_t EnumeratePublishedFilesByUserAction( EWorkshopFileAction eAction, uint32 start ) override
	{
		return Mgr().Request( "actions", std::to_string( (int)eAction ), OnActions, ( (uint64)eAction << 32 ) | start );
	}

	SteamAPICall_t EnumeratePublishedWorkshopFiles( EWorkshopEnumerationType eType, uint32 start, uint32 count, uint32 days, SteamParamStringArray_t *pTags, SteamParamStringArray_t * ) override
	{
		std::string arg = std::to_string( (int)eType ) + "," + std::to_string( start ) + "," + std::to_string( count ) + "," + std::to_string( days ) + ",";
		if ( pTags && pTags->m_nNumStrings )
			arg += pTags->m_ppStrings[0];
		return Mgr().Request( "browse", arg, OnBrowse, start );
	}

	SteamAPICall_t GetPublishedItemVoteDetails( PublishedFileId_t id ) override
	{
		return Mgr().Request( "votes", std::to_string( id ), OnVotes, id );
	}

	SteamAPICall_t GetUserPublishedItemVoteDetails( PublishedFileId_t id ) override
	{
		return Mgr().Request( "myvote", std::to_string( id ), OnMyVote, id );
	}

	SteamAPICall_t UpdateUserPublishedItemVote( PublishedFileId_t id, bool bVoteUp ) override
	{
		SteamBridge_Request( 0, "vote", ( std::to_string( id ) + ( bVoteUp ? ",1" : ",2" ) ).c_str() );
		RemoteStorageUpdateUserPublishedItemVoteResult_t result = {};
		result.m_eResult = k_EResultOK;
		result.m_nPublishedFileId = id;
		return Mgr().Immediate( result );
	}
};

typedef std::map<std::string, std::string> Data_t;

struct LobbyMessage_t
{
	uint64 from;
	std::string body;
};

struct Lobby_t
{
	uint64 owner = 0;
	int limit = 0;
	bool bMember = false;
	std::vector<uint64> members;
	Data_t data;
	Data_t unsent;
	std::map<int, LobbyMessage_t> chat;
	int nextChat = 1;
};
static std::map<uint64, Lobby_t> s_Lobbies;
static std::vector<uint64> s_FoundLobbies;

static std::string ToHex( const void *pData, int size )
{
	static const char s_Digits[] = "0123456789abcdef";
	std::string text( size * 2, 0 );
	for ( int i = 0; i < size; i++ )
	{
		const unsigned char value = ( (const unsigned char *)pData )[i];
		text[i * 2] = s_Digits[value >> 4];
		text[i * 2 + 1] = s_Digits[value & 15];
	}
	return text;
}

static std::string FromHex( const std::string &text )
{
	std::string data( text.size() / 2, 0 );
	for ( size_t i = 0; i < data.size(); i++ )
		data[i] = (char)strtoul( text.substr( i * 2, 2 ).c_str(), NULL, 16 );
	return data;
}

static std::string Join( std::initializer_list<std::string> fields )
{
	std::string text;
	for ( const std::string &field : fields )
		text += ( text.empty() ? "" : "\x1f" ) + field;
	return text;
}

static Lobby_t *OwnLobby( CSteamID id )
{
	auto it = s_Lobbies.find( id.ConvertToUint64() );
	return it != s_Lobbies.end() && it->second.bMember && it->second.owner == LocalUser().ConvertToUint64() ? &it->second : NULL;
}

static void UpdateKeepRunning()
{
	bool bPlaying = false;
	for ( const auto &entry : s_Lobbies )
		bPlaying |= entry.second.bMember;
	NetBridge_KeepRunning( bPlaying );
}

static void ForgetLobby( uint64 id )
{
	s_Lobbies.erase( id );
	UpdateKeepRunning();
}

static void SendLobbyData()
{
	for ( auto &entry : s_Lobbies )
	{
		if ( entry.second.unsent.empty() )
			continue;
		std::string arg = std::to_string( entry.first );
		for ( const auto &item : entry.second.unsent )
			arg += "\x1f" + item.first + "\x1f" + item.second;
		entry.second.unsent.clear();
		SteamBridge_Request( 0, "lobbydata", arg.c_str() );
	}
}

static void OnLobbyCreated( SteamAPICall_t hCall, uint64, bool bOk, const SteamReply_t &reply )
{
	LobbyCreated_t created = {};
	created.m_eResult = bOk ? k_EResultOK : k_EResultNoConnection;
	created.m_ulSteamIDLobby = bOk ? ToID( reply.data ) : 0;
	Mgr().Finish( hCall, created );
}

static void OnLobbyList( SteamAPICall_t hCall, uint64, bool bOk, const SteamReply_t &reply )
{
	s_FoundLobbies.clear();
	if ( bOk && reply.size )
		for ( const std::string &id : Split( reply.data, '\x1f' ) )
			s_FoundLobbies.push_back( ToID( id ) );
	LobbyMatchList_t list = {};
	list.m_nLobbiesMatching = (uint32)s_FoundLobbies.size();
	Mgr().Finish( hCall, list );
}

class CLocalMatchmaking : public CNullSteamMatchmaking
{
public:
	SteamAPICall_t CreateLobby( ELobbyType eType, int cMaxMembers ) override
	{
		return Mgr().Request( "lobbycreate", Join( { std::to_string( (int)eType ), std::to_string( cMaxMembers ) } ), OnLobbyCreated );
	}
	SteamAPICall_t JoinLobby( CSteamID id ) override
	{
		SteamBridge_Request( 0, "lobbyjoin", Text( id ).c_str() );
		return k_uAPICallInvalid;
	}
	void LeaveLobby( CSteamID id ) override
	{
		SendLobbyData();
		SteamBridge_Request( 0, "lobbyleave", Text( id ).c_str() );
		ForgetLobby( id.ConvertToUint64() );
	}
	int GetNumLobbyMembers( CSteamID id ) override { return (int)s_Lobbies[id.ConvertToUint64()].members.size(); }
	CSteamID GetLobbyMemberByIndex( CSteamID id, int iMember ) override
	{
		const std::vector<uint64> &members = s_Lobbies[id.ConvertToUint64()].members;
		return iMember >= 0 && iMember < (int)members.size() ? CSteamID( members[iMember] ) : CSteamID();
	}
	CSteamID GetLobbyOwner( CSteamID id ) override { return CSteamID( s_Lobbies[id.ConvertToUint64()].owner ); }
	int GetLobbyMemberLimit( CSteamID id ) override { return s_Lobbies[id.ConvertToUint64()].limit; }

	const char *GetLobbyData( CSteamID id, const char *pchKey ) override
	{
		const Data_t &data = s_Lobbies[id.ConvertToUint64()].data;
		auto it = data.find( pchKey );
		return it == data.end() ? "" : it->second.c_str();
	}
	bool SetLobbyData( CSteamID id, const char *pchKey, const char *pchValue ) override
	{
		Lobby_t *pLobby = OwnLobby( id );
		if ( !pLobby )
			return false;
		if ( pLobby->data[pchKey] != pchValue )
			pLobby->data[pchKey] = pLobby->unsent[pchKey] = pchValue;
		return true;
	}
	bool DeleteLobbyData( CSteamID id, const char *pchKey ) override { return SetLobbyData( id, pchKey, "" ); }
	int GetLobbyDataCount( CSteamID id ) override { return (int)s_Lobbies[id.ConvertToUint64()].data.size(); }
	bool GetLobbyDataByIndex( CSteamID id, int iData, char *pchKey, int cchKey, char *pchValue, int cchValue ) override
	{
		const Data_t &data = s_Lobbies[id.ConvertToUint64()].data;
		if ( iData < 0 || iData >= (int)data.size() )
			return false;
		auto it = data.begin();
		std::advance( it, iData );
		snprintf( pchKey, cchKey, "%s", it->first.c_str() );
		snprintf( pchValue, cchValue, "%s", it->second.c_str() );
		return true;
	}
	bool RequestLobbyData( CSteamID id ) override
	{
		SteamBridge_Request( 0, "lobbyget", Text( id ).c_str() );
		return true;
	}

	bool SendLobbyChatMsg( CSteamID id, const void *pvMsgBody, int cubMsgBody ) override
	{
		SendLobbyData();
		SteamBridge_Request( 0, "lobbychat", Join( { Text( id ), ToHex( pvMsgBody, cubMsgBody ) } ).c_str() );
		return true;
	}
	int GetLobbyChatEntry( CSteamID id, int iChatID, CSteamID *pSteamIDUser, void *pvData, int cubData, EChatEntryType *peType ) override
	{
		std::map<int, LobbyMessage_t> &chat = s_Lobbies[id.ConvertToUint64()].chat;
		auto it = chat.find( iChatID );
		if ( it == chat.end() )
			return 0;
		if ( pSteamIDUser )
			pSteamIDUser->SetFromUint64( it->second.from );
		if ( peType )
			*peType = k_EChatEntryTypeChatMsg;
		const int count = cubData < (int)it->second.body.size() ? cubData : (int)it->second.body.size();
		memcpy( pvData, it->second.body.data(), count );
		return count;
	}

	bool SetLobbyMemberLimit( CSteamID id, int cMaxMembers ) override { return Set( "limit", id, std::to_string( cMaxMembers ) ); }
	bool SetLobbyType( CSteamID id, ELobbyType eType ) override { return Set( "type", id, std::to_string( (int)eType ) ); }
	bool SetLobbyJoinable( CSteamID id, bool bJoinable ) override { return Set( "joinable", id, bJoinable ? "1" : "0" ); }
	bool SetLobbyOwner( CSteamID id, CSteamID ownerID ) override
	{
		SendLobbyData();
		return Set( "owner", id, Text( ownerID ) );
	}

	void AddRequestLobbyListStringFilter( const char *pchKey, const char *pchValue, ELobbyComparison eCompare ) override
	{
		m_Filters += "\x1f" + Join( { pchKey, pchValue, "0", std::to_string( (int)eCompare ) } );
	}
	void AddRequestLobbyListNumericalFilter( const char *pchKey, int nValue, ELobbyComparison eCompare ) override
	{
		m_Filters += "\x1f" + Join( { pchKey, std::to_string( nValue ), "1", std::to_string( (int)eCompare ) } );
	}
	void AddRequestLobbyListFilterSlotsAvailable( int nSlots ) override { m_nSlots = nSlots; }
	SteamAPICall_t RequestLobbyList() override
	{
		const std::string arg = std::to_string( m_nSlots ) + m_Filters;
		m_Filters.clear();
		m_nSlots = 1;
		return Mgr().Request( "lobbylist", arg, OnLobbyList );
	}
	CSteamID GetLobbyByIndex( int iLobby ) override
	{
		return iLobby >= 0 && iLobby < (int)s_FoundLobbies.size() ? CSteamID( s_FoundLobbies[iLobby] ) : CSteamID();
	}

private:
	static std::string Text( CSteamID id ) { return std::to_string( id.ConvertToUint64() ); }
	static bool Set( const char *pszWhat, CSteamID id, const std::string &value )
	{
		if ( !OwnLobby( id ) )
			return false;
		SteamBridge_Request( 0, "lobbyset", Join( { pszWhat, Text( id ), value } ).c_str() );
		return true;
	}

	std::string m_Filters;
	int m_nSlots = 1;
};

class CLocalNetworking : public CNullSteamNetworking
{
public:
	bool SendP2PPacket( CSteamID id, const void *pubData, uint32 cubData, EP2PSend eType, int nChannel ) override
	{
		if ( !id.IsValid() || id == LocalUser() )
			return false;
		m_Sessions[id.ConvertToUint64()].bAccepted = true;
		const NetPacketHeader_t header = { id.ConvertToUint64(), (unsigned char)nChannel, eType >= k_EP2PSendReliable };
		NetBridge_Send( &header, pubData, cubData );
		return true;
	}

	bool IsP2PPacketAvailable( uint32 *pcubMsgSize, int nChannel ) override
	{
		const Packet_t *pPacket = Next( nChannel );
		if ( pPacket && pcubMsgSize )
			*pcubMsgSize = pPacket->size;
		return pPacket != NULL;
	}

	bool ReadP2PPacket( void *pubDest, uint32 cubDest, uint32 *pcubMsgSize, CSteamID *psteamIDRemote, int nChannel ) override
	{
		const Packet_t *pPacket = Next( nChannel );
		if ( !pPacket )
			return false;
		const uint32 count = cubDest < (uint32)pPacket->size ? cubDest : pPacket->size;
		memcpy( pubDest, pPacket->data + sizeof( NetPacketHeader_t ), count );
		if ( pcubMsgSize )
			*pcubMsgSize = count;
		if ( psteamIDRemote )
			psteamIDRemote->SetFromUint64( pPacket->from );
		free( pPacket->data );
		m_Channels[nChannel].erase( m_Channels[nChannel].begin() + ( pPacket - m_Channels[nChannel].data() ) );
		return true;
	}

	bool AcceptP2PSessionWithUser( CSteamID id ) override
	{
		m_Sessions[id.ConvertToUint64()].bAccepted = true;
		return true;
	}

	bool CloseP2PSessionWithUser( CSteamID id ) override
	{
		for ( auto &channel : m_Channels )
			CloseP2PChannelWithUser( id, channel.first );
		m_Sessions.erase( id.ConvertToUint64() );
		return true;
	}

	bool CloseP2PChannelWithUser( CSteamID id, int nChannel ) override
	{
		std::vector<Packet_t> &packets = m_Channels[nChannel];
		for ( auto it = packets.begin(); it != packets.end(); )
		{
			if ( it->from != id.ConvertToUint64() )
			{
				++it;
				continue;
			}
			free( it->data );
			it = packets.erase( it );
		}
		return true;
	}

	bool GetP2PSessionState( CSteamID id, P2PSessionState_t *pState ) override
	{
		memset( pState, 0, sizeof( *pState ) );
		auto it = m_Sessions.find( id.ConvertToUint64() );
		if ( it == m_Sessions.end() )
			return false;
		pState->m_bConnectionActive = it->second.bAccepted;
		return true;
	}

	bool AllowP2PPacketRelay( bool ) override { return true; }

private:
	struct Packet_t { uint64 from; char *data; int size; };
	struct Session_t { bool bAccepted = false; time_t asked = 0; };

	void Receive()
	{
		int size;
		while ( char *pData = NetBridge_Receive( &size ) )
		{
			const NetPacketHeader_t *pHeader = (const NetPacketHeader_t *)pData;
			m_Channels[pHeader->channel].push_back( { pHeader->id, pData, size - (int)sizeof( *pHeader ) } );
		}
	}

	const Packet_t *Next( int nChannel )
	{
		Receive();
		std::vector<Packet_t> &packets = m_Channels[nChannel];
		for ( const Packet_t &packet : packets )
		{
			Session_t &session = m_Sessions[packet.from];
			if ( session.bAccepted )
				return &packet;
			if ( session.asked != time( NULL ) )
			{
				session.asked = time( NULL );
				P2PSessionRequest_t request = { CSteamID( packet.from ) };
				Mgr().Post( request );
			}
		}
		while ( packets.size() > 256 )
		{
			free( packets.front().data );
			packets.erase( packets.begin() );
		}
		return NULL;
	}

	std::map<int, std::vector<Packet_t>> m_Channels;
	std::map<uint64, Session_t> m_Sessions;
};

static std::map<std::string, int32> s_Stats;

static void OnStats( SteamAPICall_t, uint64, bool bOk, const SteamReply_t &reply )
{
	if ( bOk && reply.size )
	{
		const Fields_t fields = Split( reply.data, '\x1f' );
		for ( size_t i = 0; i + 1 < fields.size(); i += 2 )
			s_Stats[fields[i]] = atoi( fields[i + 1].c_str() );
	}
	const UserStatsReceived_t received = { s_nAppID, k_EResultOK, LocalUser() };
	Mgr().Post( received );
}

class CLocalUserStats : public CNullSteamUserStats
{
public:
	bool RequestCurrentStats() override
	{
		Mgr().Request( "stats", "", OnStats );
		return true;
	}
	bool GetStat( const char *pchName, int32 *pData ) override { return Get( pchName, pData ); }
	bool GetStat( const char *pchName, float *pData ) override { return Get( pchName, pData ); }
	bool SetStat( const char *pchName, int32 nData ) override { return Set( pchName, nData ); }
	bool SetStat( const char *pchName, float fData ) override { return Set( pchName, fData ); }

	bool GetAchievement( const char *pchName, bool *pbAchieved ) override
	{
		*pbAchieved = s_Stats.count( Achievement( pchName ) ) != 0;
		return true;
	}
	bool SetAchievement( const char *pchName ) override
	{
		Set( Achievement( pchName ), (int32)time( NULL ) );
		UserAchievementStored_t stored = {};
		stored.m_nGameID = s_nAppID;
		snprintf( stored.m_rgchAchievementName, sizeof( stored.m_rgchAchievementName ), "%s", pchName );
		Mgr().Post( stored );
		return true;
	}
	bool ClearAchievement( const char *pchName ) override { return s_Stats.erase( Achievement( pchName ) ) != 0; }

	bool StoreStats() override
	{
		std::string arg;
		for ( const auto &stat : s_Stats )
			arg += ( arg.empty() ? "" : "\x1f" ) + stat.first + "\x1f" + std::to_string( stat.second );
		SteamBridge_Request( 0, "savestats", arg.c_str() );
		const UserStatsStored_t stored = { s_nAppID, k_EResultOK };
		Mgr().Post( stored );
		return true;
	}
	bool ResetAllStats( bool bAchievementsToo ) override
	{
		for ( auto it = s_Stats.begin(); it != s_Stats.end(); )
			it = bAchievementsToo || it->first.compare( 0, 4, "ACH:" ) ? s_Stats.erase( it ) : ++it;
		return true;
	}

private:
	static std::string Achievement( const char *pchName ) { return std::string( "ACH:" ) + pchName; }

	// floats are kept as their bits
	template< class T >
	static bool Get( const char *pchName, T *pData )
	{
		auto it = s_Stats.find( pchName );
		if ( it == s_Stats.end() )
			return false;
		memcpy( pData, &it->second, sizeof( *pData ) );
		return true;
	}
	template< class T >
	static bool Set( const std::string &name, T data )
	{
		int32 bits;
		memcpy( &bits, &data, sizeof( bits ) );
		s_Stats[name] = bits;
		return true;
	}
};

static CLocalUser s_User;
static CLocalFriends s_Friends;
static CLocalUtils s_Utils;
static CLocalRemoteStorage s_RemoteStorage;
static CLocalMatchmaking s_Matchmaking;
static CNullSteamMatchmakingServers s_MatchmakingServers;
static CLocalUserStats s_UserStats;
static CNullSteamApps s_Apps;
static CLocalNetworking s_Networking;
static CLocalGameServer s_GameServer;

class CLocalClient : public CNullSteamClient
{
public:
	ISteamUser *GetISteamUser( HSteamUser, HSteamPipe, const char * ) override { return &s_User; }
	ISteamFriends *GetISteamFriends( HSteamUser, HSteamPipe, const char * ) override { return &s_Friends; }
	ISteamUtils *GetISteamUtils( HSteamPipe, const char * ) override { return &s_Utils; }
	ISteamMatchmaking *GetISteamMatchmaking( HSteamUser, HSteamPipe, const char * ) override { return &s_Matchmaking; }
	ISteamMatchmakingServers *GetISteamMatchmakingServers( HSteamUser, HSteamPipe, const char * ) override { return &s_MatchmakingServers; }
	ISteamUserStats *GetISteamUserStats( HSteamUser, HSteamPipe, const char * ) override { return &s_UserStats; }
	ISteamApps *GetISteamApps( HSteamUser, HSteamPipe, const char * ) override { return &s_Apps; }
	ISteamGameServer *GetISteamGameServer( HSteamUser, HSteamPipe, const char * ) override { return &s_GameServer; }
	ISteamNetworking *GetISteamNetworking( HSteamUser, HSteamPipe, const char * ) override { return &s_Networking; }
	ISteamRemoteStorage *GetISteamRemoteStorage( HSteamUser, HSteamPipe, const char * ) override { return &s_RemoteStorage; }
};
static CLocalClient s_Client;

static void OnLobby( const Fields_t &event )
{
	const uint64 id = ToID( event[1] );
	Lobby_t &lobby = s_Lobbies[id];
	const bool bMine = lobby.bMember && lobby.owner == LocalUser().ConvertToUint64();
	lobby.owner = ToID( event[2] );
	lobby.limit = atoi( event[3].c_str() );
	lobby.members.clear();
	for ( const std::string &member : Split( event[4], ',' ) )
		lobby.members.push_back( ToID( member ) );
	// what the owner has just set is newer than this
	if ( !bMine )
	{
		lobby.data.clear();
		for ( size_t i = 5; i + 1 < event.size(); i += 2 )
			lobby.data[event[i]] = event[i + 1];
	}
	const LobbyDataUpdate_t update = { id, id, true };
	Mgr().Post( update );
}

static void OnPageEvent( const Fields_t &event )
{
	const std::string &what = event[0];
	const uint64 id = event.size() > 1 ? ToID( event[1] ) : 0;
	if ( what == "subscribed" )
	{
		RemoteStoragePublishedFileSubscribed_t subscribed = { id, s_nAppID };
		Mgr().Post( subscribed );
	}
	else if ( what == "unsubscribed" )
	{
		RemoteStoragePublishedFileUnsubscribed_t unsubscribed = { id, s_nAppID };
		Mgr().Post( unsubscribed );
	}
	else if ( what == "persona" )
	{
		if ( s_Profiles.count( id ) )
			Mgr().Request( "profile", event[1], OnProfile, id );
	}
	else if ( what == "online" )
	{
		Mgr().Post( SteamServersConnected_t() );
	}
	else if ( what == "offline" )
	{
		s_Lobbies.clear();
		UpdateKeepRunning();
		const SteamServersDisconnected_t disconnected = { k_EResultNoConnection };
		Mgr().Post( disconnected );
	}
	else if ( what == "lobby" && event.size() >= 5 )
	{
		OnLobby( event );
	}
	else if ( what == "nolobby" )
	{
		const LobbyDataUpdate_t update = { id, id, false };
		Mgr().Post( update );
	}
	else if ( what == "entered" && event.size() == 3 )
	{
		LobbyEnter_t entered = {};
		entered.m_ulSteamIDLobby = id;
		entered.m_EChatRoomEnterResponse = atoi( event[2].c_str() );
		if ( entered.m_EChatRoomEnterResponse == k_EChatRoomEnterResponseSuccess )
		{
			s_Lobbies[id].bMember = true;
			UpdateKeepRunning();
		}
		Mgr().Post( entered );
	}
	else if ( what == "member" && event.size() == 4 )
	{
		const uint64 who = ToID( event[2] );
		const LobbyChatUpdate_t update = { id, who, who, (uint32)atoi( event[3].c_str() ) };
		Mgr().Post( update );
	}
	else if ( what == "chat" && event.size() == 4 )
	{
		Lobby_t &lobby = s_Lobbies[id];
		const int index = lobby.nextChat++;
		lobby.chat[index] = { ToID( event[2] ), FromHex( event[3] ) };
		lobby.chat.erase( index - 256 );
		const LobbyChatMsg_t message = { id, lobby.chat[index].from, k_EChatEntryTypeChatMsg, (uint32)index };
		Mgr().Post( message );
	}
	else if ( what == "join" && event.size() == 3 )
	{
		const GameLobbyJoinRequested_t request = { CSteamID( id ), CSteamID( ToID( event[2] ) ) };
		Mgr().Post( request );
	}
}

void CCallbackMgr::Run()
{
	SteamReply_t reply;
	while ( SteamBridge_Poll( &reply ) )
	{
		if ( reply.status == 2 )
		{
			auto download = s_DownloadCalls.find( reply.call );
			if ( download != s_DownloadCalls.end() )
			{
				s_Downloads[download->second].got = reply.size;
				s_Downloads[download->second].total = reply.total;
			}
			continue;
		}

		auto it = m_Handlers.find( reply.call );
		if ( it != m_Handlers.end() )
		{
			const Request_t request = it->second;
			m_Handlers.erase( it );
			request.handler( reply.call, request.context, reply.status == 1 && reply.data, reply );
		}
		else if ( !reply.call && reply.size )
		{
			OnPageEvent( Split( reply.data, '\x1f' ) );
		}
		free( reply.data );
	}

	SendLobbyData();

	std::vector<Pending_t> pending;
	pending.swap( m_Pending );
	for ( Pending_t &item : pending )
	{
		if ( item.hCall != k_uAPICallInvalid )
		{
			auto it = m_Results.find( item.hCall );
			if ( it != m_Results.end() )
			{
				CCallbackBase *pCallback = it->second;
				m_Results.erase( it );
				pCallback->Run( item.data.data(), false, item.hCall );
			}
			continue;
		}

		std::vector<CCallbackBase *> listeners;
		auto range = m_Callbacks.equal_range( item.iCallback );
		for ( auto it = range.first; it != range.second; ++it )
			listeners.push_back( it->second );
		for ( CCallbackBase *pListener : listeners )
			pListener->Run( item.data.data() );
	}
}

S_API void S_CALLTYPE SteamAPI_RegisterCallback( CCallbackBase *pCallback, int iCallback ) { Mgr().Register( pCallback, iCallback ); }
S_API void S_CALLTYPE SteamAPI_UnregisterCallback( CCallbackBase *pCallback ) { Mgr().Unregister( pCallback ); }
S_API void S_CALLTYPE SteamAPI_RegisterCallResult( CCallbackBase *pCallback, SteamAPICall_t hAPICall ) { Mgr().RegisterResult( pCallback, hAPICall ); }
S_API void S_CALLTYPE SteamAPI_UnregisterCallResult( CCallbackBase *, SteamAPICall_t hAPICall ) { Mgr().UnregisterResult( hAPICall ); }
S_API void S_CALLTYPE SteamAPI_RunCallbacks() { Mgr().Run(); }

S_API bool S_CALLTYPE SteamAPI_InitSafe()
{
	static bool s_bInit = false;
	if ( !s_bInit )
	{
		s_bInit = true;
		SteamBridge_Init();
	}
	return true;
}
S_API bool S_CALLTYPE SteamAPI_Init() { return SteamAPI_InitSafe(); }
S_API void S_CALLTYPE SteamAPI_Shutdown() {}
S_API bool S_CALLTYPE SteamAPI_IsSteamRunning() { return true; }
S_API void SteamAPI_SetTryCatchCallbacks( bool ) {}
S_API void S_CALLTYPE SteamAPI_SetMiniDumpComment( const char * ) {}
S_API HSteamPipe SteamAPI_GetHSteamPipe() { return 1; }
S_API HSteamUser SteamAPI_GetHSteamUser() { return 1; }
S_API HSteamPipe GetHSteamPipe() { return 1; }
S_API HSteamUser GetHSteamUser() { return 1; }
S_API bool SteamGameServer_InitSafe( uint32, uint16, uint16, uint16, EServerMode, const char * ) { return true; }
S_API void SteamGameServer_Shutdown() {}
S_API void SteamGameServer_RunCallbacks() {}
S_API uint32 SteamGameServer_GetIPCCallCount() { return 0; }
S_API HSteamPipe SteamGameServer_GetHSteamPipe() { return 1; }
S_API HSteamUser SteamGameServer_GetHSteamUser() { return 1; }
S_API ISteamClient *g_pSteamClientGameServer = &s_Client;
S_API ISteamClient *S_CALLTYPE SteamClient() { return &s_Client; }
S_API ISteamUser *S_CALLTYPE SteamUser() { return &s_User; }
S_API ISteamFriends *S_CALLTYPE SteamFriends() { return &s_Friends; }
S_API ISteamUtils *S_CALLTYPE SteamUtils() { return &s_Utils; }
S_API ISteamApps *S_CALLTYPE SteamApps() { return &s_Apps; }
S_API ISteamUserStats *S_CALLTYPE SteamUserStats() { return &s_UserStats; }
S_API ISteamRemoteStorage *S_CALLTYPE SteamRemoteStorage() { return &s_RemoteStorage; }
