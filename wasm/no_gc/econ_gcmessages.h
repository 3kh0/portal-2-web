#ifndef WASM_NO_GC_ECON_GCMESSAGES_H
#define WASM_NO_GC_ECON_GCMESSAGES_H

enum
{
	k_EMsgGCPlaytestReportDemo,
	k_EMsgGCPlaytestRetrieveDemoHandles,
	k_EMsgGCPlaytestRetrieveMarkedForDeleteDemos,
	k_EMsgGCPlaytestRetrieveNewDemoCount,
	k_EMsgGCPlaytestRetrieveDemoPlayersForMap,
	k_EMsgGCPlaytestRemoveDemo,
	k_EMsgGCPlaytestMarkDemoNotNew,
	k_EMsgGCPlaytestMarkDemoForDelete,
	k_EMsgGCCommunityMapIsFollowingAuthor,
	k_EMsgGCCommunityMapFollowAuthor,
	k_EMsgGCCommunityMapStopFollowingAuthor,
};

struct CNoGCBody
{
	void set_author_id( uint64 ) {}
	void set_player_id( uint64 ) {}
	void set_cloud_owner_id( uint64 ) {}
	void set_ugc_handle( uint64 ) {}
	void set_map_id( uint64 ) {}
	void set_map_file_id( uint64 ) {}

	int ugc_handle_size() const { return 0; }
	int player_id_size() const { return 0; }
	int map_id_size() const { return 0; }
	uint64 ugc_handle( int ) const { return 0; }
	uint64 map_id( int ) const { return 0; }
	uint64 map_file_id( int ) const { return 0; }
	uint32 player_id( int ) const { return 0; }
	bool personal_cloud( int ) const { return false; }
	bool new_demo( int ) const { return false; }
	int new_count( int ) const { return 0; }
	int count( int ) const { return 0; }
};

typedef CNoGCBody CMsgPlaytestReportDemo;
typedef CNoGCBody CMsgPlaytestRetrieveDemoHandles;
typedef CNoGCBody CMsgPlaytestRetrieveDemoHandlesResponse;
typedef CNoGCBody CMsgPlaytestRetrieveDemoPlayersForMap;
typedef CNoGCBody CMsgPlaytestRetrieveDemoPlayersForMapResponse;
typedef CNoGCBody CMsgPlaytestRetrieveNewDemoCountResponse;
typedef CNoGCBody CMsgPlaytestRemoveDemo;
typedef CNoGCBody CMsgPlaytestMarkDemoNotNew;
typedef CNoGCBody CMsgPlaytestMarkDemoForDelete;

struct MsgGCCommunityMapIsFollowingAuthor_t { uint64 m_ulAuthorID; };
struct MsgGCCommunityMapFollowAuthor_t { uint64 m_ulAuthorID; };
struct MsgGCCommunityMapStopFollowingAuthor_t { uint64 m_ulAuthorID; };
struct MsgGCCommunityMapIsFollowingAuthorResponse_t { bool m_bFollowing; };

#endif
