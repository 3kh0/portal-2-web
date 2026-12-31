#pragma once

#include <stdint.h>
#include <memory>
#include <vector>

struct BinkPicture
{
	std::vector<uint8_t> planes[3]; // Y, Cr, Cb without row padding
	int64_t index; // keeps counting when the movie loops
};

class CBinkPlayer
{
public:
	// path is relative to the game folder on the server
	static std::unique_ptr<CBinkPlayer> Open( const char *pszPath, bool bLoop, bool bAudio );
	~CBinkPlayer();

	int Width() const;
	int Height() const;
	int FrameCount() const;
	double FrameRate() const;

	bool IsFrameDue();
	bool Advance();
	bool IsFinished();
	const BinkPicture *Picture() const { return m_pCurrent.get(); }
	int Frame() const;

	void SetPaused( bool bPaused );
	void Seek( int nFrame );

	void MixAudio( float *pStereo, int nPairs, int nRate, float flDelay );

private:
	struct Shared;
	CBinkPlayer() {}
	double Clock();
	static void DecodeThread( std::shared_ptr<Shared> pShared );

	std::shared_ptr<Shared> m_pShared;
	std::unique_ptr<BinkPicture> m_pCurrent;
	double m_flClock = 0;
	double m_flLastTime = 0;
	double m_flSamplePos = -1;
	bool m_bPaused = false;
};
