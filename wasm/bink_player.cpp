#include "bink_player.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#include "bink_decoder.h"
#include "http_vfs.h"

static const int QUEUED_PICTURES = 6;
static const uint32_t CHUNK_BYTES = 1 << 20;
static const uint32_t KEEP_BYTES = 32 << 20;

static double Now()
{
	using namespace std::chrono;
	return duration<double>( steady_clock::now().time_since_epoch() ).count();
}

static uint32_t ReadU32( const uint8_t *p )
{
	uint32_t v;
	memcpy( &v, p, 4 );
	return v;
}

struct Track
{
	int rate;
	int channels;
};

struct CBinkPlayer::Shared
{
	std::string path;
	int width, height;
	double fps;
	uint32_t size;
	std::vector<uint32_t> offsets; // one more than there are frames, bit 0 marks a key frame
	std::vector<Track> tracks;
	bool loop, audio;

	std::mutex mutex;
	std::condition_variable wake;
	bool quit = false;
	int seek = -1;
	bool ended = false;
	std::deque<std::unique_ptr<BinkPicture>> pictures;
	std::vector<std::unique_ptr<BinkPicture>> spare;
	std::deque<float> samples;
	int64_t firstSample = 0;

	int Frames() const { return (int)offsets.size() - 1; }
};

namespace
{
class CStream
{
public:
	CStream( const std::string &path, uint32_t size, bool bKeep ) : m_path( path ), m_size( size ), m_bKeep( bKeep ) {}

	bool Read( uint32_t offset, uint32_t bytes, std::vector<uint8_t> &out )
	{
		out.resize( bytes );
		for ( uint32_t done = 0; done < bytes; )
		{
			const uint32_t pos = offset + done, index = pos / CHUNK_BYTES;
			const std::vector<uint8_t> *pChunk = Chunk( index );
			const uint32_t start = pos - index * CHUNK_BYTES;
			if ( !pChunk || start >= pChunk->size() )
				return false;
			const uint32_t n = std::min<uint32_t>( bytes - done, pChunk->size() - start );
			memcpy( out.data() + done, pChunk->data() + start, n );
			done += n;
		}
		return true;
	}

private:
	const std::vector<uint8_t> *Chunk( uint32_t index )
	{
		for ( auto &chunk : m_chunks )
			if ( chunk.first == index )
				return &chunk.second;
		const uint32_t offset = index * CHUNK_BYTES;
		if ( offset >= m_size )
			return nullptr;
		if ( !m_bKeep )
			m_chunks.clear();
		std::vector<uint8_t> data( std::min( CHUNK_BYTES, m_size - offset ) );
		if ( WasmHttp_ReadRange( m_path.c_str(), offset, data.size(), data.data() ) != (int)data.size() )
			return nullptr;
		m_chunks.emplace_back( index, std::move( data ) );
		return &m_chunks.back().second;
	}

	std::string m_path;
	uint32_t m_size;
	bool m_bKeep;
	std::vector<std::pair<uint32_t, std::vector<uint8_t>>> m_chunks;
};

struct AudioSink
{
	std::vector<float> *pOut;
	size_t pos;
	float volume;
	static void Add( void *pUser, const float *pLeft, const float *pRight, int nCount )
	{
		AudioSink &sink = *(AudioSink *)pUser;
		if ( sink.pOut->size() < ( sink.pos + nCount ) * 2 )
			sink.pOut->resize( ( sink.pos + nCount ) * 2 );
		float *p = sink.pOut->data() + sink.pos * 2;
		for ( int i = 0; i < nCount; ++i )
		{
			p[i * 2] += pLeft[i] * sink.volume;
			p[i * 2 + 1] += pRight[i] * sink.volume;
		}
		sink.pos += nCount;
	}
};
}

