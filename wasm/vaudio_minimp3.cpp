#include "tier0/platform.h"
#include "tier1/interface.h"
#include "tier1/strtools.h"
#include "vaudio/ivaudio.h"
#include <string.h>

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#include "../thirdparty/minimp3/minimp3.h"

class CMiniMP3Stream : public IAudioStream
{
public:
	explicit CMiniMP3Stream( IAudioStreamEvent *pSource ) : m_pSource( pSource )
	{
		Restart();
	}

	bool IsValid() const { return m_nRate != 0; }

	int Decode( void *pBuffer, unsigned int bufferSize ) override
	{
		unsigned int nWritten = 0;
		while ( nWritten < bufferSize )
		{
			if ( m_nPCMRead == m_nPCMBytes && !DecodeFrame() )
				break;
			const unsigned int nCopy = MIN( bufferSize - nWritten, m_nPCMBytes - m_nPCMRead );
			memcpy( (char *)pBuffer + nWritten, (char *)m_PCM + m_nPCMRead, nCopy );
			nWritten += nCopy;
			m_nPCMRead += nCopy;
		}
		m_nPosition += nWritten;
		return nWritten;
	}

	int GetOutputBits() override { return 16; }
	int GetOutputRate() override { return m_nRate; }
	int GetOutputChannels() override { return m_nChannels; }
	unsigned int GetPosition() override { return m_nPosition; }

	void SetPosition( unsigned int position ) override
	{
		if ( position < m_nPosition )
			Restart();
		char skipped[4096];
		while ( m_nPosition < position && Decode( skipped, MIN( position - m_nPosition, sizeof( skipped ) ) ) )
		{
		}
	}

private:
	void Restart()
	{
		mp3dec_init( &m_Decoder );
		m_nInput = m_nPCMBytes = m_nPCMRead = m_nPosition = 0;
		m_bRewind = true;
		DecodeFrame();
	}

	bool DecodeFrame()
	{
		m_nPCMRead = m_nPCMBytes = 0;
		for ( ;; )
		{
			if ( m_nInput < sizeof( m_Input ) / 2 )
			{
				m_nInput += m_pSource->StreamRequestData( m_Input + m_nInput, sizeof( m_Input ) - m_nInput, m_bRewind ? 0 : -1 );
				m_bRewind = false;
			}

			mp3dec_frame_info_t info;
			const int nSamples = mp3dec_decode_frame( &m_Decoder, m_Input, m_nInput, m_PCM, &info );
			if ( !info.frame_bytes )
				return false;

			m_nInput -= info.frame_bytes;
			memmove( m_Input, m_Input + info.frame_bytes, m_nInput );
			if ( nSamples )
			{
				m_nRate = info.hz;
				m_nChannels = info.channels;
				m_nPCMBytes = nSamples * info.channels * sizeof( mp3d_sample_t );
				return true;
			}
		}
	}

	IAudioStreamEvent	*m_pSource;
	mp3dec_t			m_Decoder;
	uint8_t				m_Input[16384];
	mp3d_sample_t		m_PCM[MINIMP3_MAX_SAMPLES_PER_FRAME];
	unsigned int		m_nInput = 0;
	unsigned int		m_nPCMBytes = 0;
	unsigned int		m_nPCMRead = 0;
	unsigned int		m_nPosition = 0;
	int					m_nRate = 0;
	int					m_nChannels = 0;
	bool				m_bRewind = true;
};

class CMiniMP3Audio : public IVAudio
{
public:
	IAudioStream *CreateMP3StreamDecoder( IAudioStreamEvent *pEventHandler ) override
	{
		CMiniMP3Stream *pStream = new CMiniMP3Stream( pEventHandler );
		if ( pStream->IsValid() )
			return pStream;
		delete pStream;
		return NULL;
	}
	void DestroyMP3StreamDecoder( IAudioStream *pDecoder ) override { delete pDecoder; }
	void *CreateMilesAudioEngine() override { return NULL; }
	void DestroyMilesAudioEngine( void * ) override {}
};

void *vaudio_CreateInterface( const char *pName, int *pReturnCode )
{
	static CMiniMP3Audio s_Audio;
	const bool bMatch = !V_strcmp( pName, VAUDIO_INTERFACE_VERSION );
	if ( pReturnCode )
		*pReturnCode = bMatch ? IFACE_OK : IFACE_FAILED;
	return bMatch ? static_cast<IVAudio *>( &s_Audio ) : NULL;
}
