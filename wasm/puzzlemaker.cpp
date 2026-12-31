// the chamber editor, the original only ships as a windows library
// a chamber is a grid of 128 unit voxels, portalN of a voxel is the wall on its low side along axis n
#include <png.h>
#include <emscripten.h>
#include <initializer_list>
#include "cbase.h"
#include "filesystem.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/imesh.h"
#include "materialsystem/itexture.h"
#include "vtf/vtf.h"
#include "vgui/isurface.h"
#include "vgui/iinput.h"
#include "vgui/ischeme.h"
#include "vgui/ilocalize.h"
#include "utlbuffer.h"
#include "utldict.h"
#include "ienginevgui.h"
#include "fmtstr.h"
#include "mathlib/camera.h"
#include "pixelwriter.h"
#include "puzzlemaker/puzzlemaker.h"
#include "null_puzzlemaker.h"
#include "chamber_export.h"
#include "tier0/memdbgon.h"

bool WriteJpeg( CUtlBuffer &out, const unsigned char *pRGB, int nWide, int nTall );

extern "C" void WasmMapCompile_Start( const void *pText, int nSize, const char *pName, const char *pDest, int *pStatus, char *pWhy, int nWhySize );
extern "C" void WasmMapCompile_Cancel();

namespace
{
const int N = 72, HOME = 24, MAX_SIZE = MAX_CHAMBER_SIZE, UNDO_STEPS = 100;
const int PALETTE_COLS = 4, PALETTE_ROWS = 8;

struct Cell
{
	int v[3];
	Cell( int x = 0, int y = 0, int z = 0 ) { v[0] = x; v[1] = y; v[2] = z; }
	int &operator[]( int i ) { return v[i]; }
	int operator[]( int i ) const { return v[i]; }
	bool operator==( const Cell &o ) const { return v[0] == o.v[0] && v[1] == o.v[1] && v[2] == o.v[2]; }
	Cell Step( int dir ) const { Cell c = *this; c.v[dir / 2] += ( dir & 1 ) ? 1 : -1; return c; }
	bool Inside() const { return v[0] > 0 && v[1] > 0 && v[2] > 0 && v[0] < N - 1 && v[1] < N - 1 && v[2] < N - 1; }
	Vector Low() const { return Vector( v[0], v[1], v[2] ); }
};

struct Face
{
	Cell cell;
	int dir;
	bool operator==( const Face &o ) const { return cell == o.cell && dir == o.dir; }
};

Vector DirVector( int dir ) { Vector v( 0, 0, 0 ); v[dir / 2] = ( dir & 1 ) ? 1 : -1; return v; }

struct Item
{
	KeyValues *pKeys;
	Cell cell;
	QAngle angles;
	Vector local;
	int Surface() const
	{
		matrix3x4_t m;
		AngleMatrix( angles, m );
		int nBest = 0;
		for ( int d = 1; d < 6; d++ )
			if ( DotProduct( DirVector( d ), Vector( m[0][2], m[1][2], m[2][2] ) ) < DotProduct( DirVector( nBest ), Vector( m[0][2], m[1][2], m[2][2] ) ) )
				nBest = d;
		return nBest;
	}
	const char *Type() const { return pKeys->GetString( "Type" ); }
};

struct Link { int nFrom, nTo; CUtlString type; };
struct Snapshot { CUtlString text; Cell offset; };

class CPicture : public ITextureRegenerator
{
public:
	int w, h;
	CUtlVector< unsigned char > rgba;
	bool bLines = false;
	virtual void RegenerateTextureBits( ITexture *, IVTFTexture *pVTF, Rect_t * )
	{
		for ( int m = 0; m < pVTF->MipCount(); m++ )
		{
			int mw, mh, md;
			pVTF->ComputeMipLevelDimensions( m, &mw, &mh, &md );
			CPixelWriter writer;
			writer.SetPixelMemory( pVTF->Format(), pVTF->ImageData( 0, 0, m ), pVTF->RowSizeInBytes( m ) );
			const int sx = w / mw, sy = h / mh;
			const int nx = bLines ? MAX( 1, sx / 2 ) : sx, ny = bLines ? MAX( 1, sy / 2 ) : sy;
			for ( int y = 0; y < mh; y++ )
			{
				writer.Seek( 0, y );
				for ( int x = 0; x < mw; x++ )
				{
					int sum[4] = { 0, 0, 0, 0 };
					for ( int k = 0; k < nx * ny; k++ )
						for ( int c = 0; c < 4; c++ )
							sum[c] += rgba[( ( y * sy + k / nx ) * w + x * sx + k % nx ) * 4 + c];
					for ( int c = 0; c < 4; c++ )
						sum[c] /= nx * ny;
					writer.WritePixel( sum[0], sum[1], sum[2], sum[3] );
				}
			}
		}
	}
	virtual void Release() {}
	bool Load( const char *pName )
	{
		CUtlBuffer file;
		if ( !g_pFullFileSystem->ReadFile( CFmtStr( "materials/puzzlemaker/%s", pName ), "GAME", file ) )
			return false;
		// some of the pictures have a wrong gamma tag that makes libpng brighten them
		for ( int i = 0; i + 4 < file.TellMaxPut() && i < 256; i++ )
			if ( !memcmp( (char *)file.Base() + i, "gAMA", 4 ) )
				( (char *)file.Base() )[i + 1] = 'X';
		png_image image;
		memset( &image, 0, sizeof( image ) );
		image.version = PNG_IMAGE_VERSION;
		if ( !png_image_begin_read_from_memory( &image, file.Base(), file.TellMaxPut() ) )
			return false;
		image.format = PNG_FORMAT_RGBA;
		w = image.width;
		h = image.height;
		rgba.SetCount( PNG_IMAGE_SIZE( image ) );
		return png_image_finish_read( &image, NULL, rgba.Base(), 0, NULL ) != 0;
	}
};

struct Model
{
	IMesh *pMesh;
	Vector mins, maxs;
};

struct MeshData { CUtlVector< Vector > verts; CUtlVector< Vector2D > uvs; CUtlVector< unsigned short > indices; };
struct SubType { CUtlVector< CUtlString > models, textures; CUtlString name, image, tooltip; int col, row; KeyValues *pSounds = NULL; };
struct ItemType { CUtlString type; CUtlString subProperty; CUtlVector< SubType * > subs; KeyValues *pProperties; bool bNoFloor, bNoWall, bNoCeiling, bTakesSpace, bSends, bReceives; int nHandle; CUtlString facing; CUtlVector< Cell > embedded; };

// saves from before version 14 have a type for every kind of cube, button and gel
const char *const s_OldTypes[][2] = {
	{ "ITEM_CUBE_", "ITEM_CUBE" }, { "ITEM_BUTTON_WEIGHTED", "ITEM_BUTTON_FLOOR" }, { "ITEM_BUTTON_CUBE", "ITEM_BUTTON_FLOOR" },
	{ "ITEM_BUTTON_SPHERE", "ITEM_BUTTON_FLOOR" }, { "ITEM_PAINT_BOUNCE", "ITEM_PAINT_SPLAT" }, { "ITEM_PAINT_SPEED", "ITEM_PAINT_SPLAT" },
	{ "ITEM_PAINT_PORTAL", "ITEM_PAINT_SPLAT" }, { "ITEM_PAINT_WATER", "ITEM_PAINT_SPLAT" }, { "ITEM_GLASS", "ITEM_BARRIER" },
};

enum Action_t { DO_NONE, DO_NEW, DO_OPEN, DO_SAVE, DO_SAVE_AS, DO_COOP, DO_REBUILD, DO_VIEW, DO_EXIT, DO_UNDO, DO_REDO, DO_SELECT_ALL, DO_CONTROLS, DO_PAGE_HOME, DO_PAGE_HINTS, DO_PAGE_WIKI };
struct MenuItem { const char *pText, *pKey; Action_t action; };
const MenuItem s_File[] = { { "MainMenu_NewChamber", "Ctrl+N", DO_NEW }, { "MainMenu_OpenChamber", "Ctrl+O", DO_OPEN }, { "MainMenu_Save", "Ctrl+S", DO_SAVE },
	{ "MainMenu_SaveAs", "Ctrl+Shift+S", DO_SAVE_AS }, { "ContextMenu_coop_puzzle", "", DO_COOP }, { "MainMenu_Game_View", "Tab", DO_VIEW }, { "MainMenu_Rebuild_Button", "F9", DO_REBUILD }, { "MainMenu_Exit_Button", "", DO_EXIT } };
const MenuItem s_Edit[] = { { "MainMenu_Undo_Button", "Ctrl+Z", DO_UNDO }, { "MainMenu_Redo_Button", "Ctrl+Y", DO_REDO }, { "ContextMenu_select_all", "Ctrl+A", DO_SELECT_ALL } };
const MenuItem s_Help[] = { { "HelpMenu_Home", "", DO_PAGE_HOME }, { "HelpMenu_Hints", "", DO_PAGE_HINTS }, { "HelpMenu_Keys", "", DO_CONTROLS }, { "HelpMenu_Wiki", "", DO_PAGE_WIKI } };
const struct { const char *pText; int x; const MenuItem *pItems; int nItems; } s_Menus[] = {
	{ "MainMenu_File", 10, s_File, ARRAYSIZE( s_File ) }, { "MainMenu_Edit", 83, s_Edit, ARRAYSIZE( s_Edit ) }, { "MainMenu_Help", 160, s_Help, ARRAYSIZE( s_Help ) } };
const struct { const char *pPicture, *pText; Action_t action; } s_Tools[] = {
	{ "palette/toolbar_play.png", "Toolbar_Rebuild", DO_REBUILD }, { "palette/toolbar_undo.png", "Toolbar_Undo", DO_UNDO },
	{ "palette/toolbar_redo.png", "Toolbar_Redo", DO_REDO }, { "eye", "Toolbar_Play", DO_VIEW } };
const char *const s_Controls[][2] = {
	{ "Select walls", "Click, drag, Shift to add" }, { "Select a volume", "Drag from one wall to another" }, { "Resize a volume", "Drag a yellow corner" }, { "Pull and push, fill and void", "+ and -" }, { "Portalable on or off", "P" }, { "Invert portalable", "O" },
	{ "Turn an item", "Left and right" }, { "Copy an item", "Ctrl and drag" }, { "Connect an item", "K" }, { "Delete an item", "Delete" }, { "Turn the camera", "Middle drag, Q, E, R, F" }, { "Move the camera", "Right drag, A, D" },
	{ "Zoom", "Wheel, W, S" }, { "Center the camera", "Home" } };
const int MENU_WIDTH = 230, MENU_ROW = 26, PALETTE_WIDTH = 274;

enum { HANDLE_NONE, HANDLE_TURN, HANDLE_TURN_FREE, HANDLE_CENTER_OR_EDGE, HANDLE_SLIDE };
const char *const s_szExtent = "CONNECTION_BARRIER_ANCHOR_TO_EXTENT", *const s_szTarget = "CONNECTION_CATAPULT_TARGET";
const char *const s_szStandard = "CONNECTION_STANDARD", *const s_szPolarity = "CONNECTION_TBEAM_POLARITY";

const struct { const char *pName, *pLabel, *pPrefix; const char *pOptions[6]; } s_Options[] = {
	{ "StartEnabled", "start_enabled" }, { "StartDeployed", "start_deployed" }, { "StartReversed", "start_reversed" },
	{ "CubeType", "cube_type", "cube_type_", { "standard", "companion", "reflective", "sphere", "frankenturret" } },
	{ "AutoRespawn", "auto_respawn_cube" }, { "AutoDrop", "auto_drop_cube" },
	{ "PaintType", "paint_type", "paint_type_", { "bounce", "speed", "conversion", "water" } },
	{ "PaintFlowType", "paint_flow_type", "paint_flow_type_", { "light", "medium", "heavy", "drip", "bomb" } },
	{ "DropperEnabled", "dropper_enabled" }, { "AllowStreak", "allow_streak_paint" }, { "TimerDelay", "timer_delay" }, { "Portalable", "portalable" },
	{ "ButtonType", "button_type", "button_type_", { "weighted", "cube", "sphere" } },
	{ "AngledPanelType", "angled_panel_type", "angled_panel_type_", { "90", "60", "45", "30" } },
	{ "HazardType", "barrier_hazard_type", "hazard_type_", { "fizzler", "laserfield" } },
	{ "Oscillate", "rail_oscillate" }, { "StartActive", "rail_start_active" },
	{ "BarrierType", "barrier_type", "barrier_type_", { "glass", "grating" } }, { "StartLocked", "coop_exit_starts_locked" } };
const int TIMER_MIN = 3, TIMER_MAX = 30;

enum { CURSOR_ARROW, CURSOR_MOVE, CURSOR_MOVE_PRESS, CURSOR_COPY, CURSOR_CROSS, CURSOR_POINT, CURSOR_MAGNIFY, CURSOR_HAND, CURSOR_HAND_PRESS, CURSOR_ORBIT, CURSOR_ORBIT_PRESS, CURSOR_DIR, CURSOR_DIRS = 20 };
const struct { const char *pName; int x, y; } s_Cursors[] = { { "arrow", 4, 2 }, { "arrow_move", 12, 12 }, { "arrow_move_press", 12, 12 }, { "move_copy_press", 12, 18 },
	{ "arrow_cross", 12, 10 }, { "arrowhead_pointempty", 4, 2 }, { "magnify", 13, 12 }, { "hand_open", 20, 19 }, { "hand_closed", 20, 19 }, { "arrow_orbit", 4, 2 }, { "arrow_orbit_press", 4, 2 } };
const float s_flLimits[BUDGET_COUNT] = { 1750, 8192, 65536, 512 };
const int THUMB_WIDE = 555, THUMB_TALL = 312;

enum { ROW_LINE, ROW_TITLE, ROW_DO, ROW_PULL, ROW_PUSH, ROW_PORTALABLE, ROW_CONNECT, ROW_VISIBILITY, ROW_LINKS, ROW_OPTION, ROW_DELETE, ROW_BEAM, ROW_BEAM_POLARITY };
struct Row { CUtlString text; int nAction, nArg, nValue, nCheck; bool bMore, bOff; };
}

class CPuzzleMaker : public CNullPuzzleMaker
{
public:
	virtual bool IsOverLimits() override { return m_bActive && Budget() > 1; }
	virtual void PostInit( CPuzzleMakerFrame *pFrame ) override { m_pFrame = pFrame; pFrame->SetVisible( false ); }
	virtual void Shutdown() override { m_pFrame = NULL; }
	virtual void Show( bool bShow ) override
	{
		const bool bWas = m_bVisible;
		m_bVisible = bShow && m_bActive;
		m_nDrag = DRAG_NONE;
		if ( bWas != m_bVisible )
			Play( m_bVisible ? "OnEditorStartup" : "OnEditorExit" );
		if ( !m_pFrame )
			return;
		m_pFrame->SetVisible( m_bVisible );
		if ( !m_bVisible )
			engine->ClientCmd_Unrestricted( "unpause nomsg" );
		else
		{
			m_pFrame->InvalidateLayout();
			m_pFrame->RequestFocus();
		}
	}
	virtual bool IsVisible() override { return m_bVisible; }
	virtual bool ShouldRenderWorld() override { return !m_bVisible; }
	virtual void SetActive( bool bActive ) override
	{
		m_bActive = bActive;
		m_bCompileFailed = false;
		static ConVarRef puzzlemaker_active( "puzzlemaker_active" );
		puzzlemaker_active.SetValue( bActive );
		if ( !bActive )
			engine->ClientCmd_Unrestricted( "puzzlemaker_show 0" );
	}
	virtual bool GetActive() const override { return m_bActive; }
	virtual bool HasUnsavedChanges() override { return m_bActive && m_bUnsaved; }
	virtual bool HasErrors() override { return m_bActive && !CanBuild(); }
	virtual bool HasUncompiledChanges() override { return m_bActive && m_bUncompiled; }
	virtual bool RequestQuitGame( PuzzleMakerQuitReason_t reason ) override
	{
		if ( CanQuitGame() )
			return true;
		engine->ClientCmd_Unrestricted( CFmtStr( "puzzlemaker_quit %d", reason ) );
		return false;
	}
	virtual bool CanQuitGame() override { return !HasUnsavedChanges(); }
	virtual void QuitGame() override { m_bUnsaved = false; engine->ClientCmd_Unrestricted( "quit" ); }
	virtual const PuzzleFilesInfo_t &GetPuzzleInfo() const override { return m_Info; }
	virtual void SetPuzzleInfo( const PuzzleFilesInfo_t &info ) override { m_Info = info; }
	virtual void TakeScreenshotAsync( void ( *pCallback )( const char * ), bool, bool ) override
	{
		m_pShotCallback = pCallback;
		m_bShoot = true;
	}

	virtual bool IsInCoopSession() override { return engine->GetMaxClients() > 1; }
	virtual bool IsCompiling() override { return m_nCompile[COMPILE_STEP] != PUZZLE_COMPILE_NONE; }
	virtual void CancelCompile() override
	{
		if ( IsCompiling() )
			WasmMapCompile_Cancel();
		V_memset( m_nCompile, 0, sizeof( m_nCompile ) );
	}
	virtual void CompilePuzzle() override
	{
		CancelCompile();
		m_bCompileFailed = false;
		m_flCompileStart = Plat_FloatTime();
		CUtlString text;
		Cell lo;
		Save( text, lo );
		CUtlString dir = PuzzleDir();
		CUtlBuffer save( text.Get(), text.Length(), CUtlBuffer::READ_ONLY );
		g_pFullFileSystem->WriteFile( CFmtStr( "%s%cautosave.p2c", dir.Get(), CORRECT_PATH_SEPARATOR ), "DEFAULT_WRITE_PATH", save );
		m_Vmf.Purge();
		if ( !Export( text.Get(), m_Vmf ) )
		{
			m_bCompileFailed = true;
			m_strWhy = ChamberExportError();
			if ( m_strWhy.IsEmpty() )
				m_strWhy = "The chamber could not be read.";
			Warning( "chamber export: %s\n", m_strWhy.Get() );
			return;
		}
		m_nCompile[COMPILE_STEP] = PUZZLE_COMPILE_VBSP;
		WasmMapCompile_Start( m_Vmf.Base(), m_Vmf.TellPut(), "preview", "/portal2/maps/puzzlemaker/preview.bsp", m_nCompile, m_szToolError, sizeof( m_szToolError ) );
	}
	void ToolFailed( int nStep )
	{
		static const char *const s_Doing[] = { "", "", "building the walls", "working out what can be seen from where", "calculating the lighting" };
		const char *pAdvice = "Undo your last changes and try again.";
		if ( V_stristr( m_szToolError, "exceed" ) || V_stristr( m_szToolError, "MAX_" ) || V_stristr( m_szToolError, "overflow" ) || V_stristr( m_szToolError, "too many" ) )
			pAdvice = "The chamber is too big or too detailed. Remove some items, or make it smaller.";
		else if ( V_stristr( m_szToolError, "memory" ) )
			pAdvice = "The browser ran out of memory. Close other tabs, or make the chamber smaller.";
		m_strWhy = CFmtStr( "Building stopped while %s.\n\n%s\n\n%s", s_Doing[nStep], m_szToolError, pAdvice ).Access();
	}
	const char *CompileError() const { return m_strWhy.Get(); }
	const char *ErrorList()
	{
		static CUtlString s_strList;
		s_strList = "Fix these before building:\n";
		int nFirst = -1;
		CUtlVector< CUtlString > lines;
		CUtlVector< int > counts;
		FOR_EACH_VEC( m_Items, i )
		{
			const char ch = Problem( i );
			if ( !StopsBuild( ch ) )
				continue;
			if ( nFirst < 0 )
				nFirst = i;
			char szName[128], szWhat[256];
			g_pVGuiLocalize->ConvertUnicodeToANSI( ItemName( i ), szName, sizeof( szName ) );
			g_pVGuiLocalize->ConvertUnicodeToANSI( Localize( CFmtStr( "VerboseWarn_%c", ch ) ), szWhat, sizeof( szWhat ) );
			const CUtlString line = CFmtStr( "%s: %s", szName, szWhat ).Access();
			int n = lines.Find( line );
			if ( n == lines.InvalidIndex() )
			{
				n = lines.AddToTail( line );
				counts.AddToTail( 0 );
			}
			counts[n]++;
		}
		for ( int i = 0; i < MIN( lines.Count(), 3 ); i++ )
			s_strList += counts[i] > 1 ? CFmtStr( "\n%d x %s", counts[i], lines[i].Get() ) : CFmtStr( "\n%s", lines[i].Get() );
		if ( lines.Count() > 3 )
			s_strList += CFmtStr( "\n...and %d more", lines.Count() - 3 );
		if ( nFirst >= 0 )
		{
			ClearSelection();
			m_nItem = nFirst;
		}
		return s_strList.Get();
	}
	const char *LimitList()
	{
		static CUtlString s_strList;
		static const char *const s_Names[] = { "game objects", "wall pieces", "wall sides", "lines and signs" };
		s_strList = "This chamber is too big to build. Remove some items, or make it smaller.\n";
		Budget();
		for ( int i = 0; i < BUDGET_COUNT; i++ )
			if ( m_nBudget[i] > s_flLimits[i] )
				s_strList += CFmtStr( "\n%d of %d %s used", m_nBudget[i], (int)s_flLimits[i], s_Names[i] );
		return s_strList.Get();
	}
	virtual void ExportPuzzle_Dev( const char *pName ) override
	{
		CUtlString text;
		Cell lo;
		CUtlBuffer vmf;
		Save( text, lo );
		if ( !Export( text.Get(), vmf ) )
			return;
		for ( char *p = (char *)vmf.Base(); ( p = (char *)V_strnistr( p, "$no_player_start 0", (char *)vmf.Base() + vmf.TellPut() - p ) ) != NULL; )
		{
			p += V_strlen( "$no_player_start 0" );
			p[-1] = '1';
		}
		g_pFullFileSystem->WriteFile( CFmtStr( "%s.vmf", pName ), "DEFAULT_WRITE_PATH", vmf );
	}
	virtual float GetCurrentCompileProgress( int *pnError, CUtlString *pProcess, PuzzleCompileSteps *peStep ) override
	{
		static const char *const s_Names[] = { "", "", "VBSP", "VVIS", "VRAD" };
		static const float s_flUsualOutput[] = { 1, 1, 1300, 650, 7100 };
		const int nStep = m_nCompile[COMPILE_STEP];
		if ( peStep )
			*peStep = (PuzzleCompileSteps)nStep;
		if ( pnError )
			*pnError = m_nCompile[COMPILE_ERROR];
		if ( pProcess )
			*pProcess = s_Names[nStep];
		if ( m_bCompileFailed || m_nCompile[COMPILE_ERROR] )
		{
			if ( !m_bCompileFailed )
				ToolFailed( nStep );
			m_bCompileFailed = false;
			V_memset( m_nCompile, 0, sizeof( m_nCompile ) );
			return -1;
		}
		const float flDone = m_nCompile[COMPILE_PRINTED] / s_flUsualOutput[nStep];
		return flDone / ( flDone + 0.2f );
	}

	virtual void NewPuzzle( bool ) override
	{
		Clear();
		m_Info = PuzzleFilesInfo_t();
		m_Info.m_uTimeStamp_Created = m_Info.m_uTimeStamp_Modified = time( NULL );
		m_Info.m_uFileID = 0;
		m_Info.m_bIsCoop = false;
		m_Info.m_strScreenshotFileName = "puzzles/newchamber.jpg";
		const Cell size( 8, 6, 4 );
		for ( int x = 0; x < size[0]; x++ )
			for ( int y = 0; y < size[1]; y++ )
				for ( int z = 0; z < size[2]; z++ )
					m_Open[HOME + x][HOME + y][HOME + z] = true;
		CUtlVector< Face > faces;
		AllFaces( faces );
		FOR_EACH_VEC( faces, i )
		{
			const int x = faces[i].cell[0] - HOME, y = faces[i].cell[1] - HOME, z = faces[i].cell[2] - HOME;
			const bool bEntry = x < 3 && y < 3 && z < 3, bExit = x > 4 && y > 4 && z < 2;
			White( faces[i] ) = !bEntry && !bExit && faces[i].dir != 5;
		}
		AddItem( "ITEM_ENTRY_DOOR", Cell( HOME + 1, HOME, HOME ), QAngle( -90, -90, 0 ), false );
		KeyValues *pExit = AddItem( "ITEM_EXIT_DOOR", Cell( HOME + 6, HOME + 5, HOME ), QAngle( -90, 90, 0 ), false );
		pExit->SetString( "ITEM_PROPERTY_CONNECTION_COUNT", "0" );
		pExit->SetString( "ITEM_PROPERTY_START_OPEN", "1" );
		AddItem( "ITEM_OBSERVATION_ROOM", Cell( HOME + 7, HOME + 2, HOME + 3 ), QAngle( -90, 0, 0 ), false );
		PickDoors();
		ResetView();
	}

	virtual void LoadPuzzle( const char *pName ) override
	{
		CUtlBuffer file( 0, 0, CUtlBuffer::TEXT_BUFFER );
		if ( !g_pFullFileSystem->ReadFile( pName, "MOD", file ) && !g_pFullFileSystem->ReadFile( pName, "GAME", file ) )
		{
			Warning( "chamber editor: could not read %s\n", pName );
			NewPuzzle( false );
			return;
		}
		file.PutChar( 0 );
		Clear();
		if ( !Parse( (const char *)file.Base(), Cell( HOME, HOME, HOME ), true ) )
		{
			Warning( "chamber editor: %s is not a chamber\n", pName );
			NewPuzzle( false );
			return;
		}
		m_Info.m_strPuzzleFileName = pName;
		m_strSavedTitle = m_Info.m_strPuzzleTitle;
		m_Info.m_strScreenshotFileName = PictureOf( pName );
		if ( !g_pFullFileSystem->FileExists( m_Info.m_strScreenshotFileName, "MOD" ) )
			m_Info.m_strScreenshotFileName = "puzzles/newchamber.jpg";
		ResetView();
	}

	virtual void SavePuzzle( bool bNewName ) override
	{
		if ( m_Info.m_strPuzzleFileName.IsEmpty() || ( bNewName && m_strSavedTitle != m_Info.m_strPuzzleTitle ) )
		{
			CUtlString dir = PuzzleDir();
			m_Info.m_strPuzzleFileName = CFmtStr( "%s%c%llx.p2c", dir.Get(), CORRECT_PATH_SEPARATOR, (unsigned long long)time( NULL ) ).Access();
		}
		Write( m_Info.m_strPuzzleFileName );
	}
	virtual void LoadPuzzle_Dev( const char *pName ) override { LoadPuzzle( CFmtStr( "puzzles/%s.p2c", pName ) ); }
	virtual void SavePuzzle_Dev( const char *pName ) override
	{
		g_pFullFileSystem->CreateDirHierarchy( "puzzles", "DEFAULT_WRITE_PATH" );
		Write( CFmtStr( "puzzles/%s.p2c", pName ) );
	}

	virtual bool FrameUpdate( bool ) override
	{
		if ( m_nCompile[COMPILE_DONE] && !m_nCompile[COMPILE_ERROR] )
			CompileDone();
		if ( !m_bVisible || enginevgui->IsGameUIVisible() )
			SetCursor( -1 );
		if ( !m_bVisible )
			return false;
		if ( engine->IsInGame() && !engine->IsPaused() && C_BasePlayer::GetLocalPlayer() )
			engine->ClientCmd_Unrestricted( "setpause nomsg" );
		LoadTypes();
		vgui::surface()->GetScreenSize( m_nWide, m_nTall );
		UpdateScale();
		const float dt = clamp( gpGlobals->absoluteframetime, 0.0f, 0.1f );
		if ( !Ctrl() && !enginevgui->IsGameUIVisible() )
		{
			Vector forward, right, up;
			AngleVectors( m_View, &forward, &right, &up );
			m_Target += right * ( ( Down( KEY_D ) - Down( KEY_A ) ) * dt * m_flDistance * 0.5f );
			m_flDistance *= 1.0f + ( Down( KEY_S ) - Down( KEY_W ) ) * dt;
			m_View.y += ( Down( KEY_Q ) - Down( KEY_E ) ) * dt * 90;
			m_View.x += ( Down( KEY_R ) - Down( KEY_F ) ) * dt * 60;
			ClampView();
		}
		return true;
	}