std::unique_ptr<CBinkPlayer> CBinkPlayer::Open( const char *pszPath, bool bLoop, bool bAudio )
{
	uint8_t header[44];
	if ( WasmHttp_ReadRange( pszPath, 0, sizeof( header ), header ) != sizeof( header ) || memcmp( header, "BIKi", 4 ) )
		return nullptr;

	auto s = std::make_shared<Shared>();
	const uint32_t nFrames = ReadU32( header + 8 ), nTracks = ReadU32( header + 40 );
	const uint32_t rate = ReadU32( header + 28 ), scale = ReadU32( header + 32 );
	s->path = pszPath;
	s->size = ReadU32( header + 4 ) + 8;
	s->width = ReadU32( header + 20 );
	s->height = ReadU32( header + 24 );
	if ( !nFrames || nFrames > 1000000 || nTracks > 256 || !rate || !scale || s->width > 4096 || s->height > 4096 )
		return nullptr;
	s->fps = (double)rate / scale;
	s->loop = bLoop;
	s->audio = bAudio && nTracks;

	std::vector<uint8_t> tables( nTracks * 12 + nFrames * 4 );
	if ( WasmHttp_ReadRange( pszPath, sizeof( header ), tables.size(), tables.data() ) != (int)tables.size() )
		return nullptr;
	for ( uint32_t i = 0; i < nTracks; ++i )
	{
		const uint32_t format = ReadU32( &tables[( nTracks + i ) * 4] );
		s->tracks.push_back( { (int)( format & 0xffff ), format & 0x20000000 ? 2 : 1 } );
	}
	for ( uint32_t i = 0; i < nFrames; ++i )
		s->offsets.push_back( ReadU32( &tables[nTracks * 12 + i * 4] ) );
	s->offsets.push_back( s->size );
	s->offsets[0] |= 1;

	std::unique_ptr<CBinkPlayer> pPlayer( new CBinkPlayer );
	pPlayer->m_pShared = s;
	pPlayer->m_flLastTime = Now();
	std::thread( DecodeThread, s ).detach();
	return pPlayer;
}

CBinkPlayer::~CBinkPlayer()
{
	std::lock_guard<std::mutex> lock( m_pShared->mutex );
	m_pShared->quit = true;
	m_pShared->wake.notify_all();
}

