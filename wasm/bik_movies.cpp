#include "bink_player.h"

#include "avi/ibik.h"
#include "filesystem.h"
#include "materialsystem/imaterial.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/itexture.h"
#include "materialsystem/materialsystemutil.h"
#include "tier1/KeyValues.h"
#include "tier1/strtools.h"
#include "tier1/utllinkedlist.h"
#include "tier1/utlstring.h"
#include "tier1/utlvector.h"
#include "tier3/tier3dm.h"
#include "vtf/vtf.h"

#include "tier0/memdbgon.h"

class CMoviePlane : public ITextureRegenerator
{
public:
	void Create( CBinkPlayer *pPlayer, int nPlane, const char *pMaterialName )
	{
		static const char *const s_Suffix[] = { "Y", "Cr", "Cb" };
		m_pPlayer = pPlayer;
		m_nPlane = nPlane;
		char name[MAX_PATH];
		V_StripExtension( pMaterialName, name, sizeof( name ) );
		V_strncat( name, s_Suffix[nPlane], sizeof( name ) );
		m_Texture.InitProceduralTexture( name, "bik", pPlayer->Width() >> !!nPlane, pPlayer->Height() >> !!nPlane, IMAGE_FORMAT_I8,
			TEXTUREFLAGS_CLAMPS | TEXTUREFLAGS_CLAMPT | TEXTUREFLAGS_NOMIP | TEXTUREFLAGS_PROCEDURAL | TEXTUREFLAGS_SINGLECOPY | TEXTUREFLAGS_NOLOD );
		m_Texture->SetTextureRegenerator( this );
	}

	void Destroy()
	{
		m_Texture->SetTextureRegenerator( NULL );
		m_Texture.Shutdown( true );
	}

	virtual void RegenerateTextureBits( ITexture *, IVTFTexture *pVTF, Rect_t * ) override
	{
		memset( pVTF->ImageData(), m_nPlane ? 128 : 16, pVTF->ComputeTotalSize() );
		const BinkPicture *pPicture = m_pPlayer->Picture();
		if ( !pPicture )
			return;
		const int w = m_pPlayer->Width() >> !!m_nPlane, h = m_pPlayer->Height() >> !!m_nPlane;
		const int pitch = pVTF->RowSizeInBytes( 0 );
		for ( int y = 0; y < h; ++y )
			memcpy( pVTF->ImageData() + y * pitch, &pPicture->planes[m_nPlane][y * w], w );
	}
	virtual void Release() override {}

	ITexture *Texture() { return m_Texture; }

private:
	CTextureReference m_Texture;
	CBinkPlayer *m_pPlayer;
	int m_nPlane;
};

struct Movie_t
{
	std::unique_ptr<CBinkPlayer> pPlayer;
	CMoviePlane planes[3];
	CMaterialReference material;
	int nFlags;
};

class CBikMovies : public CTier3AppSystem<IBik>
{
public:
	virtual BIKMaterial_t CreateMaterial( const char *pMaterialName, const char *pFileName, const char *pPathID, int nFlags ) override;
	virtual void DestroyMaterial( BIKMaterial_t h ) override;
	virtual bool Update( BIKMaterial_t h ) override;
	virtual bool ReadyForSwap( BIKMaterial_t h ) override
	{
		return !IsValid( h ) || m_Movies[h]->pPlayer->IsFrameDue() || m_Movies[h]->pPlayer->IsFinished();
	}
	virtual IMaterial *GetMaterial( BIKMaterial_t h ) override { return IsValid( h ) ? (IMaterial *)m_Movies[h]->material : NULL; }
	virtual void GetTexCoordRange( BIKMaterial_t h, float *pMaxU, float *pMaxV ) override
	{
		*pMaxU = *pMaxV = 1.0f;
		if ( !IsValid( h ) )
			return;
		ITexture *pTexture = m_Movies[h]->planes[0].Texture();
		*pMaxU = (float)m_Movies[h]->pPlayer->Width() / pTexture->GetActualWidth();
		*pMaxV = (float)m_Movies[h]->pPlayer->Height() / pTexture->GetActualHeight();
	}
	virtual void GetFrameSize( BIKMaterial_t h, int *pWidth, int *pHeight ) override
	{
		*pWidth = IsValid( h ) ? m_Movies[h]->pPlayer->Width() : 1;
		*pHeight = IsValid( h ) ? m_Movies[h]->pPlayer->Height() : 1;
	}
	virtual int GetFrameRate( BIKMaterial_t h ) override { return IsValid( h ) ? (int)m_Movies[h]->pPlayer->FrameRate() : -1; }
	virtual int GetFrameCount( BIKMaterial_t h ) override { return IsValid( h ) ? m_Movies[h]->pPlayer->FrameCount() : -1; }
	virtual int GetFrame( BIKMaterial_t h ) override { return IsValid( h ) ? m_Movies[h]->pPlayer->Frame() + 1 : -1; }
	virtual void SetFrame( BIKMaterial_t h, float flFrame ) override
	{
		if ( IsValid( h ) )
			m_Movies[h]->pPlayer->Seek( (int)flFrame );
	}
	virtual bool SetSDLDevice( int nRate, uint16, int ) override { m_nRate = nRate; return true; }
	virtual bool SDLMixerAudioCallback( void *pStream, int nBytes ) override;
	virtual void Pause( BIKMaterial_t h ) override
	{
		if ( IsValid( h ) )
			m_Movies[h]->pPlayer->SetPaused( true );
	}
	virtual void Unpause( BIKMaterial_t h ) override
	{
		if ( IsValid( h ) )
			m_Movies[h]->pPlayer->SetPaused( false );
	}
	virtual int GetGlobalMaterialAllocationNumber() override { return m_nAllocations; }
	virtual bool PrecacheMovie( const char *, const char * ) override { return true; }
	virtual void *GetPrecachedMovie( const char * ) override { return NULL; }
	virtual void EvictPrecachedMovie( const char * ) override {}
	virtual void EvictAllPrecachedMovies() override {}
	virtual void UpdateVolume( BIKMaterial_t ) override {}
	virtual bool IsMovieResidentInMemory( BIKMaterial_t h ) override { return IsValid( h ) && ( m_Movies[h]->nFlags & BIK_PRELOAD ); }

private:
	bool IsValid( BIKMaterial_t h ) const { return h != BIKMATERIAL_INVALID && m_Movies.IsValidIndex( h ); }