	virtual void RenderPuzzleMaker( FlashlightState_t *, CTextureReference *, CTextureReference *, VMatrix * ) override
	{
		CMatRenderContextPtr ctx( materials );
		ctx->ClearColor3ub( 206, 208, 207 );
		ctx->ClearBuffers( true, true, true );
		ctx->OverrideDepthEnable( false, false );

		BeginView( ctx );

		CUtlVector< Face > faces;
		AllFaces( faces );
		const Vector eye = Eye();
		Face hover;
		const bool bFree = m_nDrag == DRAG_NONE && !OverPanel( m_nX, m_nY );
		m_nHoverItem = bFree && m_nPlaceType < 0 && m_nConnect < 0 ? PickItem( m_nX, m_nY ) : -1;
		const float flBright = bFree && m_nHoverItem < 0 && PickFace( m_nX, m_nY, hover ) && m_Selection.Find( hover ) != m_Selection.InvalidIndex() ? 1.15f : 1.1f;
		Cell lo, hi;
		Bounds( lo, hi );
		DrawShadow( ctx, eye );
		static const char *const s_Tiles[] = { "grid0.png", "grid1.png", "grid2.png", "grid3.png", "grid0b.png", "grid1b.png", "grid3b.png" };
		for ( int t = 0; t < ARRAYSIZE( s_Tiles ); t++ )
		{
			BeginQuads( ctx, Picture( s_Tiles[t] ) );
			FOR_EACH_VEC( faces, i )
			{
				if ( Tile( faces[i] ) != t || !Seen( faces[i], eye ) )
					continue;
				const int n = m_Selection.Find( faces[i] );
				Vector tint = faces[i] == m_First ? Vector( 211, 189, 119 ) * 1.05f : Vector( 234, 223, 148 ) * flBright;
				DrawFace( faces[i], n == m_Selection.InvalidIndex() ? NULL : &tint, lo[2], hi[2] );
			}
			EndQuads();
		}

		BeginQuads( ctx, Blank() );
		FOR_EACH_VEC( faces, i )
			if ( Seen( faces[i], eye ) )
				Rim( faces[i], eye );
		EndQuads();

		FOR_EACH_VEC( m_Items, i )
			DrawItem( ctx, i );
		FOR_EACH_VEC( m_Items, i )
			DrawParts( ctx, i );
		DrawGoo( ctx );
		DrawMarks( ctx );
		if ( m_nItem >= 0 )
			DrawHandles( ctx );
		if ( m_bVolume )
			DrawCorners( ctx );

		BeginQuads( ctx, Faded() );
		if ( !m_bVolume )
			FOR_EACH_VEC( m_Selection, i )
				if ( Seen( m_Selection[i], eye ) )
					SelectionEdge( m_Selection[i], eye );
		FOR_EACH_VEC( faces, i )
			if ( !Seen( faces[i], eye ) )
				Dashes( faces[i], eye );
		if ( m_bVolume )
			for ( int i = 0; i < 24; i++ )
			{
				Vector a, b;
				VolumeEdge( i % 12, a, b );
				Vector across = CrossProduct( b - a, a - eye );
				VectorNormalize( across );
				across *= ( a - eye ).Length() * tan( DEG2RAD( 10.0f ) ) / ( i < 12 ? 130 : 220 );
				Quad( a - across, b - across, b + across, a + across, i < 12 ? Vector( 0, 0, 0 ) : Vector( 1.0f, 0.894f, 0.267f ), i < 12 ? 0.4f : 0.85f );
			}
		EndQuads();

		EndView( ctx );
		ctx->OverrideDepthEnable( false, true );
		if ( m_bShoot )
			Shoot( ctx );
	}

	virtual void RenderPuzzleMakerGlow() override
	{
		CMatRenderContextPtr ctx( materials );
		BeginView( ctx );
		m_bGlow = true;
		FOR_EACH_VEC( m_Items, i )
			if ( Glows( i ) )
			{
				DrawItem( ctx, i );
				DrawParts( ctx, i );
			}
		m_bGlow = false;
		EndView( ctx );
	}

	virtual bool CanShowInGameMenu() override
	{
		if ( m_nPlaceType < 0 && m_nMenu < 0 && !m_bControls && !m_Rows.Count() && m_nConnect < 0 )
			return true;
		m_nPlaceType = m_nMenu = m_nConnect = -1;
		m_Rows.RemoveAll();
		m_bControls = false;
		return false;
	}
	virtual void RenderPuzzleMakerUI( int x0, int y0 ) override
	{
		m_nX0 = x0;
		m_nY0 = y0;
		const float w = m_nWide / m_flScale, h = m_nTall / m_flScale, cx = w / 2, cy = h / 2;
		const float mx = m_nX / m_flScale, my = m_nY / m_flScale;
		const Color frame( 194, 197, 196, 255 ), dark( 170, 172, 171, 255 ), panel( 245, 245, 245, 255 ), text( 126, 128, 127, 255 );

		Poly( frame, { { 1, 0 }, { 258, 0 }, { 223, 34 }, { 1, 34 } } );
		Box( frame, 1, 0, w, 5 );
		Poly( frame, { { cx - 115, 0 }, { cx + 118, 0 }, { cx + 85, 32 }, { cx - 83, 32 } } );
		Poly( frame, { { w - 349, 0 }, { w, 0 }, { w, 18 }, { w - 331, 18 } } );
		Poly( frame, { { w - 17, 0 }, { w, 0 }, { w, cy - 121 }, { w - 17, cy - 138 } } );
		Poly( frame, { { w, cy - 106 }, { w, cy + 106 }, { w - 12, cy + 94 }, { w - 12, cy - 94 } } );
		Poly( frame, { { w - 17, cy + 138 }, { w, cy + 121 }, { w, h }, { w - 17, h } } );
		Poly( frame, { { w - 349, h }, { w - 331, h - 18 }, { w, h - 18 }, { w, h } } );
		Box( frame, 1, h - 5, w, h );
		Box( frame, 1, 0, 6, h );
		Icon( "palette/menu_rounded_edge.png", 6, 34, 10, 10, frame );
		Icon( "palette/mainmenu.png", 11, 38, 192, 48, Color( 186, 188, 187, 255 ) );

		for ( int i = 0; i < ARRAYSIZE( s_Menus ); i++ )
			Label( m_hMenuFont, Localize( s_Menus[i].pText ), s_Menus[i].x, 17, m_nMenu == i || ( m_nMenu < 0 && MenuTitleAt( mx, my ) == i ) ? Color( 60, 62, 61, 255 ) : text );
		const wchar_t *pTip = DrawProblems();
		const float flBudget = Budget();
		if ( flBudget > 0.7f )
		{
			Icon( flBudget > 1 ? "palette/budget_error.png" : "palette/budget_warning.png", cx + 126, 6, 24, 24, Color( 255, 255, 255, 255 ) );
			if ( fabs( mx - cx - 138 ) < 14 && my < 32 )
			{
				static const char *const s_Parts[] = { "Edicts", "Brushes", "Brushes", "Overlays" };
				for ( int i = BUDGET_COUNT - 1; i >= 0; i-- )
					if ( m_nBudget[i] / s_flLimits[i] == flBudget )
						pTip = Localize( CFmtStr( "Budget_%s_%s", flBudget > 1 ? "Error" : "Warning", s_Parts[i] ) );
			}
		}
		Feedback( mx, my );
		for ( int i = 0; i < ARRAYSIZE( s_Tools ); i++ )
		{
			const bool bOver = ToolAt( mx, my ) == i;
			Icon( s_Tools[i].pPicture, cx - 82 + i * 45, 0, 32, 32, Color( 255, 255, 255, bOver ? 255 : 150 ) );
			if ( bOver )
				pTip = Localize( s_Tools[i].pText );
		}

		const float top = PaletteTop(), x = 20 + m_flSlide, bottom = top + 515;
		Poly( dark, { { m_flSlide + 1, top - 17 }, { x, top }, { x, bottom }, { m_flSlide + 1, bottom + 19 } } );
		Box( dark, x, bottom, x + 251, bottom + 4 );
		Box( dark, x + 255, top, x + 264, bottom );
		for ( int i = 0; i < 2; i++ )
			Box( Color( 255, 255, 255, 255 ), x + 256 + i * 3, cy - 15, x + 257 + i * 3, cy + 15 );
		const Color edge( 83, 84, 84, 255 );
		Box( edge, x, top - 26, x + 66, top + 1 );
		Box( edge, x, top, x + 255, bottom );
		Box( panel, x + 1, top + 1, x + 254, bottom - 1 );
		Box( panel, x + 1, top - 25, x + 65, top + 2 );
		Label( m_hSmallFont, Localize( "Palette_tab_items" ), x + 10, top - 12, Color( 0, 0, 0, 255 ) );
		Box( Color( 218, 220, 220, 255 ), x + 6, top + 6, x + 249, top + 493 );
		const int nOver = PaletteAt( mx, my );
		FOR_EACH_VEC( m_Types, t )
			FOR_EACH_VEC( m_Types[t]->subs, u )
			{
				const SubType *p = m_Types[t]->subs[u];
				if ( p->image.IsEmpty() )
					continue;
				const float ix = x + 6 + p->col * 61, iy = top + 6 + p->row * 61;
				Icon( p->image, ix, iy, 60, 60, Color( 255, 255, 255, 255 ) );
				if ( nOver == t * 100 + u && !p->tooltip.IsEmpty() )
					pTip = g_pVGuiLocalize->Find( p->tooltip );
				if ( nOver == t * 100 + u || ( m_nPlaceType == t && m_nPlaceSub == u ) )
					Outline( Color( 255, 160, 40, 255 ), ix, iy, ix + 60, iy + 60, 2 );
			}

		if ( m_nPlaceType >= 0 && !OverPanel( m_nX, m_nY ) )
			Icon( m_Types[m_nPlaceType]->subs[m_nPlaceSub]->image, mx + 14, my + 14, 40, 40, Color( 255, 255, 255, 220 ) );
		if ( m_nMenu >= 0 )
		{
			const float bx = s_Menus[m_nMenu].x - 4, by = 34;
			const int nRows = s_Menus[m_nMenu].nItems, nRow = MenuRowAt( mx, my );
			Window( bx, by, bx + MENU_WIDTH, by + nRows * MENU_ROW + 8 );
			for ( int i = 0; i < nRows; i++ )
			{
				const MenuItem &item = s_Menus[m_nMenu].pItems[i];
				const float cyRow = by + 4 + ( i + 0.5f ) * MENU_ROW;
				const bool bOn = ( item.action != DO_UNDO || m_Undo.Count() ) && ( item.action != DO_REDO || m_Redo.Count() );
				if ( i == nRow && bOn )
					Box( Color( 218, 221, 220, 255 ), bx + 1, cyRow - MENU_ROW / 2, bx + MENU_WIDTH - 1, cyRow + MENU_ROW / 2 );
				const Color c = bOn ? Color( 20, 20, 20, 255 ) : Color( 170, 172, 171, 255 );
				Label( m_hSmallFont, Localize( item.pText ), bx + 30, cyRow, c );
				if ( item.action == DO_COOP )
					Icon( m_Info.m_bIsCoop ? "palette/checkbox_checked.png" : "palette/checkbox_unchecked.png", bx + 8, cyRow - 8, 16, 16, Color( 255, 255, 255, 255 ) );
				if ( item.action == DO_VIEW || item.action == DO_EXIT )
					Box( Color( 205, 207, 206, 255 ), bx + 8, cyRow - MENU_ROW / 2, bx + MENU_WIDTH - 8, cyRow - MENU_ROW / 2 + 1 );
				Label( m_hSmallFont, Wide( item.pKey ), bx + MENU_WIDTH - 12, cyRow, text, 1 );
			}
			pTip = NULL;
		}
		if ( m_bControls )
		{
			const float bx = cx - 220, by = cy - 160;
			Window( bx, by, bx + 440, by + 60 + ARRAYSIZE( s_Controls ) * 25 );
			Label( m_hMenuFont, L"Controls", bx + 20, by + 26, text );
			for ( int i = 0; i < ARRAYSIZE( s_Controls ); i++ )
			{
				Label( m_hSmallFont, Wide( s_Controls[i][0] ), bx + 20, by + 60 + i * 25, Color( 20, 20, 20, 255 ) );
				Label( m_hSmallFont, Wide( s_Controls[i][1] ), bx + 420, by + 60 + i * 25, text, 1 );
			}
			pTip = NULL;
		}
		if ( m_Rows.Count() )
		{
			DrawMenu();
			pTip = NULL;
		}
		if ( m_nConnect >= 0 )
			Label( m_hMediumFont, L"Click the item to connect to", cx, h - 40, Color( 60, 62, 61, 255 ), 0.5f );
		if ( pTip )
		{
			int tw, th;
			vgui::surface()->GetTextSize( m_hSmallFont, pTip, tw, th );
			const float half = tw / m_flScale / 2 + 8, tx = clamp( mx + 12, 4.0f, w - half * 2 - 4 ), ty = my + 22;
			Window( tx, ty, tx + half * 2, ty + 24 );
			Label( m_hSmallFont, pTip, tx + 8, ty + 12, Color( 20, 20, 20, 255 ) );
		}
		if ( m_flNoteUntil > Plat_FloatTime() )
			Label( m_hMediumFont, Wide( m_szNote ), cx, h - 40, Color( 60, 62, 61, 255 ), 0.5f );
	}

	virtual void OnCursorMoved( int x, int y ) override
	{
		const int dx = x - m_nX, dy = y - m_nY;
		m_nX = x;
		m_nY = y;
		if ( m_nDrag == DRAG_TURN )
		{
			m_View.y -= dx * 0.3f;
			m_View.x += dy * 0.3f;
			ClampView();
		}
		else if ( m_nDrag == DRAG_PAN )
		{
			Vector forward, right, up;
			AngleVectors( m_View, &forward, &right, &up );
			const float flScale = 2 * m_flDistance * tan( DEG2RAD( FovX() / 2 ) ) / m_nWide;
			m_Target += ( up * dy - right * dx ) * flScale;
		}
		else if ( m_nDrag == DRAG_PUSH )
			DragPush();
		else if ( m_nDrag == DRAG_CORNER )
			DragCorner();
		else if ( m_nDrag >= DRAG_ITEM )
			DragItem();
		else if ( m_nDrag == DRAG_SELECT )
		{
			Face f;
			if ( PickFace( x, y, f ) )
				SelectBetween( m_First, f );
		}
	}

	virtual void OnMouseReleased( ButtonCode_t code ) override
	{
		const bool bStill = abs( m_nX - m_nPressX ) + abs( m_nY - m_nPressY ) < 6;
		const int nDrag = m_nDrag;
		m_nDrag = DRAG_NONE;
		if ( code == MOUSE_RIGHT && nDrag == DRAG_PAN && bStill )
			OpenMenu();
		Face f;
		if ( code == MOUSE_LEFT && m_nPlaceType >= 0 && !bStill && !OverPanel( m_nX, m_nY ) && PickFace( m_nX, m_nY, f ) )
			Place( f );
	}
	virtual void OnMouseDoublePressed( ButtonCode_t code ) override
	{
		Face f;
		const bool bWall = code == MOUSE_LEFT && m_nPlaceType < 0 && m_nConnect < 0 && !OverPanel( m_nX, m_nY ) && PickItem( m_nX, m_nY ) < 0 && PickFace( m_nX, m_nY, f );
		if ( !bWall )
		{
			OnMousePressed( code );
			return;
		}
		m_nItem = -1;
		ClearSelection();
		m_First = f;
		m_Selection.AddToTail( f );
		for ( int i = 0; i < m_Selection.Count(); i++ )
			for ( int d = 0; d < 6; d++ )
			{
				Face next = m_Selection[i];
				next.cell = next.cell.Step( d );
				if ( d / 2 != f.dir / 2 && IsOpen( next.cell ) && !IsOpen( next.cell.Step( f.dir ) ) && m_Selection.Find( next ) == m_Selection.InvalidIndex() )
					m_Selection.AddToTail( next );
			}
		Play( "TileDoubleClick" );
	}
	virtual void OnMousePressed( ButtonCode_t code ) override
	{
		if ( code == MOUSE_WHEEL_UP || code == MOUSE_WHEEL_DOWN )
		{
			m_flDistance *= code == MOUSE_WHEEL_UP ? 0.9f : 1.1f;
			ClampView();
			return;
		}
		if ( code == MOUSE_MIDDLE )
		{
			m_nDrag = DRAG_TURN;
			return;
		}
		m_nPressX = m_nX;
		m_nPressY = m_nY;
		if ( m_Rows.Count() )
		{
			if ( code == MOUSE_LEFT || code == MOUSE_RIGHT )
				ClickMenu( code == MOUSE_LEFT );
			if ( code == MOUSE_LEFT )
				return;
		}
		if ( code == MOUSE_RIGHT )
		{
			m_nPlaceType = m_nConnect = -1;
			m_nDrag = DRAG_PAN;
			return;
		}
		if ( code != MOUSE_LEFT )
			return;
		const float mx = m_nX / m_flScale, my = m_nY / m_flScale;
		if ( m_bControls )
		{
			m_bControls = false;
			return;
		}
		const int nTitle = MenuTitleAt( mx, my );
		if ( m_nMenu >= 0 || nTitle >= 0 )
		{
			const int nRow = MenuRowAt( mx, my );
			const Action_t action = nRow < 0 ? DO_NONE : s_Menus[m_nMenu].pItems[nRow].action;
			m_nMenu = nTitle == m_nMenu ? -1 : nTitle;
			Do( action );
			return;
		}
		if ( ToolAt( mx, my ) >= 0 )
		{
			Do( s_Tools[ToolAt( mx, my )].action );
			return;
		}
		if ( OverPanel( m_nX, m_nY ) )
		{
			if ( mx > PALETTE_WIDTH + m_flSlide && OverPalette( mx, my ) )
			{
				m_bPinned = !m_bPinned;
				Play( m_bPinned ? "RaisePanel" : "LowerPanel" );
			}
			const int nHit = PaletteAt( mx, my );
			m_nPlaceType = nHit >= 0 ? nHit / 100 : -1;
			m_nPlaceSub = nHit >= 0 ? nHit % 100 : 0;
			return;
		}
		Face f;
		const bool bFace = PickFace( m_nX, m_nY, f );
		if ( m_nPlaceType >= 0 )
		{
			if ( bFace )
				Place( f );
			return;
		}
		if ( m_nConnect >= 0 )
		{
			const int nOther = PickItem( m_nX, m_nY );
			if ( nOther >= 0 && nOther != m_nConnect )
				Connect( m_nConnect, nOther );
			m_nConnect = -1;
			return;
		}
		m_bMoved = false;
		if ( m_nItem >= 0 && PickHandle() )
			return;
		m_nCorner = PickCorner();
		if ( m_nCorner >= 0 )
		{
			m_nDrag = DRAG_CORNER;
			m_vecGrab = CornerAt( m_nCorner );
			m_CornerFrom = m_nCorner ? m_VolumeHigh : m_VolumeLow;
			m_nGrabDir = -1;
			m_nPushed = 0;
			return;
		}
		if ( GrabWall() )
		{
			m_nDrag = DRAG_PUSH;
			m_nPushed = 0;
			if ( m_bVolume )
				Keep( m_Base );
			return;
		}
		m_nItem = PickItem( m_nX, m_nY );
		const bool bAdd = Down( KEY_LSHIFT ) || Down( KEY_RSHIFT );
		if ( m_nItem >= 0 || !bAdd )
			ClearSelection();
		if ( m_nItem >= 0 )
		{
			m_nDrag = DRAG_ITEM;
			return;
		}
		if ( !bFace )
		{
			m_nDrag = DRAG_TURN;
			return;
		}
		if ( !m_Selection.FindAndRemove( f ) )
			m_Selection.AddToTail( f );
		m_Kept = m_Selection;
		m_First = f;
		m_nDrag = DRAG_SELECT;
		Play( "tilepick" );
	}

	virtual void OnKeyCodeTyped( ButtonCode_t code ) override
	{
		if ( Ctrl() )
		{
			const bool bShift = Down( KEY_LSHIFT ) || Down( KEY_RSHIFT );
			switch ( code )
			{
			case KEY_Z: Do( bShift ? DO_REDO : DO_UNDO ); break;
			case KEY_Y: Do( DO_REDO ); break;
			case KEY_A: Do( DO_SELECT_ALL ); break;
			case KEY_S: Do( bShift ? DO_SAVE_AS : DO_SAVE ); break;
			case KEY_N: Do( DO_NEW ); break;
			case KEY_O: Do( DO_OPEN ); break;
			}
			return;
		}
		switch ( code )
		{
		case KEY_TAB: Do( DO_VIEW ); break;
		case KEY_F9: Do( DO_REBUILD ); break;
		case KEY_HOME: ResetView(); break;
		case KEY_P:
		case KEY_O:
			if ( m_Selection.Count() )
			{
				Remember();
				bool bAnyBlack = false;
				FOR_EACH_VEC( m_Selection, i )
					bAnyBlack |= !White( m_Selection[i] );
				FOR_EACH_VEC( m_Selection, i )
					White( m_Selection[i] ) = code == KEY_O ? !White( m_Selection[i] ) : bAnyBlack;
			}
			break;
		case KEY_EQUAL: case KEY_PAD_PLUS: Push( true ); break;
		case KEY_MINUS: case KEY_PAD_MINUS: Push( false ); break;
		case KEY_LEFT: Turn( 1 ); break;
		case KEY_RIGHT: Turn( -1 ); break;
		case KEY_K: m_nConnect = CanConnect( m_nItem ) ? m_nItem : -1; break;
		case KEY_DELETE:
		case KEY_BACKSPACE: DeleteSelected(); break;
		}
	}

private:
	enum { DRAG_NONE, DRAG_TURN, DRAG_PAN, DRAG_SELECT, DRAG_ITEM, DRAG_EXTENT, DRAG_GRIP, DRAG_PEAK, DRAG_PUSH, DRAG_CORNER };
	CPuzzleMakerFrame *m_pFrame = NULL;
	void ( *m_pShotCallback )( const char * ) = NULL;
	bool m_bShoot = false, m_bBudgetOld = true, m_bGlow = false;
	struct HitTest { Vector eye, dir; float flBest; bool bHit; } *m_pHit = NULL;
	CUtlBuffer m_Shot;
	CUtlString m_strShotFor;
	int m_nBudget[BUDGET_COUNT] = {};
	int m_nCursor = -1, m_nHeard = -1, m_nHovered = -1, m_nHoverItem = -1, m_nPushed = 0;
	bool m_bPrecached = false;
	Vector m_vecGrab;
	int m_nGrabDir = 0;
	PuzzleFilesInfo_t m_Info;
	CUtlString m_strSavedTitle;
	bool m_bVisible = false, m_bActive = false, m_bUnsaved = false, m_bCompileFailed = false, m_bUncompiled = true;
	enum { COMPILE_STEP, COMPILE_PRINTED, COMPILE_ERROR, COMPILE_DONE, COMPILE_FIELDS };
	int m_nCompile[COMPILE_FIELDS] = {};	// written by the browser's main thread
	char m_szToolError[256] = "";
	CUtlString m_strWhy;
	double m_flCompileStart = 0;
	float m_flCompileTime = 0;
	CUtlBuffer m_Vmf;
	bool m_Open[N][N][N];
	bool m_White[N][N][N][3];
	CUtlVector< Item > m_Items;
	CUtlVector< Link > m_Links;
	CUtlVector< Snapshot > m_Undo, m_Redo;
	CUtlVector< Face > m_Selection, m_Kept;
	bool m_bVolume = false;
	Cell m_VolumeLow, m_VolumeHigh;
	Cell m_CornerFrom;
	int m_nCorner = -1;
	struct Room { bool open[N][N][N], white[N][N][N][3]; CUtlVector< Cell > cells; CUtlVector< int > lengths; Cell low, high; };
	Room m_Base;
	Face m_First;
	int m_nItem = -1, m_nPlaceType = -1, m_nPlaceSub = 0, m_nDrag = DRAG_NONE;
	int m_nBeamFrom = -1, m_nBeamTo = -1, m_nConnect = -1, m_nPart = -1, m_nPressX = 0, m_nPressY = 0, m_nMenuX = 0, m_nMenuY = 0, m_nSub = -1;
	bool m_bMoved = false;
	CUtlVector< Row > m_Rows, m_SubRows;
	bool m_Goo[N][N][N];
	std::vector< ChamberMark > m_Marks;
	bool m_bMarksOld = true;
	Cell m_MarkedLow;
	KeyValues *m_pItemFile = NULL;
	int m_nX = -100, m_nY = -100, m_nWide = 1280, m_nTall = 720;
	QAngle m_View;
	Vector m_Target;
	float m_flDistance = 18;
	char m_szNote[128] = "";
	double m_flNoteUntil = 0;
	vgui::HFont m_hSmallFont = 0, m_hMediumFont = 0, m_hMenuFont = 0;
	float m_flScale = 0, m_flSlide = 0;
	bool m_bPinned = true, m_bControls = false;
	int m_nMenu = -1, m_nX0 = 0, m_nY0 = 0;
	CUtlVector< ItemType * > m_Types;
	CUtlDict< IMaterial *, int > m_Pictures;
	CUtlDict< int, int > m_Icons;
	CUtlDict< Model, int > m_Models;
	CUtlDict< MeshData *, int > m_Shapes;
	CMeshBuilder m_Builder;
	IMesh *m_pQuads = NULL;
	IMatRenderContext *m_pQuadContext = NULL;
	int m_nQuads = 0;

	void Play( const char *pName )
	{
		static ConVarRef puzzlemaker_play_sounds( "puzzlemaker_play_sounds" );
		if ( !m_pFrame || !puzzlemaker_play_sounds.GetBool() || !engine->IsInGame() )
			return;
		if ( !m_bPrecached )
		{
			m_bPrecached = true;
			KeyValues *pSounds = new KeyValues( "sounds" );
			KeyValues::AutoDelete autoDelete( pSounds );
			pSounds->LoadFromFile( g_pFullFileSystem, "scripts/game_sounds_editor.txt", "GAME" );
			for ( KeyValues *p = pSounds; p; p = p->GetNextKey() )
				m_pFrame->PrecacheSound( p->GetName() );
		}
		m_pFrame->PlaySoundEffect( V_strstr( pName, "." ) ? pName : CFmtStr( "P2Editor.%s", pName ).Access() );
	}
	void PlayItem( int n, const char *pWhat )
	{
		const int t = m_Items.IsValidIndex( n ) ? FindType( m_Items[n].Type() ) : -1;
		if ( t < 0 || !m_Types[t]->subs.Count() )
			return;
		const ItemType &type = *m_Types[t];
		const SubType &sub = *type.subs[type.subProperty.IsEmpty() ? 0 : clamp( m_Items[n].pKeys->GetInt( type.subProperty ), 0, type.subs.Count() - 1 )];
		const char *pSound = sub.pSounds ? sub.pSounds->GetString( pWhat ) : "";
		if ( *pSound )
			Play( pSound );
	}