void CBinkPlayer::DecodeThread( std::shared_ptr<Shared> s )
{
	std::unique_ptr<BinkVideo, void ( * )( BinkVideo * )> pVideo( BinkVideo_Create( s->width, s->height ), BinkVideo_Destroy );
	std::vector<std::unique_ptr<BinkAudio, void ( * )( BinkAudio * )>> audio;
	for ( size_t i = 0; s->audio && i < s->tracks.size() && i < 2 && s->tracks[i].rate == s->tracks[0].rate; ++i )
		audio.emplace_back( BinkAudio_Create( s->tracks[i].rate, s->tracks[i].channels ), BinkAudio_Destroy );

	CStream stream( s->path, s->size, s->loop && s->size <= KEEP_BYTES );
	std::vector<uint8_t> packet;
	std::vector<float> mixed;
	const int nFrames = s->Frames();
	int nFrame = 0, nSkipTo = 0;
	int64_t nLoopStart = 0;
	double flPreload = 0; // the first frames carry sound ahead of the picture

	for ( ;; )
	{
		std::unique_ptr<BinkPicture> pPicture;
		{
			std::unique_lock<std::mutex> lock( s->mutex );
			s->wake.wait( lock, [&] { return s->quit || s->seek >= 0 || ( !s->ended && s->pictures.size() < (size_t)QUEUED_PICTURES ); } );
			if ( s->quit )
				return;
			if ( s->seek >= 0 )
			{
				nSkipTo = std::min( s->seek, nFrames - 1 );
				s->seek = -1;
				s->ended = false;
				s->pictures.clear();
				s->samples.clear();
				nLoopStart = 0;
				for ( nFrame = nSkipTo; !( s->offsets[nFrame] & 1 ); )
					--nFrame;
				s->firstSample = 0;
				if ( nFrame && !audio.empty() )
					s->firstSample = ( nFrame / s->fps + flPreload ) * s->tracks[0].rate;
				for ( auto &p : audio )
					BinkAudio_Reset( p.get() );
			}
			if ( !s->spare.empty() )
			{
				pPicture = std::move( s->spare.back() );
				s->spare.pop_back();
			}
		}

		const uint32_t offset = s->offsets[nFrame] & ~1u, end = s->offsets[nFrame + 1] & ~1u;
		if ( end <= offset || !stream.Read( offset, end - offset, packet ) )
		{
			fprintf( stderr, "[bink] cannot read frame %d of %s\n", nFrame, s->path.c_str() );
			std::lock_guard<std::mutex> lock( s->mutex );
			s->ended = true;
			continue;
		}

		const uint8_t *p = packet.data(), *pEnd = p + packet.size();
		mixed.clear();
		for ( size_t i = 0; i < s->tracks.size() && pEnd - p >= 4; ++i )
		{
			const uint32_t bytes = std::min<uint32_t>( ReadU32( p ), pEnd - p - 4 );
			p += 4;
			if ( i < audio.size() && audio[i] && bytes >= 4 )
			{
				AudioSink sink = { &mixed, 0, i ? 0.5f : 1.0f };
				BinkAudio_Decode( audio[i].get(), p, bytes, AudioSink::Add, &sink );
			}
			p += bytes;
		}
		if ( nFrame == 0 && !audio.empty() )
			flPreload = mixed.size() / 2.0 / s->tracks[0].rate - 1 / s->fps;

		if ( BinkVideo_Decode( pVideo.get(), p, pEnd - p ) < 0 )
			fprintf( stderr, "[bink] frame %d of %s is damaged\n", nFrame, s->path.c_str() );

		if ( nFrame >= nSkipTo )
		{
			if ( !pPicture )
				pPicture.reset( new BinkPicture );
			pPicture->index = nLoopStart + nFrame;
			for ( int i = 0; i < 3; ++i )
			{
				const int w = s->width >> !!i, h = s->height >> !!i;
				int stride;
				const uint8_t *pSrc = BinkVideo_Plane( pVideo.get(), i, &stride );
				pPicture->planes[i].resize( w * h );
				for ( int y = 0; y < h; ++y )
					memcpy( &pPicture->planes[i][y * w], pSrc + y * stride, w );
			}
		}
		else
		{
			pPicture.reset();
		}

		std::lock_guard<std::mutex> lock( s->mutex );
		if ( s->seek >= 0 )
			continue;
		s->samples.insert( s->samples.end(), mixed.begin(), mixed.end() );
		if ( pPicture )
			s->pictures.push_back( std::move( pPicture ) );
		if ( ++nFrame == nFrames )
		{
			nFrame = nSkipTo = 0;
			nLoopStart += nFrames;
			s->ended = !s->loop;
			if ( s->loop && !audio.empty() )
			{
				const int64_t due = (int64_t)( nLoopStart / s->fps * s->tracks[0].rate );
				const int64_t have = s->firstSample + (int64_t)s->samples.size() / 2;
				if ( have > due )
					s->samples.resize( s->samples.size() - std::min<size_t>( ( have - due ) * 2, s->samples.size() ) );
				else
					s->samples.resize( s->samples.size() + ( due - have ) * 2, 0.0f );
				BinkAudio_Reset( audio[0].get() );
				if ( audio.size() > 1 )
					BinkAudio_Reset( audio[1].get() );
			}
		}
	}
}

int CBinkPlayer::Width() const { return m_pShared->width; }
int CBinkPlayer::Height() const { return m_pShared->height; }
int CBinkPlayer::FrameCount() const { return m_pShared->Frames(); }
double CBinkPlayer::FrameRate() const { return m_pShared->fps; }

int CBinkPlayer::Frame() const
{
	return m_pCurrent ? (int)( m_pCurrent->index % m_pShared->Frames() ) : 0;
}

