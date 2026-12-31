#ifndef WASM_NO_GC_CLIENTSYSTEM_H
#define WASM_NO_GC_CLIENTSYSTEM_H

namespace GCSDK
{
	class IMsgNetPacket {};
	class CGCClient {};

	class CGCClientJob
	{
	public:
		CGCClientJob( CGCClient * ) {}
		virtual ~CGCClientJob() {}
		virtual bool BYieldingRunGCJob( IMsgNetPacket *pNetPacket ) = 0;
	};

	template< class T >
	class CGCMsg
	{
	public:
		CGCMsg( int ) : m_Body() {}
		CGCMsg( IMsgNetPacket * ) : m_Body() {}
		T &Body() { return m_Body; }
	private:
		T m_Body;
	};

	template< class T > using CProtoBufMsg = CGCMsg< T >;
}

class CGCClientSystem
{
public:
	template< class T > bool BSendMessage( const T & ) { return false; }
};

inline CGCClientSystem *GCClientSystem()
{
	static CGCClientSystem s_System;
	return &s_System;
}

#define GC_REG_JOB( ... )

#endif