	CUtlLinkedList<Movie_t *, BIKMaterial_t> m_Movies;
	int m_nAllocations = 0;
	int m_nRate = 44100;
};

static CBikMovies g_BikMovies;
EXPOSE_SINGLE_INTERFACE_GLOBALVAR( CBikMovies, IBik, BIK_INTERFACE_VERSION, g_BikMovies );

// looks for the movie on the server, the file system would download all of it first
static std::unique_ptr<CBinkPlayer> OpenMovie( const char *pFileName, const char *pPathID, int nFlags )
{
	char fileName[MAX_PATH];
	V_strncpy( fileName, pFileName, sizeof( fileName ) );
	V_DefaultExtension( fileName, ".bik", sizeof( fileName ) );
	V_FixSlashes( fileName, '/' );
	V_strlower( fileName );

	char searchPaths[4096];
	g_pFullFileSystem->GetSearchPath( pPathID, false, searchPaths, sizeof( searchPaths ) );
	CUtlVector<char *> paths;
	V_SplitString( searchPaths, ";", paths );
	std::unique_ptr<CBinkPlayer> pPlayer;
	for ( int i = 0; i < paths.Count() && !pPlayer; ++i )
	{
		char fullPath[MAX_PATH * 2];
		V_ComposeFileName( paths[i], fileName, fullPath, sizeof( fullPath ) );
		pPlayer = CBinkPlayer::Open( fullPath, ( nFlags & BIK_LOOP ) != 0, !( nFlags & BIK_NO_AUDIO ) );
	}
	for ( int i = 0; i < paths.Count(); ++i )
		delete[] paths[i];
	return pPlayer;
}

BIKMaterial_t CBikMovies::CreateMaterial( const char *pMaterialName, const char *pFileName, const char *pPathID, int nFlags )
{
	std::unique_ptr<CBinkPlayer> pPlayer = OpenMovie( pFileName, pPathID, nFlags );
	if ( !pPlayer )
	{
		Warning( "Cannot play movie %s\n", pFileName );
		return BIKMATERIAL_INVALID;
	}

	char materialName[MAX_PATH];
	V_strncpy( materialName, pMaterialName, sizeof( materialName ) );
	V_FixSlashes( materialName, '/' );

	Movie_t *pMovie = new Movie_t;
	pMovie->pPlayer = std::move( pPlayer );
	pMovie->nFlags = nFlags;
	for ( int i = 0; i < 3; ++i )
		pMovie->planes[i].Create( pMovie->pPlayer.get(), i, materialName );

	KeyValues *pKeyValues = new KeyValues( "Bik" );
	pKeyValues->SetString( "$ytexture", pMovie->planes[0].Texture()->GetName() );
	pKeyValues->SetString( "$crtexture", pMovie->planes[1].Texture()->GetName() );
	pKeyValues->SetString( "$cbtexture", pMovie->planes[2].Texture()->GetName() );
	pKeyValues->SetInt( "$spriteorientation", 3 );
	for ( const char *pFlag : { "$nofog", "$translucent", "$vertexcolor", "$vertexalpha", "$nolod", "$nomip", "$nobasetexture" } )
		pKeyValues->SetInt( pFlag, 1 );
	pMovie->material.Init( materialName, pKeyValues );
	pMovie->material->Refresh();

	++m_nAllocations;
	return m_Movies.AddToTail( pMovie );
}

void CBikMovies::DestroyMaterial( BIKMaterial_t h )
{
	if ( !IsValid( h ) )
		return;
	Movie_t *pMovie = m_Movies[h];
	m_Movies.Remove( h );
	pMovie->material.Shutdown( true );
	for ( CMoviePlane &plane : pMovie->planes )
		plane.Destroy();
	delete pMovie;
}

bool CBikMovies::Update( BIKMaterial_t h )
{
	if ( !IsValid( h ) )
		return false;
	Movie_t *pMovie = m_Movies[h];
	if ( pMovie->pPlayer->Advance() )
	{
		for ( CMoviePlane &plane : pMovie->planes )
			plane.Texture()->Download();
	}
	return !pMovie->pPlayer->IsFinished();
}

bool CBikMovies::SDLMixerAudioCallback( void *pStream, int nBytes )
{
	if ( !m_Movies.Count() )
		return false;
	static ConVarRef snd_mixahead( "snd_mixahead" );
	FOR_EACH_LL( m_Movies, i )
		m_Movies[i]->pPlayer->MixAudio( (float *)pStream, nBytes / ( 2 * sizeof( float ) ), m_nRate, snd_mixahead.GetFloat() );
	return true;
}