	void SetCursor( int nCursor )
	{
		if ( nCursor == m_nCursor )
			return;
		m_nCursor = nCursor;
		CUtlString name;
		int x = 15, y = 15;
		CUtlBuffer file;
		if ( nCursor >= CURSOR_DIR )
			name = CFmtStr( "dir%04d", nCursor - CURSOR_DIR ).Access();
		else if ( nCursor >= 0 )
		{
			name = s_Cursors[nCursor].pName;
			x = s_Cursors[nCursor].x;
			y = s_Cursors[nCursor].y;
		}
		if ( nCursor >= 0 )
			g_pFullFileSystem->ReadFile( CFmtStr( "materials/puzzlemaker/cursors/cursor_%s.png", name.Get() ), "GAME", file );
		// a rule that beats the style SDL writes on the canvas
		MAIN_THREAD_EM_ASM( {
			Module.editorCursors ??= {};
			let style = document.getElementById( 'editor-cursor' );
			if ( !style )
			{
				style = document.createElement( 'style' );
				style.id = 'editor-cursor';
				document.head.append( style );
			}
			if ( $1 )
				Module.editorCursors[$0] ??= URL.createObjectURL( new Blob( [HEAPU8.slice( $1, $1 + $2 )], { type: 'image/png' } ) );
			const picture = $1 && Module.editorCursors[$0];
			style.textContent = picture ? '#canvas{cursor:url(' + picture + ') ' + $3 + ' ' + $4 + ',default!important}' : "";
		}, nCursor, file.TellMaxPut() ? file.Base() : NULL, file.TellMaxPut(), x, y );
	}
	int WantedCursor()
	{
		Face f;
		Vector at;
		switch ( m_nDrag )
		{
		case DRAG_TURN: return CURSOR_ORBIT_PRESS;
		case DRAG_PAN: return CURSOR_HAND_PRESS;
		case DRAG_SELECT: return CURSOR_CROSS;
		case DRAG_CORNER:
		case DRAG_PUSH: return m_nGrabDir < 0 ? CURSOR_MOVE_PRESS : DirCursor( m_vecGrab, m_nGrabDir );
		case DRAG_ITEM: return Ctrl() ? CURSOR_COPY : CURSOR_MOVE_PRESS;
		case DRAG_NONE: break;
		default: return CURSOR_MOVE_PRESS;
		}
		if ( OverPanel( m_nX, m_nY ) || m_nPlaceType >= 0 )
			return CURSOR_ARROW;
		if ( m_nConnect >= 0 )
			return CURSOR_POINT;
		if ( m_nItem >= 0 )
		{
			const int nPart = m_nPart;
			const bool bHandle = PickHandle();
			m_nDrag = DRAG_NONE;
			m_nPart = nPart;
			if ( bHandle )
				return CURSOR_MOVE;
		}
		if ( PickCorner() >= 0 )
			return CURSOR_MOVE;
		if ( GrabWall() )
			return m_nGrabDir < 0 ? CURSOR_MOVE : DirCursor( m_vecGrab, m_nGrabDir );
		if ( PickItem( m_nX, m_nY ) >= 0 )
			return CURSOR_MOVE;
		return PickFace( m_nX, m_nY, f ) ? CURSOR_ARROW : CURSOR_ORBIT;
	}
	int DirCursor( const Vector &at, int dir ) const
	{
		float x, y, x2, y2;
		if ( !OnScreen( at, x, y ) || !OnScreen( at + DirVector( dir ) * 0.1f, x2, y2 ) )
			return CURSOR_ARROW;
		const int n = RoundFloatToInt( RAD2DEG( atan2( x2 - x, y - y2 ) ) / 9 );
		return CURSOR_DIR + ( n + 2 * CURSOR_DIRS ) % CURSOR_DIRS;
	}
	void Feedback( float mx, float my )
	{
		if ( !enginevgui->IsGameUIVisible() )
			SetCursor( WantedCursor() );
		int nHover = -1;
		if ( m_Rows.Count() )
			nHover = RowAt( true ) >= 0 ? 200 + RowAt( true ) : RowAt( false ) >= 0 ? 100 + RowAt( false ) : -1;
		else if ( m_nMenu >= 0 )
			nHover = MenuRowAt( mx, my ) >= 0 ? 300 + MenuRowAt( mx, my ) : -1;
		else if ( ToolAt( mx, my ) >= 0 )
			nHover = 400 + ToolAt( mx, my );
		else if ( PaletteAt( mx, my ) >= 0 )
			nHover = 1000 + PaletteAt( mx, my );
		if ( nHover != m_nHovered && nHover >= 0 )
			Play( "MenuFocus" );
		m_nHovered = nHover;
		if ( m_nItem != m_nHeard )
		{
			PlayItem( m_nHeard, "SOUND_EDITING_DEACTIVATE" );
			PlayItem( m_nItem, "SOUND_EDITING_ACTIVATE" );
			m_nHeard = m_nItem;
		}
	}

	KeyValues *ReadBack( Cell &lo )
	{
		CUtlString text;
		Save( text, lo );
		if ( !m_pItemFile )
		{
			m_pItemFile = new KeyValues( "ItemData" );
			m_pItemFile->LoadFromFile( g_pFullFileSystem, "scripts/editoritems.txt", "GAME" );
		}
		KeyValues *pChamber = new KeyValues( "portal2_puzzle" );
		pChamber->UsesEscapeSequences( true );
		if ( pChamber->LoadFromBuffer( "chamber", text ) )
			return pChamber;
		pChamber->deleteThis();
		return NULL;
	}
	float Budget()
	{
		if ( m_bBudgetOld && m_nDrag == DRAG_NONE )
		{
			m_bBudgetOld = false;
			Cell lo;
			if ( KeyValues *pChamber = ReadBack( lo ) )
			{
				ChamberBudget( pChamber, m_pItemFile, m_nBudget );
				pChamber->deleteThis();
			}
		}
		float flMost = 0;
		for ( int i = 0; i < BUDGET_COUNT; i++ )
			flMost = MAX( flMost, m_nBudget[i] / s_flLimits[i] );
		return flMost;
	}

	void Shoot( IMatRenderContext *ctx )
	{
		m_bShoot = false;
		CUtlVector< unsigned char > screen, small;
		screen.SetCount( m_nWide * m_nTall * 3 );
		small.SetCount( THUMB_WIDE * THUMB_TALL * 3 );
		ctx->ReadPixels( 0, 0, m_nWide, m_nTall, screen.Base(), IMAGE_FORMAT_RGB888 );
		const float flStep = MIN( (float)m_nWide / THUMB_WIDE, (float)m_nTall / THUMB_TALL );
		const float x0 = ( m_nWide - flStep * THUMB_WIDE ) / 2, y0 = ( m_nTall - flStep * THUMB_TALL ) / 2;
		for ( int y = 0; y < THUMB_TALL; y++ )
			for ( int x = 0; x < THUMB_WIDE; x++ )
			{
				const int left = x0 + x * flStep, top = y0 + y * flStep;
				const int right = clamp( (int)( x0 + ( x + 1 ) * flStep ), left + 1, m_nWide ), bottom = clamp( (int)( y0 + ( y + 1 ) * flStep ), top + 1, m_nTall );
				int nSum[3] = { 0, 0, 0 };
				for ( int v = top; v < bottom; v++ )
					for ( int u = left; u < right; u++ )
						for ( int c = 0; c < 3; c++ )
							nSum[c] += screen[( v * m_nWide + u ) * 3 + c];
				for ( int c = 0; c < 3; c++ )
					small[( y * THUMB_WIDE + x ) * 3 + c] = nSum[c] / ( ( right - left ) * ( bottom - top ) );
			}
		m_Shot.Purge();
		WriteJpeg( m_Shot, small.Base(), THUMB_WIDE, THUMB_TALL );
		if ( !m_strShotFor.IsEmpty() )
			WriteShot( m_strShotFor );
		m_strShotFor = "";
		if ( m_pShotCallback )
		{
			CUtlString name = CFmtStr( "%s%cpreview.jpg", PuzzleDir().Get(), CORRECT_PATH_SEPARATOR ).Access();
			WriteShot( name );
			m_pShotCallback( name );
			m_pShotCallback = NULL;
		}
	}
	void WriteShot( const char *pName )
	{
		CUtlBuffer copy( m_Shot.Base(), m_Shot.TellPut(), CUtlBuffer::READ_ONLY );
		g_pFullFileSystem->WriteFile( pName, "DEFAULT_WRITE_PATH", copy );
	}
	static CUtlString PictureOf( const char *pPuzzle )
	{
		char szName[MAX_PATH];
		V_StripExtension( pPuzzle, szName, sizeof( szName ) );
		V_strcat( szName, ".jpg", sizeof( szName ) );
		return szName;
	}

	bool GrabWall()
	{
		if ( !m_Selection.Count() && !m_bVolume )
			return false;
		const Vector eye = Eye();
		if ( Down( KEY_SPACE ) )
		{
			Face f;
			float t;
			Vector dir;
			if ( !PickFace( m_nX, m_nY, f, &t ) )
				return false;
			Ray( m_nX, m_nY, dir );
			m_vecGrab = eye + dir * t;
			m_nGrabDir = m_bVolume ? -1 : m_Selection[0].dir;
			return true;
		}
		const float mx = m_nX / m_flScale, my = m_nY / m_flScale;
		float flBest = 6;
		if ( m_bVolume )
		{
			for ( int i = 0; i < 12; i++ )
			{
				Vector a, b;
				float ax, ay, bx, by;
				VolumeEdge( i, a, b );
				if ( !OnScreen( a, ax, ay ) || !OnScreen( b, bx, by ) )
					continue;
				const float dx = bx - ax, dy = by - ay, t = clamp( ( ( mx - ax ) * dx + ( my - ay ) * dy ) / MAX( dx * dx + dy * dy, 0.01f ), 0.0f, 1.0f );
				const float flFar = sqrtf( Sqr( ax + dx * t - mx ) + Sqr( ay + dy * t - my ) );
				if ( flFar < flBest )
				{
					flBest = flFar;
					m_vecGrab = a + ( b - a ) * t;
					m_nGrabDir = -1;
				}
			}
			return flBest < 6;
		}
		FOR_EACH_VEC( m_Selection, i )
		{
			const Face &f = m_Selection[i];
			if ( !Seen( f, eye ) )
				continue;
			for ( int d = 0; d < 6; d++ )
			{
				Face next = f;
				next.cell = f.cell.Step( d );
				if ( d / 2 == f.dir / 2 || m_Selection.Find( next ) != m_Selection.InvalidIndex() )
					continue;
				const Vector mid = Center( f.cell ) + ( DirVector( f.dir ) + DirVector( d ) ) * 0.5f, half = CrossProduct( DirVector( f.dir ), DirVector( d ) ) * 0.5f;
				float ax, ay, bx, by;
				if ( !OnScreen( mid - half, ax, ay ) || !OnScreen( mid + half, bx, by ) )
					continue;
				const float dx = bx - ax, dy = by - ay, t = clamp( ( ( mx - ax ) * dx + ( my - ay ) * dy ) / MAX( dx * dx + dy * dy, 0.01f ), 0.0f, 1.0f );
				const float flFar = sqrtf( Sqr( ax + dx * t - mx ) + Sqr( ay + dy * t - my ) );
				if ( flFar < flBest )
				{
					flBest = flFar;
					m_vecGrab = mid + half * ( 2 * t - 1 );
					m_nGrabDir = f.dir;
				}
			}
		}
		return flBest < 6;
	}
	Vector CornerAt( int nCorner ) const
	{
		return nCorner ? m_VolumeHigh.Low() + Vector( 1.05f, 1.05f, 1.05f ) : m_VolumeLow.Low() - Vector( 0.05f, 0.05f, 0.05f );
	}
	int PickCorner()
	{
		Model *p = m_bVolume ? GetModel( "handle_grip_resize.3ds", Picture( "grip" ), false ) : NULL;
		if ( !p )
			return -1;
		const Vector eye = Eye();
		Vector dir;
		Ray( m_nX, m_nY, dir );
		float flBest = 1e9f;
		int nBest = -1;
		for ( int i = 0; i < 2; i++ )
		{
			matrix3x4_t m;
			AngleMatrix( QAngle( 0, 0, 0 ), CornerAt( i ), m );
			if ( HitModel( Grown( *p ), m, eye, dir, flBest ) )
				nBest = i;
		}
		return nBest;
	}
	void DrawCorners( IMatRenderContext *ctx )
	{
		const int nHot = m_nDrag == DRAG_CORNER ? m_nCorner : m_nDrag == DRAG_NONE && !OverPanel( m_nX, m_nY ) ? PickCorner() : -1;
		for ( int i = 0; i < 2; i++ )
		{
			matrix3x4_t m;
			AngleMatrix( QAngle( 0, 0, 0 ), CornerAt( i ), m );
			const char *pPicture = i == nHot ? "griphot" : "grip";
			DrawModel( ctx, "handle_grip_resize.3ds", pPicture, m, MATERIAL_CULLED | MATERIAL_FADED | MATERIAL_ON_TOP );
			DrawModel( ctx, "handle_grip_resize.3ds", pPicture, m );
		}
	}
	void DragCorner()
	{
		if ( !m_nPushed )
			m_nGrabDir = WayOnScreen();
		if ( m_nGrabDir < 0 )
			return;
		const int a = m_nGrabDir / 2, nWay = ( m_nGrabDir & 1 ) ? 1 : -1;
		const int nWanted = m_CornerFrom[a] + nWay * RoundFloatToInt( OnLine( m_vecGrab, DirVector( m_nGrabDir ) ) );
		const int nTo = m_nCorner ? clamp( nWanted, m_VolumeLow[a], N - 1 ) : clamp( nWanted, 0, m_VolumeHigh[a] );
		m_nPushed = nTo - m_CornerFrom[a];
		Cell &corner = m_nCorner ? m_VolumeHigh : m_VolumeLow;
		if ( corner[a] == nTo )
			return;
		corner = m_CornerFrom;
		corner[a] = nTo;
		VolumeFaces();
	}
	int WayOnScreen() const
	{
		float x0, y0, x, y, flBest = 0;
		const float mx = m_nX / m_flScale, my = m_nY / m_flScale;
		if ( !OnScreen( m_vecGrab, x0, y0 ) || Sqr( mx - x0 ) + Sqr( my - y0 ) < 64 )
			return -1;
		int nBest = -1;
		for ( int d = 0; d < 6; d++ )
		{
			if ( !OnScreen( m_vecGrab + DirVector( d ), x, y ) )
				continue;
			const float flAlong = ( ( x - x0 ) * ( mx - x0 ) + ( y - y0 ) * ( my - y0 ) ) / MAX( sqrtf( Sqr( x - x0 ) + Sqr( y - y0 ) ), 0.01f );
			if ( flAlong > flBest )
			{
				flBest = flAlong;
				nBest = d;
			}
		}
		return nBest;
	}
	void DragVolume()
	{
		if ( m_nGrabDir < 0 )
			m_nGrabDir = WayOnScreen();
		if ( m_nGrabDir < 0 )
			return;
		const int nWanted = RoundFloatToInt( OnLine( m_vecGrab, DirVector( m_nGrabDir ) ) );
		if ( nWanted == m_nPushed )
			return;
		PutBack( m_Base );
		const int nDone = MoveVolume( nWanted );
		if ( nDone && !m_bMoved )
		{
			PutBack( m_Base );
			Changed();
			MoveVolume( nDone );
		}
		else if ( nDone != m_nPushed )
			Changed();
		if ( nDone != m_nPushed )
			Play( nDone < m_nPushed ? "CarveGeo" : "ExtrudeGeo" );
		m_nPushed = nDone;
	}
	void DragPush()
	{
		if ( m_bVolume )
		{
			DragVolume();
			return;
		}
		const int nWanted = RoundFloatToInt( OnLine( m_vecGrab, DirVector( m_nGrabDir ) ) );
		while ( nWanted != m_nPushed && m_Selection.Count() )
		{
			const bool bIn = nWanted < m_nPushed;
			if ( !Push( bIn, true ) )
				break;
			m_nPushed += bIn ? -1 : 1;
		}
	}

	void Do( Action_t action )
	{
		if ( action != DO_NONE )
			Play( "MenuSelect" );
		switch ( action )
		{
		case DO_NEW: engine->ClientCmd_Unrestricted( "puzzlemaker_new_chamber" ); break;
		case DO_OPEN: engine->ClientCmd_Unrestricted( "puzzlemaker_open_chamber" ); break;
		case DO_SAVE:
			if ( !m_Info.m_strPuzzleFileName.IsEmpty() )
			{
				m_Shot.Purge();
				SavePuzzle( false );
				Note( m_bUnsaved ? "The chamber could not be saved" : "Chamber saved" );
				break;
			}
		case DO_SAVE_AS: engine->ClientCmd_Unrestricted( "puzzlemaker_save_chamber" ); break;
		case DO_COOP: SetCoop( !m_Info.m_bIsCoop ); break;
		case DO_REBUILD: engine->ClientCmd_Unrestricted( "puzzlemaker_compile_and_preview" ); break;
		case DO_VIEW: engine->ClientCmd_Unrestricted( "puzzlemaker_show 0" ); break;
		case DO_EXIT: engine->ClientCmd_Unrestricted( CFmtStr( "puzzlemaker_quit %d", PUZZLEMAKER_QUIT_TO_MAINMENU ) ); break;
		case DO_UNDO: Step( true ); break;
		case DO_REDO: Step( false ); break;
		case DO_SELECT_ALL:
			ClearSelection();
			AllFaces( m_Selection );
			break;
		case DO_CONTROLS: m_bControls = true; break;
		case DO_PAGE_HOME: engine->ClientCmd_Unrestricted( "puzzlemaker_show_overlay_web_page home" ); break;
		case DO_PAGE_HINTS: engine->ClientCmd_Unrestricted( "puzzlemaker_show_overlay_web_page hints" ); break;
		case DO_PAGE_WIKI: engine->ClientCmd_Unrestricted( "puzzlemaker_show_overlay_web_page wiki" ); break;
		}
	}
	static float Down( ButtonCode_t code ) { return vgui::input()->IsKeyDown( code ) ? 1 : 0; }
	static bool Ctrl() { return Down( KEY_LCONTROL ) || Down( KEY_RCONTROL ) || Down( KEY_LWIN ) || Down( KEY_RWIN ); }
	bool IsOpen( const Cell &c ) const { return c.Inside() && m_Open[c[0]][c[1]][c[2]]; }
	bool IsWhite( const Face &f ) const
	{
		const Cell c = ( f.dir & 1 ) ? f.cell.Step( f.dir ) : f.cell;
		return c.Inside() && m_White[c[0]][c[1]][c[2]][f.dir / 2];
	}
	bool &White( const Face &f )
	{
		const Cell c = ( f.dir & 1 ) ? f.cell.Step( f.dir ) : f.cell;
		return m_White[c[0]][c[1]][c[2]][f.dir / 2];
	}
	void Note( const char *pText ) { V_strncpy( m_szNote, pText, sizeof( m_szNote ) ); m_flNoteUntil = Plat_FloatTime() + 4; }

	void Bounds( Cell &lo, Cell &hi ) const
	{
		lo = Cell( N, N, N );
		hi = Cell( -1, -1, -1 );
		for ( int x = 0; x < N; x++ )
			for ( int y = 0; y < N; y++ )
				for ( int z = 0; z < N; z++ )
					if ( m_Open[x][y][z] )
					{
						const Cell c( x, y, z );
						for ( int i = 0; i < 3; i++ )
						{
							lo[i] = MIN( lo[i], c[i] );
							hi[i] = MAX( hi[i], c[i] );
						}
					}
	}

	void AllFaces( CUtlVector< Face > &faces ) const
	{
		faces.RemoveAll();
		for ( int x = 1; x < N - 1; x++ )
			for ( int y = 1; y < N - 1; y++ )
				for ( int z = 1; z < N - 1; z++ )
					if ( m_Open[x][y][z] )
						for ( int d = 0; d < 6; d++ )
							if ( !IsOpen( Cell( x, y, z ).Step( d ) ) )
							{
								Face f;
								f.cell = Cell( x, y, z );
								f.dir = d;
								faces.AddToTail( f );
							}
	}

	float FovX() const { return RAD2DEG( 2 * atan( tan( DEG2RAD( 10.0f ) ) * m_nWide / m_nTall ) ); }
	Vector Eye() const { Vector forward; AngleVectors( m_View, &forward ); return m_Target - forward * m_flDistance; }
	void ClampView()
	{
		m_View.x = clamp( m_View.x, -80.0f, 80.0f );
		m_flDistance = clamp( m_flDistance, 6.0f, 250.0f );
	}
	void ResetView()
	{
		Cell lo, hi;
		Bounds( lo, hi );
		m_Target = ( lo.Low() + hi.Low() + Vector( 1, 1, 1 ) ) * 0.5f;
		m_View = QAngle( 23.9f, 67.6f, 0 );
		m_flDistance = 3.64f * ( hi.Low() - lo.Low() + Vector( 1, 1, 1 ) ).Length();
	}
	void Ray( int x, int y, Vector &dir ) const
	{
		Vector forward, right, up;
		AngleVectors( m_View, &forward, &right, &up );
		const float flTan = tan( DEG2RAD( FovX() / 2 ) );
		dir = forward + right * ( ( 2.0f * x / m_nWide - 1 ) * flTan ) + up * ( ( 1 - 2.0f * y / m_nTall ) * flTan * m_nTall / m_nWide );
	}
	bool Seen( const Face &f, const Vector &eye ) const
	{
		const int a = f.dir / 2;
		const float flPlane = f.cell[a] + ( f.dir & 1 );
		return ( f.dir & 1 ) ? eye[a] < flPlane : eye[a] > flPlane;
	}
	bool PickFace( int x, int y, Face &best, float *pDist = NULL ) const
	{
		CUtlVector< Face > faces;
		AllFaces( faces );
		const Vector eye = Eye();
		Vector dir;
		Ray( x, y, dir );
		float flBest = 1e9f;
		FOR_EACH_VEC( faces, i )
		{
			const Face &f = faces[i];
			const int a = f.dir / 2, b = ( a + 1 ) % 3, c = ( a + 2 ) % 3;
			if ( !Seen( f, eye ) || fabs( dir[a] ) < 1e-6f )
				continue;
			const float t = ( f.cell[a] + ( f.dir & 1 ) - eye[a] ) / dir[a];
			const Vector p = eye + dir * t;
			if ( t > 0 && t < flBest && p[b] >= f.cell[b] && p[b] < f.cell[b] + 1 && p[c] >= f.cell[c] && p[c] < f.cell[c] + 1 )
			{
				flBest = t;
				best = f;
			}
		}
		if ( pDist )
			*pDist = flBest;
		return flBest < 1e9f;
	}
	int PickItem( int x, int y )
	{
		Face f;
		float flBest;
		PickFace( x, y, f, &flBest );
		flBest += 0.05f;
		int nBest = -1;
		const Vector eye = Eye();
		Vector dir;
		Ray( x, y, dir );
		FOR_EACH_VEC( m_Items, i )
		{
			const char *pName = NULL;
			Model *p = ItemModel( i, NULL, &pName );
			if ( !p )
				continue;
			matrix3x4_t m;
			ItemMatrix( m_Items[i], m );
			const MeshData *pShape = HitShape( pName );
			if ( Shown( i ) && ( pShape ? HitMesh( *pShape, m, eye, dir, flBest ) : HitModel( *p, m, eye, dir, flBest ) ) )
				nBest = i;
			HitTest hit = { eye, dir, flBest, false };
			m_pHit = &hit;
			DrawParts( NULL, i );
			m_pHit = NULL;
			flBest = hit.flBest;
			if ( hit.bHit )
				nBest = i;
		}
		return nBest;
	}
	const MeshData *HitShape( const char *pName )
	{
		int i = m_Shapes.Find( pName );
		if ( i == m_Shapes.InvalidIndex() )
		{
			MeshData *pMesh = new MeshData;
			CUtlBuffer file;
			if ( g_pFullFileSystem->ReadFile( CFmtStr( "models/puzzlemaker/selection_%s", pName ), "GAME", file ) )
				Read3ds( (const byte *)file.Base(), (const byte *)file.Base() + file.TellMaxPut(), *pMesh, 0 );
			FOR_EACH_VEC( pMesh->indices, k )
				if ( pMesh->indices[k] >= pMesh->verts.Count() )
					pMesh->indices.RemoveAll();
			i = m_Shapes.Insert( pName, pMesh );
		}
		return m_Shapes[i]->indices.Count() ? m_Shapes[i] : NULL;
	}
	static bool HitMesh( const MeshData &mesh, const matrix3x4_t &m, const Vector &eye, const Vector &dir, float &flBest )
	{
		Vector start, delta;
		VectorITransform( eye, m, start );
		VectorIRotate( dir, m, delta );
		bool bHit = false;
		for ( int k = 0; k + 2 < mesh.indices.Count(); k += 3 )
		{
			const Vector &a = mesh.verts[mesh.indices[k]], ab = mesh.verts[mesh.indices[k + 1]] - a, ac = mesh.verts[mesh.indices[k + 2]] - a;
			const Vector across = CrossProduct( delta, ac );
			const float flDet = DotProduct( ab, across );
			if ( fabs( flDet ) < 1e-9f )
				continue;
			const Vector from = start - a, side = CrossProduct( from, ab );
			const float u = DotProduct( from, across ) / flDet, v = DotProduct( delta, side ) / flDet, t = DotProduct( ac, side ) / flDet;
			if ( u < 0 || v < 0 || u + v > 1 || t <= 0 || t >= flBest )
				continue;
			flBest = t;
			bHit = true;
		}
		return bHit;
	}
	static bool HitModel( const Model &model, const matrix3x4_t &m, const Vector &eye, const Vector &dir, float &flBest )
	{
		Vector start, delta;
		VectorITransform( eye, m, start );
		VectorIRotate( dir, m, delta );
		float t0 = 0, t1 = flBest;
		for ( int a = 0; a < 3; a++ )
		{
			const float inv = 1 / ( fabs( delta[a] ) < 1e-6f ? 1e-6f : delta[a] );
			const float u = ( model.mins[a] - start[a] ) * inv, v = ( model.maxs[a] - start[a] ) * inv;
			t0 = MAX( t0, MIN( u, v ) );
			t1 = MIN( t1, MAX( u, v ) );
		}
		if ( t0 > t1 || t0 >= flBest )
			return false;
		flBest = t0;
		return true;
	}