// the clock never runs past the picture on screen, a slow download stalls the movie and does not skip
double CBinkPlayer::Clock()
{
	const double now = Now();
	if ( !m_bPaused && m_pCurrent )
		m_flClock += now - m_flLastTime;
	m_flLastTime = now;
	return m_flClock;
}

bool CBinkPlayer::IsFrameDue()
{
	std::lock_guard<std::mutex> lock( m_pShared->mutex );
	const double clock = Clock();
	const auto &pictures = m_pShared->pictures;
	return !pictures.empty() && ( !m_pCurrent || ( !m_bPaused && pictures.front()->index <= clock * m_pShared->fps ) );
}

bool CBinkPlayer::Advance()
{
	Shared &s = *m_pShared;
	std::lock_guard<std::mutex> lock( s.mutex );
	const double clock = Clock();
	bool bChanged = false;
	while ( !s.pictures.empty() && ( !m_pCurrent || ( !m_bPaused && s.pictures.front()->index <= clock * s.fps ) ) )
	{
		if ( !m_pCurrent )
			m_flClock = s.pictures.front()->index / s.fps;
		else
			s.spare.push_back( std::move( m_pCurrent ) );
		m_pCurrent = std::move( s.pictures.front() );
		s.pictures.pop_front();
		bChanged = true;
	}
	if ( bChanged )
		s.wake.notify_all();
	if ( m_pCurrent )
		m_flClock = std::min( m_flClock, ( m_pCurrent->index + 1 ) / s.fps );
	return bChanged;
}

bool CBinkPlayer::IsFinished()
{
	std::lock_guard<std::mutex> lock( m_pShared->mutex );
	if ( !m_pShared->ended || !m_pShared->pictures.empty() )
		return false;
	return !m_pCurrent || Clock() * m_pShared->fps >= m_pCurrent->index + 1;
}

void CBinkPlayer::SetPaused( bool bPaused )
{
	std::lock_guard<std::mutex> lock( m_pShared->mutex );
	Clock();
	m_bPaused = bPaused;
}

void CBinkPlayer::Seek( int nFrame )
{
	if ( m_pCurrent && Frame() == nFrame )
		return;
	std::lock_guard<std::mutex> lock( m_pShared->mutex );
	m_pShared->seek = std::max( nFrame, 0 );
	m_pShared->pictures.clear();
	m_pShared->samples.clear();
	m_pShared->wake.notify_all();
	m_pCurrent.reset();
	m_flSamplePos = -1;
}

void CBinkPlayer::MixAudio( float *pStereo, int nPairs, int nRate, float flDelay )
{
	Shared &s = *m_pShared;
	std::lock_guard<std::mutex> lock( s.mutex );
	if ( !s.audio || !m_pCurrent || m_bPaused || s.seek >= 0 )
		return;

	const double rate = s.tracks[0].rate, expected = ( Clock() + flDelay ) * rate;
	if ( fabs( m_flSamplePos - expected ) > rate * 0.08 )
		m_flSamplePos = expected;
	for ( int i = 0; i < nPairs; ++i, m_flSamplePos += rate / nRate )
	{
		const double local = m_flSamplePos - s.firstSample;
		const int64_t n = (int64_t)floor( local );
		if ( n < 0 || ( n + 2 ) * 2 > (int64_t)s.samples.size() )
			continue;
		const float t = local - n;
		for ( int c = 0; c < 2; ++c )
			pStereo[i * 2 + c] += s.samples[n * 2 + c] * ( 1 - t ) + s.samples[n * 2 + 2 + c] * t;
	}
	const int64_t used = std::min<int64_t>( (int64_t)( m_flSamplePos - rate * 0.2 ) - s.firstSample, s.samples.size() / 2 );
	if ( used > 0 )
	{
		s.samples.erase( s.samples.begin(), s.samples.begin() + used * 2 );
		s.firstSample += used;
	}
}