	static void Corners( const Face &f, Vector c[4] )
	{
		const int a = f.dir / 2, u = a == 0 ? 1 : 0, v = a == 2 ? 1 : 2;
		for ( int i = 0; i < 4; i++ )
		{
			c[i] = f.cell.Low();
			c[i][a] += f.dir & 1;
			c[i][u] += i == 1 || i == 2;
			c[i][v] += i >= 2;
		}
	}
	void BeginQuads( IMatRenderContext *ctx, IMaterial *pMaterial )
	{
		if ( m_pHit )
			return;
		ctx->Bind( pMaterial );
		m_pQuadContext = ctx;
		m_nQuads = 0;
	}
	void EndQuads()
	{
		if ( m_nQuads )
		{
			m_Builder.End();
			m_pQuads->Draw();
		}
		m_nQuads = 0;
	}
	void QuadPoint( const Vector &p, float u, float v, const Vector &tint, float flAlpha )
	{
		if ( m_nQuads == 4000 )
			EndQuads();
		if ( !m_nQuads++ )
		{
			m_pQuads = m_pQuadContext->GetDynamicMesh();
			m_Builder.Begin( m_pQuads, MATERIAL_QUADS, 1000 );
		}
		m_Builder.Position3fv( p.Base() );
		m_Builder.Color4f( tint.x, tint.y, tint.z, flAlpha );
		m_Builder.TexCoord2f( 0, u, v );
		m_Builder.AdvanceVertex();
	}
	void Quad( const Vector &a, const Vector &b, const Vector &c, const Vector &d, const Vector &tint, float flAlpha = 1 )
	{
		QuadPoint( a, 0, 1, tint, flAlpha );
		QuadPoint( b, 1, 1, tint, flAlpha );
		QuadPoint( c, 1, 0, tint, flAlpha );
		QuadPoint( d, 0, 0, tint, flAlpha );
	}
	int Tile( const Face &f )
	{
		const bool bWhite = White( f );
		if ( f.dir >= 4 )
			return bWhite ? 3 : 6;
		unsigned int n = f.cell[0] * 73856093u ^ f.cell[1] * 19349663u ^ f.cell[2] * 83492791u ^ f.dir * 2654435761u;
		n = ( n ^ n >> 13 ) * 1274126177u;
		n = ( n ^ n >> 16 ) % 100;
		return bWhite ? ( n < 68 ? 0 : n < 82 ? 1 : 2 ) : ( n < 40 ? 4 : 5 );
	}
	int CornerDark( const Face &f, int s, int t, int nLow, int nHigh ) const
	{
		if ( f.dir == 5 )
			return 0;
		const bool bFloor = f.dir == 4;
		const int side = ( f.dir / 2 == 0 ? 2 : 0 ) + s, z = f.cell[2];
		const Cell along = f.cell.Step( side );
		int n = !IsOpen( along );
		if ( bFloor )
		{
			const Cell across = f.cell.Step( 2 + t ), both = along.Step( 2 + t );
			n += !IsOpen( across ) + !IsOpen( both );
			if ( z - nLow < nHigh - nLow - 1 )
				n += !IsOpen( f.cell.Step( 5 ) ) + !IsOpen( along.Step( 5 ) ) + !IsOpen( across.Step( 5 ) ) + !IsOpen( both.Step( 5 ) );
		}
		else if ( t )
			n = z == nHigh ? 0 : n + 2 * !IsOpen( f.cell.Step( 5 ) ) + !IsOpen( along.Step( 5 ) );
		else
			n += !IsOpen( along.Step( 4 ) );
		return MIN( n, 3 );
	}
	void DrawFace( const Face &f, const Vector *pTint, int nLow, int nHigh )
	{
		static const Vector s_Base[6] = { Vector( 179, 180, 178 ), Vector( 179, 180, 178 ), Vector( 206, 207, 205 ), Vector( 206, 207, 205 ), Vector( 242, 243, 241 ), Vector( 151, 153, 150 ) };
		static const float s_Dark[4] = { 1, 0.95f, 0.88f, 0.72f };
		static const int s_Corner[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
		const int a = f.dir / 2, axis[2] = { a == 0 ? 1 : 0, a == 2 ? 1 : 2 };
		const int nPercent = 100.0f - ( nHigh - nLow + 1 ) * 1.3f + ( f.cell[2] - nLow ) * 2;
		const Vector base = ( pTint ? *pTint : s_Base[f.dir] ) * ( nPercent / 25500.0f );
		Vector p[4], tint[4], middle = f.cell.Low(), average( 0, 0, 0 );
		middle[a] += f.dir & 1;
		for ( int k = 0; k < 4; k++ )
		{
			p[k] = middle;
			p[k][axis[0]] += s_Corner[k][0];
			p[k][axis[1]] += s_Corner[k][1];
			tint[k] = base * s_Dark[CornerDark( f, s_Corner[k][0], s_Corner[k][1], nLow, nHigh )];
			for ( int i = 0; i < 3; i++ )
				tint[k][i] = MIN( tint[k][i], 1.0f );
			average += tint[k] * 0.25f;
		}
		middle[axis[0]] += 0.5f;
		middle[axis[1]] += 0.5f;
		for ( int k = 0; k < 4; k++ )
		{
			const int n = ( k + 1 ) % 4;
			QuadPoint( p[k], s_Corner[k][0], 1 - s_Corner[k][1], tint[k], 1 );
			QuadPoint( p[n], s_Corner[n][0], 1 - s_Corner[n][1], tint[n], 1 );
			QuadPoint( middle, 0.5f, 0.5f, average, 1 );
			QuadPoint( middle, 0.5f, 0.5f, average, 1 );
		}
	}
	void SelectionEdge( const Face &f, const Vector &eye )
	{
		const Vector out = DirVector( f.dir );
		for ( int d = 0; d < 6; d++ )
		{
			Face next = f;
			next.cell = f.cell.Step( d );
			if ( d / 2 == f.dir / 2 || m_Selection.Find( next ) != m_Selection.InvalidIndex() )
				continue;
			const int c = 3 - d / 2 - f.dir / 2;
			Vector p = f.cell.Low() - out * 0.01f;
			p[d / 2] += d & 1;
			p[f.dir / 2] += f.dir & 1;
			Vector q = p;
			q[c] += 1;
			const Vector across = DirVector( d ) * ( ( p - eye ).Length() * tan( DEG2RAD( 10.0f ) ) / 160 );
			Quad( p - across, q - across, q + across, p + across, Vector( 1.0f, 0.894f, 0.267f ), 0.84f );
		}
	}
	void BeginView( IMatRenderContext *ctx )
	{
		VMatrix view, proj;
		Camera_t camera;
		camera.m_origin = Eye();
		camera.m_angles = m_View;
		ComputeViewMatrix( &view, camera );
		MatrixBuildPerspectiveX( proj, FovX(), (float)m_nWide / m_nTall, 1.0f, 600.0f );
		ctx->MatrixMode( MATERIAL_PROJECTION );
		ctx->PushMatrix();
		ctx->LoadMatrix( proj );
		ctx->MatrixMode( MATERIAL_VIEW );
		ctx->PushMatrix();
		ctx->LoadMatrix( view );
		ctx->MatrixMode( MATERIAL_MODEL );
		ctx->PushMatrix();
		ctx->LoadIdentity();
	}
	void EndView( IMatRenderContext *ctx )
	{
		ctx->MatrixMode( MATERIAL_MODEL );
		ctx->PopMatrix();
		ctx->MatrixMode( MATERIAL_VIEW );
		ctx->PopMatrix();
		ctx->MatrixMode( MATERIAL_PROJECTION );
		ctx->PopMatrix();
	}
	void DrawShadow( IMatRenderContext *ctx, const Vector &eye )
	{
		Cell lo, hi;
		Bounds( lo, hi );
		const float z = lo[2] - 1.0f;
		if ( eye.z <= z )
			return;
		const int MARGIN = 6;
		const int w = ( hi[0] - lo[0] + 1 ) * 2 + MARGIN * 2 + 1, h = ( hi[1] - lo[1] + 1 ) * 2 + MARGIN * 2 + 1;
		CUtlVector< float > cover, blur;
		cover.SetCount( w * h );
		blur.SetCount( w * h );
		for ( int y = 0; y < h; y++ )
			for ( int x = 0; x < w; x++ )
			{
				const int cx = lo[0] + ( x - MARGIN ) / 2, cy = lo[1] + ( y - MARGIN ) / 2;
				bool bOpen = false;
				if ( x >= MARGIN && y >= MARGIN && cx <= hi[0] && cy <= hi[1] )
					for ( int c = lo[2]; c <= hi[2] && !bOpen; c++ )
						bOpen = m_Open[cx][cy][c];
				cover[y * w + x] = bOpen;
			}
		for ( int nPass = 0; nPass < 4; nPass++ )
		{
			const int dx = nPass & 1, dy = !dx;
			for ( int y = 0; y < h; y++ )
				for ( int x = 0; x < w; x++ )
				{
					float flSum = 0;
					for ( int k = -2; k <= 2; k++ )
					{
						const int sx = x + dx * k, sy = y + dy * k;
						if ( sx >= 0 && sy >= 0 && sx < w && sy < h )
							flSum += cover[sy * w + sx];
					}
					blur[y * w + x] = flSum / 5;
				}
			cover.Swap( blur );
		}
		static const int s_Corner[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
		BeginQuads( ctx, Faded() );
		for ( int y = 0; y + 1 < h; y++ )
			for ( int x = 0; x + 1 < w; x++ )
				if ( cover[y * w + x] + cover[y * w + x + 1] + cover[( y + 1 ) * w + x] + cover[( y + 1 ) * w + x + 1] > 0 )
					for ( int k = 0; k < 4; k++ )
					{
						const int px = x + s_Corner[k][0], py = y + s_Corner[k][1];
						QuadPoint( Vector( lo[0] + ( px - MARGIN ) * 0.5f, lo[1] + ( py - MARGIN ) * 0.5f, z ), 0, 0, Vector( 0.698f, 0.71f, 0.706f ), MIN( 1.0f, cover[py * w + px] * 2.0f ) );
					}
		EndQuads();
	}
	void Dashes( const Face &f, const Vector &eye )
	{
		for ( int e = 0; e < f.dir; e++ )
		{
			Face side;
			side.cell = f.cell;
			side.dir = e;
			if ( e / 2 == f.dir / 2 || IsOpen( f.cell.Step( e ) ) || Seen( side, eye ) )
				continue;
			const int a = 3 - e / 2 - f.dir / 2;
			Vector p = f.cell.Low();
			p[e / 2] += e & 1;
			p[f.dir / 2] += f.dir & 1;
			Vector along( 0, 0, 0 );
			along[a] = 1;
			Vector across = CrossProduct( along, p - eye );
			VectorNormalize( across );
			across *= ( p - eye ).Length() * tan( DEG2RAD( 10.0f ) ) / 360;
			for ( int i = 0; i < 6; i++ )
			{
				const Vector s = p + along * ( i / 6.0f ), t = s + along * ( 0.5f / 6 );
				Quad( s - across, t - across, t + across, s + across, Vector( 0.36f, 0.37f, 0.37f ), 0.6f );
			}
		}
	}
	void Rim( const Face &f, const Vector &eye )
	{
		const float flThick = 0.28f, flLine = 0.05f;
		const Vector out = DirVector( f.dir );
		for ( int e = 0; e < 6; e++ )
		{
			Face side;
			side.cell = f.cell;
			side.dir = e;
			if ( e / 2 == f.dir / 2 || IsOpen( f.cell.Step( e ) ) || Seen( side, eye ) )
				continue;
			const int a = 3 - e / 2 - f.dir / 2;
			Vector p = f.cell.Low();
			p[e / 2] += e & 1;
			p[f.dir / 2] += f.dir & 1;
			Vector q = p;
			q[a] += 1;
			float flJoin[2];
			for ( int k = 0; k < 2; k++ )
			{
				side.dir = a * 2 + k;
				flJoin[k] = !IsOpen( f.cell.Step( side.dir ) ) && Seen( side, eye );
			}
			Vector p2 = p + out * flThick, q2 = q + out * flThick;
			p2[a] -= flThick * flJoin[0];
			q2[a] += flThick * flJoin[1];
			Vector p3 = p2 + out * flLine, q3 = q2 + out * flLine;
			p3[a] -= flLine * flJoin[0];
			q3[a] += flLine * flJoin[1];
			Quad( p, q, q2, p2, Vector( 0.416f, 0.424f, 0.412f ) );
			Quad( p2, q2, q3, p3, Vector( 0.24f, 0.25f, 0.245f ) );
		}
	}

	enum { MATERIAL_CULLED = 1, MATERIAL_FADED = 2, MATERIAL_ON_TOP = 4 };
	static const char *Suffix( int nFlags ) { return nFlags & MATERIAL_ON_TOP ? "_top" : nFlags & MATERIAL_FADED ? "_faded" : ""; }
	IMaterial *MakeMaterial( const char *pName, CPicture *pPicture, int nFlags = 0 )
	{
		KeyValues *pKeys = new KeyValues( "UnlitGeneric" );
		if ( pPicture )
		{
			CFmtStr name( "_puzzlemaker/%s%s", pName, Suffix( nFlags ) );
			ITexture *pTexture = materials->CreateProceduralTexture( name, TEXTURE_GROUP_OTHER, pPicture->w, pPicture->h, IMAGE_FORMAT_RGBA8888, TEXTUREFLAGS_ANISOTROPIC );
			pTexture->SetTextureRegenerator( pPicture );
			pTexture->Download();
			pTexture->IncrementReferenceCount();
			pKeys->SetString( "$basetexture", name );
		}
		else
			pKeys->SetString( "$basetexture", "vgui/white" );
		pKeys->SetInt( "$vertexcolor", 1 );
		pKeys->SetInt( "$nocull", !( nFlags & MATERIAL_CULLED ) );
		pKeys->SetInt( "$ignorez", ( nFlags & MATERIAL_ON_TOP ) != 0 );
		pKeys->SetInt( "$vertexalpha", ( nFlags & MATERIAL_FADED ) != 0 );
		if ( ( nFlags & MATERIAL_FADED ) && ( nFlags & MATERIAL_ON_TOP ) )
			pKeys->SetFloat( "$alpha", 0.5f );
		IMaterial *pMaterial = materials->CreateMaterial( CFmtStr( "__puzzlemaker_%s%s", pName, Suffix( nFlags ) ), pKeys );
		pMaterial->IncrementReferenceCount();
		// the vertex format is zero until it is loaded
		pMaterial->Refresh();
		return pMaterial;
	}
	IMaterial *Blank()
	{
		static IMaterial *s_pBlank = MakeMaterial( "blank", NULL );
		return s_pBlank;
	}
	IMaterial *Faded()
	{
		static IMaterial *s_pFaded = MakeMaterial( "faded", NULL, MATERIAL_FADED );
		return s_pFaded;
	}
	static IMaterial *GlowMaterial()
	{
		static CMaterialReference s_Glow( "dev/glow_color", TEXTURE_GROUP_OTHER );
		return s_Glow;
	}
	static void DrawEye( CPicture &picture )
	{
		const int n = picture.w = picture.h = 128;
		picture.rgba.SetCount( n * n * 4 );
		for ( int i = 0; i < n * n; i++ )
		{
			const float x = ( i % n - 64 ) / 56.0f, y = ( i / n - 64 ) / 56.0f, flRound = sqrt( x * x + y * y );
			const float flLid = fabs( fabs( y ) - 0.56f * ( 1 - x * x ) ) * 0.85f;
			float flLine = fabs( x ) > 1.04f ? 1 : flLid;
			flLine = MIN( flLine, fabs( flRound - 0.42f ) );
			flLine = MIN( flLine, MAX( 0.0f, flRound - 0.2f ) );
			const bool bShine = Square( x + 0.13f ) + Square( y + 0.13f ) < 0.012f;
			unsigned char *p = &picture.rgba[i * 4];
			p[0] = 41;
			p[1] = p[2] = 48;
			p[3] = bShine ? 0 : 250 * clamp( ( 0.075f - flLine ) * 30, 0.0f, 1.0f );
		}
	}
	static void DrawWindow( CPicture &picture )
	{
		const int w = picture.w = 256, h = picture.h = 128;
		picture.rgba.SetCount( w * h * 4 );
		for ( int i = 0; i < w * h; i++ )
		{
			const float x = i % w, y = i / w;
			const float flGlow = clamp( 1.1f - sqrt( Square( ( x - 118 ) / 120 ) + Square( ( y - 18 ) / 95 ) ), 0.0f, 1.0f );
			Vector c = Vector( 66, 96, 118 ) + Vector( 92, 98, 84 ) * flGlow;
			if ( y > 88 )
				c *= 0.8f;
			const float flHead = sqrt( Square( x - 200 ) + Square( ( y - 50 ) * 0.85f ) ) - 11;
			const float flBody = MAX( fabs( x - 200 ) - ( y < 98 ? 14 : 10 ), 66 - y );
			c = Lerp( clamp( 0.5f - MIN( flHead, flBody ) * 0.4f, 0.0f, 1.0f ), c, Vector( 26, 29, 31 ) );
			if ( x < 4 || y < 4 || x >= w - 4 || y >= h - 4 || fabs( x - 127.5f ) < 4 || fabs( y - 88 ) < 3 )
				c.Init( 52, 58, 58 );
			unsigned char *p = &picture.rgba[i * 4];
			for ( int k = 0; k < 3; k++ )
				p[k] = c[k];
			p[3] = 255;
		}
	}
	static bool LoadPicture( const char *pName, CPicture &picture )
	{
		if ( !V_strcmp( pName, "eye" ) )
			DrawEye( picture );
		else if ( !V_strcmp( pName, "window" ) )
			DrawWindow( picture );
		else if ( !V_strncmp( pName, "grip", 4 ) )
		{
			picture.w = picture.h = 4;
			for ( int i = 0; i < 16; i++ )
			{
				picture.rgba.AddToTail( pName[4] ? 255 : 240 );
				picture.rgba.AddToTail( pName[4] ? 255 : 210 );
				picture.rgba.AddToTail( 0 );
				picture.rgba.AddToTail( 255 );
			}
		}
		else
		{
			picture.bLines = !V_strncmp( pName, "grid", 4 );
			return picture.Load( pName );
		}
		return true;
	}
	IMaterial *Picture( const char *pName, int nFlags = 0 )
	{
		const CFmtStr key( "%s%s", pName, Suffix( nFlags ) );
		int i = m_Pictures.Find( key );
		if ( i == m_Pictures.InvalidIndex() )
		{
			CPicture *pPicture = new CPicture;
			const bool bOk = LoadPicture( pName, *pPicture );
			if ( !bOk )
				Warning( "chamber editor: no picture %s\n", pName );
			i = m_Pictures.Insert( key, bOk ? MakeMaterial( pName, pPicture, nFlags ) : Blank() );
		}
		return m_Pictures[i];
	}
	void Icon( const char *pName, float x, float y, float w, float h, Color color )
	{
		int i = m_Icons.Find( pName );
		if ( i == m_Icons.InvalidIndex() )
		{
			CPicture picture;
			int id = -1;
			if ( LoadPicture( pName, picture ) )
			{
				id = vgui::surface()->CreateNewTextureID( true );
				vgui::surface()->DrawSetTextureRGBALinear( id, picture.rgba.Base(), picture.w, picture.h );
			}
			i = m_Icons.Insert( pName, id );
		}
		if ( m_Icons[i] < 0 )
			return;
		vgui::surface()->DrawSetColor( color );
		vgui::surface()->DrawSetTexture( m_Icons[i] );
		vgui::surface()->DrawTexturedRect( SX( x ), SY( y ), SX( x + w ), SY( y + h ) );
	}
	int SX( float x ) const { return m_nX0 + RoundFloatToInt( x * m_flScale ); }
	int SY( float y ) const { return m_nY0 + RoundFloatToInt( y * m_flScale ); }
	void Box( Color color, float x0, float y0, float x1, float y1 )
	{
		vgui::surface()->DrawSetColor( color );
		vgui::surface()->DrawFilledRect( SX( x0 ), SY( y0 ), SX( x1 ), SY( y1 ) );
	}
	void Outline( Color color, float x0, float y0, float x1, float y1, float n )
	{
		Box( color, x0, y0, x1, y0 + n );
		Box( color, x0, y1 - n, x1, y1 );
		Box( color, x0, y0, x0 + n, y1 );
		Box( color, x1 - n, y0, x1, y1 );
	}
	void Window( float x0, float y0, float x1, float y1 )
	{
		Box( Color( 170, 172, 171, 255 ), x0 + 4, y0 + 4, x1 + 4, y1 + 4 );
		Box( Color( 83, 84, 84, 255 ), x0, y0, x1, y1 );
		Box( Color( 245, 245, 245, 255 ), x0 + 1, y0 + 1, x1 - 1, y1 - 1 );
	}
	void Poly( Color color, std::initializer_list< Vector2D > points )
	{
		static int s_nWhite = -1;
		if ( s_nWhite < 0 )
		{
			unsigned char white[4 * 4 * 4];
			memset( white, 255, sizeof( white ) );
			s_nWhite = vgui::surface()->CreateNewTextureID( true );
			vgui::surface()->DrawSetTextureRGBALinear( s_nWhite, white, 4, 4 );
		}
		vgui::Vertex_t verts[8];
		int n = 0;
		for ( const Vector2D &p : points )
			verts[n++].Init( Vector2D( SX( p.x ), SY( p.y ) ), Vector2D( 0.5f, 0.5f ) );
		vgui::surface()->DrawSetColor( color );
		vgui::surface()->DrawSetTexture( s_nWhite );
		vgui::surface()->DrawTexturedPolygon( n, verts );
	}
	void Label( vgui::HFont hFont, const wchar_t *pText, float x, float y, Color color, float flAlign = 0 )
	{
		int w, h;
		vgui::surface()->GetTextSize( hFont, pText, w, h );
		vgui::surface()->DrawSetTextFont( hFont );
		vgui::surface()->DrawSetTextColor( color );
		vgui::surface()->DrawSetTextPos( SX( x ) - w * flAlign, SY( y ) - h / 2 );
		vgui::surface()->DrawPrintText( pText, V_wcslen( pText ) );
	}
	static const wchar_t *Wide( const char *pText )
	{
		static wchar_t s_wsz[256];
		g_pVGuiLocalize->ConvertANSIToUnicode( pText, s_wsz, sizeof( s_wsz ) );
		return s_wsz;
	}
	static const wchar_t *Localize( const char *pName )
	{
		const wchar_t *pText = g_pVGuiLocalize->Find( CFmtStr( "#PORTAL2_PuzzleEditor_%s", pName ) );
		return pText ? pText : Wide( pName );
	}
	void UpdateScale()
	{
		const float flScale = MAX( 0.6f, MIN( m_nTall / 720.0f, m_nWide / 1000.0f ) );
		if ( flScale != m_flScale )
		{
			m_flScale = flScale;
			const struct { vgui::HFont *pFont; int nTall, nWeight; } fonts[] = { { &m_hSmallFont, 18, 400 }, { &m_hMediumFont, 21, 400 }, { &m_hMenuFont, 26, 800 } };
			for ( int i = 0; i < ARRAYSIZE( fonts ); i++ )
			{
				*fonts[i].pFont = vgui::surface()->CreateFont();
				vgui::surface()->SetFontGlyphSet( *fonts[i].pFont, fonts[i].nWeight > 600 ? "Arial Bold" : "Arial", RoundFloatToInt( fonts[i].nTall * flScale ), fonts[i].nWeight, 0, 0, vgui::ISurface::FONTFLAG_ANTIALIAS );
			}
		}
		const float mx = m_nX / m_flScale, my = m_nY / m_flScale;
		const bool bOpen = m_bPinned || ( m_nDrag == DRAG_NONE && m_nX >= 0 && ( mx < 12 || OverPalette( mx, my ) ) );
		m_flSlide = Approach( bOpen ? 0 : -PALETTE_WIDTH, m_flSlide, MIN( gpGlobals->absoluteframetime, 0.1f ) * 1400 );
	}

	static void Read3ds( const byte *p, const byte *pEnd, MeshData &mesh, int nBase )
	{
		while ( p + 6 <= pEnd )
		{
			const int nId = p[0] | p[1] << 8;
			const int nSize = p[2] | p[3] << 8 | p[4] << 16 | p[5] << 24;
			if ( nSize < 6 || nSize > pEnd - p )
				return;
			const byte *q = p + 6, *pNext = p + nSize;
			if ( nId == 0x4d4d || nId == 0x3d3d || nId == 0x4100 )
				Read3ds( q, pNext, mesh, nBase );
			else if ( nId == 0x4000 )
			{
				while ( q < pNext && *q )
					q++;
				Read3ds( q + 1, pNext, mesh, mesh.verts.Count() );
			}
			else if ( ( nId == 0x4110 || nId == 0x4120 || nId == 0x4140 ) && q + 2 <= pNext )
			{
				const int nStride = nId == 0x4110 ? 12 : 8;
				const int nCount = MIN( q[0] | q[1] << 8, ( pNext - q - 2 ) / nStride );
				q += 2;
				for ( int i = 0; i < nCount; i++, q += nStride )
				{
					if ( nId == 0x4120 )
					{
						for ( int k = 0; k < 3; k++ )
							mesh.indices.AddToTail( nBase + ( q[k * 2] | q[k * 2 + 1] << 8 ) );
						continue;
					}
					float f[3];
					memcpy( f, q, nStride );
					if ( nId == 0x4110 )
						mesh.verts.AddToTail( Vector( f[0], f[1], f[2] ) );
					else
						mesh.uvs.AddToTail( Vector2D( f[0], 1 - f[1] ) );
				}
			}
			p = pNext;
		}
	}
	Model *GetModel( const char *pName, IMaterial *pMaterial, bool bBare )
	{
		const CFmtStr key( "%s%s", pName, bBare ? "-" : "" );
		int i = m_Models.Find( key );
		if ( i != m_Models.InvalidIndex() )
			return m_Models[i].pMesh ? &m_Models[i] : NULL;
		Model model;
		model.pMesh = NULL;
		CUtlBuffer file;
		MeshData mesh;
		if ( g_pFullFileSystem->ReadFile( CFmtStr( "models/puzzlemaker/%s", pName ), "GAME", file ) )
			Read3ds( (const byte *)file.Base(), (const byte *)file.Base() + file.TellMaxPut(), mesh, 0 );
		else
			Warning( "chamber editor: no model %s\n", pName );
		for ( int k = mesh.indices.Count() - 3; bBare && k >= 0; k -= 3 )
			if ( mesh.verts[mesh.indices[k]].z > -0.4f )
				mesh.indices.RemoveMultiple( k, 3 );
		const int nVerts = mesh.verts.Count();
		bool bGood = nVerts && nVerts < 65536 && mesh.indices.Count();
		FOR_EACH_VEC( mesh.indices, k )
			bGood &= mesh.indices[k] < nVerts;
		if ( bGood )
		{
			CUtlVector< Vector > normals;
			normals.SetCount( nVerts );
			FOR_EACH_VEC( normals, k )
				normals[k].Init();
			for ( int k = 0; k + 2 < mesh.indices.Count(); k += 3 )
			{
				const unsigned short *t = &mesh.indices[k];
				const Vector n = CrossProduct( mesh.verts[t[1]] - mesh.verts[t[0]], mesh.verts[t[2]] - mesh.verts[t[0]] );
				for ( int j = 0; j < 3; j++ )
					normals[t[j]] += n;
			}
			ClearBounds( model.mins, model.maxs );
			CMatRenderContextPtr ctx( materials );
			model.pMesh = ctx->CreateStaticMesh( pMaterial->GetVertexFormat() & ~VERTEX_FORMAT_COMPRESSED, TEXTURE_GROUP_OTHER, pMaterial );
			CMeshBuilder builder;
			builder.Begin( model.pMesh, MATERIAL_TRIANGLES, nVerts, mesh.indices.Count() );
			Vector light( 0.4f, 0.3f, 0.85f );
			VectorNormalize( light );
			for ( int k = 0; k < nVerts; k++ )
			{
				AddPointToBounds( mesh.verts[k], model.mins, model.maxs );
				VectorNormalize( normals[k] );
				const float flLight = 0.62f + 0.38f * MAX( 0.0f, DotProduct( normals[k], light ) );
				builder.Position3fv( mesh.verts[k].Base() );
				builder.Normal3fv( normals[k].Base() );
				builder.Color4f( flLight, flLight, flLight, 1 );
				builder.TexCoord2f( 0, k < mesh.uvs.Count() ? mesh.uvs[k].x : 0, k < mesh.uvs.Count() ? mesh.uvs[k].y : 0 );
				builder.AdvanceVertex();
			}
			for ( int k = 0; k + 2 < mesh.indices.Count(); k += 3 )
				for ( int j = 2; j >= 0; j-- )
					builder.FastIndex( mesh.indices[k + j] );
			builder.End();
		}
		i = m_Models.Insert( key, model );
		return m_Models[i].pMesh ? &m_Models[i] : NULL;
	}

	int FindType( const char *pType ) const
	{
		FOR_EACH_VEC( m_Types, i )
			if ( !V_stricmp( m_Types[i]->type, pType ) )
				return i;
		return -1;
	}
	Model *ItemModel( int nItem, const char **ppTexture = NULL, const char **ppName = NULL )
	{
		const Item &item = m_Items[nItem];
		const int t = FindType( item.Type() );
		if ( t < 0 || IsExtent( nItem ) || !m_Types[t]->subs.Count() )
			return NULL;
		const ItemType &type = *m_Types[t];
		const int nSub = type.subProperty.IsEmpty() ? 0 : clamp( item.pKeys->GetInt( type.subProperty ), 0, type.subs.Count() - 1 );
		const SubType &sub = *type.subs[nSub];
		int nModel = 0;
		if ( !V_stricmp( type.type, "ITEM_PANEL_ANGLED" ) || !V_stricmp( type.type, "ITEM_PANEL_CLEAR" ) )
			nModel = item.pKeys->GetInt( "ITEM_PROPERTY_ANGLED_PANEL_TYPE" ) + ( item.pKeys->GetInt( "ITEM_PROPERTY_PORTALABLE", 1 ) ? 0 : 4 );
		else if ( !V_stricmp( type.type, "ITEM_EXIT_DOOR" ) )
			nModel = item.pKeys->GetInt( "ITEM_PROPERTY_START_OPEN", 1 );
		else if ( !V_stricmp( type.type, "ITEM_COOP_EXIT_DOOR" ) )
			nModel = !item.pKeys->GetInt( "ITEM_PROPERTY_COOP_EXIT_STARTS_LOCKED" );
		else if ( !V_stricmp( type.type, "ITEM_PISTON_PLATFORM" ) )
			nModel = 4;
		else if ( !V_stricmp( type.type, "ITEM_CATAPULT_TARGET" ) && m_nItem != nItem && m_nItem != Linked( nItem, s_szTarget ) )
			return NULL;
		else if ( !V_stricmp( type.type, "ITEM_DROPPER_PAINT" ) )
			nModel = item.pKeys->GetInt( "ITEM_PROPERTY_PAINT_TYPE" );
		if ( !sub.models.Count() )
			return NULL;
		nModel = clamp( nModel, 0, sub.models.Count() - 1 );
		IMaterial *pMaterial = Picture( sub.textures[nModel], MATERIAL_CULLED );
		if ( ppTexture )
			*ppTexture = sub.textures[nModel];
		if ( ppName )
			*ppName = sub.models[nModel];
		Face f;
		f.cell = item.cell;
		f.dir = item.Surface();
		const bool bBare = V_stristr( item.Type(), "_DOOR" ) && ( V_stristr( item.Type(), "EXIT" ) || !Seen( f, Eye() ) );
		return GetModel( sub.models[nModel], pMaterial, bBare );
	}
	static void ItemMatrix( const Item &item, matrix3x4_t &m )
	{
		AngleMatrix( item.angles, item.cell.Low() + Vector( 0.5f, 0.5f, 0.5f ) + item.local, m );
	}
	void Sign( IMatRenderContext *ctx, const char *pName, const matrix3x4_t &m, float x, float y, float flTall, float flWide, int nMaterial = 0, const Color *pTint = NULL )
	{
		static const int s_Corner[4][2] = { { -1, 1 }, { -1, -1 }, { 1, -1 }, { 1, 1 } };
		Vector c[4];
		for ( int i = 0; i < 4; i++ )
			VectorTransform( Vector( x + s_Corner[i][0] * flTall / 2, y + s_Corner[i][1] * flWide / 2, -0.49f ), m, c[i] );
		const bool bGlow = m_bGlow && pTint;
		BeginQuads( ctx, bGlow ? Faded() : Picture( pName, nMaterial ) );
		Quad( c[0], c[1], c[2], c[3], pTint ? Vector( pTint->r(), pTint->g(), pTint->b() ) / 255.0f : nMaterial ? Vector( 1, 1, 1 ) : Vector( 0.92f, 0.92f, 0.92f ), bGlow ? pTint->a() / 255.0f : 1 );
		EndQuads();
	}
	bool Shown( int n ) const
	{
		Face f;
		f.cell = m_Items[n].cell;
		f.dir = m_Items[n].Surface();
		return Seen( f, Eye() ) || V_stristr( m_Items[n].Type(), "_DOOR" );
	}
	bool Selected( int n ) const { return n == m_nItem; }
	bool Hovered( int n ) const { return n == m_nHoverItem; }
	bool Misplaced( int n ) const { const char ch = Problem( n ); return ch && ch <= 'G'; }
	bool Glows( int n ) const { return Selected( n ) || Hovered( n ) || Misplaced( n ); }
	Color Tint( int n ) const
	{
		const bool bSelected = Selected( n ), bHovered = Hovered( n );
		if ( Misplaced( n ) )
		{
			if ( bSelected )
				return m_bGlow ? Color( 255, 91, 13, bHovered ? 251 : 215 ) : bHovered ? Color( 255, 131, 33, 254 ) : Color( 247, 111, 23, 225 );
			return m_bGlow ? Color( 255, 41, 13, bHovered ? 155 : 115 ) : Color( 247, 71, 23, bHovered ? 254 : 218 );
		}
		Face f;
		f.cell = m_Items[n].cell;
		f.dir = m_Items[n].Surface();
		const bool bWhite = IsWhite( f );
		if ( bSelected )
		{
			if ( !m_bGlow )
				return bHovered ? Color( 255, 252, 230, 255 ) : Color( 255, 246, 214, 255 );
			if ( bHovered )
				return bWhite ? Color( 249, 235, 17, 115 ) : Color( 249, 255, 37, 80 );
			return bWhite ? Color( 238, 198, 0, 95 ) : Color( 255, 220, 15, 65 );
		}
		if ( !bHovered )
			return Color( 240, 240, 240, 255 );
		return !m_bGlow ? Color( 255, 255, 255, 255 ) : bWhite ? Color( 90, 90, 90, 205 ) : Color( 70, 70, 70, 205 );
	}
	void DrawTinted( IMatRenderContext *ctx, Model *pModel, const char *pTexture, const matrix3x4_t &m, Color tint )
	{
		IMaterial *pMaterial = m_bGlow ? GlowMaterial() : Picture( pTexture, MATERIAL_CULLED );
		pMaterial->ColorModulate( tint.r() / 255.0f, tint.g() / 255.0f, tint.b() / 255.0f );
		if ( m_bGlow )
			pMaterial->AlphaModulate( tint.a() / 255.0f );
		ctx->MatrixMode( MATERIAL_MODEL );
		ctx->LoadMatrix( m );
		ctx->Bind( pMaterial );
		pModel->pMesh->Draw();
		ctx->LoadIdentity();
		pMaterial->ColorModulate( 1, 1, 1 );
		pMaterial->AlphaModulate( 1 );
	}
	void DrawPart( IMatRenderContext *ctx, const char *pModel, const char *pTexture, const matrix3x4_t &m, Color tint )
	{
		Model *p = GetModel( pModel, Picture( pTexture, MATERIAL_CULLED ), false );
		if ( p && m_pHit )
			m_pHit->bHit |= HitModel( *p, m, m_pHit->eye, m_pHit->dir, m_pHit->flBest );
		else if ( p )
			DrawTinted( ctx, p, pTexture, m, tint );
	}
	void DrawItem( IMatRenderContext *ctx, int nItem )
	{
		const char *pTexture;
		Model *pModel = ItemModel( nItem, &pTexture );
		if ( !pModel )
			return;
		const Item &item = m_Items[nItem];
		Face f;
		f.cell = item.cell;
		f.dir = item.Surface();
		if ( !Shown( nItem ) )
			return;
		matrix3x4_t m;
		ItemMatrix( item, m );
		const Color tint = Tint( nItem );
		if ( V_stricmp( item.Type(), "ITEM_OBSERVATION_ROOM" ) )
			DrawTinted( ctx, pModel, pTexture, m, tint );
		else
			Sign( ctx, "window", m, 0, 0.5f, 1, 2, 0, &tint );
		if ( !m_bGlow && Is( nItem, "ITEM_COOP_EXIT_DOOR" ) && Seen( f, Eye() ) )
		{
			Sign( ctx, "signage_doorexit_coop_orange.png", m, 0.625f, 0.125f, 0.2375f, 0.2375f, MATERIAL_FADED );
			Sign( ctx, "signage_doorexit_coop_blue.png", m, 0.625f, -0.125f, 0.2375f, 0.2375f, MATERIAL_FADED );
		}
	}

	float PaletteTop() const { return m_nTall / m_flScale / 2 - 258; }
	bool OverPalette( float x, float y ) const { return x < PALETTE_WIDTH + 10 + m_flSlide && y > PaletteTop() - 26 && y < PaletteTop() + 519; }
	int MenuTitleAt( float x, float y ) const { return x < 0 || y >= 34 || x >= 225 ? -1 : x < 65 ? 0 : x < 140 ? 1 : 2; }
	int MenuRowAt( float x, float y ) const
	{
		if ( m_nMenu < 0 || x < s_Menus[m_nMenu].x - 4 || x >= s_Menus[m_nMenu].x - 4 + MENU_WIDTH || y < 38 )
			return -1;
		const int nRow = ( y - 38 ) / MENU_ROW;
		return nRow < s_Menus[m_nMenu].nItems ? nRow : -1;
	}
	int ToolAt( float x, float y ) const
	{
		const float f = ( x - m_nWide / m_flScale / 2 + 88 ) / 45;
		return y < 32 && f >= 0 && f < ARRAYSIZE( s_Tools ) ? (int)f : -1;
	}
	bool OverPanel( int nX, int nY ) const
	{
		const float x = nX / m_flScale, y = nY / m_flScale;
		return m_nMenu >= 0 || m_bControls || m_Rows.Count() || MenuTitleAt( x, y ) >= 0 || ToolAt( x, y ) >= 0 || OverPalette( x, y );
	}
	int PaletteAt( float x, float y ) const
	{
		x -= 26 + m_flSlide;
		y -= PaletteTop() + 6;
		if ( m_nMenu >= 0 || x < 0 || y < 0 || x >= PALETTE_COLS * 61 || y >= PALETTE_ROWS * 61 )
			return -1;
		FOR_EACH_VEC( m_Types, t )
			FOR_EACH_VEC( m_Types[t]->subs, u )
			{
				const SubType *p = m_Types[t]->subs[u];
				if ( !p->image.IsEmpty() && p->col == (int)( x / 61 ) && p->row == (int)( y / 61 ) )
					return t * 100 + u;
			}
		return -1;
	}
	CUtlString PuzzleDir()
	{
		char szDir[MAX_PATH];
		V_strncpy( szDir, engine->GetSaveDirName(), sizeof( szDir ) );
		V_FixSlashes( szDir );
		V_StripTrailingSlash( szDir );
		const char *pId = V_strrchr( szDir, CORRECT_PATH_SEPARATOR );
		CUtlString dir = CFmtStr( "puzzles%c%s", CORRECT_PATH_SEPARATOR, pId ? pId + 1 : szDir ).Access();
		g_pFullFileSystem->CreateDirHierarchy( dir.Get(), "DEFAULT_WRITE_PATH" );
		return dir;
	}

	bool Export( const char *pText, CUtlBuffer &vmf )
	{
		KeyValues *pChamber = new KeyValues( "portal2_puzzle" ), *pItems = new KeyValues( "ItemData" );
		KeyValues::AutoDelete freeChamber( pChamber ), freeItems( pItems );
		pChamber->UsesEscapeSequences( true );
		return pChamber->LoadFromBuffer( "chamber", pText ) && pItems->LoadFromFile( g_pFullFileSystem, "scripts/editoritems.txt", "GAME" )
			&& ExportChamber( pChamber, pItems, vmf );
	}

	void CompileDone()
	{
		V_memset( m_nCompile, 0, sizeof( m_nCompile ) );
		m_flCompileTime = Plat_FloatTime() - m_flCompileStart;
		m_bUncompiled = false;
		Msg( "chamber built in %.1f seconds\n", m_flCompileTime );
		if ( m_Info.m_bIsCoop == IsInCoopSession() )
			engine->ClientCmd_Unrestricted( "puzzlemaker_show 0; changelevel puzzlemaker/preview" );
		else
			engine->ClientCmd_Unrestricted( CFmtStr( "puzzlemaker_show 0; puzzlemaker_switch_session puzzlemaker/preview %s", m_Info.m_bIsCoop ? "mp" : "sp" ) );
	}

	void LoadTypes()
	{
		if ( m_Types.Count() )
			return;
		static const char *const s_Texts[][2] = {
			{ "PORTAL2_PuzzleMaker_CompileFailed_OverLimits", "This test chamber is too big to build. Please remove some items or walls." },
			{ "PORTAL2_PuzzleEditor_Budget_Warning_Edicts", "This chamber has nearly as many items as the game can handle" },
			{ "PORTAL2_PuzzleEditor_Budget_Warning_Brushes", "This chamber has nearly as many walls as the game can handle" },
			{ "PORTAL2_PuzzleEditor_Budget_Warning_Overlays", "This chamber has nearly as many lines and signs as the game can handle" },
			{ "PORTAL2_PuzzleEditor_Budget_Error_Edicts", "This chamber has too many items to build" },
			{ "PORTAL2_PuzzleEditor_Budget_Error_Brushes", "This chamber has too many walls to build" },
			{ "PORTAL2_PuzzleEditor_Budget_Error_Overlays", "This chamber has too many lines and signs to build" } };
		for ( int i = 0; i < ARRAYSIZE( s_Texts ); i++ )
			if ( !g_pVGuiLocalize->Find( CFmtStr( "#%s", s_Texts[i][0] ) ) )
			{
				wchar_t wszText[128];
				g_pVGuiLocalize->ConvertANSIToUnicode( s_Texts[i][1], wszText, sizeof( wszText ) );
				g_pVGuiLocalize->AddString( s_Texts[i][0], wszText, "" );
			}
		KeyValues *pFile = new KeyValues( "ItemData" );
		KeyValues::AutoDelete autoDelete( pFile );
		if ( !pFile->LoadFromFile( g_pFullFileSystem, "scripts/editoritems.txt", "GAME" ) )
			Warning( "chamber editor: scripts/editoritems.txt is missing\n" );
		FOR_EACH_TRUE_SUBKEY( pFile, pItem )
		{
			if ( V_stricmp( pItem->GetName(), "Item" ) )
				continue;
			ItemType *pType = new ItemType;
			pType->type = pItem->GetString( "Type" );
			KeyValues *pEditor = pItem->FindKey( "Editor", true );
			if ( const char *pKey = ChamberPropertyKey( pEditor->GetString( "SubTypeProperty" ) ) )
				pType->subProperty = pKey;
			pType->facing = pEditor->GetString( "DesiredFacing" );
			pType->bTakesSpace = pEditor->GetInt( "OccupiesVoxel", 1 ) != 0;
			pType->bSends = pItem->FindKey( "Exporting/Outputs/CONNECTION_STANDARD" ) != NULL;
			pType->bReceives = pItem->FindKey( "Exporting/Inputs/CONNECTION_STANDARD" ) != NULL;
			const char *pHandle = pEditor->GetString( "MovementHandle" );
			pType->nHandle = V_stristr( pHandle, "4_DIR" ) ? HANDLE_TURN : V_stristr( pHandle, "36_DIR" ) ? HANDLE_TURN_FREE : V_stristr( pHandle, "5_POS" ) ? HANDLE_CENTER_OR_EDGE
				: V_stristr( pHandle, "_POSITIONS" ) ? HANDLE_SLIDE : HANDLE_NONE;
			const char *pBad = pEditor->GetString( "InvalidSurface" );
			pType->bNoFloor = V_stristr( pBad, "FLOOR" ) != NULL;
			pType->bNoWall = V_stristr( pBad, "WALL" ) != NULL;
			pType->bNoCeiling = V_stristr( pBad, "CEILING" ) != NULL;
			if ( KeyValues *pEmbedded = pItem->FindKey( "Exporting/EmbeddedVoxels" ) )
				FOR_EACH_TRUE_SUBKEY( pEmbedded, p )
				{
					Cell a, b, c;
					const bool bVolume = !V_stricmp( p->GetName(), "Volume" );
					sscanf( p->GetString( bVolume ? "Pos1" : "Pos", "0 0 0" ), "%d %d %d", &a[0], &a[1], &a[2] );
					b = a;
					if ( bVolume )
						sscanf( p->GetString( "Pos2" ), "%d %d %d", &b[0], &b[1], &b[2] );
					for ( c[0] = MIN( a[0], b[0] ); c[0] <= MAX( a[0], b[0] ); c[0]++ )
						for ( c[1] = MIN( a[1], b[1] ); c[1] <= MAX( a[1], b[1] ); c[1]++ )
							for ( c[2] = MIN( a[2], b[2] ); c[2] <= MAX( a[2], b[2] ); c[2]++ )
								pType->embedded.AddToTail( c );
				}
			KeyValues *pProperties = pItem->FindKey( "Properties" );
			pType->pProperties = pProperties ? pProperties->MakeCopy() : NULL;
			FOR_EACH_TRUE_SUBKEY( pEditor, pSub )
			{
				if ( V_stricmp( pSub->GetName(), "SubType" ) )
					continue;
				SubType *p = new SubType;
				p->name = pSub->GetString( "Name" );
				p->col = p->row = 0;
				FOR_EACH_TRUE_SUBKEY( pSub, pPart )
				{
					if ( !V_stricmp( pPart->GetName(), "Model" ) )
					{
						const char *pModel = pPart->GetString( "ModelName" );
						p->models.AddToTail( V_stricmp( pModel, "laserfield.3ds" ) ? pModel : "fizzler.3ds" );
						p->textures.AddToTail( pPart->GetString( "TextureName" ) );
					}
					else if ( !V_stricmp( pPart->GetName(), "Sounds" ) )
						p->pSounds = pPart->MakeCopy();
					else if ( !V_stricmp( pPart->GetName(), "Palette" ) )
					{
						p->image = pPart->GetString( "Image" );
						p->tooltip = pPart->GetString( "Tooltip" );
						sscanf( pPart->GetString( "Position" ), "%d %d", &p->col, &p->row );
					}
				}
				pType->subs.AddToTail( p );
			}
			m_Types.AddToTail( pType );
		}
	}

	void ClearSelection()
	{
		m_Selection.RemoveAll();
		m_bVolume = false;
	}
	bool InVolume( const Cell &c ) const
	{
		for ( int i = 0; i < 3; i++ )
			if ( c[i] < m_VolumeLow[i] || c[i] > m_VolumeHigh[i] )
				return false;
		return true;
	}
	void VolumeEdge( int i, Vector &a, Vector &b ) const
	{
		const int along = i / 4, u = ( along + 1 ) % 3, v = ( along + 2 ) % 3;
		a[along] = m_VolumeLow[along];
		b[along] = m_VolumeHigh[along] + 1;
		a[u] = b[u] = ( i & 1 ) ? m_VolumeHigh[u] + 1 : m_VolumeLow[u];
		a[v] = b[v] = ( i & 2 ) ? m_VolumeHigh[v] + 1 : m_VolumeLow[v];
	}
	void VolumeFaces()
	{
		AllFaces( m_Selection );
		for ( int i = m_Selection.Count() - 1; i >= 0; i-- )
			if ( !InVolume( m_Selection[i].cell ) && !InVolume( m_Selection[i].cell.Step( m_Selection[i].dir ) ) )
				m_Selection.Remove( i );
	}
	void SelectVolume( const Face &a, const Face &b )
	{
		m_bVolume = true;
		for ( int i = 0; i < 3; i++ )
		{
			const Face &low = a.cell[i] <= b.cell[i] ? a : b, &high = a.cell[i] <= b.cell[i] ? b : a;
			int lo = low.cell[i], hi = high.cell[i];
			if ( lo != hi )
			{
				lo += low.dir == i * 2 + 1;
				hi -= high.dir == i * 2;
			}
			m_VolumeLow[i] = MIN( lo, hi );
			m_VolumeHigh[i] = MAX( lo, hi );
		}
		VolumeFaces();
	}
	void Keep( Room &room )
	{
		memcpy( room.open, m_Open, sizeof( m_Open ) );
		memcpy( room.white, m_White, sizeof( m_White ) );
		room.cells.RemoveAll();
		room.lengths.RemoveAll();
		FOR_EACH_VEC( m_Items, k )
		{
			room.cells.AddToTail( m_Items[k].cell );
			room.lengths.AddToTail( IsExtent( k ) ? ExtentLength( k ) : 0 );
		}
		room.low = m_VolumeLow;
		room.high = m_VolumeHigh;
	}
	void PutBack( const Room &room )
	{
		memcpy( m_Open, room.open, sizeof( m_Open ) );
		memcpy( m_White, room.white, sizeof( m_White ) );
		FOR_EACH_VEC( m_Items, k )
			m_Items[k].cell = room.cells[k];
		m_VolumeLow = room.low;
		m_VolumeHigh = room.high;
		VolumeFaces();
		m_bMarksOld = m_bBudgetOld = true;
	}
	void FitParts( const CUtlVector< int > &lengths )
	{
		FOR_EACH_VEC( m_Items, k )
		{
			if ( IsExtent( k ) )
				SetExtent( k, lengths[k] );
			else if ( ( Is( k, "ITEM_CUBE" ) || Is( k, "ITEM_PAINT_SPLAT" ) ) && Dropper( k ) >= 0 )
				PutDropper( k, Dropper( k ) );
		}
	}
	bool IsDropper( int n ) const { return Is( n, "ITEM_DROPPER_CUBE" ) || Is( n, "ITEM_DROPPER_PAINT" ); }
	bool HasWall( int n ) const
	{
		const Cell c = m_Items[n].cell, up = c.Step( 5 );
		const int dir = m_Items[n].Surface();
		return IsOpen( c ) && !IsOpen( c.Step( dir ) ) && ( !IsTall( m_Items[n].Type() ) || ( IsOpen( up ) && !IsOpen( up.Step( dir ) ) ) );
	}
	static bool &WhiteIn( Room &room, const Face &f )
	{
		const Cell c = ( f.dir & 1 ) ? f.cell.Step( f.dir ) : f.cell;
		return room.white[c[0]][c[1]][c[2]][f.dir / 2];
	}
	bool StepVolume( int dir )
	{
		static Room s_Was;
		Keep( s_Was );
		CUtlVector< bool > stood, moves;
		FOR_EACH_VEC( m_Items, k )
		{
			stood.AddToTail( HasWall( k ) );
			moves.AddToTail( InVolume( m_Items[k].cell ) );
		}
		const int a = dir / 2;
		Cell c;
		for ( c[0] = m_VolumeLow[0]; c[0] <= m_VolumeHigh[0]; c[0]++ )
			for ( c[1] = m_VolumeLow[1]; c[1] <= m_VolumeHigh[1]; c[1]++ )
				for ( c[2] = m_VolumeLow[2]; c[2] <= m_VolumeHigh[2]; c[2]++ )
				{
					const Cell to = c.Step( dir ), behind = c.Step( dir ^ 1 );
					const bool bOpen = s_Was.open[c[0]][c[1]][c[2]], bLast = c[a] == ( ( dir & 1 ) ? m_VolumeLow[a] : m_VolumeHigh[a] );
					if ( bOpen && !to.Inside() )
					{
						Note( "The chamber cannot get any bigger that way" );
						PutBack( s_Was );
						return false;
					}
					if ( to.Inside() )
						m_Open[to[0]][to[1]][to[2]] = bOpen;
					if ( bLast )
						m_Open[c[0]][c[1]][c[2]] = behind.Inside() && s_Was.open[behind[0]][behind[1]][behind[2]];
				}
		for ( c[0] = m_VolumeLow[0]; c[0] <= m_VolumeHigh[0]; c[0]++ )
			for ( c[1] = m_VolumeLow[1]; c[1] <= m_VolumeHigh[1]; c[1]++ )
				for ( c[2] = m_VolumeLow[2]; c[2] <= m_VolumeHigh[2]; c[2]++ )
				{
					const bool bLast = c[a] == ( ( dir & 1 ) ? m_VolumeLow[a] : m_VolumeHigh[a] );
					for ( int d = 0; d < 6; d++ )
					{
						Face from, to;
						from.cell = c;
						from.dir = d;
						to.cell = c.Step( dir );
						to.dir = d;
						if ( to.cell.Inside() && ( to.cell.Step( d ) ).Inside() )
							White( to ) = WhiteIn( s_Was, from );
						to = from;
						from.cell = c.Step( dir ^ 1 );
						if ( bLast && d / 2 != a && from.cell.Inside() && c.Inside() )
							White( to ) = WhiteIn( s_Was, from );
					}
				}
		Cell lo, hi;
		Bounds( lo, hi );
		const char *pWhy = NULL;
		for ( int i = 0; i < 3; i++ )
			if ( hi[i] - lo[i] >= MAX_SIZE )
				pWhy = "The chamber cannot get any bigger that way";
		FOR_EACH_VEC( m_Items, k )
			if ( moves[k] )
				m_Items[k].cell = m_Items[k].cell.Step( dir );
		m_VolumeLow = m_VolumeLow.Step( dir );
		m_VolumeHigh = m_VolumeHigh.Step( dir );
		FOR_EACH_VEC( m_Items, k )
			if ( !IsExtent( k ) && !IsDropper( k ) && ( ( stood[k] && !HasWall( k ) ) || ( !moves[k] && InVolume( m_Items[k].cell ) ) ) )
				pWhy = "An item is in the way";
		if ( pWhy )
		{
			Note( pWhy );
			PutBack( s_Was );
			return false;
		}
		return true;
	}
	int MoveVolume( int nWanted )
	{
		CUtlVector< int > lengths;
		FOR_EACH_VEC( m_Items, k )
			lengths.AddToTail( IsExtent( k ) ? ExtentLength( k ) : 0 );
		int n = 0;
		while ( n != nWanted && StepVolume( nWanted > 0 ? m_nGrabDir : m_nGrabDir ^ 1 ) )
			n += nWanted > 0 ? 1 : -1;
		FitParts( lengths );
		VolumeFaces();
		return n;
	}
	bool FillVolume( bool bFill )
	{
		CUtlVector< Face > before;
		AllFaces( before );
		bool bAny = false;
		Cell c;
		for ( c[0] = m_VolumeLow[0]; c[0] <= m_VolumeHigh[0]; c[0]++ )
			for ( c[1] = m_VolumeLow[1]; c[1] <= m_VolumeHigh[1]; c[1]++ )
				for ( c[2] = m_VolumeLow[2]; c[2] <= m_VolumeHigh[2]; c[2]++ )
					bAny |= c.Inside() && IsOpen( c ) == bFill;
		if ( !bAny )
			return false;
		CUtlVector< int > gone;
		FOR_EACH_VEC( m_Items, k )
		{
			if ( IsExtent( k ) || IsDropper( k ) )
				continue;
			const Cell at = m_Items[k].cell;
			const int dir = m_Items[k].Surface();
			const bool bTall = IsTall( m_Items[k].Type() );
			if ( !InVolume( at ) && !( bTall && InVolume( at.Step( 5 ) ) ) && ( bFill || ( !InVolume( at.Step( dir ) ) && !( bTall && InVolume( at.Step( 5 ).Step( dir ) ) ) ) ) )
				continue;
			if ( !CanDelete( k ) )
			{
				Note( "Every chamber needs exactly one of the items in there" );
				return false;
			}
			gone.AddToTail( k );
		}
		Remember();
		Play( bFill ? "ExtrudeGeo" : "CarveGeo" );
		CUtlVector< KeyValues * > keys;
		FOR_EACH_VEC( gone, i )
			keys.AddToTail( m_Items[gone[i]].pKeys );
		FOR_EACH_VEC( keys, i )
			FOR_EACH_VEC( m_Items, k )
				if ( m_Items[k].pKeys == keys[i] )
				{
					DeleteItem( k );
					break;
				}
		CUtlVector< int > lengths;
		FOR_EACH_VEC( m_Items, k )
			lengths.AddToTail( IsExtent( k ) ? ExtentLength( k ) : 0 );
		for ( c[0] = m_VolumeLow[0]; c[0] <= m_VolumeHigh[0]; c[0]++ )
			for ( c[1] = m_VolumeLow[1]; c[1] <= m_VolumeHigh[1]; c[1]++ )
				for ( c[2] = m_VolumeLow[2]; c[2] <= m_VolumeHigh[2]; c[2]++ )
					if ( c.Inside() )
						m_Open[c[0]][c[1]][c[2]] = !bFill;
		CUtlVector< Face > after;
		AllFaces( after );
		FOR_EACH_VEC( after, i )
			if ( before.Find( after[i] ) == before.InvalidIndex() )
				White( after[i] ) = true;
		FitParts( lengths );
		VolumeFaces();
		return true;
	}

	void SelectBetween( const Face &a, const Face &b )
	{
		if ( a.dir != b.dir || a.cell[a.dir / 2] != b.cell[a.dir / 2] )
		{
			SelectVolume( a, b );
			return;
		}
		m_bVolume = false;
		m_Selection = m_Kept;
		const int u = ( a.dir / 2 + 1 ) % 3, v = ( a.dir / 2 + 2 ) % 3;
		Face f = a;
		for ( int i = MIN( a.cell[u], b.cell[u] ); i <= MAX( a.cell[u], b.cell[u] ); i++ )
			for ( int j = MIN( a.cell[v], b.cell[v] ); j <= MAX( a.cell[v], b.cell[v] ); j++ )
			{
				f.cell[u] = i;
				f.cell[v] = j;
				if ( IsOpen( f.cell ) && !IsOpen( f.cell.Step( f.dir ) ) && m_Selection.Find( f ) == m_Selection.InvalidIndex() )
					m_Selection.AddToTail( f );
			}
	}

	bool Push( bool bPush, bool bDragged = false )
	{
		if ( m_bVolume )
			return FillVolume( bPush );
		if ( !m_Selection.Count() )
			return false;
		Cell lo, hi;
		Bounds( lo, hi );
		FOR_EACH_VEC( m_Selection, i )
		{
			const Face &f = m_Selection[i];
			const Cell to = f.cell.Step( bPush ? f.dir ^ 1 : f.dir );
			const int a = f.dir / 2;
			if ( !bPush && ( !to.Inside() || MAX( hi[a], to[a] ) - MIN( lo[a], to[a] ) >= MAX_SIZE || !to.Step( f.dir ).Inside() ) )
			{
				Note( "The chamber cannot get any bigger that way" );
				return false;
			}
			if ( bPush && !IsOpen( to ) )
			{
				Note( "There is no room to push that wall in" );
				return false;
			}
			FOR_EACH_VEC( m_Items, k )
			{
				const bool bHere = m_Items[k].cell == f.cell && !IsExtent( k ), bMoves = bHere && m_Items[k].Surface() == f.dir;
				if ( bPush && ( ( bHere && !bMoves ) || ( bMoves && Occupied( to, f.dir, k ) ) ) )
				{
					Note( "An item is in the way" );
					return false;
				}
			}
		}
		if ( bDragged )
			Changed();
		else
			Remember();
		Play( bPush ? "ExtrudeGeo" : "CarveGeo" );
		CUtlVector< int > lengths;
		FOR_EACH_VEC( m_Items, k )
			lengths.AddToTail( IsExtent( k ) ? ExtentLength( k ) : 0 );
		CUtlVector< bool > white;
		FOR_EACH_VEC( m_Selection, i )
			white.AddToTail( White( m_Selection[i] ) );
		CUtlVector< Face > before;
		AllFaces( before );
		FOR_EACH_VEC( m_Selection, i )
		{
			Face &f = m_Selection[i];
			const Cell from = f.cell, to = f.cell.Step( bPush ? f.dir ^ 1 : f.dir );
			const Cell &change = bPush ? from : to;
			m_Open[change[0]][change[1]][change[2]] = !bPush;
			FOR_EACH_VEC( m_Items, k )
				if ( m_Items[k].cell == from && m_Items[k].Surface() == f.dir && !IsExtent( k ) )
					m_Items[k].cell = to;
			f.cell = to;
		}
		FOR_EACH_VEC( m_Items, k )
			if ( lengths[k] || IsExtent( k ) )
				SetExtent( k, lengths[k] );
		FOR_EACH_VEC( m_Selection, i )
		{
			const Cell from = m_Selection[i].cell.Step( bPush ? m_Selection[i].dir : m_Selection[i].dir ^ 1 );
			for ( int d = 0; d < 6; d++ )
			{
				Face f;
				f.cell = bPush ? from.Step( d ) : m_Selection[i].cell;
				f.dir = bPush ? d ^ 1 : d;
				if ( IsOpen( f.cell ) && !IsOpen( f.cell.Step( f.dir ) ) && before.Find( f ) == before.InvalidIndex() )
					White( f ) = white[i];
			}
		}
		for ( int i = m_Selection.Count() - 1; i >= 0; i-- )
			if ( !IsOpen( m_Selection[i].cell ) || IsOpen( m_Selection[i].cell.Step( m_Selection[i].dir ) ) )
				m_Selection.Remove( i );
		return true;
	}

	static Vector Center( const Cell &c ) { return c.Low() + Vector( 0.5f, 0.5f, 0.5f ); }
	static Vector Column( const matrix3x4_t &m, int i ) { return Vector( m[0][i], m[1][i], m[2][i] ); }
	static Vector Axis( const Item &item, int i )
	{
		matrix3x4_t m;
		AngleMatrix( item.angles, m );
		return Column( m, i );
	}
	static int DirOf( const Vector &v )
	{
		int nBest = 0;
		for ( int d = 1; d < 6; d++ )
			if ( DotProduct( DirVector( d ), v ) > DotProduct( DirVector( nBest ), v ) )
				nBest = d;
		return nBest;
	}
	static QAngle Facing( const Vector &forward, const Vector &up )
	{
		QAngle angles;
		matrix3x4_t m( forward, CrossProduct( up, forward ), up, vec3_origin );
		MatrixAngles( m, angles );
		for ( int i = 0; i < 3; i++ )
			angles[i] = RoundFloatToInt( angles[i] );
		return angles;
	}
	static Cell Along( Cell c, const Vector &v, int n )
	{
		for ( int i = 0; i < 3; i++ )
			c[i] += RoundFloatToInt( v[i] ) * n;
		return c;
	}
	bool Is( int nItem, const char *pType ) const { return m_Items.IsValidIndex( nItem ) && !V_stricmp( m_Items[nItem].Type(), pType ); }
	bool IsExtent( int nItem ) const { return V_stristr( m_Items[nItem].Type(), "_EXTENT" ) != NULL; }
	int Linked( int nItem, const char *pLink ) const
	{
		FOR_EACH_VEC( m_Links, i )
			if ( !V_stricmp( m_Links[i].type, pLink ) && ( m_Links[i].nFrom == nItem || m_Links[i].nTo == nItem ) )
				return m_Links[i].nFrom == nItem ? m_Links[i].nTo : m_Links[i].nFrom;
		return -1;
	}
	int Dropper( int nItem ) const
	{
		const int n = Linked( nItem, "CONNECTION_BOX_DROPPER" );
		return n >= 0 ? n : Linked( nItem, "CONNECTION_PAINT_DROPPER" );
	}
	void AddLink( int nFrom, int nTo, const char *pType )
	{
		Link link;
		link.nFrom = nFrom;
		link.nTo = nTo;
		link.type = pType;
		m_Links.AddToTail( link );
	}

	static bool IsTall( const char *pType ) { return StringHasPrefix( pType, "ITEM_COOP_" ); }
	bool Covers( int i, const Cell &c, int dir ) const
	{
		return m_Items[i].Surface() == dir && ( m_Items[i].cell == c || ( IsTall( m_Items[i].Type() ) && m_Items[i].cell.Step( 5 ) == c ) );
	}
	void SetCoop( bool bCoop )
	{
		static const char *const s_Doors[][2] = { { "ITEM_ENTRY_DOOR", "ITEM_COOP_ENTRY_DOOR" }, { "ITEM_EXIT_DOOR", "ITEM_COOP_EXIT_DOOR" } };
		Remember();
		m_Info.m_bIsCoop = bCoop;
		FOR_EACH_VEC( m_Items, i )
			for ( int d = 0; d < ARRAYSIZE( s_Doors ); d++ )
				if ( Is( i, s_Doors[d][!bCoop] ) )
				{
					KeyValues *pKeys = m_Items[i].pKeys;
					const bool bOpen = bCoop ? pKeys->GetInt( "ITEM_PROPERTY_START_OPEN", 1 ) != 0 : !pKeys->GetInt( "ITEM_PROPERTY_COOP_EXIT_STARTS_LOCKED" );
					pKeys->SetString( "Type", s_Doors[d][bCoop] );
					if ( d )
					{
						pKeys->SetInt( "ITEM_PROPERTY_START_OPEN", bOpen );
						pKeys->SetInt( "ITEM_PROPERTY_COOP_EXIT_STARTS_LOCKED", !bOpen );
					}
					break;
				}
	}
	void PickDoors()
	{
		FOR_EACH_VEC( m_Items, i )
			if ( V_stristr( m_Items[i].Type(), "_DOOR" ) && m_Items[i].pKeys->GetInt( "DoorInstanceID", -1 ) < 0 )
				m_Items[i].pKeys->SetInt( "DoorInstanceID", RandomInt( 0, V_stristr( m_Items[i].Type(), "ENTRY" ) ? 6 : 3 ) );
	}
	bool Occupied( const Cell &c, int dir, int nExcept = -1, bool bStrip = false ) const
	{
		int nStrips = 0;
		FOR_EACH_VEC( m_Items, i )
		{
			if ( i == nExcept || !Covers( i, c, dir ) )
				continue;
			const int t = FindType( m_Items[i].Type() );
			if ( t >= 0 && nExcept < 0 && bStrip && !V_stricmp( m_Items[i].Type(), "ITEM_LIGHT_PANEL" ) && ++nStrips < 4 )
				continue;
			if ( t < 0 || m_Types[t]->bTakesSpace )
				return true;
		}
		return false;
	}
	const char *WhyNot( int t, const Face &f, int nExcept ) const
	{
		const ItemType &type = *m_Types[t];
		if ( ( f.dir == 4 && type.bNoFloor ) || ( f.dir == 5 && type.bNoCeiling ) || ( f.dir < 4 && type.bNoWall ) || ( f.dir != 4 && !V_stricmp( type.type, "ITEM_GOO" ) ) )
			return "That item does not fit on this surface";
		if ( type.bTakesSpace && Occupied( f.cell, f.dir, nExcept, !V_stricmp( type.type, "ITEM_LIGHT_PANEL" ) ) )
			return "There is already an item there";
		if ( IsTall( type.type ) && Occupied( f.cell.Step( 5 ), f.dir, nExcept ) )
			return "There is an item in the way";
		if ( !V_stricmp( type.type, "ITEM_PISTON_PLATFORM" ) && !IsOpen( f.cell.Step( f.dir ^ 1 ) ) )
			return "The platform needs room to move";
		return NULL;
	}
	QAngle DefaultAngles( const ItemType &type, int dir ) const
	{
		const Vector up = -DirVector( dir );
		if ( dir >= 4 )
			return dir == 4 ? QAngle( 0, 0, 0 ) : QAngle( 0, 0, 180 );
		if ( !V_stricmp( type.facing, "DESIRES_DOWN" ) )
			return Facing( Vector( 0, 0, -1 ), up );
		if ( !V_stricmp( type.facing, "DESIRES_HORIZONTAL" ) )
			return Facing( CrossProduct( Vector( 0, 0, 1 ), up ), up );
		return Facing( Vector( 0, 0, 1 ), up );
	}

	void Place( const Face &f )
	{
		const ItemType &type = *m_Types[m_nPlaceType];
		if ( const char *pWhy = WhyNot( m_nPlaceType, f, -1 ) )
		{
			Note( pWhy );
			return;
		}
		Remember();
		KeyValues *pKeys = AddItem( type.type, f.cell, DefaultAngles( type, f.dir ), true );
		if ( type.pProperties )
			FOR_EACH_TRUE_SUBKEY( type.pProperties, p )
				if ( const char *pKey = ChamberPropertyKey( p->GetName() ) )
					pKeys->SetString( pKey, p->GetString( "DefaultValue", "0" ) );
		if ( !type.subProperty.IsEmpty() )
			pKeys->SetInt( type.subProperty, m_nPlaceSub );
		m_nItem = m_Items.Count() - 1;
		if ( IsStrip( m_nItem ) )
			PutStrip( m_nItem );
		MakeParts( m_nItem );
		ClearSelection();
		m_nPlaceType = -1;
		PlayItem( m_nItem, "SOUND_CREATED" );
		m_nHeard = m_nItem;
	}
	bool IsStrip( int n ) const { return Is( n, "ITEM_LIGHT_PANEL" ); }
	bool SameWall( int a, int b ) const { return a != b && m_Items[a].cell == m_Items[b].cell && m_Items[a].Surface() == m_Items[b].Surface(); }
	bool StripsTouch( int a, int b ) const
	{
		return fabs( DotProduct( Axis( m_Items[a], 0 ), Axis( m_Items[b], 0 ) ) ) < 0.5f || ( m_Items[a].local - m_Items[b].local ).Length() < 0.2f;
	}
	bool StripFree( int n ) const
	{
		FOR_EACH_VEC( m_Items, i )
			if ( IsStrip( i ) && SameWall( i, n ) && StripsTouch( i, n ) )
				return false;
		return true;
	}
	void PutStrip( int n )
	{
		static const float s_flSlots[] = { 0.125f, -0.125f, 0.375f, -0.375f };
		FOR_EACH_VEC( m_Items, i )
			if ( IsStrip( i ) && SameWall( i, n ) )
			{
				m_Items[n].angles = m_Items[i].angles;
				break;
			}
		for ( int i = 0; i < ARRAYSIZE( s_flSlots ); i++ )
		{
			m_Items[n].local = Axis( m_Items[n], 0 ) * s_flSlots[i];
			if ( StripFree( n ) )
				return;
		}
	}
	int AddPart( int nOwner, const char *pType, const QAngle &angles, const char *pLink )
	{
		AddItem( pType, m_Items[nOwner].cell, angles, false );
		AddLink( nOwner, m_Items.Count() - 1, pLink );
		return m_Items.Count() - 1;
	}
	void MakeParts( int n )
	{
		const Vector f = Axis( m_Items[n], 0 ), l = Axis( m_Items[n], 1 ), u = Axis( m_Items[n], 2 );
		if ( Is( n, "ITEM_BARRIER_HAZARD" ) )
		{
			AddPart( n, "ITEM_BARRIER_HAZARD_EXTENT", Facing( -l, f ), s_szExtent );
			AddPart( n, "ITEM_BARRIER_HAZARD_EXTENT", Facing( l, f ), s_szExtent );
		}
		else if ( Is( n, "ITEM_BARRIER" ) )
		{
			AddPart( n, "ITEM_BARRIER_EXTENT", Facing( -l, f ), s_szExtent );
			AddPart( n, "ITEM_BARRIER_EXTENT", Facing( u, f ), s_szExtent );
			AddPart( n, "ITEM_BARRIER_EXTENT", Facing( l, f ), s_szExtent );
		}
		else if ( Is( n, "ITEM_RAIL_PLATFORM" ) )
		{
			const Vector ways[4] = { f, -l, -f, l };
			for ( int i = 0; i < 4; i++ )
				AddPart( n, "ITEM_RAIL_PLATFORM_EXTENT", Facing( ways[i], u ), s_szExtent );
		}
		else if ( Is( n, "ITEM_PISTON_PLATFORM" ) )
		{
			for ( int i = 0; i < 2; i++ )
			{
				const int nPart = AddPart( n, "ITEM_PISTON_PLATFORM_EXTENT", m_Items[n].angles, s_szExtent );
				m_Items[nPart].pKeys->SetInt( "EndHandle", i );
				SetExtent( nPart, i );
			}
		}
		else if ( Is( n, "ITEM_CATAPULT" ) )
		{
			const int nPart = AddPart( n, "ITEM_CATAPULT_TARGET", m_Items[n].angles, s_szTarget );
			m_Items[nPart].pKeys->SetString( "ITEM_PROPERTY_VERTICAL_ALIGNMENT", "0" );
			m_Items[n].pKeys->SetFloat( "CatapultHeight", 2 );
			const Cell to = Along( m_Items[n].cell, -DirVector( DirOf( f ) ^ 1 ), 2 );
			if ( IsOpen( to ) && IsOpen( Along( to, f, -1 ) ) && !IsOpen( Along( to, u, -1 ) ) )
				m_Items[nPart].cell = to;
			AimCatapult( n );
		}
		else if ( m_Items[n].pKeys->GetInt( "ITEM_PROPERTY_DROPPER_ENABLED" ) )
			AddDropper( n );
	}

	void PutDropper( int nItem, int nDropper )
	{
		Cell c = m_Items[nItem].cell;
		while ( IsOpen( c.Step( 5 ) ) )
			c = c.Step( 5 );
		m_Items[nDropper].cell = c;
		const int dir = m_Items[nItem].Surface();
		if ( Is( nDropper, "ITEM_DROPPER_PAINT" ) )
			m_Items[nItem].pKeys->SetInt( "ITEM_PROPERTY_VERTICAL_ALIGNMENT", dir >= 4 );
		CopyOptions( nItem, nDropper );
	}
	void AddDropper( int n )
	{
		const bool bCube = Is( n, "ITEM_CUBE" );
		const int nDropper = AddPart( n, bCube ? "ITEM_DROPPER_CUBE" : "ITEM_DROPPER_PAINT", bCube ? QAngle( 0, 180, 180 ) : QAngle( 0, 0, 180 ),
			bCube ? "CONNECTION_BOX_DROPPER" : "CONNECTION_PAINT_DROPPER" );
		PutDropper( n, nDropper );
	}
	void CopyOptions( int nFrom, int nTo )
	{
		FOR_EACH_VALUE( m_Items[nFrom].pKeys, p )
			if ( StringHasPrefix( p->GetName(), "ITEM_PROPERTY_" ) && V_stricmp( p->GetName(), "ITEM_PROPERTY_CONNECTION_COUNT" ) )
				m_Items[nTo].pKeys->SetString( p->GetName(), p->GetString() );
	}

	Vector ExtentWay( int nExtent ) const { return Axis( m_Items[nExtent], Is( nExtent, "ITEM_PISTON_PLATFORM_EXTENT" ) ? 2 : 0 ); }
	int ExtentLength( int nExtent ) const
	{
		const int nOwner = Linked( nExtent, s_szExtent );
		if ( nOwner < 0 )
			return 0;
		const Vector d = m_Items[nExtent].cell.Low() - m_Items[nOwner].cell.Low();
		return RoundFloatToInt( DotProduct( d, ExtentWay( nExtent ) ) );
	}
	void SetExtent( int nExtent, int nWanted )
	{
		const int nOwner = Linked( nExtent, s_szExtent );
		if ( nOwner < 0 )
			return;
		const Item &owner = m_Items[nOwner];
		const Vector way = ExtentWay( nExtent ), up = Axis( owner, 2 );
		const bool bPiston = Is( nExtent, "ITEM_PISTON_PLATFORM_EXTENT" ), bRail = Is( nExtent, "ITEM_RAIL_PLATFORM_EXTENT" );
		Cell c = owner.cell;
		int n = 0;
		for ( ; n < ( bPiston ? MIN( nWanted, 4 ) : nWanted ); n++ )
		{
			const Cell next = Along( c, way, 1 );
			if ( !IsOpen( next ) || ( bRail && IsOpen( Along( next, up, -1 ) ) ) )
				break;
			c = next;
		}
		if ( bPiston )
		{
			FOR_EACH_VEC( m_Links, i )
			{
				const int nOther = m_Links[i].nTo;
				if ( m_Links[i].nFrom == nOwner && nOther != nExtent && Is( nOther, "ITEM_PISTON_PLATFORM_EXTENT" ) )
				{
					const int nLevel = ExtentLength( nOther );
					if ( nLevel == n && m_nDrag == DRAG_EXTENT )
						return;
					const bool bEnd = m_Items[nExtent].pKeys->GetInt( "EndHandle" ) != 0;
					owner.pKeys->SetInt( "ITEM_PROPERTY_PISTON_LIFT_BOTTOM_LEVEL", MIN( n, nLevel ) );
					owner.pKeys->SetInt( "ITEM_PROPERTY_PISTON_LIFT_TOP_LEVEL", MAX( MAX( n, nLevel ), 1 ) );
					owner.pKeys->SetInt( "ITEM_PROPERTY_PISTON_LIFT_START_UP", bEnd ? nLevel > n : n > nLevel );
				}
			}
		}
		m_Items[nExtent].cell = c;
	}

	bool Straight( int nPlate, int nTarget ) const
	{
		const Vector up = Axis( m_Items[nPlate], 2 ), d = m_Items[nTarget].cell.Low() - m_Items[nPlate].cell.Low();
		return fabs( up.z ) > 0.5f && CrossProduct( up, d ).Length() < 0.1f;
	}
	void AimCatapult( int nPlate )
	{
		const int nTarget = Linked( nPlate, s_szTarget );
		if ( nTarget < 0 )
			return;
		const bool bStraight = Straight( nPlate, nTarget );
		m_Items[nPlate].pKeys->SetInt( "ITEM_PROPERTY_VERTICAL_ALIGNMENT", bStraight );
		m_Items[nTarget].pKeys->SetInt( "ITEM_PROPERTY_VERTICAL_ALIGNMENT", bStraight );
	}
	Vector OnSurface( int nItem ) const { return Center( m_Items[nItem].cell ) + DirVector( m_Items[nItem].Surface() ) * 0.5f; }
	Vector Flight( int nPlate, float flPart ) const
	{
		const int nTarget = Linked( nPlate, s_szTarget );
		const Vector a = OnSurface( nPlate );
		if ( nTarget < 0 )
			return a;
		if ( Straight( nPlate, nTarget ) )
			return a + Axis( m_Items[nPlate], 2 ) * ( m_Items[nPlate].pKeys->GetFloat( "CatapultHeight" ) * ( 1 - Square( 2 * flPart - 1 ) ) );
		const Vector d = OnSurface( nTarget ) - a;
		const float flTime = MAX( d.Length(), 1.0f ) * 128 / MAX( m_Items[nPlate].pKeys->GetFloat( "ITEM_PROPERTY_CATAPULT_SPEED" ), 50.0f );
		return a + d * flPart + Vector( 0, 0, 300 * flTime * flTime / 128 * flPart * ( 1 - flPart ) );
	}
	void DragPeak()
	{
		const int nTarget = Linked( m_nItem, s_szTarget );
		if ( nTarget < 0 )
			return;
		KeyValues *pKeys = m_Items[m_nItem].pKeys;
		const Vector a = OnSurface( m_nItem ), d = OnSurface( nTarget ) - a;
		if ( Straight( m_nItem, nTarget ) )
		{
			pKeys->SetFloat( "CatapultHeight", clamp( OnLine( a, Axis( m_Items[m_nItem], 2 ) ), 0.25f, 30.0f ) );
			return;
		}
		const float flHeight = MAX( OnLine( a + d * 0.5f, Vector( 0, 0, 1 ) ), 0.05f );
		pKeys->SetFloat( "ITEM_PROPERTY_CATAPULT_SPEED", clamp( MAX( d.Length(), 1.0f ) * 128 / sqrtf( flHeight * 128 / 75 ), 100.0f, 4000.0f ) );
	}

	float OnLine( const Vector &start, const Vector &way ) const
	{
		Vector dir;
		Ray( m_nX, m_nY, dir );
		const Vector w = start - Eye();
		const float b = DotProduct( way, dir ), c = dir.LengthSqr(), d = DotProduct( way, w ), e = DotProduct( dir, w );
		const float flBelow = way.LengthSqr() * c - b * b;
		return flBelow < 1e-5f ? 0 : ( b * e - c * d ) / flBelow;
	}
	void MoveItem( int n, const Cell &cell, const QAngle &angles )
	{
		CUtlVector< int > parts, lengths;
		CUtlVector< matrix3x4_t > ways;
		matrix3x4_t was, now, back;
		AngleMatrix( m_Items[n].angles, was );
		AngleMatrix( angles, now );
		MatrixInvert( was, back );
		FOR_EACH_VEC( m_Links, i )
			if ( m_Links[i].nFrom == n && !V_stricmp( m_Links[i].type, s_szExtent ) )
			{
				parts.AddToTail( m_Links[i].nTo );
				lengths.AddToTail( ExtentLength( m_Links[i].nTo ) );
				matrix3x4_t part, own;
				AngleMatrix( m_Items[m_Links[i].nTo].angles, part );
				ConcatTransforms( back, part, own );
				ConcatTransforms( now, own, part );
				ways.AddToTail( part );
			}
		m_Items[n].cell = cell;
		m_Items[n].angles = angles;
		FOR_EACH_VEC( parts, i )
		{
			m_Items[parts[i]].angles = Facing( Column( ways[i], 0 ), Column( ways[i], 2 ) );
			m_Items[parts[i]].cell = Along( cell, ExtentWay( parts[i] ), lengths[i] );
		}
		FOR_EACH_VEC( parts, i )
			SetExtent( parts[i], lengths[i] );
		if ( Is( n, "ITEM_CATAPULT" ) )
			AimCatapult( n );
		else if ( Is( n, "ITEM_CATAPULT_TARGET" ) )
			AimCatapult( Linked( n, s_szTarget ) );
		else if ( ( Is( n, "ITEM_CUBE" ) || Is( n, "ITEM_PAINT_SPLAT" ) ) && Dropper( n ) >= 0 )
			PutDropper( n, Dropper( n ) );
	}
	void Changed()
	{
		if ( !m_bMoved )
			Remember();
		m_bMoved = m_bMarksOld = m_bBudgetOld = true;
	}
	void DragItem()
	{
		if ( !m_Items.IsValidIndex( m_nItem ) )
			return;
		if ( m_nDrag == DRAG_PEAK )
		{
			Changed();
			DragPeak();
		}
		else if ( m_nDrag == DRAG_EXTENT )
		{
			const int nWanted = RoundFloatToInt( OnLine( Center( m_Items[m_nItem].cell ), ExtentWay( m_nPart ) ) );
			if ( MAX( nWanted, 0 ) == ExtentLength( m_nPart ) )
				return;
			Changed();
			Play( "ConfigPseudoHandleChanged" );
			SetExtent( m_nPart, MAX( nWanted, 0 ) );
		}
		else if ( m_nDrag == DRAG_GRIP )
			DragGrip();
		else
		{
			Face f;
			const int n = m_nItem, t = FindType( m_Items[n].Type() );
			if ( t < 0 || !PickFace( m_nX, m_nY, f ) )
				return;
			int nMove = n;
			if ( Is( n, "ITEM_DROPPER_CUBE" ) )
			{
				nMove = Dropper( n );
				if ( nMove < 0 )
					return;
				while ( IsOpen( f.cell.Step( 4 ) ) )
					f.cell = f.cell.Step( 4 );
				f.dir = 4;
			}
			if ( m_Items[nMove].cell == f.cell && m_Items[nMove].Surface() == f.dir )
				return;
			const bool bCopy = !m_bMoved && nMove == n && m_Items[n].pKeys->GetInt( "Deletable", 1 ) && !Is( n, "ITEM_CATAPULT_TARGET" )
				&& Ctrl();
			if ( WhyNot( FindType( m_Items[nMove].Type() ), f, bCopy ? -1 : nMove ) )
				return;
			Changed();
			if ( bCopy )
			{
				nMove = m_nItem = m_nHeard = Duplicate( n );
				PlayItem( n, "SOUND_CREATED" );
			}
			if ( m_Items[nMove].Surface() != f.dir )
				m_Items[nMove].local.Init();
			const bool bSameWay = m_Items[nMove].Surface() == f.dir;
			if ( IsStrip( nMove ) )
			{
				MoveItem( nMove, f.cell, bSameWay ? m_Items[nMove].angles : DefaultAngles( *m_Types[FindType( m_Items[nMove].Type() )], f.dir ) );
				if ( !bSameWay || !StripFree( nMove ) )
					PutStrip( nMove );
				return;
			}
			MoveItem( nMove, f.cell, m_Items[nMove].Surface() == f.dir ? m_Items[nMove].angles : DefaultAngles( *m_Types[FindType( m_Items[nMove].Type() )], f.dir ) );
		}
	}

	int Duplicate( int nItem )
	{
		CUtlVector< int > group;
		Group( nItem, group );
		const int nFirst = m_Items.Count(), nLinks = m_Links.Count();
		FOR_EACH_VEC( group, g )
		{
			Item copy = m_Items[group[g]];
			copy.pKeys = copy.pKeys->MakeCopy();
			m_Items.AddToTail( copy );
		}
		for ( int i = 0; i < nLinks; i++ )
		{
			const Link link = m_Links[i];
			const int a = group.Find( link.nFrom ), b = group.Find( link.nTo );
			if ( !IsSignal( link ) && a != group.InvalidIndex() && b != group.InvalidIndex() )
				AddLink( nFirst + a, nFirst + b, link.type );
		}
		FOR_EACH_VEC( group, g )
			UpdateCounts( nFirst + g );
		return nFirst;
	}

	int HandleOf( int n ) const
	{
		const int t = FindType( m_Items[n].Type() );
		return t < 0 || !m_Items[n].pKeys->GetInt( "Deletable", 1 ) ? HANDLE_NONE : m_Types[t]->nHandle;
	}
	void Aim( int n, Vector p )
	{
		Item &item = m_Items[n];
		const Vector up = Axis( item, 2 );
		p -= up * DotProduct( p, up );
		const int nHandle = HandleOf( n );
		QAngle angles = item.angles;
		Vector local( 0, 0, 0 );
		CUtlString type = item.Type();
		Vector way( 0, 0, 0 );
		if ( nHandle == HANDLE_TURN_FREE && fabs( up.z ) > 0.5f )
			angles.y = RoundFloatToInt( RAD2DEG( atan2( -p.y, -p.x ) ) / 10 ) * 10;
		else
		{
			way = DirVector( DirOf( p ) );
			const bool bEdge = p.Length() > 0.25f;
			if ( nHandle == HANDLE_CENTER_OR_EDGE )
			{
				char szType[64];
				V_StrSubst( item.Type(), bEdge ? "_CENTER" : "_OFFSET", bEdge ? "_OFFSET" : "_CENTER", szType, sizeof( szType ) );
				type = szType;
				if ( FindType( type ) < 0 )
					return;
			}
			if ( nHandle == HANDLE_SLIDE && bEdge )
				local = way * 0.4f;
			if ( IsStrip( n ) )
				local = way * ( fabs( DotProduct( p, way ) ) > 0.25f ? 0.375f : 0.125f );
			if ( bEdge || nHandle == HANDLE_TURN || nHandle == HANDLE_TURN_FREE )
				angles = Facing( nHandle == HANDLE_SLIDE && fabs( DotProduct( Axis( item, 0 ), way ) ) > 0.5f ? Axis( item, 0 ) : -way, up );
		}
		if ( angles == item.angles && local == item.local && !V_stricmp( type, item.Type() ) )
			return;
		if ( IsStrip( n ) )
		{
			const Item was = item;
			item.local = local;
			item.angles = Facing( -way, up );
			const bool bFree = StripFree( n );
			angles = item.angles;
			item = was;
			if ( !bFree )
				return;
		}
		Changed();
		Play( nHandle == HANDLE_TURN ? "Config4WayChanged" : nHandle == HANDLE_CENTER_OR_EDGE ? "Config5WayChanged" : nHandle == HANDLE_SLIDE ? "Config8WayChanged" : "Config36WayChanged" );
		item.pKeys->SetString( "Type", type );
		item.local = local;
		MoveItem( n, item.cell, angles );
	}
	void DragGrip()
	{
		const Vector up = Axis( m_Items[m_nItem], 2 ), at = OnSurface( m_nItem ), eye = Eye();
		Vector dir;
		Ray( m_nX, m_nY, dir );
		const float flDown = DotProduct( dir, up );
		if ( fabs( flDown ) > 0.01f )
			Aim( m_nItem, eye + dir * ( DotProduct( at - eye, up ) / flDown ) - at );
	}
	void Turn( int nWay )
	{
		if ( m_nItem < 0 || HandleOf( m_nItem ) == HANDLE_NONE )
			return;
		m_bMoved = false;
		const Item &item = m_Items[m_nItem];
		matrix3x4_t m;
		AngleMatrix( item.angles, m );
		const float flTurn = DEG2RAD( ( HandleOf( m_nItem ) == HANDLE_TURN_FREE ? 10 : 90 ) * nWay );
		const Vector p = item.local.Length() > 0.1f ? item.local : Column( m, 0 ) * -0.45f;
		Aim( m_nItem, p * cosf( flTurn ) + CrossProduct( Column( m, 2 ), p ) * sinf( flTurn ) );
	}

	bool HandleModel( int nPart, const char **ppModel, matrix3x4_t &m ) const
	{
		const Item &item = m_Items[nPart];
		const Vector up = Axis( item, 2 );
		if ( Is( nPart, "ITEM_PISTON_PLATFORM_EXTENT" ) )
		{
			*ppModel = "handle_grip_sphere.3ds";
			AngleMatrix( item.angles, Center( item.cell ) + up * ( item.pKeys->GetInt( "EndHandle" ) ? 0.12f : -0.24f ), m );
			return true;
		}
		*ppModel = "handle_grip_trianglesmall.3ds";
		const Vector way = Axis( item, 0 );
		AngleMatrix( Facing( -way, up ), Center( item.cell ), m );
		return true;
	}
	bool PickHandle()
	{
		const Vector eye = Eye();
		Vector dir;
		Ray( m_nX, m_nY, dir );
		float flBest = 1e9f;
		int nDrag = DRAG_NONE;
		FOR_EACH_VEC( m_Links, i )
		{
			if ( m_Links[i].nFrom != m_nItem || V_stricmp( m_Links[i].type, s_szExtent ) )
				continue;
			const char *pModel;
			matrix3x4_t m;
			HandleModel( m_Links[i].nTo, &pModel, m );
			Model *p = GetModel( pModel, Picture( "buttonweight.png", MATERIAL_ON_TOP ), false );
			if ( p && HitModel( Grown( *p ), m, eye, dir, flBest ) )
			{
				nDrag = DRAG_EXTENT;
				m_nPart = m_Links[i].nTo;
			}
		}
		matrix3x4_t m;
		if ( Is( m_nItem, "ITEM_CATAPULT" ) )
		{
			AngleMatrix( QAngle( 0, 0, 0 ), Flight( m_nItem, 0.5f ), m );
			Model *p = GetModel( "handle_grip_sphere.3ds", Picture( "buttonweight.png", MATERIAL_ON_TOP ), false );
			if ( p && HitModel( Grown( *p ), m, eye, dir, flBest ) )
				nDrag = DRAG_PEAK;
		}
		const char *pRing, *pGrip;
		if ( GripModel( &pRing, &pGrip, m ) )
		{
			Model *p = GetModel( pGrip, Picture( "buttonweight.png", MATERIAL_ON_TOP ), false );
			if ( p && HitModel( Grown( *p ), m, eye, dir, flBest ) )
				nDrag = DRAG_GRIP;
		}
		m_nDrag = nDrag;
		return nDrag != DRAG_NONE;
	}
	static Model Grown( Model model )
	{
		model.mins -= Vector( 0.05f, 0.05f, 0.05f );
		model.maxs += Vector( 0.05f, 0.05f, 0.05f );
		return model;
	}
	bool GripModel( const char **ppRing, const char **ppGrip, matrix3x4_t &m ) const
	{
		const Item &item = m_Items[m_nItem];
		const int nHandle = HandleOf( m_nItem );
		if ( nHandle == HANDLE_NONE )
			return false;
		Vector at = Center( item.cell );
		*ppRing = "rotation.3ds";
		*ppGrip = "rotationgrip.3ds";
		if ( nHandle == HANDLE_CENTER_OR_EDGE )
		{
			*ppRing = "handle5way.3ds";
			*ppGrip = "handle_grip_diamond.3ds";
			at -= Axis( item, 2 ) * 0.25f;
			if ( V_stristr( item.Type(), "_OFFSET" ) )
				at -= Axis( item, 0 ) * 0.45f;
		}
		else if ( nHandle == HANDLE_SLIDE )
		{
			*ppRing = "handle6way.3ds";
			*ppGrip = "handle_grip_diamond.3ds";
			at += item.local - Axis( item, 2 ) * 0.25f;
		}
		AngleMatrix( item.angles, at, m );
		return true;
	}

	void DrawModel( IMatRenderContext *ctx, const char *pModel, const char *pTexture, const matrix3x4_t &m, int nFlags = MATERIAL_CULLED )
	{
		IMaterial *pMaterial = Picture( pTexture, nFlags );
		Model *p = GetModel( pModel, pMaterial, false );
		if ( !p )
			return;
		ctx->MatrixMode( MATERIAL_MODEL );
		ctx->LoadMatrix( m );
		ctx->Bind( pMaterial );
		p->pMesh->Draw();
		ctx->LoadIdentity();
	}
	void DrawHandles( IMatRenderContext *ctx )
	{
		matrix3x4_t m;
		const char *pModel, *pRing, *pGrip;
		if ( GripModel( &pRing, &pGrip, m ) )
		{
			matrix3x4_t ring;
			AngleMatrix( m_Items[m_nItem].angles, Center( m_Items[m_nItem].cell ), ring );
			DrawModel( ctx, pRing, "motionplatform.png", ring );
			DrawModel( ctx, pGrip, "buttonweight.png", m, MATERIAL_CULLED | MATERIAL_ON_TOP );
		}
		FOR_EACH_VEC( m_Links, i )
			if ( m_Links[i].nFrom == m_nItem && !V_stricmp( m_Links[i].type, s_szExtent ) )
			{
				HandleModel( m_Links[i].nTo, &pModel, m );
				DrawModel( ctx, pModel, "buttonweight.png", m, MATERIAL_CULLED | MATERIAL_ON_TOP );
			}
		const int nPlate = Is( m_nItem, "ITEM_CATAPULT" ) ? m_nItem : Is( m_nItem, "ITEM_CATAPULT_TARGET" ) ? Linked( m_nItem, s_szTarget ) : -1;
		if ( nPlate < 0 )
			return;
		AngleMatrix( QAngle( 0, 0, 0 ), Flight( nPlate, 0.5f ), m );
		DrawModel( ctx, "handle_grip_sphere.3ds", "buttonweight.png", m, MATERIAL_CULLED | MATERIAL_ON_TOP );
		const Vector eye = Eye();
		BeginQuads( ctx, Faded() );
		const int nDots = 40;
		for ( int i = 0; i < nDots; i++ )
		{
			const Vector a = Flight( nPlate, (float)i / nDots ), b = Flight( nPlate, ( i + 0.6f ) / nDots );
			Vector side = CrossProduct( b - a, eye - a );
			VectorNormalize( side );
			side *= 0.035f;
			Quad( a - side, b - side, b + side, a + side, Vector( 0.1f, 0.6f, 0.85f ) );
		}
		EndQuads();
	}
	void Pane( const Vector &middle, const Vector &x, const Vector &y, const Vector &tint, float flAlpha )
	{
		if ( m_pHit )
		{
			const Vector out = CrossProduct( x, y );
			const float flAhead = DotProduct( m_pHit->dir, out ), t = fabs( flAhead ) < 1e-6f ? -1 : DotProduct( middle - m_pHit->eye, out ) / flAhead;
			const Vector at = m_pHit->eye + m_pHit->dir * t - middle;
			if ( t > 0 && t < m_pHit->flBest && fabs( DotProduct( at, x ) ) <= x.LengthSqr() && fabs( DotProduct( at, y ) ) <= y.LengthSqr() )
			{
				m_pHit->flBest = t;
				m_pHit->bHit = true;
			}
			return;
		}
		Quad( middle - x - y, middle + x - y, middle + x + y, middle - x + y, tint, flAlpha );
	}
	void DrawParts( IMatRenderContext *ctx, int n )
	{
		const Item &item = m_Items[n];
		const Vector f = Axis( item, 0 ), l = Axis( item, 1 ), u = Axis( item, 2 );
		const bool bHazard = Is( n, "ITEM_BARRIER_HAZARD" ), bBarrier = Is( n, "ITEM_BARRIER" ), bRail = Is( n, "ITEM_RAIL_PLATFORM" ), bPiston = Is( n, "ITEM_PISTON_PLATFORM" );
		if ( !bHazard && !bBarrier && !bRail && !bPiston )
			return;
		const Color tint = Tint( n );
		int nLeft = 0, nRight = 0, nUp = 0, nFront = 0, nBack = 0, nStart = 0, nEnd = 0;
		FOR_EACH_VEC( m_Links, i )
		{
			if ( m_Links[i].nFrom != n || V_stricmp( m_Links[i].type, s_szExtent ) )
				continue;
			const Vector d = m_Items[m_Links[i].nTo].cell.Low() - item.cell.Low();
			const int x = RoundFloatToInt( DotProduct( d, l ) ), y = RoundFloatToInt( DotProduct( d, f ) ), z = RoundFloatToInt( DotProduct( d, u ) );
			nLeft = MAX( nLeft, x );
			nRight = MAX( nRight, -x );
			nFront = MAX( nFront, y );
			nBack = MAX( nBack, -y );
			nUp = MAX( nUp, z );
			( m_Items[m_Links[i].nTo].pKeys->GetInt( "EndHandle" ) ? nEnd : nStart ) = z;
		}
		matrix3x4_t m;
		if ( bPiston )
		{
			for ( int i = 0; i < MIN( nStart, 3 ); i++ )
			{
				const float flUp = i + 1 + 0.3f - i * 0.05f - ( i == nStart - 1 ? i * 0.25f : 0 );
				AngleMatrix( item.angles, Center( item.cell ) + u * flUp, m );
				DrawPart( ctx, CFmtStr( "piston_lift_section0%d.3ds", i + 1 ), "pistonlift.png", m, tint );
			}
			AngleMatrix( item.angles, Center( Along( item.cell, u, nEnd ) ), m );
			DrawPart( ctx, "destination_target_outline.3ds", "arm_4panel.png", m, tint );
			return;
		}
		if ( bRail )
		{
			const bool bLong = nFront + nBack > nLeft + nRight;
			const Vector way = bLong ? f : l;
			const QAngle angles = Facing( CrossProduct( way, u ), u );
			for ( int i = bLong ? -nBack : -nRight; i <= ( bLong ? nFront : nLeft ); i++ )
			{
				AngleMatrix( angles, Center( Along( item.cell, way, i ) ), m );
				DrawPart( ctx, "arm_motionplatform_rail.3ds", "arm_motionplatform.png", m, tint );
			}
			return;
		}
		if ( bBarrier )
		{
			const bool bGrate = item.pKeys->GetInt( "ITEM_PROPERTY_BARRIER_TYPE" ) == 1;
			BeginQuads( ctx, Faded() );
			for ( int x = -nRight; x <= nLeft; x++ )
				for ( int z = 0; z <= nUp; z++ )
				{
					const Cell c = Along( Along( item.cell, l, x ), u, z );
					if ( !IsOpen( c ) )
						continue;
					const Vector p = Center( c ) - f * 0.49f;
					if ( m_bGlow || m_pHit )
					{
						Pane( p, l * 0.5f, u * 0.5f, Vector( tint.r(), tint.g(), tint.b() ) / 255.0f, tint.a() / 255.0f );
						continue;
					}
					Pane( p, l * 0.5f, u * 0.5f, bGrate ? Vector( 0.35f, 0.36f, 0.36f ) : Vector( 0.62f, 0.8f, 0.86f ), bGrate ? 0.3f : 0.45f );
					const Vector edge( 0.3f, 0.33f, 0.34f );
					if ( x == -nRight || !IsOpen( Along( c, l, -1 ) ) )
						Pane( p - l * 0.47f, l * 0.03f, u * 0.5f, edge, 1 );
					if ( x == nLeft || !IsOpen( Along( c, l, 1 ) ) )
						Pane( p + l * 0.47f, l * 0.03f, u * 0.5f, edge, 1 );
					if ( !z )
						Pane( p - u * 0.47f, l * 0.5f, u * 0.03f, edge, 1 );
					if ( z == nUp || !IsOpen( Along( c, u, 1 ) ) )
						Pane( p + u * 0.47f, l * 0.5f, u * 0.03f, edge, 1 );
					for ( int i = 1; bGrate && i < 8; i++ )
					{
						Pane( p + l * ( i / 8.0f - 0.5f ), l * 0.012f, u * 0.5f, edge, 1 );
						Pane( p + u * ( i / 8.0f - 0.5f ), l * 0.5f, u * 0.012f, edge, 1 );
					}
				}
			EndQuads();
			return;
		}
		const bool bLaser = item.pKeys->GetInt( "ITEM_PROPERTY_BARRIER_HAZARD_TYPE" ) == 1;
		for ( int x = -nRight; x <= nLeft; x++ )
		{
			Cell a = Along( item.cell, l, x );
			if ( !IsOpen( a ) )
				continue;
			while ( x && IsOpen( Along( a, u, -1 ) ) )
				a = Along( a, u, -1 );
			Cell b = a;
			while ( IsOpen( Along( b, u, 1 ) ) )
				b = Along( b, u, 1 );
			if ( x )
			{
				AngleMatrix( item.angles, Center( a ) + item.local, m );
				DrawPart( ctx, "fizzler.3ds", "fizzler.png", m, tint );
			}
			AngleMatrix( Facing( f, -u ), Center( b ) + item.local, m );
			DrawPart( ctx, "fizzler.3ds", "fizzler.png", m, tint );
			if ( m_bGlow )
				continue;
			const Vector middle = ( Center( a ) + Center( b ) ) * 0.5f + item.local;
			const Vector half = u * ( ( Center( b ) - Center( a ) ).Length() * 0.5f + 0.38f );
			BeginQuads( ctx, Faded() );
			if ( bLaser && !m_pHit )
				for ( int i = 0; i < 4; i++ )
					Pane( middle + l * ( i * 0.25f - 0.375f ), l * 0.02f, half, Vector( 0.95f, 0.2f, 0.15f ), 0.8f );
			else
				Pane( middle, l * 0.5f, half, Vector( 0.25f, 0.62f, 0.95f ), 0.35f );
			EndQuads();
		}
	}
	void UpdateMarks()
	{
		if ( !m_bMarksOld )
			return;
		m_bMarksOld = false;
		if ( KeyValues *pChamber = ReadBack( m_MarkedLow ) )
		{
			ChamberMarks( pChamber, m_pItemFile, m_Marks );
			pChamber->deleteThis();
		}
	}
	void DrawMarks( IMatRenderContext *ctx )
	{
		static const char *const s_Signs[] = { "box", "cross", "dot", "moon", "slash", "triangle", "sine", "star", "circle", "wavy" };
		const Vector eye = Eye();
		UpdateMarks();
		for ( size_t k = 0; k < m_Marks.size() * 2; k++ )
		{
			const ChamberMark &mark = m_Marks[k % m_Marks.size()];
			const bool bSign = mark.nKind != MARK_LINE && mark.nKind != MARK_CORNER;
			if ( bSign != ( k >= m_Marks.size() ) )
				continue;
			const Vector normal( mark.normal[0], mark.normal[1], mark.normal[2] ), up( mark.up[0], mark.up[1], mark.up[2] ), right = CrossProduct( up, normal );
			Vector a( mark.from[0], mark.from[1], mark.from[2] ), b( mark.to[0], mark.to[1], mark.to[2] );
			a += m_MarkedLow.Low() + normal * ( bSign ? 0.015f : 0.01f );
			b += m_MarkedLow.Low() + normal * ( bSign ? 0.015f : 0.01f );
			if ( DotProduct( eye - a, normal ) <= 0 )
				continue;
			const bool bChosen = mark.nLink >= 0 && mark.nLink < m_Links.Count() && m_nItem >= 0 && ( m_Links[mark.nLink].nFrom == LinkEnd( m_nItem ) || m_Links[mark.nLink].nTo == LinkEnd( m_nItem ) );
			const Vector tint = bChosen ? Vector( 1.0f, 0.62f, 0.2f ) : Vector( 1, 1, 1 );
			CUtlString name;
			float flSize = 0.1125f;
			switch ( mark.nKind )
			{
			case MARK_LINE:
			case MARK_CORNER:
				name = "antline_circle_full.png";
				flSize = 0.045f;
				break;
			case MARK_SIGN: name = CFmtStr( "signage_shape_%s.png", s_Signs[mark.nSign] ).Access(); break;
			case MARK_PANEL: name = "signage_indicator_unchecked.png"; break;
			case MARK_TIMER: name = "signage_indicator_timer.png"; break;
			case MARK_EXIT: name = "signage_doorexit02.png"; break;
			case MARK_ARROW: name = "signage_doorexit01.png"; break;
			}
			BeginQuads( ctx, Picture( name, MATERIAL_FADED ) );
			const int nDots = mark.nKind == MARK_LINE ? RoundFloatToInt( ( b - a ).Length() * 8 ) : 1;
			for ( int n = 0; n < nDots; n++ )
				Pane( a + ( b - a ) * ( ( n + 0.5f ) / nDots ), right * flSize, up * flSize, tint, 1 );
			EndQuads();
		}
	}
	void DrawGoo( IMatRenderContext *ctx )
	{
		CUtlVector< Cell > open;
		memset( m_Goo, 0, sizeof( m_Goo ) );
		BeginQuads( ctx, Faded() );
		FOR_EACH_VEC( m_Items, i )
		{
			if ( !Is( i, "ITEM_GOO" ) )
				continue;
			const int nTop = m_Items[i].cell[2];
			open.AddToTail( m_Items[i].cell );
			while ( open.Count() )
			{
				const Cell c = open.Tail();
				open.Remove( open.Count() - 1 );
				if ( !IsOpen( c ) || c[2] > nTop || m_Goo[c[0]][c[1]][c[2]] )
					continue;
				m_Goo[c[0]][c[1]][c[2]] = true;
				for ( int d = 0; d < 6; d++ )
					open.AddToTail( c.Step( d ) );
				if ( c[2] == nTop )
					Pane( c.Low() + Vector( 0.5f, 0.5f, 0.75f ), Vector( 0.5f, 0, 0 ), Vector( 0, 0.5f, 0 ), Vector( 0.36f, 0.33f, 0.2f ), 0.85f );
			}
		}
		EndQuads();
	}

	void Embedded( int n, CUtlVector< Cell > &cells ) const
	{
		const int t = FindType( m_Items[n].Type() );
		for ( int i = 0; t >= 0 && i < m_Types[t]->embedded.Count(); i++ )
		{
			const Cell &c = m_Types[t]->embedded[i];
			Cell at = m_Items[n].cell;
			for ( int a = 0; a < 3; a++ )
				at = Along( at, Axis( m_Items[n], a ), c[a] - ( a == 2 ) );
			cells.AddToTail( at );
		}
	}
	// a letter of the VerboseWarn texts, up to H and M they keep the chamber from being built
	char Problem( int n ) const
	{
		const Item &item = m_Items[n];
		const int t = FindType( item.Type() ), dir = item.Surface();
		if ( t < 0 || IsExtent( n ) )
			return 0;
		const bool bTall = IsTall( item.Type() );
		if ( !IsOpen( item.cell ) || ( bTall && !IsOpen( item.cell.Step( 5 ) ) ) )
			return 'G';
		if ( IsOpen( item.cell.Step( dir ) ) )
			return 'F';
		FOR_EACH_VEC( m_Items, i )
		{
			const int nOther = FindType( m_Items[i].Type() );
			if ( i != n && nOther >= 0 && m_Types[t]->bTakesSpace && m_Types[nOther]->bTakesSpace && ( Covers( i, item.cell, dir ) || ( bTall && Covers( i, item.cell.Step( 5 ), dir ) ) ) )
			{
				if ( t == nOther && IsStrip( n ) && !StripsTouch( i, n ) )
					continue;
				return t == nOther ? 'B' : 'A';
			}
		}
		CUtlVector< Cell > mine, theirs;
		Embedded( n, mine );
		FOR_EACH_VEC( mine, i )
			if ( IsOpen( mine[i] ) )
				return 'D';
		for ( int i = 0; mine.Count() && i < m_Items.Count(); i++ )
			if ( i != n )
				Embedded( i, theirs );
		FOR_EACH_VEC( mine, i )
			if ( theirs.Find( mine[i] ) != theirs.InvalidIndex() )
				return 'E';
		if ( Is( n, "ITEM_CATAPULT" ) || Is( n, "ITEM_CATAPULT_TARGET" ) )
		{
			const int nOther = Linked( n, s_szTarget );
			if ( nOther < 0 || ( m_Items[nOther].cell == item.cell && m_Items[nOther].Surface() == dir && !Straight( n, nOther ) ) || ( dir < 4 && m_Items[nOther].Surface() == dir ) )
				return 'M';
		}
		if ( !Is( n, "ITEM_GOO" ) && m_Goo[item.cell[0]][item.cell[1]][item.cell[2]] )
		{
			if ( dir == 4 )
				return 'K';
			if ( dir < 4 && !V_stristr( item.Type(), "OBSERVATION" ) )
				return 'L';
		}
		if ( Receives( n ) && !m_Types[t]->bSends )
		{
			KeyValues *pStart = item.pKeys->FindKey( "ITEM_PROPERTY_START_ENABLED" );
			bool bLinked = false;
			FOR_EACH_VEC( m_Links, i )
				bLinked |= m_Links[i].nTo == n && IsSignal( m_Links[i] );
			if ( pStart && !pStart->GetInt() && !bLinked )
				return 'I';
		}
		return 0;
	}
	static bool StopsBuild( char ch ) { return ch && ( ch <= 'G' || ch == 'M' ); }
	bool CanBuild() const
	{
		FOR_EACH_VEC( m_Items, i )
			if ( StopsBuild( Problem( i ) ) )
				return false;
		return true;
	}
	bool OnScreen( const Vector &p, float &x, float &y ) const
	{
		Vector forward, right, up;
		AngleVectors( m_View, &forward, &right, &up );
		const Vector d = p - Eye();
		const float flAhead = DotProduct( d, forward ), flTan = tan( DEG2RAD( FovX() / 2 ) );
		if ( flAhead < 0.1f )
			return false;
		x = ( DotProduct( d, right ) / ( flAhead * flTan ) + 1 ) * m_nWide / 2 / m_flScale;
		y = ( 1 - DotProduct( d, up ) / ( flAhead * flTan ) * m_nWide / m_nTall ) * m_nTall / 2 / m_flScale;
		return true;
	}
	const wchar_t *DrawProblems()
	{
		const wchar_t *pTip = NULL;
		FOR_EACH_VEC( m_Items, i )
		{
			const char ch = Problem( i );
			float x, y;
			if ( !ch || !OnScreen( Center( m_Items[i].cell ), x, y ) )
				continue;
			Icon( "palette/item_error_icon.png", x - 11, y - 11, 22, 22, Color( 255, 255, 255, 255 ) );
			if ( fabs( m_nX / m_flScale - x ) < 12 && fabs( m_nY / m_flScale - y ) < 12 )
				pTip = Localize( CFmtStr( "VerboseWarn_%c", ch ) );
		}
		return pTip;
	}

	int LinkEnd( int n ) const
	{
		return Is( n, "ITEM_CUBE" ) || Is( n, "ITEM_PAINT_SPLAT" ) ? Dropper( n ) : n;
	}
	bool Sends( int n ) const { const int t = m_Items.IsValidIndex( n ) ? FindType( m_Items[n].Type() ) : -1; return t >= 0 && m_Types[t]->bSends; }
	bool Receives( int n ) const { const int t = m_Items.IsValidIndex( n ) ? FindType( m_Items[n].Type() ) : -1; return t >= 0 && m_Types[t]->bReceives; }
	bool CanConnect( int n ) const { return n >= 0 && ( Sends( n ) || Receives( LinkEnd( n ) ) ); }
	static bool IsSignal( const Link &link ) { return !V_stricmp( link.type, s_szStandard ) || !V_stricmp( link.type, s_szPolarity ); }
	void Connect( int a, int b )
	{
		if ( !Sends( a ) )
			V_swap( a, b );
		b = LinkEnd( b );
		if ( !Sends( a ) || !Receives( b ) )
		{
			Note( "Those two items cannot be connected" );
			return;
		}
		if ( Is( b, "ITEM_TBEAM" ) )
		{
			m_nMenuX = m_nX;
			m_nMenuY = m_nY;
			m_nBeamFrom = a;
			m_nBeamTo = b;
			m_Rows.RemoveAll();
			AddRow( m_Rows, Text( "tbeam_connection" ), ROW_TITLE );
			AddRow( m_Rows, Text( "tbeam_activate" ), ROW_BEAM );
			AddRow( m_Rows, Text( "tbeam_polarity" ), ROW_BEAM_POLARITY );
			return;
		}
		ConnectAs( a, b, s_szStandard );
	}
	void ConnectAs( int a, int b, const char *pType )
	{
		FOR_EACH_VEC( m_Links, i )
			if ( m_Links[i].nFrom == a && m_Links[i].nTo == b && !V_stricmp( m_Links[i].type, pType ) )
			{
				Note( "Those two items are already connected" );
				return;
			}
		Remember();
		AddLink( a, b, pType );
		UpdateCounts( b );
		Play( "ConnectItems" );
	}
	void UpdateCounts( int n )
	{
		KeyValues *pKeys = m_Items[n].pKeys;
		if ( !Receives( n ) )
			return;
		int nCount = 0, nPolarity = 0;
		FOR_EACH_VEC( m_Links, i )
			if ( m_Links[i].nTo == n )
			{
				nCount += !V_stricmp( m_Links[i].type, s_szStandard );
				nPolarity += !V_stricmp( m_Links[i].type, s_szPolarity );
			}
		const int nBefore = pKeys->GetInt( "ITEM_PROPERTY_CONNECTION_COUNT" );
		pKeys->SetInt( "ITEM_PROPERTY_CONNECTION_COUNT", nCount );
		if ( Is( n, "ITEM_TBEAM" ) )
			pKeys->SetInt( "ITEM_PROPERTY_CONNECTION_COUNT_POLARITY", nPolarity );
		if ( Is( n, "ITEM_EXIT_DOOR" ) )
			pKeys->SetInt( "ITEM_PROPERTY_START_OPEN", !nCount );
		else if ( Is( n, "ITEM_COOP_EXIT_DOOR" ) && !nBefore != !nCount )
			pKeys->SetInt( "ITEM_PROPERTY_COOP_EXIT_STARTS_LOCKED", nCount > 0 );
	}

	void Group( int nItem, CUtlVector< int > &group ) const
	{
		group.AddToTail( nItem );
		for ( int g = 0; g < group.Count(); g++ )
			FOR_EACH_VEC( m_Links, i )
				if ( !IsSignal( m_Links[i] ) )
				{
					const int nOther = m_Links[i].nFrom == group[g] ? m_Links[i].nTo : m_Links[i].nTo == group[g] ? m_Links[i].nFrom : -1;
					if ( nOther >= 0 && group.Find( nOther ) == group.InvalidIndex() )
						group.AddToTail( nOther );
				}
	}
	void DeleteItem( int nItem )
	{
		CUtlVector< int > gone;
		Group( nItem, gone );
		for ( int n = m_Items.Count() - 1; n >= 0; n-- )
			if ( gone.Find( n ) != gone.InvalidIndex() )
				RemoveItem( n );
		m_nItem = m_nPart = m_nConnect = -1;
	}
	void RemoveItem( int n )
	{
		m_Items[n].pKeys->deleteThis();
		m_Items.Remove( n );
		for ( int i = m_Links.Count() - 1; i >= 0; i-- )
		{
			if ( m_Links[i].nFrom == n || m_Links[i].nTo == n )
			{
				m_Links.Remove( i );
				continue;
			}
			m_Links[i].nFrom -= m_Links[i].nFrom > n;
			m_Links[i].nTo -= m_Links[i].nTo > n;
		}
		m_nItem -= m_nItem > n;
	}
	bool CanDelete( int n ) const
	{
		const int nOwner = Dropper( n ) >= 0 && ( Is( n, "ITEM_DROPPER_CUBE" ) || Is( n, "ITEM_DROPPER_PAINT" ) ) ? Dropper( n ) : Is( n, "ITEM_CATAPULT_TARGET" ) ? Linked( n, s_szTarget ) : n;
		return nOwner >= 0 && m_Items[nOwner].pKeys->GetInt( "Deletable", 1 );
	}
	void DeleteSelected()
	{
		if ( m_nItem < 0 )
			return;
		if ( !CanDelete( m_nItem ) )
		{
			Note( "Every chamber needs exactly one of these" );
			return;
		}
		if ( Is( m_nItem, "ITEM_DROPPER_CUBE" ) || Is( m_nItem, "ITEM_DROPPER_PAINT" ) )
		{
			for ( int i = 0; i < ARRAYSIZE( s_Options ); i++ )
				if ( !V_strcmp( s_Options[i].pName, "DropperEnabled" ) )
					SetOption( i, 0 );
			return;
		}
		Remember();
		PlayItem( m_nItem, "SOUND_DELETED" );
		DeleteItem( m_nItem );
		m_nHeard = m_nItem;
	}

	static const wchar_t *Text( const char *pName ) { return Localize( CFmtStr( "ContextMenu_%s", pName ) ); }
	static Row &AddRow( CUtlVector< Row > &rows, const wchar_t *pText, int nAction, int nArg = 0, int nValue = 0, int nCheck = -1 )
	{
		char szText[256];
		g_pVGuiLocalize->ConvertUnicodeToANSI( pText, szText, sizeof( szText ) );
		Row &row = rows[rows.AddToTail()];
		row.text = szText;
		row.nAction = nAction;
		row.nArg = nArg;
		row.nValue = nValue;
		row.nCheck = nCheck;
		row.bMore = row.bOff = false;
		return row;
	}
	const wchar_t *ItemName( int n ) const
	{
		const int t = FindType( m_Items[n].Type() );
		if ( t < 0 || !m_Types[t]->subs.Count() )
			return L"?";
		const int nSub = m_Types[t]->subProperty.IsEmpty() ? 0 : clamp( m_Items[n].pKeys->GetInt( m_Types[t]->subProperty ), 0, m_Types[t]->subs.Count() - 1 );
		const wchar_t *pName = g_pVGuiLocalize->Find( CFmtStr( "#%s", m_Types[t]->subs[nSub]->name.Get() ) );
		return pName ? pName : Wide( m_Items[n].Type() );
	}
	static const char *OptionKey( int nOption ) { return ChamberPropertyKey( s_Options[nOption].pName ); }
	void OpenMenu()
	{
		m_nMenuX = m_nX;
		m_nMenuY = m_nY;
		m_nSub = -1;
		m_Rows.RemoveAll();
		m_SubRows.RemoveAll();
		const int nItem = PickItem( m_nX, m_nY );
		Face f;
		if ( nItem >= 0 )
		{
			m_nItem = nItem;
			ClearSelection();
			ItemRows();
			return;
		}
		if ( PickFace( m_nX, m_nY, f ) )
		{
			if ( m_Selection.Find( f ) == m_Selection.InvalidIndex() && !( m_bVolume && InVolume( f.cell ) ) )
			{
				ClearSelection();
				m_Selection.AddToTail( f );
				m_nItem = -1;
			}
			int nWhite = 0;
			FOR_EACH_VEC( m_Selection, i )
				nWhite += White( m_Selection[i] );
			AddRow( m_Rows, Text( m_bVolume ? "volume" : "surface" ), ROW_TITLE );
			AddRow( m_Rows, Text( "portalable" ), ROW_PORTALABLE, 0, 0, !nWhite ? 0 : nWhite == m_Selection.Count() ? 1 : 3 );
			AddRow( m_Rows, L"", ROW_LINE );
			AddRow( m_Rows, Text( m_bVolume ? "fill" : "extrude" ), ROW_PULL );
			AddRow( m_Rows, Text( m_bVolume ? "void" : "carve" ), ROW_PUSH );
			return;
		}
		AddRow( m_Rows, Text( "chamber" ), ROW_TITLE );
		AddRow( m_Rows, Text( "undo" ), ROW_DO, DO_UNDO ).bOff = !m_Undo.Count();
		AddRow( m_Rows, Text( "redo" ), ROW_DO, DO_REDO ).bOff = !m_Redo.Count();
		AddRow( m_Rows, Text( "select_all" ), ROW_DO, DO_SELECT_ALL );
	}
	void ItemRows()
	{
		const int n = m_nItem, t = FindType( m_Items[n].Type() ), nEnd = LinkEnd( n );
		AddRow( m_Rows, ItemName( n ), ROW_TITLE );
		if ( CanConnect( n ) )
		{
			AddRow( m_Rows, Text( "connect_to" ), ROW_CONNECT );
			AddRow( m_Rows, Text( "connection_visibility" ), ROW_VISIBILITY ).bMore = true;
			FOR_EACH_VEC( m_Links, i )
				if ( IsSignal( m_Links[i] ) && ( m_Links[i].nFrom == nEnd || m_Links[i].nTo == nEnd ) )
				{
					AddRow( m_Rows, Text( "remove_connections" ), ROW_LINKS ).bMore = true;
					break;
				}
			AddRow( m_Rows, L"", ROW_LINE );
		}
		bool bAny = false;
		for ( int i = 0; i < ARRAYSIZE( s_Options ); i++ )
		{
			if ( t < 0 || !m_Types[t]->pProperties || !m_Types[t]->pProperties->FindKey( s_Options[i].pName ) )
				continue;
			const int nValue = m_Items[n].pKeys->GetInt( OptionKey( i ), m_Types[t]->pProperties->FindKey( s_Options[i].pName )->GetInt( "DefaultValue" ) );
			Row &row = AddRow( m_Rows, Text( s_Options[i].pLabel ), ROW_OPTION, i, nValue, s_Options[i].pPrefix || IsTimer( i ) ? -1 : nValue != 0 );
			row.bMore = s_Options[i].pPrefix != NULL;
			bAny = true;
		}
		if ( bAny )
			AddRow( m_Rows, L"", ROW_LINE );
		AddRow( m_Rows, Text( "delete_item" ), ROW_DELETE ).bOff = !CanDelete( n );
	}
	static bool IsTimer( int nOption ) { return !V_strcmp( s_Options[nOption].pName, "TimerDelay" ); }
	void OpenSub( int nRow )
	{
		m_SubRows.RemoveAll();
		m_nSub = m_Rows[nRow].bMore ? nRow : -1;
		if ( m_nSub < 0 )
			return;
		const Row &row = m_Rows[nRow];
		if ( row.nAction == ROW_VISIBILITY )
		{
			static const char *const s_Ways[] = { "antline", "signage", "none" };
			for ( int i = 0; i < 3; i++ )
				AddRow( m_SubRows, Text( CFmtStr( "connection_visibilty_%s", s_Ways[i] ) ), ROW_VISIBILITY, 0, i, m_Items[m_nItem].pKeys->GetInt( "ConnectionVisibility" ) == i ? 2 : -1 );
		}
		else if ( row.nAction == ROW_LINKS )
		{
			const int n = LinkEnd( m_nItem );
			FOR_EACH_VEC( m_Links, i )
				if ( IsSignal( m_Links[i] ) && ( m_Links[i].nFrom == n || m_Links[i].nTo == n ) )
					AddRow( m_SubRows, ItemName( m_Links[i].nFrom == n ? m_Links[i].nTo : m_Links[i].nFrom ), ROW_LINKS, i );
		}
		else
			for ( int i = 0; s_Options[row.nArg].pOptions[i]; i++ )
				AddRow( m_SubRows, Text( CFmtStr( "%s%s", s_Options[row.nArg].pPrefix, s_Options[row.nArg].pOptions[i] ) ), ROW_OPTION, row.nArg, i, row.nValue == i ? 2 : -1 );
	}
	void SetOption( int nOption, int nValue )
	{
		const int n = m_nItem;
		KeyValues *pKeys = m_Items[n].pKeys;
		const char *pName = s_Options[nOption].pName;
		Remember();
		pKeys->SetInt( OptionKey( nOption ), nValue );
		if ( !V_strcmp( pName, "AngledPanelType" ) )
			pKeys->SetString( "ITEM_PROPERTY_ANGLED_PANEL_ANIMATION", CFmtStr( "ramp_%s_deg_open", s_Options[nOption].pOptions[nValue] ) );
		const int nOther = Dropper( n );
		if ( !V_strcmp( pName, "DropperEnabled" ) )
			Play( nValue ? "DropperEnabled" : "DropperDisabled" );
		if ( V_strcmp( pName, "DropperEnabled" ) )
		{
			if ( nOther >= 0 )
				CopyOptions( n, nOther );
			return;
		}
		if ( nOther < 0 )
		{
			if ( nValue )
				AddDropper( n );
		}
		else if ( !nValue )
		{
			const int nDropper = Is( n, "ITEM_CUBE" ) || Is( n, "ITEM_PAINT_SPLAT" ) ? nOther : n, nItem = nDropper == n ? nOther : n;
			m_Items[nItem].pKeys->SetInt( OptionKey( nOption ), 0 );
			m_nItem = nItem;
			RemoveItem( nDropper );
		}
	}

	void MenuBox( bool bSub, float &x, float &y, float &w, float &h ) const
	{
		const CUtlVector< Row > &rows = bSub ? m_SubRows : m_Rows;
		const float flWide = m_nWide / m_flScale, flTall = m_nTall / m_flScale;
		w = bSub ? 170 : 215;
		h = 8;
		FOR_EACH_VEC( rows, i )
		{
			h += RowTall( rows[i] );
			if ( rows[i].nAction != ROW_TITLE )
				continue;
			int tw, th;
			vgui::surface()->GetTextSize( m_hSmallFont, Wide( rows[i].text ), tw, th );
			w = MAX( w, tw / m_flScale + 20 );
		}
		if ( !bSub )
		{
			x = MIN( m_nMenuX / m_flScale, flWide - w - 6 );
			y = MAX( 0.0f, MIN( m_nMenuY / m_flScale, flTall - h - 6 ) );
			return;
		}
		float x0, y0, w0, h0;
		MenuBox( false, x0, y0, w0, h0 );
		x = x0 + w0 + w < flWide ? x0 + w0 - 2 : x0 - w + 2;
		for ( int i = 0; i < m_nSub; i++ )
			y0 += RowTall( m_Rows[i] );
		y = MIN( y0, flTall - h - 6 );
	}
	static float RowTall( const Row &row ) { return row.nAction == ROW_LINE ? 9 : MENU_ROW; }
	int RowAt( bool bSub ) const
	{
		const CUtlVector< Row > &rows = bSub ? m_SubRows : m_Rows;
		float x, y, w, h;
		if ( !rows.Count() )
			return -1;
		MenuBox( bSub, x, y, w, h );
		const float mx = m_nX / m_flScale, my = m_nY / m_flScale;
		if ( mx < x || mx >= x + w )
			return -1;
		y += 4;
		FOR_EACH_VEC( rows, i )
		{
			if ( my >= y && my < y + RowTall( rows[i] ) )
				return rows[i].nAction == ROW_LINE || rows[i].nAction == ROW_TITLE || rows[i].bOff ? -1 : i;
			y += RowTall( rows[i] );
		}
		return -1;
	}
	void ClickMenu( bool bUse )
	{
		const int nSub = RowAt( true ), nMain = nSub < 0 ? RowAt( false ) : -1;
		if ( bUse && nMain >= 0 && m_Rows[nMain].bMore )
			return;
		const bool bHit = bUse && ( nSub >= 0 || nMain >= 0 );
		Row row;
		if ( bHit )
			row = nSub >= 0 ? m_SubRows[nSub] : m_Rows[nMain];
		if ( bHit && row.nAction == ROW_OPTION && IsTimer( row.nArg ) )
		{
			float x, y, w, h;
			MenuBox( false, x, y, w, h );
			for ( int i = 0; i < nMain; i++ )
				y += RowTall( m_Rows[i] );
			const bool bMore = m_nY / m_flScale < y + 4 + MENU_ROW / 2;
			int nValue = row.nValue + ( bMore ? 1 : -1 );
			nValue = bMore ? clamp( nValue, TIMER_MIN, TIMER_MAX ) : nValue < TIMER_MIN ? 0 : nValue;
			if ( nValue != row.nValue )
			{
				SetOption( row.nArg, nValue );
				Play( bMore ? "MenuIncrement" : "MenuDecrement" );
			}
			m_Rows[nMain].nValue = nValue;
			return;
		}
		m_Rows.RemoveAll();
		m_SubRows.RemoveAll();
		m_nSub = -1;
		if ( !bHit )
			return;
		if ( row.nAction != ROW_DO )
			Play( "MenuSelect" );
		switch ( row.nAction )
		{
		case ROW_DO: Do( (Action_t)row.nArg ); break;
		case ROW_PULL: Push( true ); break;
		case ROW_PUSH: Push( false ); break;
		case ROW_PORTALABLE: OnKeyCodeTyped( KEY_P ); break;
		case ROW_CONNECT: m_nConnect = m_nItem; break;
		case ROW_DELETE: DeleteSelected(); break;
		case ROW_BEAM: ConnectAs( m_nBeamFrom, m_nBeamTo, s_szStandard ); break;
		case ROW_BEAM_POLARITY: ConnectAs( m_nBeamFrom, m_nBeamTo, s_szPolarity ); break;
		case ROW_OPTION: SetOption( row.nArg, nSub >= 0 ? row.nValue : !row.nValue ); break;
		case ROW_VISIBILITY:
			Remember();
			m_Items[m_nItem].pKeys->SetInt( "ConnectionVisibility", row.nValue );
			break;
		case ROW_LINKS:
			if ( m_Links.IsValidIndex( row.nArg ) )
			{
				Remember();
				const int nTo = m_Links[row.nArg].nTo;
				m_Links.Remove( row.nArg );
				Play( "DisconnectItems" );
				UpdateCounts( nTo );
			}
			break;
		}
	}
	void DrawMenu()
	{
		const int nOver = RowAt( true ) < 0 ? RowAt( false ) : -1;
		if ( nOver >= 0 && nOver != m_nSub )
			OpenSub( nOver );
		for ( int s = 0; s < 2; s++ )
		{
			const CUtlVector< Row > &rows = s ? m_SubRows : m_Rows;
			if ( !rows.Count() )
				continue;
			float x, y, w, h;
			MenuBox( s, x, y, w, h );
			Window( x, y, x + w, y + h );
			y += 4;
			const int nRow = s ? RowAt( true ) : nOver;
			FOR_EACH_VEC( rows, i )
			{
				const Row &row = rows[i];
				const float flTall = RowTall( row ), cy = y + flTall / 2;
				if ( row.nAction == ROW_LINE )
					Box( Color( 205, 207, 206, 255 ), x + 8, cy, x + w - 8, cy + 1 );
				else
				{
					if ( i == nRow || ( !s && i == m_nSub ) )
						Box( Color( 218, 221, 220, 255 ), x + 1, y, x + w - 1, y + flTall );
					const Color c = row.nAction == ROW_TITLE ? Color( 126, 128, 127, 255 ) : row.bOff ? Color( 170, 172, 171, 255 ) : Color( 20, 20, 20, 255 );
					Label( m_hSmallFont, Wide( row.text ), x + ( row.nAction == ROW_TITLE ? 10 : 30 ), cy, c );
					static const char *const s_Marks[] = { "checkbox_unchecked", "checkbox_checked", "menu_item_checkmark", "checkbox_partial" };
					if ( row.nCheck >= 0 )
						Icon( CFmtStr( "palette/%s.png", s_Marks[row.nCheck] ), x + 8, cy - 8, 16, 16, Color( 255, 255, 255, 255 ) );
					if ( row.bMore )
						Icon( "palette/flyout_menu_icon.png", x + w - 20, cy - 6, 12, 12, Color( 255, 255, 255, 255 ) );
					if ( row.nAction == ROW_OPTION && IsTimer( row.nArg ) )
					{
						Label( m_hSmallFont, row.nValue ? Wide( CFmtStr( "%d", row.nValue ) ) : Text( "no_reset" ), x + w - 28, cy, c, 1 );
						Icon( "palette/timer_button_up.png", x + w - 24, y + 1, 16, 12, Color( 255, 255, 255, 255 ) );
						Icon( "palette/timer_button_down.png", x + w - 24, cy, 16, 12, Color( 255, 255, 255, 255 ) );
					}
				}
				y += flTall;
			}
		}
	}

	KeyValues *AddItem( const char *pType, const Cell &cell, const QAngle &angles, bool bDeletable )
	{
		Item item;
		item.pKeys = new KeyValues( "Item" );
		item.pKeys->SetInt( "Index", 0 );
		item.pKeys->SetString( "Type", pType );
		item.pKeys->SetInt( "Deletable", bDeletable );
		item.cell = cell;
		item.angles = angles;
		item.local.Init();
		m_Items.AddToTail( item );
		return item.pKeys;
	}

	void ClearRoom()
	{
		m_bMarksOld = m_bBudgetOld = true;
		m_nHeard = -1;
		memset( m_Open, 0, sizeof( m_Open ) );
		memset( m_White, 1, sizeof( m_White ) );
		FOR_EACH_VEC( m_Items, i )
			m_Items[i].pKeys->deleteThis();
		m_Items.RemoveAll();
		m_Links.RemoveAll();
		ClearSelection();
		m_nItem = m_nConnect = m_nPart = -1;
		m_nDrag = DRAG_NONE;
		m_Rows.RemoveAll();
	}
	void Clear()
	{
		ClearRoom();
		m_Undo.RemoveAll();
		m_Redo.RemoveAll();
		m_nPlaceType = -1;
		m_bUnsaved = false;
	}

	void Save( CUtlString &text, Cell &lo )
	{
		Cell hi;
		Bounds( lo, hi );
		KeyValues *pRoot = new KeyValues( "portal2_puzzle" );
		KeyValues::AutoDelete autoDelete( pRoot );
		pRoot->UsesEscapeSequences( true );
		pRoot->SetString( "AppID", "644" );
		pRoot->SetInt( "Version", SAVE_FILE_VERSION_NUMBER );
		pRoot->SetUint64( "FileID", m_Info.m_uFileID );
		pRoot->SetUint64( "Timestamp_Created", m_Info.m_uTimeStamp_Created );
		pRoot->SetUint64( "Timestamp_Modified", m_Info.m_uTimeStamp_Modified );
		pRoot->SetString( "Title", m_Info.m_strPuzzleTitle.Get() );
		pRoot->SetString( "Description", m_Info.m_strDescription.Get() );
		if ( m_flCompileTime )
			pRoot->SetFloat( "CompileTime", m_flCompileTime );
		pRoot->SetInt( "Coop", m_Info.m_bIsCoop );
		pRoot->SetString( "ChamberSize", CFmtStr( "%d %d %d", hi[0] - lo[0] + 1, hi[1] - lo[1] + 1, hi[2] - lo[2] + 1 ) );
		KeyValues *pVoxels = pRoot->CreateNewKey();
		pVoxels->SetName( "Voxels" );
		KeyValues *pLast = NULL;
		for ( int x = lo[0]; x <= hi[0] + 1; x++ )
			for ( int y = lo[1]; y <= hi[1] + 1; y++ )
				for ( int z = lo[2]; z <= hi[2] + 1; z++ )
				{
					KeyValues *p = new KeyValues( "Voxel" );
					p->SetString( "Position", CFmtStr( "%d %d %d", x - lo[0], y - lo[1], z - lo[2] ) );
					p->SetInt( "Solid", !m_Open[x][y][z] && x <= hi[0] && y <= hi[1] && z <= hi[2] );
					p->SetInt( "Portal0", m_White[x][y][z][0] );
					p->SetInt( "Portal1", m_White[x][y][z][1] );
					p->SetInt( "Portal2", m_White[x][y][z][2] );
					if ( pLast )
						pLast->SetNextKey( p );
					else
						pVoxels->AddSubKey( p );
					pLast = p;
				}
		KeyValues *pItems = pRoot->CreateNewKey();
		pItems->SetName( "Items" );
		FOR_EACH_VEC( m_Items, i )
		{
			KeyValues *p = m_Items[i].pKeys;
			const Cell &c = m_Items[i].cell;
			p->SetInt( "Index", i );
			UpdateCounts( i );
			p->SetString( "VoxelPos", CFmtStr( "%d %d %d", c[0] - lo[0], c[1] - lo[1], c[2] - lo[2] ) );
			p->SetString( "LocalPos", CFmtStr( "%g %g %g", m_Items[i].local.x, m_Items[i].local.y, m_Items[i].local.z ) );
			p->SetString( "Angles", CFmtStr( "%g %g %g", m_Items[i].angles.x, m_Items[i].angles.y, m_Items[i].angles.z ) );
			if ( !p->FindKey( "Facing" ) )
				p->SetString( "Facing", "0 0 0" );
			pItems->AddSubKey( p->MakeCopy() );
		}
		KeyValues *pLinks = pRoot->CreateNewKey();
		pLinks->SetName( "Connections" );
		// the original keeps the doors of both modes in the file and turns one pair off
		int nIndex = m_Items.Count();
		FOR_EACH_VEC( m_Items, i )
		{
			if ( !V_stristr( m_Items[i].Type(), "_DOOR" ) )
				continue;
			const bool bEntry = V_stristr( m_Items[i].Type(), "ENTRY" ) != NULL, bCoop = IsTall( m_Items[i].Type() );
			KeyValues *p = new KeyValues( "Item" );
			p->SetInt( "Index", nIndex );
			p->SetString( "Type", bCoop ? ( bEntry ? "ITEM_ENTRY_DOOR" : "ITEM_EXIT_DOOR" ) : ( bEntry ? "ITEM_COOP_ENTRY_DOOR" : "ITEM_COOP_EXIT_DOOR" ) );
			p->SetInt( "Deletable", 0 );
			static const char *const s_Same[] = { "VoxelPos", "LocalPos", "Angles", "Facing" };
			for ( int k = 0; k < ARRAYSIZE( s_Same ); k++ )
				p->SetString( s_Same[k], m_Items[i].pKeys->GetString( s_Same[k] ) );
			p->SetInt( "DoorInstanceID", 0 );
			p->SetInt( "Enabled", 0 );
			pItems->AddSubKey( p );
			KeyValues *pPair = pLinks->CreateNewKey();
			pPair->SetName( "Connection" );
			pPair->SetInt( "Sender", bCoop ? nIndex : i );
			pPair->SetInt( "Receiver", bCoop ? i : nIndex );
			pPair->SetString( "Type", s_szExtent );
			nIndex++;
		}
		FOR_EACH_VEC( m_Links, i )
		{
			KeyValues *p = pLinks->CreateNewKey();
			p->SetName( "Connection" );
			p->SetInt( "Sender", m_Links[i].nFrom );
			p->SetInt( "Receiver", m_Links[i].nTo );
			p->SetString( "Type", m_Links[i].type );
		}
		CUtlBuffer out( 0, 0, CUtlBuffer::TEXT_BUFFER );
		pRoot->RecursiveSaveToFile( out, 0 );
		out.PutChar( 0 );
		text = (const char *)out.Base();
	}

	bool Parse( const char *pText, const Cell &offset, bool bInfo )
	{
		KeyValues *pRoot = new KeyValues( "portal2_puzzle" );
		KeyValues::AutoDelete autoDelete( pRoot );
		pRoot->UsesEscapeSequences( true );
		if ( !pRoot->LoadFromBuffer( "chamber", pText ) || !pRoot->FindKey( "Voxels" ) )
			return false;
		int size[3] = { 0, 0, 0 };
		sscanf( pRoot->GetString( "ChamberSize" ), "%d %d %d", &size[0], &size[1], &size[2] );
		for ( int i = 0; i < 3; i++ )
			if ( size[i] < 1 || size[i] > MAX_SIZE )
				return false;
		if ( bInfo )
		{
			m_Info = PuzzleFilesInfo_t();
			m_Info.m_strPuzzleTitle = pRoot->GetString( "Title" );
			m_Info.m_strDescription = pRoot->GetString( "Description" );
			m_Info.m_uFileID = pRoot->GetUint64( "FileID" );
			m_Info.m_uTimeStamp_Created = pRoot->GetUint64( "Timestamp_Created", time( NULL ) );
			m_Info.m_uTimeStamp_Modified = pRoot->GetUint64( "Timestamp_Modified", time( NULL ) );
		}
		m_Info.m_bIsCoop = pRoot->GetBool( "Coop" );
		ClearRoom();
		// older files leave out the open cells that touch no wall
		for ( int i = 0; i < size[0] * size[1] * size[2]; i++ )
		{
			Cell c;
			c[0] = offset[0] + i % size[0];
			c[1] = offset[1] + i / size[0] % size[1];
			c[2] = offset[2] + i / size[0] / size[1];
			if ( c.Inside() )
				m_Open[c[0]][c[1]][c[2]] = true;
		}
		FOR_EACH_TRUE_SUBKEY( pRoot->FindKey( "Voxels" ), p )
		{
			Cell c;
			if ( sscanf( p->GetString( "Position" ), "%d %d %d", &c[0], &c[1], &c[2] ) != 3 )
				continue;
			const bool bRoom = c[0] < size[0] && c[1] < size[1] && c[2] < size[2];
			for ( int i = 0; i < 3; i++ )
				c[i] += offset[i];
			if ( !c.Inside() )
				continue;
			m_Open[c[0]][c[1]][c[2]] = bRoom && !p->GetInt( "Solid" );
			m_White[c[0]][c[1]][c[2]][0] = p->GetInt( "Portal0", 1 ) != 0;
			m_White[c[0]][c[1]][c[2]][1] = p->GetInt( "Portal1", 1 ) != 0;
			m_White[c[0]][c[1]][c[2]][2] = p->GetInt( "Portal2", 1 ) != 0;
		}
		KeyValues *pItems = pRoot->FindKey( "Items", true );
		CUtlVector< int > where;
		FOR_EACH_TRUE_SUBKEY( pItems, p )
		{
			if ( V_stristr( p->GetString( "Type" ), "_DOOR" ) && !p->GetInt( "Enabled", 1 ) )
			{
				where.AddToTail( -1 );
				continue;
			}
			where.AddToTail( m_Items.Count() );
			Item item;
			sscanf( p->GetString( "VoxelPos" ), "%d %d %d", &item.cell[0], &item.cell[1], &item.cell[2] );
			for ( int i = 0; i < 3; i++ )
				item.cell[i] += offset[i];
			UTIL_StringToVector( item.angles.Base(), p->GetString( "Angles" ) );
			UTIL_StringToVector( item.local.Base(), p->GetString( "LocalPos" ) );
			item.pKeys = p->MakeCopy();
			if ( pRoot->GetInt( "Version" ) < SAVE_FILE_VERSION_NUMBER )
				for ( int i = 0; i < ARRAYSIZE( s_OldTypes ); i++ )
					if ( StringHasPrefix( item.Type(), s_OldTypes[i][0] ) )
					{
						item.pKeys->SetString( "Type", s_OldTypes[i][1] );
						break;
					}
			m_Items.AddToTail( item );
		}
		KeyValues *pLinks = pRoot->FindKey( "Connections", true );
		FOR_EACH_TRUE_SUBKEY( pLinks, p )
		{
			Link link;
			link.nFrom = p->GetInt( "Sender" );
			link.nTo = p->GetInt( "Receiver" );
			if ( !where.IsValidIndex( link.nFrom ) || !where.IsValidIndex( link.nTo ) )
				continue;
			link.nFrom = where[link.nFrom];
			link.nTo = where[link.nTo];
			link.type = p->GetString( "Type" );
			if ( m_Items.IsValidIndex( link.nFrom ) && m_Items.IsValidIndex( link.nTo ) )
				m_Links.AddToTail( link );
		}
		PickDoors();
		return true;
	}

	void Write( const char *pName )
	{
		m_Info.m_uTimeStamp_Modified = time( NULL );
		m_strSavedTitle = m_Info.m_strPuzzleTitle;
		Snapshot now;
		Save( now.text, now.offset );
		CUtlBuffer file( 0, 0, CUtlBuffer::TEXT_BUFFER );
		file.PutString( now.text );
		if ( g_pFullFileSystem->WriteFile( pName, "DEFAULT_WRITE_PATH", file ) )
			m_bUnsaved = false;
		else
			Warning( "chamber editor: could not write %s\n", pName );
		m_Info.m_strScreenshotFileName = PictureOf( pName );
		if ( m_Shot.TellPut() )
			WriteShot( m_Info.m_strScreenshotFileName );
		else
		{
			m_strShotFor = m_Info.m_strScreenshotFileName;
			m_bShoot = true;
		}
	}

	void Remember()
	{
		Snapshot &now = m_Undo[m_Undo.AddToTail()];
		Save( now.text, now.offset );
		if ( m_Undo.Count() > UNDO_STEPS )
			m_Undo.Remove( 0 );
		m_Redo.RemoveAll();
		m_bUnsaved = m_bUncompiled = m_bMarksOld = m_bBudgetOld = true;
	}
	void Step( bool bUndo )
	{
		CUtlVector< Snapshot > &from = bUndo ? m_Undo : m_Redo, &to = bUndo ? m_Redo : m_Undo;
		if ( !from.Count() )
			return;
		Snapshot &now = to[to.AddToTail()];
		Save( now.text, now.offset );
		const Snapshot next = from.Tail();
		from.Remove( from.Count() - 1 );
		Parse( next.text, next.offset, false );
		m_bUnsaved = m_bUncompiled = true;
	}
};

static CPuzzleMaker s_PuzzleMaker;
IPuzzleMaker *g_pPuzzleMaker = &s_PuzzleMaker;
const char *PuzzleCompileError() { return s_PuzzleMaker.CompileError(); }
const char *PuzzleErrorList() { return s_PuzzleMaker.ErrorList(); }
const char *PuzzleLimitList() { return s_PuzzleMaker.LimitList(); }
