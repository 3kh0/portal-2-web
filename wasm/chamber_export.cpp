#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "tier1/KeyValues.h"
#include "tier1/utlbuffer.h"
#include "tier1/strtools.h"
#include "chamber_export.h"

#include "tier0/memdbgon.h"

namespace
{

const int MAX_CELLS = MAX_CHAMBER_SIZE + 1;
const int CELL = 128;

struct Int3
{
	int v[3];
	int &operator[]( int i ) { return v[i]; }
	int operator[]( int i ) const { return v[i]; }
	Int3 operator+( const Int3 &o ) const { return { { v[0] + o[0], v[1] + o[1], v[2] + o[2] } }; }
	Int3 operator-( const Int3 &o ) const { return { { v[0] - o[0], v[1] - o[1], v[2] - o[2] } }; }
	Int3 operator-() const { return { { -v[0], -v[1], -v[2] } }; }
	Int3 operator*( int n ) const { return { { v[0] * n, v[1] * n, v[2] * n } }; }
	bool operator==( const Int3 &o ) const { return v[0] == o[0] && v[1] == o[1] && v[2] == o[2]; }
	bool operator!=( const Int3 &o ) const { return !( *this == o ); }
	bool operator<( const Int3 &o ) const { return std::lexicographical_compare( v, v + 3, o.v, o.v + 3 ); }
};

struct Vec
{
	float v[3];
	Vec() : v{ 0, 0, 0 } {}
	Vec( float x, float y, float z ) : v{ x, y, z } {}
	Vec( const Int3 &o ) : v{ (float)o[0], (float)o[1], (float)o[2] } {}
	float &operator[]( int i ) { return v[i]; }
	float operator[]( int i ) const { return v[i]; }
	Vec operator+( const Vec &o ) const { return Vec( v[0] + o[0], v[1] + o[1], v[2] + o[2] ); }
	Vec operator-( const Vec &o ) const { return Vec( v[0] - o[0], v[1] - o[1], v[2] - o[2] ); }
	Vec operator*( float f ) const { return Vec( v[0] * f, v[1] * f, v[2] * f ); }
	float Length() const { return sqrtf( v[0] * v[0] + v[1] * v[1] + v[2] * v[2] ); }
};

int Dot( const Int3 &a, const Int3 &b ) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float Dot( const Vec &a, const Vec &b ) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Int3 Cross( const Int3 &a, const Int3 &b ) { return { { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] } }; }
Vec Cross( const Vec &a, const Vec &b ) { return Vec( a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] ); }
Int3 Abs( const Int3 &a ) { return { { abs( a[0] ), abs( a[1] ), abs( a[2] ) } }; }
int Round( float f ) { return (int)( f < 0 ? f - 0.5f : f + 0.5f ); }
Int3 Round( const Vec &a ) { return { { Round( a[0] ), Round( a[1] ), Round( a[2] ) } }; }
Vec Normalized( const Vec &a ) { return a * ( 1.0f / ( a.Length() + 1.1920929e-07f ) ); }

// +x +y +z -x -y -z
const Int3 s_Dir[6] = { { { 1, 0, 0 } }, { { 0, 1, 0 } }, { { 0, 0, 1 } }, { { -1, 0, 0 } }, { { 0, -1, 0 } }, { { 0, 0, -1 } } };
const Int3 s_PanelUp[6] = { { { 0, 1, 0 } }, { { 0, 0, -1 } }, { { 0, 1, 0 } }, { { 0, 1, 0 } }, { { 0, 0, 1 } }, { { 0, -1, 0 } } };

int Opposite( int dir ) { return ( dir + 3 ) % 6; }

int DirIndex( const Int3 &d )
{
	for ( int i = 0; i < 3; i++ )
	{
		if ( d[i] == 1 ) return i;
		if ( d[i] == -1 ) return i + 3;
	}
	return -1;
}

float DegToRad( float f ) { return f * 0.017453292f; }

void AngleAxes( const Vec &a, Int3 &forward, Int3 &up )
{
	float sp = sinf( DegToRad( a[0] ) ), cp = cosf( DegToRad( a[0] ) );
	float sy = sinf( DegToRad( a[1] ) ), cy = cosf( DegToRad( a[1] ) );
	float sr = sinf( DegToRad( a[2] ) ), cr = cosf( DegToRad( a[2] ) );
	forward = Round( Vec( cp * cy, cp * sy, -sp ) );
	up = Round( Vec( cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp ) );
}

Vec AxesAngles( const Int3 &forward, const Int3 &up )
{
	const float R = 57.29578f;
	Vec left = Cross( Vec( up ), Vec( forward ) ), f = forward;
	float xy = sqrtf( f[0] * f[0] + f[1] * f[1] );
	if ( xy > 0.001f )
		return Vec( Round( Vec( atan2f( -f[2], xy ) * R, atan2f( f[1], f[0] ) * R, atan2f( left[2], (float)up[2] ) * R ) ) );
	return Vec( Round( Vec( atan2f( -f[2], xy ) * R, atan2f( -left[0], left[1] ) * R, 0 ) ) );
}

typedef std::string Str;

Str Fmt( const char *pFormat, ... )
{
	char sz[2048];
	va_list args;
	va_start( args, pFormat );
	V_vsnprintf( sz, sizeof( sz ), pFormat, args );
	va_end( args );
	return sz;
}

Str Num( float f )
{
	return Fmt( "%g", f == 0 ? 0.0f : f );
}

Str Key( const char *pName, const Str &value ) { return Fmt( "\t\"%s\" \"", pName ) + value + "\"\n"; }
Str Key( const char *pName, const Vec &v ) { return Key( pName, Num( v[0] ) + " " + Num( v[1] ) + " " + Num( v[2] ) ); }

const char *const s_pEditor =
	"\teditor\n\t{\n\t\t\"color\" \"255 255 255\"\n\t\t\"visgroupshown\" \"1\"\n\t\t\"visgroupautoshown\" \"1\"\n\t\t\"logicalpos\" \"[0 0]\"\n\t}\n}\n";

Int3 ReadInt3( const char *p )
{
	Int3 n = { { 0, 0, 0 } };
	sscanf( p, "%d %d %d", &n[0], &n[1], &n[2] );
	return n;
}

Vec ReadVec( const char *p )
{
	Vec v;
	sscanf( p, "%f %f %f", &v[0], &v[1], &v[2] );
	return v;
}

const char *const BACKING = "ANIM_WP/FRAMEWORK/BACKPANELS_CHEAP";
const char *const BEAMS = "ANIM_WP/FRAMEWORK/SQUAREBEAMS";
const char *const NODRAW = "TOOLS/TOOLSNODRAW";
const char *const TRIGGER = "TOOLS/TOOLSTRIGGER";

enum TextureFit_t
{
	FIT_EDGE,
	FIT_STRETCH,
	FIT_BEVEL,
	FIT_DIAGONAL,
	FIT_WORLD,
	FIT_FIZZLER,
	FIT_ROTATED,
	FIT_LASER,
	FIT_GOO,
	FIT_FLIP_EDGE
};

struct Side
{
	Vec p[4];
	int nID = 0;
	int nFit = FIT_EDGE;
	Str material;
	Vec axis[2];
	float shift[2] = { 0, 0 };
	float scale[2] = { 0.25f, 0.25f };
	float rotation = 0;
	float size = 512;		// what the original assumes about every texture
	int nSmoothing = 0;
	Vec normal;

	void Bounds( float lo[2], float hi[2] ) const
	{
		for ( int i = 0; i < 2; i++ )
		{
			lo[i] = hi[i] = Dot( p[0], axis[i] ) / scale[i];
			for ( int n = 1; n < 4; n++ )
			{
				float f = Dot( p[n], axis[i] ) / scale[i];
				lo[i] = MIN( lo[i], f );
				hi[i] = MAX( hi[i], f );
			}
		}
	}

	void Tidy()
	{
		for ( int i = 0; i < 2; i++ )
		{
			for ( int k = 0; k < 4; k++ )
			{
				float &f = k < 3 ? axis[i][k] : shift[i];
				if ( fabsf( f - floorf( f + 0.5f ) ) < 0.001f )
					f = floorf( f + 0.5f );
			}
			shift[i] = fmodf( shift[i], size );
		}
	}

	void ToEdge( int i )
	{
		float lo[2], hi[2];
		Bounds( lo, hi );
		shift[i] = -lo[i];
		Tidy();
	}

	void Rotate( float degrees )
	{
		Vec k = Vec( Round( Cross( axis[1], axis[0] ) ) );
		float s = sinf( DegToRad( degrees ) ), c = cosf( DegToRad( degrees ) );
		for ( int i = 0; i < 2; i++ )
			axis[i] = axis[i] * c + Cross( k, axis[i] ) * s + k * ( Dot( k, axis[i] ) * ( 1 - c ) );
		shift[0] = shift[1] = 0;
	}

	void Stretch()
	{
		float lo[2], hi[2];
		scale[0] = scale[1] = 1;
		Bounds( lo, hi );
		for ( int i = 0; i < 2; i++ )
			scale[i] = ( hi[i] - lo[i] ) / size;
		ToEdge( 1 );
		ToEdge( 0 );
	}

	void Finish( int nNewID )
	{
		nID = nNewID;
		normal = Normalized( Cross( p[0] - p[1], p[2] - p[1] ) );
		static const int s_Order[6] = { 2, 5, 4, 1, 3, 0 };
		int nDir = 2;
		float best = 0;
		for ( int i = 0; i < 6; i++ )
		{
			float d = Dot( normal, Vec( s_Dir[s_Order[i]] ) );
			if ( d >= best )
			{
				best = d;
				nDir = s_Order[i];
			}
		}
		axis[0] = nDir % 3 == 0 ? Vec( 0, 1, 0 ) : Vec( 1, 0, 0 );
		axis[1] = nDir % 3 == 2 ? Vec( 0, -1, 0 ) : Vec( 0, 0, -1 );

		Vec along = Normalized( p[3] - p[0] );
		int nAcross = DirIndex( Round( Cross( along, normal ) ) );
		bool bLevel = nAcross % 3 == 1 && DirIndex( Round( normal ) ) % 3 == 2;
		switch ( nFit )
		{
		case FIT_EDGE:
			ToEdge( 1 );
			ToEdge( 0 );
			break;
		case FIT_STRETCH:
			Stretch();
			break;
		case FIT_BEVEL:
			if ( Dot( axis[1], normal ) != 0 )
				Rotate( rotation = 90 );
			scale[0] = 0.15f;
			ToEdge( 1 );
			ToEdge( 0 );
			shift[0] += 17;
			break;
		case FIT_DIAGONAL:
			Rotate( rotation = 45 );
			scale[0] = scale[1] = 0.15f;
			break;
		case FIT_FIZZLER:
			Rotate( rotation = nAcross % 3 == 2 ? 270 : bLevel ? 90 : 0 );
			Stretch();
			break;
		case FIT_ROTATED:
			Rotate( rotation );
			ToEdge( 1 );
			ToEdge( 0 );
			break;
		case FIT_LASER:
			Rotate( rotation = nAcross % 3 == 2 || bLevel ? 90 : 0 );
			Stretch();
			shift[1] += 256;
			break;
		case FIT_GOO:
			ToEdge( 1 );
			ToEdge( 0 );
			scale[0] = scale[1] = 1;
			break;
		case FIT_FLIP_EDGE:
			if ( along[2] != 0 || ( along[0] == 0 && normal[2] != 0 ) )
				Rotate( rotation = 90 );
			scale[0] = 0.15f;
			ToEdge( 0 );
			break;
		}
	}

	Str Text() const
	{
		Str s = Fmt( "\t\tside\n\t\t{\n\t\t\t\"id\" \"%u\"\n\t\t\t\"plane\" \"", nID );
		for ( int i = 0; i < 3; i++ )
			s += Str( i ? " (" : "(" ) + Num( p[i][0] ) + " " + Num( p[i][1] ) + " " + Num( p[i][2] ) + ")";
		s += "\"\n\t\t\t\"material\" \"" + material + "\"\n";
		for ( int i = 0; i < 2; i++ )
			s += Str( i ? "\t\t\t\"vaxis\" \"[" : "\t\t\t\"uaxis\" \"[" ) + Num( axis[i][0] ) + " " + Num( axis[i][1] ) + " " + Num( axis[i][2] ) + " " + Num( shift[i] ) + "] " + Num( scale[i] ) + "\"\n";
		return s + "\t\t\t\"rotation\" \"" + Num( rotation ) + Fmt( "\"\n\t\t\t\"lightmapscale\" \"16\"\n\t\t\t\"smoothing_groups\" \"%d\"\n\t\t}\n", nSmoothing );
	}
};

struct Brush
{
	Side side[6];

	void Material( int nFirst, int nCount, const Str &material, int nFit, int nSmoothing = 0 )
	{
		for ( int i = nFirst; i < nFirst + nCount; i++ )
		{
			side[i].material = material;
			side[i].nFit = nFit;
			side[i].nSmoothing = nSmoothing;
		}
	}
};

struct Property
{
	const char *pKey;
	const char *pName;
	const char *pFixup;
	const char *pDefault;
};

const Property s_Properties[] =
{
	{ "ITEM_PROPERTY_CONNECTION_COUNT", "ConnectionCount", "connectioncount", "0" },
	{ "ITEM_PROPERTY_CONNECTION_COUNT_POLARITY", "ConnectionCountPolarity", "connectioncount_polarity", "0" },
	{ "ITEM_PROPERTY_BUTTON_TYPE", "ButtonType", "", "0" },
	{ "ITEM_PROPERTY_ANGLED_PANEL_TYPE", "AngledPanelType", "", "2" },
	{ "ITEM_PROPERTY_PAINT_TYPE", "PaintType", "", "3" },
	{ "ITEM_PROPERTY_PAINT_EXPORT_TYPE", "PaintExportType", "paint_type", "4" },
	{ "ITEM_PROPERTY_PAINT_FLOW_TYPE", "PaintFlowType", "", "1" },
	{ "ITEM_PROPERTY_CUBE_TYPE", "CubeType", "cube_type", "0" },
	{ "ITEM_PROPERTY_DROPPER_FALL_STRAIGHT_DOWN", "ItemFallStraightDown", "item_fall_straight_down", "1" },
	{ "ITEM_PROPERTY_AUTO_RESPAWN_CUBE", "AutoRespawn", "disable_autorespawn", "0" },
	{ "ITEM_PROPERTY_AUTO_DROP_CUBE", "AutoDrop", "disable_autodrop", "0" },
	{ "ITEM_PROPERTY_DROPPER_ENABLED", "DropperEnabled", "", "1" },
	{ "ITEM_PROPERTY_ALLOW_STREAK_PAINT", "AllowStreak", "", "1" },
	{ "ITEM_PROPERTY_START_ENABLED", "StartEnabled", "start_enabled", "0" },
	{ "ITEM_PROPERTY_START_DEPLOYED", "StartDeployed", "start_deployed", "1" },
	{ "ITEM_PROPERTY_START_OPEN", "StartOpen", "start_open", "1" },
	{ "ITEM_PROPERTY_START_REVERSED", "StartReversed", "start_reversed", "0" },
	{ "ITEM_PROPERTY_TIMER_DELAY", "TimerDelay", "timer_delay", "3" },
	{ "ITEM_PROPERTY_TIMER_SOUND", "TimerSound", "timer_sound", "0" },
	{ "ITEM_PROPERTY_CATAPULT_SPEED", "CatapultSpeed", "catapult_speed", "500" },
	{ "ITEM_PROPERTY_TARGET_NAME", "TargetName", "target_name", "0" },
	{ "ITEM_PROPERTY_PORTALABLE", "Portalable", "", "0" },
	{ "ITEM_PROPERTY_INDICATOR_NAME", "IndicatorName", "indicator_name", "" },
	{ "ITEM_PROPERTY_ANGLED_PANEL_ANIMATION", "AngledPanelAnimation", "animation", "ramp_45_deg_open" },
	{ "ITEM_PROPERTY_BARRIER_HAZARD_TYPE", "HazardType", "", "0" },
	{ "ITEM_PROPERTY_BARRIER_TYPE", "BarrierType", "", "0" },
	{ "ITEM_PROPERTY_PISTON_LIFT_BOTTOM_LEVEL", "BottomLevel", "bottom_level", "0" },
	{ "ITEM_PROPERTY_PISTON_LIFT_TOP_LEVEL", "TopLevel", "top_level", "1" },
	{ "ITEM_PROPERTY_PISTON_LIFT_START_UP", "StartUp", "start_up", "1" },
	{ "ITEM_PROPERTY_PISTON_ALLOW_AUTO_TRIGGER", "AutoTrigger", "allow_auto_trigger", "1" },
	{ "ITEM_PROPERTY_VERTICAL_ALIGNMENT", "VerticalAlignment", "", "0" },
	{ "ITEM_PROPERTY_RAIL_OSCILLATE", "Oscillate", "", "1" },
	{ "ITEM_PROPERTY_RAIL_STARTING_POSITION", "StartingPosition", "starting_position", "0" },
	{ "ITEM_PROPERTY_RAIL_TRAVEL_DISTANCE", "TravelDistance", "travel_distance", "0" },
	{ "ITEM_PROPERTY_RAIL_SPEED", "Speed", "speed", "100" },
	{ "ITEM_PROPERTY_RAIL_TRAVEL_DIRECTION", "TravelDirection", "travel_direction", "1" },
	{ "ITEM_PROPERTY_RAIL_START_ACTIVE", "StartActive", "start_active", "0" },
	{ "ITEM_PROPERTY_IS_PANEL_TIMER", "IsTimer", "is_timer", "0" },
	{ "ITEM_PROPERTY_HELPER_RADIUS", "HelperRadius", "helper_radius", "64" },
	{ "ITEM_PROPERTY_USE_HELPER_ANGLES", "UseHelperAngles", "use_helper_angles", "0" },
	{ "ITEM_PROPERTY_FORCE_PLACEMENT", "ForcePlacement", "force_placement", "0" },
	{ "ITEM_PROPERTY_DOOR_INSTANCE_ID", "DoorInstanceID", "door_instance_id", "-1" },
	{ "ITEM_PROPERTY_DOOR_IS_COOP", "CoopDoor", "", "0" },
	{ "ITEM_PROPERTY_COOP_EXIT_STARTS_LOCKED", "StartLocked", "start_locked", "0" },
};

struct Def
{
	KeyValues *pKeys;
	KeyValues *pExport;
	Str type;
	std::vector< Str > instances;
	std::vector< Int3 > sizes;
	Str targetName;
	Int3 offset;
};

struct Item
{
	const Def *pDef;
	KeyValues *pSaved;
	int nIndex;
	Str type;
	Int3 cell;
	Vec local, angles;
	Int3 normal, tangent;
	std::map< Str, Str > props;
	std::vector< Int3 > embedded;
	std::set< Int3 > voxels;

	Int3 Side() const { return Cross( normal, tangent ); }
	Int3 Turn( const Int3 &p ) const { return tangent * p[0] + Side() * p[1] + normal * p[2]; }
	const Str &Prop( const char *pKey ) const
	{
		static const Str s_Empty;
		std::map< Str, Str >::const_iterator it = props.find( pKey );
		return it == props.end() ? s_Empty : it->second;
	}
	int Number( const char *pKey ) const { return atoi( Prop( pKey ).c_str() ); }
	Str Name() const { return pDef->targetName + Fmt( "%d", nIndex ); }

	Vec Surface() const { return Vec( cell ) + Vec( 0.5f, 0.5f, 0.5f ) - Vec( normal ) * 0.5f; }
};

struct Link
{
	int nFrom, nTo;
	Str type;
};

struct Cell
{
	bool bSolid;
	bool bWhite[3];
	int nGoo;			// 1 below the surface, 2 at it
};

const char *const SIGNAL = "CONNECTION_STANDARD";
const char *const POLARITY = "CONNECTION_TBEAM_POLARITY";
const int TURN_COST = 10;

void FaceAxes( int dir, Int3 &u, Int3 &v )
{
	static const Int3 s_U[6] = { { { 0, 1, 0 } }, { { -1, 0, 0 } }, { { 1, 0, 0 } }, { { 0, -1, 0 } }, { { 1, 0, 0 } }, { { 1, 0, 0 } } };
	static const Int3 s_V[6] = { { { 0, 0, 1 } }, { { 0, 0, 1 } }, { { 0, 1, 0 } }, { { 0, 0, 1 } }, { { 0, 0, 1 } }, { { 0, -1, 0 } } };
	u = s_U[dir];
	v = s_V[dir];
}

struct Spot
{
	Int3 cell;
	int dir;
	Int3 at;		// 0 to 7 on each axis of the cell, the one along the normal is not used

	Vec Pos() const
	{
		Vec p;
		for ( int i = 0; i < 3; i++ )
			p[i] = cell[i] + ( i == dir % 3 ? ( dir < 3 ? 0.0f : 1.0f ) : ( at[i] + 0.5f ) / 8 );
		return p;
	}
	bool operator==( const Spot &o ) const { return cell == o.cell && dir == o.dir && at[( dir + 1 ) % 3] == o.at[( dir + 1 ) % 3] && at[( dir + 2 ) % 3] == o.at[( dir + 2 ) % 3]; }
};

struct Node
{
	Spot spot;
	int nCost, nDir, nPrev;
	bool bDone;
	bool bLine[3];
};

struct ConnectionPoint
{
	Spot first, second;
	Int3 out, out2;
	Int3 beside;
	bool bUsed;
};
typedef std::vector< std::vector< ConnectionPoint > > PointGroups;

class CChamberExport
{
public:
	CChamberExport( KeyValues *pChamber, KeyValues *pItemData ) : m_pChamber( pChamber )
	{
		FOR_EACH_SUBKEY( pItemData, pKeys )
		{
			if ( V_stricmp( pKeys->GetName(), "Item" ) )
				continue;
			Def &def = m_Defs[ pKeys->GetString( "Type" ) ];
			def.pKeys = pKeys;
			def.type = pKeys->GetString( "Type" );
			def.pExport = pKeys->FindKey( "Exporting", true );
			def.targetName = def.pExport->GetString( "TargetName" );
			def.offset = ReadInt3( def.pExport->GetString( "Offset" ) );
			if ( KeyValues *pInstances = def.pExport->FindKey( "Instances" ) )
			{
				FOR_EACH_TRUE_SUBKEY( pInstances, pInstance )
				{
					def.instances.push_back( pInstance->GetString( "Name" ) );
					def.sizes.push_back( { { pInstance->GetInt( "EntityCount" ), pInstance->GetInt( "BrushCount" ), pInstance->GetInt( "BrushSideCount" ) } } );
				}
			}
		}
	}

	bool Run( CUtlBuffer &vmf );
	bool Marks( std::vector< ChamberMark > &marks );
	int m_nCounts[BUDGET_COUNT] = {};

private:
	KeyValues *m_pChamber;
	std::map< Str, Def > m_Defs;
	std::vector< Item > m_Items;
	std::vector< Link > m_Links;
	Cell m_Cells[MAX_CELLS][MAX_CELLS][MAX_CELLS];
	Int3 m_Size;
	Str m_Out;
	unsigned m_nNextID;
	std::multimap< std::pair< Int3, int >, int > m_ExtraSides;

	int NextID() { return ++m_nNextID; }

	bool Inside( const Int3 &c ) const
	{
		for ( int i = 0; i < 3; i++ )
		{
			if ( c[i] < 0 || c[i] >= m_Size[i] )
				return false;
		}
		return true;
	}
	bool Solid( const Int3 &c ) const { return !Inside( c ) || m_Cells[c[0]][c[1]][c[2]].bSolid; }
	bool Goo( const Int3 &c ) const { return Inside( c ) && m_Cells[c[0]][c[1]][c[2]].nGoo; }

	bool White( Int3 c, int dir ) const
	{
		if ( dir >= 3 )
			c = c + s_Dir[dir - 3];
		if ( c[0] < 0 || c[1] < 0 || c[2] < 0 || c[0] >= MAX_CELLS || c[1] >= MAX_CELLS || c[2] >= MAX_CELLS )
			return false;
		return m_Cells[c[0]][c[1]][c[2]].bWhite[dir % 3];
	}

	int FaceID( Int3 c, int dir ) const
	{
		if ( dir < 3 )
		{
			c = c + s_Dir[dir];
			dir += 3;
		}
		// 27 gives the ids of the original, which stops at 25 cells
		const int n = MAX( m_Size[0], MAX( m_Size[1], m_Size[2] ) ) <= 25 ? 27 : MAX_CELLS + 1;
		return ( ( c[0] * n + c[1] ) * n + c[2] ) * 3 + 1 + dir;
	}

	bool Read();
	bool ReadItems();
	void Voxels( Item &item );
	int Count( int nItem, const char *pType, bool bFrom ) const;
	const Item *Other( int nItem, const char *pType, int n = 0 ) const;
	std::vector< const Item * > Others( const Item &item, const char *pType ) const;
	Item &AddItem( const char *pType, const Int3 &cell, const Vec &angles );

	bool HasPanel( const Int3 &solid, int dir ) const;
	Str Tile( int dir, bool bWhite, int nGrid ) const;
	void World();
	void CellBrush( const Int3 &c );
	void EmbeddedFaces( const Item &item );
	void PanelBrush( Brush &brush, const Vec &front, const Int3 &normal, const Int3 &up, const Int3 &size, const Str &material, const Int3 &solid );
	void GooBrushes();
	void GooTriggers();
	void PointLights();

	void Prism( Brush &brush, const Vec &front, const Vec &normal, const Vec &up, const Vec &size, bool bBevel );
	void Box( Brush &brush, const Vec &lo, const Vec &hi );
	void Write( const Brush &brush );

	void Begin( const char *pClass, const Str &name );
	void End() { m_Out += s_pEditor; }
	void BeginInstance( const Item &item, int nInstance, const Str &name );
	void Instance( const Item &item, int nInstance );
	void InstanceAt( const Item &item, int nInstance, const Str &name, const Int3 &cell, const Vec &angles, bool bFixups );
	void Frame( const Item &item, int nInstance );
	Vec Origin( const Item &item ) const { return ( Vec( item.cell ) + item.local ) * CELL + Vec( item.pDef->offset ); }
	Str Fixups( const Item &item ) const;
	Str Connections( const Item &item ) const;
	Str Action( const Item &item, bool bOutput, const char *pType, const char *pWhen ) const;
	static Str Output( const Str &when, const Str &target, const Str &input, const char *pParam = "", const char *pDelay = "0", const char *pTimes = "-1" );
	bool SurfaceWhite( const Item &item ) const { return White( item.cell, DirIndex( item.normal ) ); }

	void ExportItem( Item &item );
	void ExportButton( const Item &item );
	void ExportPedestal( const Item &item );
	void ExportCatapult( const Item &item, const Item *pTarget );
	void CatapultTrigger( const Item &item, const Item *pTarget, const Str &name, const Str &target, bool bHelper );
	float CatapultSpeed( const Item &item, const Item *pTarget, bool bObject ) const;
	void ExportHazard( const Item &item );
	void HazardField( const Item &item, const Int3 &start, const Int3 &end );
	std::vector< std::pair< Int3, Int3 > > HazardRows( const Item &item ) const;
	bool Follow( const Int3 &from, const Int3 &step, const Int3 &normal, Int3 &out ) const;
	void ExportAngledPanel( const Item &item );
	void ExportFlipPanel( const Item &item );
	void ExportRail( Item &item );
	void ExportPaintDropper( const Item &item );
	void ExportDoor( const Item &item );
	void BarrierBox( const Item &item, Int3 &lo, Int3 &hi ) const;
	bool BarrierAt( const Int3 &c, const Int3 &tangent, int nType ) const;
	const Item *BarrierOwner( const Int3 &c, const Int3 &tangent ) const;
	void ExportBarrier( const Item &item );
	void BarrierPane( const Item &item, const Int3 &c );
	void BarrierFrames( const Item &item );
	void ItemOverlays( const Item &item );
	std::set< std::pair< Int3, std::pair< int, int > > > m_FrameDone;

	void FillGoo();
	bool Walk( Spot &spot, Int3 &d ) const;
	void BlockFaces();
	void BlockQuarter( const Int3 &c, const Int3 &normal, const Int3 &pos );
	static int Quarter( int dir, const Int3 &q ) { return q[( dir + 1 ) % 3] * 4 + q[( dir + 2 ) % 3]; }
	bool Usable( const Spot &spot ) const;
	const PointGroups &Points( int nItem );
	int NodeAt( const Spot &spot ) const;
	void MakeNodes();
	void Mark( int nKind, int nLink, int nSign, const Vec &a, const Vec &b, int dir, const Int3 &up );
	bool PlaceSign( const ConnectionPoint &point, int nSteps, int nKind, int nLink, int nSign );
	int PanelKind( const Link &link ) const;
	bool Route( int nLink );
	void Lines();
	void ExportMarks();
	void AddIndicators();
	Str Indicator( const Item &item ) const { return "@" + item.Name() + "_indicator"; }
	std::set< std::pair< Int3, std::pair< int, int > > > m_Blocked;		// cell, face and quarter, -1 is all of it
	std::map< int, PointGroups > m_Points;
	std::map< std::pair< Int3, int >, int > m_FaceNodes;
	std::vector< Node > m_Nodes;
	std::vector< ChamberMark > m_Marks;

	void Overlay( const Str &material, const Str &name, const Vec &center, const Int3 &normal, const Int3 &u, float flWide, float flTall, float flEndU, float flStartV, float flRotation = 0 );
};

static Str s_Why;

bool CChamberExport::Read()
{
	for ( int i = 0; i < MAX_CELLS * MAX_CELLS * MAX_CELLS; i++ )
		m_Cells[0][0][i] = { false, { false, false, false }, 0 };
	m_Size = ReadInt3( m_pChamber->GetString( "ChamberSize", "0 0 0" ) );
	for ( int i = 0; i < 3; i++ )
	{
		if ( m_Size[i] < 1 || m_Size[i] >= MAX_CELLS )
		{
			s_Why = m_Size[i] < 1 ? Str( "The chamber has no open space in it." ) : Fmt( "The chamber is %d tiles long. The most that can be built is %d.", m_Size[i], MAX_CHAMBER_SIZE );
			return false;
		}
	}
	if ( KeyValues *pVoxels = m_pChamber->FindKey( "Voxels" ) )
	{
		FOR_EACH_TRUE_SUBKEY( pVoxels, pVoxel )
		{
			Int3 c = ReadInt3( pVoxel->GetString( "Position" ) );
			if ( c[0] < 0 || c[1] < 0 || c[2] < 0 || c[0] >= MAX_CELLS || c[1] >= MAX_CELLS || c[2] >= MAX_CELLS )
				continue;
			Cell &cell = m_Cells[c[0]][c[1]][c[2]];
			cell.bSolid = pVoxel->GetInt( "Solid" ) != 0;
			cell.bWhite[0] = pVoxel->GetInt( "Portal0" ) != 0;
			cell.bWhite[1] = pVoxel->GetInt( "Portal1" ) != 0;
			cell.bWhite[2] = pVoxel->GetInt( "Portal2" ) != 0;
		}
	}
	return ReadItems();
}

bool CChamberExport::ReadItems()
{
	std::map< int, int > where;
	if ( KeyValues *pItems = m_pChamber->FindKey( "Items" ) )
	{
		FOR_EACH_TRUE_SUBKEY( pItems, pSaved )
		{
			const char *pType = pSaved->GetString( "Type" );
			if ( V_stristr( pType, "_DOOR" ) && !pSaved->GetInt( "Enabled", 1 ) )
				continue;
			Vec angles = ReadVec( pSaved->GetString( "Angles" ) );
			int nOld = pSaved->GetInt( "Index" );
			size_t nCount = m_Items.size();
			AddItem( pType, ReadInt3( pSaved->GetString( "VoxelPos" ) ), angles );
			if ( m_Items.size() == nCount )
			{
				Warning( "chamber export: no item called %s\n", pType );
				s_Why = Fmt( "The chamber has an item this game does not know (%s). Please delete it.", pType );
				return false;
			}
			Item &item = m_Items.back();
			item.pSaved = pSaved;
			item.local = ReadVec( pSaved->GetString( "LocalPos" ) );
			for ( int i = 0; i < ARRAYSIZE( s_Properties ); i++ )
			{
				if ( const char *pValue = pSaved->GetString( s_Properties[i].pKey, NULL ) )
					item.props[s_Properties[i].pKey] = pValue;
			}
			where[nOld] = item.nIndex;
		}
	}
	if ( KeyValues *pLinks = m_pChamber->FindKey( "Connections" ) )
	{
		FOR_EACH_TRUE_SUBKEY( pLinks, pLink )
		{
			int nFrom = pLink->GetInt( "Sender" ), nTo = pLink->GetInt( "Receiver" );
			if ( where.count( nFrom ) && where.count( nTo ) )
				m_Links.push_back( { where[nFrom], where[nTo], pLink->GetString( "Type" ) } );
		}
	}
	for ( Item &item : m_Items )
		Voxels( item );
	return true;
}

Item &CChamberExport::AddItem( const char *pType, const Int3 &cell, const Vec &angles )
{
	std::map< Str, Def >::iterator it = m_Defs.find( pType );
	static const char *const s_Sub[][2] =
	{
		{ "ITEM_BUTTON_WEIGHTED", "ITEM_BUTTON_FLOOR" }, { "ITEM_BUTTON_CUBE", "ITEM_BUTTON_FLOOR" }, { "ITEM_BUTTON_SPHERE", "ITEM_BUTTON_FLOOR" },
		{ "ITEM_CUBE_WEIGHTED", "ITEM_CUBE" }, { "ITEM_CUBE_COMPANION", "ITEM_CUBE" }, { "ITEM_CUBE_REFLECTOR", "ITEM_CUBE" }, { "ITEM_CUBE_SPHERE", "ITEM_CUBE" }, { "ITEM_CUBE_FRANKEN", "ITEM_CUBE" },
		{ "ITEM_PAINT_BOUNCE", "ITEM_PAINT_SPLAT" }, { "ITEM_PAINT_SPEED", "ITEM_PAINT_SPLAT" }, { "ITEM_PAINT_PORTAL", "ITEM_PAINT_SPLAT" }, { "ITEM_PAINT_WATER", "ITEM_PAINT_SPLAT" },
		{ "ITEM_GLASS", "ITEM_BARRIER" }, { "ITEM_GRATING", "ITEM_BARRIER" },
	};
	for ( int i = 0; it == m_Defs.end() && i < ARRAYSIZE( s_Sub ); i++ )
	{
		if ( !V_stricmp( pType, s_Sub[i][0] ) )
			it = m_Defs.find( s_Sub[i][1] );
	}
	if ( it == m_Defs.end() )
		return m_Items.back();
	Item item;
	item.pDef = &it->second;
	item.pSaved = NULL;
	item.nIndex = m_Items.size();
	item.type = it->second.type;
	item.cell = cell;
	item.angles = angles;
	AngleAxes( angles, item.tangent, item.normal );
	KeyValues *pProps = item.pDef->pKeys->FindKey( "Properties" );
	for ( int i = 0; pProps && i < ARRAYSIZE( s_Properties ); i++ )
	{
		if ( KeyValues *pProp = pProps->FindKey( s_Properties[i].pName ) )
			item.props[s_Properties[i].pKey] = pProp->GetString( "DefaultValue", s_Properties[i].pDefault );
	}
	if ( !V_stricmp( pType, "ITEM_GRATING" ) )
		item.props["ITEM_PROPERTY_BARRIER_TYPE"] = "1";
	m_Items.push_back( item );
	return m_Items.back();
}

void CChamberExport::Voxels( Item &item )
{
	for ( int n = 0; n < 2; n++ )
	{
		KeyValues *pVoxels = item.pDef->pExport->FindKey( n ? "EmbeddedVoxels" : "OccupiedVoxels" );
		if ( !pVoxels )
			continue;
		FOR_EACH_TRUE_SUBKEY( pVoxels, pVoxel )
		{
			Int3 a = ReadInt3( pVoxel->GetString( "Pos", "0 0 0" ) ), b = a;
			if ( !V_stricmp( pVoxel->GetName(), "Volume" ) )
			{
				a = ReadInt3( pVoxel->GetString( "Pos1" ) );
				b = ReadInt3( pVoxel->GetString( "Pos2" ) );
			}
			for ( int x = MIN( a[0], b[0] ); x <= MAX( a[0], b[0] ); x++ )
			{
				for ( int y = MIN( a[1], b[1] ); y <= MAX( a[1], b[1] ); y++ )
				{
					for ( int z = MIN( a[2], b[2] ); z <= MAX( a[2], b[2] ); z++ )
					{
						Int3 c = item.cell + item.Turn( { { x, y, z } } );
						if ( n )
							c = c - item.normal;
						if ( item.voxels.insert( c ).second && n )
							item.embedded.push_back( c );
					}
				}
			}
		}
	}
	if ( item.type == "ITEM_RAIL_PLATFORM" )
	{
		std::vector< Int3 > cells( 1, item.cell );
		for ( const Item *pExtent : Others( item, "CONNECTION_BARRIER_ANCHOR_TO_EXTENT" ) )
		{
			Int3 d = pExtent->cell - item.cell;
			if ( Dot( pExtent->normal, d ) || Dot( pExtent->Side(), d ) || Dot( pExtent->tangent, d ) < 0 )
				continue;
			for ( Int3 c = pExtent->cell; c != item.cell; c = c - pExtent->tangent )
				cells.push_back( c );
		}
		for ( const Int3 &c : cells )
		{
			item.voxels.insert( c );
			if ( item.voxels.insert( c - item.normal ).second )
				item.embedded.push_back( c - item.normal );
		}
	}
}

int CChamberExport::Count( int nItem, const char *pType, bool bFrom ) const
{
	int n = 0;
	for ( const Link &link : m_Links )
		n += ( bFrom ? link.nFrom : link.nTo ) == nItem && link.type == pType;
	return n;
}

std::vector< const Item * > CChamberExport::Others( const Item &item, const char *pType ) const
{
	std::vector< const Item * > found;
	for ( const Link &link : m_Links )
	{
		if ( link.type == pType && link.nFrom == item.nIndex )
			found.push_back( &m_Items[link.nTo] );
	}
	return found;
}

const Item *CChamberExport::Other( int nItem, const char *pType, int n ) const
{
	for ( const Link &link : m_Links )
	{
		if ( link.type == pType && ( link.nFrom == nItem || link.nTo == nItem ) && !n-- )
			return &m_Items[link.nFrom == nItem ? link.nTo : link.nFrom];
	}
	return NULL;
}

void CChamberExport::Prism( Brush &brush, const Vec &front, const Vec &normal, const Vec &up, const Vec &size, bool bBevel )
{
	Vec q[2][4];
	for ( int n = 0; n < 2; n++ )
	{
		Vec out = normal * ( n ? -1.0f : 1.0f ), side = Cross( up, out );
		Vec c = n ? front + out * size[2] : front;
		float flInset = n && bBevel ? size[2] : 0;
		Vec s = side * ( size[0] * 0.5f - flInset ), t = up * ( size[1] * 0.5f - flInset );
		q[n][0] = c + s + t;
		q[n][1] = c + s - t;
		q[n][2] = c - s - t;
		q[n][3] = c - s + t;
	}
	static const int s_Corner[6][4] = { { 1, 2, 3, 0 }, { 5, 6, 7, 4 }, { 4, 7, 0, 3 }, { 2, 1, 6, 5 }, { 3, 2, 5, 4 }, { 7, 6, 1, 0 } };
	for ( int i = 0; i < 6; i++ )
	{
		for ( int k = 0; k < 4; k++ )
			brush.side[i].p[k] = q[s_Corner[i][k] / 4][s_Corner[i][k] % 4];
		brush.side[i].Finish( NextID() );
	}
}

void CChamberExport::Box( Brush &brush, const Vec &lo, const Vec &hi )
{
	Vec size = hi - lo;
	Prism( brush, lo + size * 0.5f + Vec( 0, 0, size[2] * 0.5f ), Vec( 0, 0, 1 ), Vec( 0, 1, 0 ), size, false );
}

void CChamberExport::Write( const Brush &brush )
{
	m_nCounts[BUDGET_BRUSHES]++;
	m_nCounts[BUDGET_SIDES] += 6;
	m_Out += Fmt( "\tsolid\n\t{\n\t\t\"id\" \"%u\"\n", NextID() );
	for ( int i = 0; i < 6; i++ )
		m_Out += brush.side[i].Text();
	m_Out += "\t\teditor\n\t\t{\n\t\t\t\"color\" \"255 255 255\"\n\t\t\t\"visgroupshown\" \"1\"\n\t\t\t\"visgroupautoshown\" \"1\"\n\t\t}\n\t}\n";
}

Str CChamberExport::Tile( int dir, bool bWhite, int nGrid ) const
{
	if ( !bWhite )
	{
		if ( dir % 3 == 2 )
			return "metal/black_floor_metal_001c";
		return nGrid == 1 ? "metal/black_wall_metal_002e" : nGrid == 2 ? "metal/black_wall_metal_002a" : nGrid == 3 ? "metal/black_wall_metal_002b" : "metal/black_wall_metal_002c";
	}
	if ( dir == 2 )
		return nGrid == 4 ? "tile/white_floor_tile002b" : "tile/white_floor_tile002a";
	if ( dir == 5 )
		return nGrid == 4 ? "tile/white_floor_tile002b" : "tile/white_wall_tile003f";
	switch ( nGrid )
	{
	case 0: return "tile/white_wall_tile003h";
	case 2: return "tile/white_wall_tile003c";
	case 3: return "tile/white_wall_tile003f";
	case 4: return "tile/white_floor_tile002b";
	}
	return "tile/white_wall_tile003a";
}

bool CChamberExport::HasPanel( const Int3 &solid, int dir ) const
{
	Int3 open = solid + s_Dir[dir];
	for ( const Item &item : m_Items )
	{
		if ( item.type == "ITEM_LIGHT_PANEL" && item.cell == open && item.normal == s_Dir[dir] )
			return true;
		if ( item.type == "ITEM_BARRIER_HAZARD" )
		{
			for ( const std::pair< Int3, Int3 > &row : HazardRows( item ) )
			{
				if ( ( row.first == open && item.normal == s_Dir[dir] ) || ( row.second == open && item.normal == -s_Dir[dir] ) )
					return true;
			}
		}
	}
	return false;
}

void CChamberExport::CellBrush( const Int3 &c )
{
	m_nCounts[BUDGET_BRUSHES]++;
	m_nCounts[BUDGET_SIDES] += 6;
	m_Out += Fmt( "\tsolid\n\t{\n\t\t\"id\" \"%u\"\n", NextID() );
	Vec lo = Vec( c ) * CELL, hi = lo + Vec( CELL, CELL, CELL );
	const float x0 = lo[0], y0 = lo[1], z0 = lo[2], x1 = hi[0], y1 = hi[1], z1 = hi[2];
	const Vec planes[6][3] =
	{
		{ Vec( x1, y1, z0 ), Vec( x1, y0, z0 ), Vec( x1, y0, z1 ) },
		{ Vec( x1, y1, z1 ), Vec( x0, y1, z1 ), Vec( x0, y1, z0 ) },
		{ Vec( x0, y1, z1 ), Vec( x1, y1, z1 ), Vec( x1, y0, z1 ) },
		{ Vec( x0, y1, z1 ), Vec( x0, y0, z1 ), Vec( x0, y0, z0 ) },
		{ Vec( x1, y0, z0 ), Vec( x0, y0, z0 ), Vec( x0, y0, z1 ) },
		{ Vec( x0, y0, z0 ), Vec( x1, y0, z0 ), Vec( x1, y1, z0 ) },
	};
	for ( int dir = 0; dir < 6; dir++ )
	{
		Int3 next = c + s_Dir[dir];
		Side side;
		side.nID = Solid( next ) ? NextID() : FaceID( c, dir );
		for ( int i = 0; i < 3; i++ )
			side.p[i] = planes[dir][i];
		side.material = Goo( next ) ? Str( "metal/black_wall_metal_002b" ) : Tile( dir, White( next, dir ), HasPanel( c, dir ) ? 3 : 5 );
		side.axis[0] = dir % 3 == 0 ? Vec( 0, 1, 0 ) : Vec( 1, 0, 0 );
		side.axis[1] = dir % 3 == 2 ? Vec( 0, -1, 0 ) : Vec( 0, 0, -1 );
		m_Out += side.Text();
	}
	m_Out += "\t\teditor\n\t\t{\n\t\t\t\"color\" \"0 183 193\"\n\t\t\t\"visgroupshown\" \"1\"\n\t\t\t\"visgroupautoshown\" \"1\"\n\t\t}\n\t}\n";
}

void CChamberExport::PanelBrush( Brush &brush, const Vec &front, const Int3 &normal, const Int3 &up, const Int3 &size, const Str &material, const Int3 &solid )
{
	brush.Material( 0, 1, material, FIT_EDGE, 0 );
	brush.Material( 1, 1, BACKING, FIT_STRETCH, 2 );
	brush.Material( 2, 4, BEAMS, FIT_BEVEL, 2 );
	Prism( brush, front, normal, up, size, true );
	int dir = DirIndex( normal );
	if ( size[0] == CELL && size[1] == CELL )
		brush.side[0].nID = FaceID( solid, dir );
	else
	{
		brush.side[0].nID = NextID();
		m_ExtraSides.insert( std::make_pair( std::make_pair( solid, dir ), brush.side[0].nID ) );
	}
}

void CChamberExport::EmbeddedFaces( const Item &item )
{
	const Int3 half = { { 64, 64, 64 } };
	for ( const Int3 &c : item.embedded )
	{
		for ( int dir = 0; dir < 6; dir++ )
		{
			Int3 next = c + s_Dir[dir];
			if ( item.voxels.count( next ) )
				continue;
			bool bGoo = Goo( next ), bPanel = HasPanel( c, dir );
			Brush brush;
			PanelBrush( brush, c * CELL + half + s_Dir[dir] * 64, s_Dir[dir], s_PanelUp[dir], { { 128, 128, 4 } },
				Tile( dir, !bGoo && White( next, dir ), bGoo || bPanel ? 3 : 5 ), c );
			Write( brush );
		}
	}
	KeyValues *pFace = item.pDef->pExport->FindKey( "EmbedFace" );
	if ( !pFace || item.embedded.empty() )
		return;
	Int3 solid = item.cell - item.normal;
	int dir = DirIndex( item.normal );
	bool bCovered = Goo( item.cell + item.normal ) || HasPanel( solid, dir );
	FOR_EACH_TRUE_SUBKEY( pFace, pSolid )
	{
		Int3 center = item.Turn( ReadInt3( pSolid->GetString( "Center" ) ) - half ) + half + solid * CELL;
		Int3 cell = Round( ( Vec( center ) + Vec( item.normal ) * 64 - Vec( half ) ) * ( 1.0f / CELL ) );
		const char *pGrid = pSolid->GetString( "Grid" );
		int nGrid = !V_strcmp( pGrid, "4x4" ) ? 4 : !V_strcmp( pGrid, "2x2" ) ? 2 : 5;
		Brush brush;
		PanelBrush( brush, center, item.normal, item.Turn( { { 0, 1, 0 } } ), ReadInt3( pSolid->GetString( "Dimensions" ) ),
			bCovered ? Tile( dir, false, 3 ) : Tile( dir, White( cell, dir ), nGrid ), solid );
		Write( brush );
	}
}

void CChamberExport::GooBrushes()
{
	std::set< int > heights;
	for ( int pass = 0; pass < 2; pass++ )
	{
		for ( int x = 0; x < m_Size[0]; x++ )
		{
			for ( int y = 0; y < m_Size[1]; y++ )
			{
				for ( int z = 0; z < m_Size[2]; z++ )
				{
					if ( m_Cells[x][y][z].nGoo != 2 )
						continue;
					heights.insert( z );
					if ( !pass )
						continue;
					int nLow = z;
					while ( nLow > 0 && m_Cells[x][y][nLow - 1].nGoo == 1 )
						nLow--;
					Brush brush;
					brush.Material( 0, 6, NODRAW, FIT_EDGE );
					brush.Material( 0, 1, heights.size() > 1 ? "nature/toxicslime_puzzlemaker_cheap" : "NATURE/TOXICSLIME_A2_BRIDGE_INTRO", FIT_GOO );
					Box( brush, Vec( x, y, nLow ) * CELL, Vec( x + 1, y + 1, z + 1 ) * CELL - Vec( 0, 0, 32 ) );
					Write( brush );
				}
			}
		}
	}
}

void CChamberExport::GooTriggers()
{
	for ( int z = 0; z < m_Size[2]; z++ )
	{
		for ( int x = 0; x < m_Size[0]; x++ )
		{
			for ( int y = 0; y < m_Size[1]; y++ )
			{
				if ( m_Cells[x][y][z].nGoo != 2 )
					continue;
				int nEnd = y;
				while ( nEnd + 1 < m_Size[1] && m_Cells[x][nEnd + 1][z].nGoo == 2 )
					nEnd++;
				for ( int n = 0; n < 2; n++ )
				{
					Begin( n ? "trigger_multiple" : "trigger_hurt", "" );
					m_Out += n ? "\t\"spawnflags\" \"4104\"\n\t\"StartDisabled\" \"0\"\n\t\"wait\" \"0.1\"\n"
						: "\t\"damage\" \"1000\"\n\t\"damagecap\" \"1000\"\n\t\"damagemodel\" \"0\"\n\t\"damagetype\" \"262144\"\n\t\"nodmgforce\" \"0\"\n\t\"spawnflags\" \"4097\"\n\t\"StartDisabled\" \"0\"\n";
					m_Out += Key( "origin", ( Vec( x, y, z ) + Vec( 0.5f, 0.5f, 0.5f ) ) * CELL );
					if ( n )
						m_Out += "\tconnections\n\t{\n" + Output( "OnStartTouch", "!activator", "SilentDissolve" ) + Output( "OnStartTouch", "!activator", "Kill", "", "0.1" ) + "\t}\n";
					Brush brush;
					brush.Material( 0, 6, TRIGGER, FIT_EDGE );
					Box( brush, Vec( x, y, z ) * CELL, Vec( x + 1, nEnd + 1, z + 1 ) * CELL - Vec( 0, 0, (int)( CELL * ( n ? 0.8f : 0.4f ) ) ) );
					Write( brush );
					End();
				}
				y = nEnd;
			}
		}
	}
}

void CChamberExport::World()
{
	bool bPaint = false;
	for ( const Item &item : m_Items )
		bPaint |= item.type == "ITEM_PAINT_SPLAT";
	m_Out += Fmt( "world\n{\n\t\"id\" \"%u", NextID() );
	m_Out += "\"\n\t\"mapversion\" \"1\"\n\t\"classname\" \"worldspawn\"\n\t\"detailmaterial\" \"detail/detailsprites\"\n\t\"detailvbsp\" \"detail.vbsp\"\n\t\"maxblobcount\" \"250\"\n\t\"maxpropscreenwidth\" \"-1\"\n\t\"skyname\" \"sky_black_nofog\"\n\t\"paintinmap\" \"";
	m_Out += bPaint ? "1\"\n" : "0\"\n";

	std::set< Int3 > embedded;
	for ( const Item &item : m_Items )
		embedded.insert( item.embedded.begin(), item.embedded.end() );
	Int3 c;
	for ( c[0] = -1; c[0] <= m_Size[0]; c[0]++ )
	{
		for ( c[1] = -1; c[1] <= m_Size[1]; c[1]++ )
		{
			for ( c[2] = -1; c[2] <= m_Size[2]; c[2]++ )
			{
				if ( !Solid( c ) || embedded.count( c ) )
					continue;
				bool bSeen = false;
				for ( int dir = 0; dir < 6; dir++ )
					bSeen |= !Solid( c + s_Dir[dir] );
				if ( bSeen )
					CellBrush( c );
			}
		}
	}
	for ( const Item &item : m_Items )
		EmbeddedFaces( item );
	GooBrushes();
	m_Out += "}\n";
}

void CChamberExport::Begin( const char *pClass, const Str &name )
{
	if ( !V_strcmp( pClass, "info_overlay" ) )
		m_nCounts[BUDGET_OVERLAYS]++;
	else if ( V_strcmp( pClass, "func_instance" ) )
		m_nCounts[BUDGET_EDICTS]++;
	m_Out += Fmt( "entity\n{\n\t\"id\" \"%u\"\n\t\"classname\" \"%s\"\n", NextID(), pClass );
	if ( !name.empty() )
		m_Out += Key( "targetname", name );
}

void CChamberExport::BeginInstance( const Item &item, int nInstance, const Str &name )
{
	Begin( "func_instance", name );
	for ( int i = 0; i < 3; i++ )
		m_nCounts[i] += item.pDef->sizes[nInstance][i];
	m_Out += Key( "file", item.pDef->instances[nInstance] );
}

Str CChamberExport::Fixups( const Item &item ) const
{
	Str s;
	KeyValues *pProps = item.pDef->pKeys->FindKey( "Properties" );
	for ( int i = 0; pProps && i < ARRAYSIZE( s_Properties ); i++ )
	{
		KeyValues *pProp = pProps->FindKey( s_Properties[i].pName );
		int nIndex = pProp ? pProp->GetInt( "Index" ) : 0;
		const Str &value = item.Prop( s_Properties[i].pKey );
		if ( nIndex && s_Properties[i].pFixup[0] && !value.empty() )
			s += Fmt( "\t\"replace%02d\" \"$%s ", nIndex, s_Properties[i].pFixup ) + value + "\"\n";
	}
	return s;
}

Str CChamberExport::Output( const Str &when, const Str &target, const Str &input, const char *pParam, const char *pDelay, const char *pTimes )
{
	return "\t\t\"" + when + "\" \"" + target + "\x1b" + input + "\x1b" + pParam + "\x1b" + pDelay + "\x1b" + pTimes + "\"\n";
}

Str CChamberExport::Action( const Item &item, bool bOutput, const char *pType, const char *pWhen ) const
{
	KeyValues *pList = item.pDef->pExport->FindKey( bOutput ? "Outputs" : "Inputs" );
	KeyValues *pAction = pList ? pList->FindKey( pType ) : NULL;
	return pAction ? pAction->GetString( pWhen ) : "";
}

Str CChamberExport::Connections( const Item &item ) const
{
	Str s;
	bool bAny = false;
	for ( const Link &link : m_Links )
	{
		if ( link.nFrom != item.nIndex )
			continue;
		bAny = true;
		for ( const char *pWhen : { "Activate", "Deactivate" } )
		{
			Str when = Action( item, true, link.type.c_str(), pWhen ), input = Action( m_Items[link.nTo], false, link.type.c_str(), pWhen );
			// senders only list the plain signal
			if ( when.empty() && link.type == "CONNECTION_TBEAM_POLARITY" )
				when = Action( item, true, SIGNAL, pWhen );
			if ( !when.empty() && !input.empty() )
				s += Output( when, m_Items[link.nTo].Name(), input );
		}
	}
	return bAny ? "\tconnections\n\t{\n" + s + "\t}\n" : "";
}

void CChamberExport::Instance( const Item &item, int nInstance )
{
	if ( nInstance >= (int)item.pDef->instances.size() )
		return;
	BeginInstance( item, nInstance, item.Name() );
	m_Out += Key( "origin", Origin( item ) ) + Key( "angles", item.angles ) + Connections( item ) + Fixups( item );
	End();
}

void CChamberExport::InstanceAt( const Item &item, int nInstance, const Str &name, const Int3 &cell, const Vec &angles, bool bFixups )
{
	if ( nInstance >= (int)item.pDef->instances.size() )
		return;
	BeginInstance( item, nInstance, name );
	m_Out += Key( "origin", Vec( cell * CELL + item.pDef->offset ) ) + Key( "angles", angles );
	if ( bFixups )
		m_Out += Fixups( item );
	End();
}

void CChamberExport::Frame( const Item &item, int nInstance )
{
	if ( nInstance >= (int)item.pDef->instances.size() )
		return;
	BeginInstance( item, nInstance, "" );
	m_Out += Key( "origin", Vec( item.cell ) * CELL + Vec( 64, 64, 64 ) ) + Key( "angles", item.angles );
	End();
}

void CChamberExport::Overlay( const Str &material, const Str &name, const Vec &center, const Int3 &normal, const Int3 &u, float flWide, float flTall, float flEndU, float flStartV, float flRotation )
{
	Begin( "info_overlay", name );
	Int3 right = u, up = Cross( normal, u );
	for ( int n = (int)flRotation; n >= 90; n -= 90 )
	{
		Int3 was = right;
		right = up;
		up = -was;
	}
	float w = flWide * 0.5f, h = flTall * 0.5f;
	m_Out += "\t\"fademindist\" \"-1\"\n" + Key( "material", material );
	m_Out += Key( "origin", center ) + Key( "BasisOrigin", center ) + Key( "BasisNormal", Vec( normal ) );
	m_Out += Key( "BasisU", Vec( right ) ) + Key( "BasisV", Vec( up ) ) + Key( "angles", AxesAngles( right, normal ) );
	m_Out += Key( "StartU", "0" ) + Key( "EndU", Num( flEndU ) ) + Key( "StartV", Num( flStartV ) ) + Key( "EndV", "0" );

	Vec lo, hi;
	for ( int i = 0; i < 3; i++ )
	{
		float r = fabsf( right[i] * w ) + fabsf( up[i] * h );
		lo[i] = ( center[i] - r ) / CELL;
		hi[i] = ( center[i] + r ) / CELL;
	}
	int dir = DirIndex( normal );
	Int3 a, b;
	for ( int i = 0; i < 3; i++ )
	{
		a[i] = (int)floorf( lo[i] + 0.01f );
		b[i] = MAX( a[i], (int)ceilf( hi[i] - 0.01f ) - 1 );
	}
	a[dir % 3] = b[dir % 3] = Round( center[dir % 3] / CELL ) - ( dir < 3 ? 1 : 0 );
	Str sides;
	Int3 c;
	for ( c[0] = a[0]; c[0] <= b[0]; c[0]++ )
	{
		for ( c[1] = a[1]; c[1] <= b[1]; c[1]++ )
		{
			for ( c[2] = a[2]; c[2] <= b[2]; c[2]++ )
			{
				sides += Fmt( sides.empty() ? "%d" : " %d", FaceID( c, dir ) );
				std::pair< Int3, int > face( c, dir );
				for ( std::multimap< std::pair< Int3, int >, int >::iterator it = m_ExtraSides.lower_bound( face ); it != m_ExtraSides.upper_bound( face ); ++it )
					sides += Fmt( " %d", it->second );
			}
		}
	}
	m_Out += Key( "sides", sides );
	m_Out += Key( "uv0", Vec( -w, -h, 0 ) ) + Key( "uv1", Vec( -w, h, 0 ) ) + Key( "uv2", Vec( w, h, 0 ) ) + Key( "uv3", Vec( w, -h, 0 ) );
	End();
}

void CChamberExport::ItemOverlays( const Item &item )
{
	const Int3 half = { { 64, 64, 0 } };
	FOR_EACH_TRUE_SUBKEY( item.pDef->pExport, pOverlay )
	{
		if ( V_stricmp( pOverlay->GetName(), "Overlay" ) )
			continue;
		Int3 size = ReadInt3( pOverlay->GetString( "Dimensions" ) );
		Vec center = item.Surface() * CELL + Vec( item.Turn( ReadInt3( pOverlay->GetString( "Center" ) ) - half ) );
		Overlay( pOverlay->GetString( "Material" ), "", center, item.normal, item.tangent, size[0], size[1], 1, 1, pOverlay->GetFloat( "Rotation" ) );
	}
}

void CChamberExport::ExportButton( const Item &item )
{
	static const int s_White[3] = { 0, 2, 4 };
	int nType = clamp( item.Number( "ITEM_PROPERTY_BUTTON_TYPE" ), 0, 2 );
	Instance( item, s_White[nType] + ( SurfaceWhite( item ) ? 0 : 1 ) );
}

void CChamberExport::ExportPedestal( const Item &item )
{
	Item copy = item;
	if ( copy.Prop( "ITEM_PROPERTY_TIMER_DELAY" ) == "0" )
		copy.props["ITEM_PROPERTY_TIMER_DELAY"] = "99999999999";
	Instance( copy, 0 );

	const Int3 half = { { 64, 64, 64 } };
	Int3 up = item.Side(), center = item.Turn( Int3( { { 16, 64, 8 } } ) - half ) + half + item.cell * CELL;
	Brush brush;
	brush.Material( 0, 1, "METAL/BLACK_FLOOR_METAL_001C", FIT_EDGE, 2 );
	brush.Material( 1, 1, NODRAW, FIT_EDGE, 2 );
	brush.Material( 2, 4, "PLASTIC/PLASTICWALL004A", FIT_ROTATED, 2 );
	int dir = DirIndex( item.normal );
	bool bShort = dir % 3 == 1 && abs( up[0] ) == 1;
	if ( bShort )
		brush.side[2].rotation = brush.side[3].rotation = 90;
	else if ( dir % 3 != 2 )
		brush.side[4].rotation = brush.side[5].rotation = 90;
	Prism( brush, center, item.normal, up, Vec( 32, 96, 8 ), false );
	Begin( "func_detail", "" );
	Write( brush );
	End();
}

float CChamberExport::CatapultSpeed( const Item &item, const Item *pTarget, bool bObject ) const
{
	if ( !pTarget )
		return 0;
	Vec from = item.Surface(), delta = pTarget->Surface() + Vec( 0, 0, bObject ? -0.25f : 0 ) - from;
	float flHeight = item.pSaved ? item.pSaved->GetFloat( "CatapultHeight" ) : 0;
	if ( item.Prop( "ITEM_PROPERTY_VERTICAL_ALIGNMENT" ) != "1" )
	{
		flHeight = MAX( flHeight, delta[2] > 0 ? delta[2] : delta[2] == 0 ? 0.5f : 0.0f );
		float flTime = sqrtf( ( flHeight - delta[2] ) * CELL * 2 / 600 ) + sqrtf( flHeight * CELL * 2 / 600 );
		return delta.Length() * CELL / flTime;
	}
	if ( item.normal[2] != 1 )
		flHeight += delta[2];
	return sqrtf( MAX( flHeight, 0.0f ) * CELL / ( bObject ? 600.0f : 300.0f ) ) * 600;
}

void CChamberExport::CatapultTrigger( const Item &item, const Item *pTarget, const Str &name, const Str &target, bool bHelper )
{
	Vec origin = Vec( Round( item.Surface() * CELL + Vec( item.normal ) * ( bHelper ? 56.0f : 4.0f ) ) );
	Str speeds = Key( "physicsSpeed", Num( CatapultSpeed( item, pTarget, true ) ) ) + Key( "playerSpeed", Num( CatapultSpeed( item, pTarget, false ) ) );
	Begin( "trigger_catapult", name );
	if ( bHelper )
	{
		bool bExact = target.empty();
		m_Out += "\t\"spawnflags\" \"4105\"\n\t\"StartDisabled\" \"1\"\n\t\"Visible\" \"0\"\n" + Key( "useExactVelocity", bExact ? "0" : "1" );
		if ( bExact )
		{
			Vec a = AxesAngles( item.normal, item.tangent );
			m_Out += Key( "launchDirection", Fmt( "%d %d %d", (int)a[0], (int)a[1], (int)a[2] ) );
		}
		else
			m_Out += Key( "launchTarget", target ) + Key( "AirCtrlSupressionTime", "0" );
		m_Out += speeds + Key( "origin", origin ) + "\tconnections\n\t{\n" + Output( "OnCatapulted", name, "Disable" ) + "\t}\n";
	}
	else
	{
		bool bUp = target == item.Name() + "-helperTrigger";
		m_Out += "\t\"spawnflags\" \"4105\"\n\t\"StartDisabled\" \"0\"\n\t\"Visible\" \"0\"\n" + Key( "launchTarget", target ) + speeds;
		if ( !bUp )
			m_Out += "\t\"AirCtrlSupressionTime\" \"0\"\n";
		m_Out += Key( "origin", origin ) + "\tconnections\n\t{\n" + Output( "OnCatapulted", item.Name(), bUp ? "instance:animate_straightup_relay;Trigger" : "instance:animate_angled_relay;Trigger" );
		if ( bUp )
			m_Out += Output( "OnCatapulted", target, "Enable" );
		m_Out += "\t}\n";
	}
	Brush brush;
	brush.Material( 0, 6, TRIGGER, FIT_EDGE );
	Prism( brush, Vec( origin ) + Vec( item.normal ) * 8, item.normal, item.tangent, Vec( 48, 48, 16 ), false );
	Write( brush );
	End();
}

void CChamberExport::ExportCatapult( const Item &item, const Item *pTarget )
{
	BeginInstance( item, 0, item.Name() );
	m_Out += Key( "origin", Origin( item ) ) + Key( "angles", item.angles ) + Fixups( item );
	End();

	float flHeight = item.pSaved ? item.pSaved->GetFloat( "CatapultHeight" ) : 0;
	bool bVertical = item.Prop( "ITEM_PROPERTY_VERTICAL_ALIGNMENT" ) == "1", bUp = bVertical && item.normal[2] == 1;
	Str target = item.Name() + "-target", helper = item.Name() + "-helperTrigger";
	if ( bUp && flHeight * CELL >= 56 )
	{
		CatapultTrigger( item, pTarget, helper, "", true );
		CatapultTrigger( item, pTarget, item.Name() + "-trigger", helper, false );
		return;
	}
	Begin( "info_target", target );
	Vec at = bUp || !pTarget ? item.Surface() + Vec( item.normal ) * flHeight : pTarget->Surface();
	m_Out += Key( "origin", at * CELL );
	End();
	if ( item.normal[2] == -1 )
		CatapultTrigger( item, pTarget, helper, target, true );
	CatapultTrigger( item, pTarget, item.Name() + "-trigger", item.normal[2] == -1 ? helper : target, false );
}

bool CChamberExport::Follow( const Int3 &from, const Int3 &step, const Int3 &normal, Int3 &out ) const
{
	Int3 up = from, down = from;
	out = from;
	while ( !Solid( up ) || !Solid( down ) )
	{
		bool bFound = false;
		if ( !Solid( up + step ) )
		{
			out = up + step;
			bFound = true;
		}
		else
			up = up + normal;
		if ( !Solid( down + step ) )
		{
			out = down + step;
			bFound = true;
		}
		else
			down = down - normal;
		if ( bFound )
			return true;
	}
	return false;
}

std::vector< std::pair< Int3, Int3 > > CChamberExport::HazardRows( const Item &item ) const
{
	std::vector< std::pair< Int3, Int3 > > rows;
	Int3 side = Abs( item.Side() );
	int nLow = 0, nHigh = 0;
	for ( const Item *pExtent : Others( item, "CONNECTION_BARRIER_ANCHOR_TO_EXTENT" ) )
	{
		int n = Dot( pExtent->cell - item.cell, side );
		nLow = MIN( nLow, n );
		nHigh = MAX( nHigh, n );
	}
	Int3 c = item.cell;
	for ( int n = 0; n > nLow; n-- )
		Follow( c, -side, item.normal, c );
	for ( int n = nLow; n <= nHigh; n++ )
	{
		Int3 a = c, b = c;
		while ( !Solid( a - item.normal ) && c != item.cell )
			a = a - item.normal;
		while ( !Solid( b + item.normal ) )
			b = b + item.normal;
		if ( !Solid( c ) )
			rows.push_back( std::make_pair( a, b ) );
		Follow( c, side, item.normal, c );
	}
	return rows;
}

void CChamberExport::HazardField( const Item &item, const Int3 &start, const Int3 &end )
{
	const Vec half( 0.5f, 0.5f, 0.5f ), n = item.normal, t = item.tangent, side = item.Side();
	Int3 p1 = Round( ( Vec( start ) + half + item.local - n * 0.5f ) * CELL ), p2 = Round( ( Vec( end ) + half + item.local + n * 0.5f ) * CELL );
	int nLength = Dot( p2 - p1, item.normal );
	Vec mid = Vec( p1 ) + n * (float)( nLength / 2 );
	Str name = item.Name() + "_brush";
	if ( item.Prop( "ITEM_PROPERTY_BARRIER_HAZARD_TYPE" ) != "1" )
	{
		Begin( "trigger_portal_cleanser", name );
		m_Out += "\t\"drawinfastreflection\" \"0\"\n\t\"spawnflags\" \"4105\"\n\t\"StartDisabled\" \"0\"\n\t\"UseScanline\" \"1\"\n\t\"Visible\" \"1\"\n" + Key( "origin", mid );
		struct { Vec center; float len; const char *pMaterial; } parts[3];
		int nParts = 1;
		if ( nLength <= CELL )
			parts[0] = { mid + t, (float)nLength, "EFFECTS/FIZZLER" };
		else
		{
			int dir = DirIndex( item.normal );
			bool bSwap = dir == 2 || dir == 3 || dir == 4;
			nParts = 3;
			parts[0] = { Vec( p1 ) + n * 32 + t, 64, bSwap ? "EFFECTS/FIZZLER_R" : "EFFECTS/FIZZLER_L" };
			parts[1] = { parts[0].center + n * (float)( ( nLength - CELL ) / 2 + 32 ), (float)( nLength - CELL ), "EFFECTS/FIZZLER_CENTER" };
			parts[2] = { Vec( p2 ) - n * 32 + t, 64, bSwap ? "EFFECTS/FIZZLER_L" : "EFFECTS/FIZZLER_R" };
		}
		for ( int i = 0; i < nParts; i++ )
		{
			Brush brush;
			for ( Side &s : brush.side )
				s.size = 1024;
			brush.Material( 0, 2, parts[i].pMaterial, FIT_FIZZLER );
			brush.Material( 2, 2, "EFFECTS/FIZZLER_CENTER", FIT_EDGE );
			brush.Material( 4, 2, NODRAW, FIT_EDGE );
			Prism( brush, parts[i].center, t, side, Vec( parts[i].len, 128, 2 ), false );
			Write( brush );
		}
		End();
		return;
	}
	for ( int i = 0; i < 2; i++ )
	{
		Begin( i ? "func_brush" : "trigger_hurt", name );
		m_Out += i ? "\t\"disablereceiveshadows\" \"0\"\n\t\"disableshadows\" \"0\"\n\t\"InputFilter\" \"0\"\n\t\"invert_exclusion\" \"0\"\n\t\"renderamt\" \"255\"\n\t\"rendercolor\" \"255 255 255\"\n\t\"renderfx\" \"14\"\n\t\"rendermode\" \"0\"\n\t\"solidbsp\" \"0\"\n\t\"Solidity\" \"1\"\n\t\"spawnflags\" \"2\"\n\t\"StartDisabled\" \"0\"\n\t\"vrad_brush_cast_shadows\" \"0\"\n"
			: "\t\"damage\" \"500\"\n\t\"damagecap\" \"500\"\n\t\"damagemodel\" \"0\"\n\t\"damagetype\" \"256\"\n\t\"nodmgforce\" \"1\"\n\t\"spawnflags\" \"1\"\n\t\"StartDisabled\" \"0\"\n";
		m_Out += Key( "origin", mid );
		Brush brush;
		brush.Material( 0, 2, i ? "effects/laserplane" : "tools/toolstrigger", i ? FIT_LASER : FIT_EDGE );
		brush.Material( 2, 4, i ? NODRAW : "tools/toolstrigger", FIT_EDGE );
		Prism( brush, mid + t, t, side, Vec( nLength, 128, 2 ), false );
		Write( brush );
		End();
	}
}

void CChamberExport::ExportHazard( const Item &item )
{
	Str start = item.Name() + "_modelStart", stop = item.Name() + "_modelEnd", index = Fmt( "%d", item.nIndex );
	BeginInstance( item, 0, item.Name() );
	m_Out += Key( "origin", Origin( item ) ) + Key( "angles", item.angles ) + "\tconnections\n\t{\n";
	for ( const Str &target : { start + index, stop + index, item.Name() + "_brush" } )
	{
		const char *pInput = target == item.Name() + "_brush" ? "CONNECTION_HAZARD_BRUSH" : "CONNECTION_HAZARD_MODEL";
		for ( const char *pWhen : { "Activate", "Deactivate" } )
			m_Out += Output( Action( item, true, "CONNECTION_HAZARD", pWhen ), target, Action( item, false, pInput, pWhen ) );
	}
	m_Out += "\t}\n" + Fixups( item );
	End();
	for ( const std::pair< Int3, Int3 > &row : HazardRows( item ) )
	{
		HazardField( item, row.first, row.second );
		for ( int i = 0; i < 2; i++ )
		{
			BeginInstance( item, 1, ( i ? stop : start ) + index );
			m_Out += Key( "origin", ( Vec( i ? row.second : row.first ) + item.local ) * CELL + Vec( item.pDef->offset ) );
			m_Out += Key( "angles", i ? AxesAngles( item.tangent, -item.normal ) : item.angles );
			m_Out += Key( "replace01", item.Prop( "ITEM_PROPERTY_BARRIER_HAZARD_TYPE" ) == "1" ? "$skin 2" : "$skin 0" );
			End();
		}
	}
}

void CChamberExport::ExportAngledPanel( const Item &item )
{
	Instance( item, 0 );
	if ( item.type != "ITEM_PANEL_ANGLED" )
		return;
	Int3 solid = item.cell - item.normal;
	int dir = DirIndex( item.normal );
	Vec front = item.Surface() * CELL;
	Str name = item.Name() + "_panel_top", arms = item.Name() + "-model_arms";
	Brush brush;
	PanelBrush( brush, front, item.normal, s_PanelUp[dir], { { 128, 128, 2 } }, Tile( dir, White( item.cell, dir ), 5 ), solid );
	Begin( "func_brush", name );
	m_Out += "\t\"_minlight\" \"0\"\n\t\"disableshadowdepth\" \"0\"\n\t\"drawinfastreflection\" \"0\"\n\t\"shadowdepthnocache\" \"0\"\n\t\"disablereceiveshadows\" \"0\"\n\t\"disableshadows\" \"0\"\n\t\"InputFilter\" \"0\"\n\t\"invert_exclusion\" \"0\"\n\t\"renderamt\" \"255\"\n\t\"rendercolor\" \"255 255 255\"\n\t\"renderfx\" \"0\"\n\t\"rendermode\" \"0\"\n\t\"solidbsp\" \"1\"\n\t\"Solidity\" \"0\"\n\t\"spawnflags\" \"2\"\n\t\"StartDisabled\" \"0\"\n\t\"vrad_brush_cast_shadows\" \"0\"\n";
	m_Out += Key( "parentname", arms ) + Key( "origin", front );
	Write( brush );
	End();
	Begin( "logic_auto", "" );
	m_Out += "\t\"spawnflags\" \"1\"\n" + Key( "origin", front );
	m_Out += "\tconnections\n\t{\n" + Output( "OnMapSpawn", name, "SetParentAttachmentMaintainOffset", "panel_attach", "0.1" ) + "\t}\n";
	End();
}

void CChamberExport::ExportFlipPanel( const Item &item )
{
	BeginInstance( item, 0, item.Name() );
	m_Out += Key( "origin", Origin( item ) ) + Key( "angles", item.angles ) + Fixups( item );
	m_Out += Key( "replace02", SurfaceWhite( item ) ? "$start_deployed 1" : "$start_deployed 0" );
	End();

	Int3 solid = item.cell - item.normal;
	int dir = DirIndex( item.normal );
	Vec front = item.Surface() * CELL;
	Brush brush;
	brush.Material( 0, 1, Tile( dir, true, 5 ), FIT_STRETCH );
	brush.Material( 1, 1, Tile( dir, false, 5 ), FIT_STRETCH );
	brush.Material( 2, 4, BEAMS, FIT_FLIP_EDGE, 2 );
	Prism( brush, front, item.normal, s_PanelUp[dir], Vec( 124, 124, 8 ), false );
	brush.side[0].nID = FaceID( solid, dir );
	int nFlags = item.normal[2] == 0 ? 0x20 : item.tangent[1] ? 0x60 : item.tangent[0] ? 0xa0 : 0;
	Begin( "func_door_rotating", item.Name() + "-flipping_panel" );
	m_Out += "\t\"speed\" \"380\"\n\t\"noise1\" \"World.a3JumpIntroRotatingPanelTravel\"\n\t\"noise2\" \"World.a3JumpIntroRotatingPanelArrive\"\n\t\"wait\" \"-1\"\n\t\"distance\" \"180\"\n" + Key( "spawnflags", Fmt( "%d", nFlags ) );
	m_Out += Key( "origin", front - Vec( item.normal ) * 4 );
	Write( brush );
	End();
}

void CChamberExport::ExportRail( Item &item )
{
	Int3 a = item.cell, b = item.cell;
	bool bFound = false;
	for ( const Item *pExtent : Others( item, "CONNECTION_BARRIER_ANCHOR_TO_EXTENT" ) )
	{
		if ( Dot( pExtent->cell - item.cell, pExtent->tangent ) > 0 )
		{
			for ( int i = 0; i < 3; i++ )
			{
				a[i] = MIN( a[i], pExtent->cell[i] );
				b[i] = MAX( b[i], pExtent->cell[i] );
			}
			bFound = true;
		}
	}
	int nPlatform = item.Prop( "ITEM_PROPERTY_RAIL_OSCILLATE" ) == "1" ? 5 : 4;
	if ( !bFound )
	{
		InstanceAt( item, nPlatform, item.Name(), item.cell, item.angles, true );
		InstanceAt( item, 6, "", item.cell, item.angles, false );
		return;
	}
	Int3 step = b - a;
	int nSteps = abs( step[0] + step[1] + step[2] );
	for ( int i = 0; i < 3; i++ )
		step[i] = step[i] ? 1 : 0;

	float flWhere = (float)Dot( item.cell - a, step ) / nSteps;
	bool bBack = flWhere >= 0.5f;
	Int3 travel = bBack ? -step : step;
	item.props["ITEM_PROPERTY_RAIL_STARTING_POSITION"] = Num( bBack ? 1 - flWhere : flWhere );
	item.props["ITEM_PROPERTY_RAIL_TRAVEL_DISTANCE"] = Num( nSteps * CELL );
	int nForward = Dot( travel, item.tangent );
	item.props["ITEM_PROPERTY_RAIL_TRAVEL_DIRECTION"] = nForward == 1 ? "0 0 0" : nForward == -1 ? "0 180 0" : Dot( travel, item.Side() ) == 1 ? "0 90 0" : "0 270 0";

	Vec track = AxesAngles( -step, item.normal );
	for ( Int3 c = a; ; c = c + step )
	{
		bool bGrate = true;
		for ( int dir = 0; dir < 6; dir++ )
			bGrate &= Solid( c + s_Dir[dir] ) || s_Dir[dir] == -item.tangent;
		if ( c == a || c == b )
		{
			Int3 away = c == a ? b - a : a - b;
			if ( Dot( away, item.tangent ) < 1 && bGrate )
				InstanceAt( item, 0, "", c, item.angles, false );
			InstanceAt( item, c == a ? 1 : 3, "", c, track, false );
		}
		else
			InstanceAt( item, 2, "", c, track, false );
		if ( c == item.cell )
			InstanceAt( item, nPlatform, item.Name(), c, item.angles, true );
		if ( c == b )
			break;
	}
}

void CChamberExport::ExportPaintDropper( const Item &item )
{
	if ( item.Prop( "ITEM_PROPERTY_DROPPER_ENABLED" ) == "0" )
		return;
	int nFlow = item.Number( "ITEM_PROPERTY_PAINT_FLOW_TYPE" );
	const Item *pSplat = Other( item.nIndex, "CONNECTION_PAINT_DROPPER" );
	BeginInstance( item, nFlow == 4 ? 1 : 0, item.Name() );
	m_Out += Key( "origin", Origin( item ) ) + Key( "angles", item.angles ) + Fixups( item );
	if ( nFlow != 4 )
	{
		float flSpeed = 0;
		if ( pSplat )
		{
			Vec d = pSplat->Surface() * CELL - item.Surface() * CELL - Vec( item.normal ) * 48;
			if ( d[2] < 0 )
				flSpeed = sqrtf( d[0] * d[0] + d[1] * d[1] ) / sqrtf( d[2] * -2 / 600 );
		}
		static const int s_Blobs[4] = { 5, 10, 20, 1 }, s_Sound[4] = { 2, 2, 3, 1 };
		bool bDrip = nFlow == 3;
		nFlow = clamp( nFlow, 0, 3 );
		m_Out += Key( "replace04", "$max_blob_speed " + Num( flSpeed ) );
		m_Out += Key( "replace05", item.Prop( "ITEM_PROPERTY_ALLOW_STREAK_PAINT" ) == "1" ? "$streak_time 0.35" : "$streak_time 0" );
		m_Out += Key( "replace06", Fmt( "$blobs_per_second %d", s_Blobs[nFlow] ) );
		m_Out += Key( "replace07", bDrip ? "$spread_angle 0" : "$spread_angle 8" );
		m_Out += Key( "replace08", bDrip ? "$render_mode 1" : "$render_mode 0" );
		m_Out += Key( "replace09", Fmt( "$ambient_sound %d", s_Sound[nFlow] ) );
		m_Out += Key( "replace10", bDrip ? "$angled_blobs_per_second 0" : "$angled_blobs_per_second 3" );
	}
	End();
	if ( item.Number( "ITEM_PROPERTY_PAINT_FLOW_TYPE" ) != 4 || item.normal[2] || !pSplat )
		return;
	Str target = item.Name() + "-target";
	Begin( "info_target", target );
	m_Out += Key( "origin", pSplat->Surface() * CELL );
	End();
	Vec origin = Vec( Round( item.Surface() * CELL + Vec( item.normal ) * 48 ) ), d = pSplat->Surface() * CELL - origin;
	Str speed = Num( d[2] < 0 ? d.Length() / sqrtf( d[2] * -2 / 300 ) : 0 );
	Begin( "trigger_catapult", item.Name() + "-catapult" );
	m_Out += "\t\"spawnflags\" \"4105\"\n\t\"StartDisabled\" \"0\"\n\t\"Visible\" \"0\"\n" + Key( "launchTarget", target ) + Key( "physicsSpeed", speed ) + Key( "playerSpeed", speed ) + Key( "origin", origin );
	Brush brush;
	brush.Material( 0, 6, TRIGGER, FIT_EDGE );
	Prism( brush, origin + Vec( item.normal ) * 16, item.normal, item.tangent, Vec( 32, 32, 32 ), false );
	Write( brush );
	End();
}

void CChamberExport::ExportDoor( const Item &item )
{
	bool bEntry = item.type == "ITEM_ENTRY_DOOR" || item.type == "ITEM_COOP_ENTRY_DOOR", bCoop = item.type == "ITEM_COOP_ENTRY_DOOR" || item.type == "ITEM_COOP_EXIT_DOOR";
	int nCount = item.pDef->instances.size(), nAfter = bEntry ? ( bCoop ? 2 : 3 ) : 0, nFrame = nCount - nAfter - 2;
	if ( nFrame < 1 )
		return;
	int nDoor = item.pSaved ? item.pSaved->GetInt( "DoorInstanceID" ) : 0;
	if ( nDoor < 0 || nDoor >= nFrame )
		nDoor = 0;
	if ( bEntry && bCoop )
		Instance( item, 0 );
	else
	{
		BeginInstance( item, nDoor, item.Name() );
		m_Out += Key( "origin", Origin( item ) ) + Key( "angles", item.angles ) + Fixups( item );
		m_Out += Key( bEntry ? "replace01" : "replace03", "$no_player_start 0" );
		End();
		Frame( item, SurfaceWhite( item ) ? nFrame : nFrame + 1 );
	}
	for ( int i = nCount - nAfter; i < nCount; i++ )
	{
		BeginInstance( item, i, "" );
		m_Out += "\t\"fixup_style\" \"0\"\n";
		if ( i == nCount - 1 )
			m_Out += "\t\"replace01\" \"$arrival_video ???\"\n\t\"replace02\" \"$departure_video ???\"\n" + Key( "origin", bCoop ? "-3000 -3000 0" : "-2500 -2500 0" );
		else if ( i == nCount - 2 )
			m_Out += Key( "origin", "-2000 -2000 0" );
		else
			m_Out += Key( "origin", "-2000 2000 0" ) + Key( "replace01", "$no_player_start 0" );
		End();
	}
}

void CChamberExport::BarrierBox( const Item &item, Int3 &lo, Int3 &hi ) const
{
	lo = hi = item.cell;
	for ( const Item *pExtent : Others( item, "CONNECTION_BARRIER_ANCHOR_TO_EXTENT" ) )
	{
		for ( int i = 0; i < 3; i++ )
		{
			lo[i] = MIN( lo[i], pExtent->cell[i] );
			hi[i] = MAX( hi[i], pExtent->cell[i] );
		}
	}
}

const Item *CChamberExport::BarrierOwner( const Int3 &c, const Int3 &tangent ) const
{
	for ( const Item &item : m_Items )
	{
		Int3 lo, hi;
		if ( item.type != "ITEM_BARRIER" || item.tangent != tangent )
			continue;
		BarrierBox( item, lo, hi );
		if ( c[0] >= lo[0] && c[1] >= lo[1] && c[2] >= lo[2] && c[0] <= hi[0] && c[1] <= hi[1] && c[2] <= hi[2] )
			return &item;
	}
	return NULL;
}

bool CChamberExport::BarrierAt( const Int3 &c, const Int3 &tangent, int nType ) const
{
	if ( Solid( c ) )
		return false;
	for ( const Item &item : m_Items )
	{
		Int3 lo, hi;
		if ( item.type != "ITEM_BARRIER" || item.tangent != tangent || ( nType >= 0 && item.Number( "ITEM_PROPERTY_BARRIER_TYPE" ) != nType ) )
			continue;
		BarrierBox( item, lo, hi );
		if ( c[0] >= lo[0] && c[1] >= lo[1] && c[2] >= lo[2] && c[0] <= hi[0] && c[1] <= hi[1] && c[2] <= hi[2] )
			return true;
	}
	return false;
}

void CChamberExport::BarrierPane( const Item &item, const Int3 &c )
{
	bool bGrating = item.Number( "ITEM_PROPERTY_BARRIER_TYPE" ) == 1;
	Begin( bGrating ? "func_brush" : "func_detail", "" );
	if ( bGrating )
	{
		m_Out += "\t\"disablereceiveshadows\" \"0\"\n\t\"disableshadows\" \"0\"\n\t\"InputFilter\" \"0\"\n\t\"invert_exclusion\" \"0\"\n\t\"renderamt\" \"255\"\n\t\"rendercolor\" \"255 255 255\"\n\t\"renderfx\" \"14\"\n\t\"rendermode\" \"0\"\n\t\"solidbsp\" \"0\"\n\t\"Solidity\" \"1\"\n\t\"spawnflags\" \"2\"\n\t\"StartDisabled\" \"0\"\n\t\"vrad_brush_cast_shadows\" \"0\"\n";
		m_Out += Key( "origin", Vec( Round( ( Vec( item.cell ) + Vec( 0.5f, 0.5f, 0.5f ) + Vec( item.tangent ) * 0.95f ) * CELL ) ) );
	}
	Brush brush;
	const char *pMaterial = bGrating ? "metal/metalgrate018" : "glass/glasswindow007a_less_shiny";
	brush.Material( 0, 2, pMaterial, bGrating ? FIT_WORLD : FIT_DIAGONAL );
	brush.Material( 2, 4, NODRAW, FIT_EDGE );
	Vec center = Vec( c * CELL ) + Vec( 64, 64, 64 ) - Vec( item.tangent ) * 63;
	Prism( brush, center, item.tangent, s_PanelUp[DirIndex( item.tangent )], Vec( 128, 128, 0.5f ), false );
	Write( brush );
	End();
}

void CChamberExport::ExportBarrier( const Item &item )
{
	Int3 lo, hi, c;
	BarrierBox( item, lo, hi );
	for ( int pass = 0; pass < 2; pass++ )
	{
		for ( c[0] = lo[0]; c[0] <= hi[0]; c[0]++ )
		{
			for ( c[1] = lo[1]; c[1] <= hi[1]; c[1]++ )
			{
				for ( c[2] = lo[2]; c[2] <= hi[2]; c[2]++ )
				{
					if ( Solid( c ) )
						continue;
					if ( !pass )
						InstanceAt( item, 0, item.Name(), c, item.angles, true );
					else if ( BarrierOwner( c, item.tangent ) == &item )
						BarrierPane( item, c );
				}
			}
		}
	}
}

void CChamberExport::BarrierFrames( const Item &item )
{
	Int3 lo, hi, c, nearest = item.cell;
	BarrierBox( item, lo, hi );
	Vec middle = Vec( lo ) + ( Vec( hi ) - Vec( lo ) ) * 0.5f;
	const Int3 t = item.tangent;
	int nType = item.Number( "ITEM_PROPERTY_BARRIER_TYPE" );
	for ( c[0] = lo[0]; c[0] <= hi[0]; c[0]++ )
	{
		for ( c[1] = lo[1]; c[1] <= hi[1]; c[1]++ )
		{
			for ( c[2] = lo[2]; c[2] <= hi[2]; c[2]++ )
			{
				if ( Solid( c ) )
					continue;
				if ( ( middle - Vec( c ) ).Length() < ( middle - Vec( nearest ) ).Length() )
					nearest = c;
				if ( BarrierOwner( c, t ) != &item )
					continue;
				auto Done = [&]( const Int3 &a, const Int3 &b ) {
					int i = DirIndex( a ), k = DirIndex( b );
					return std::make_pair( c, std::make_pair( MIN( i, k ), MAX( i, k ) ) );
				};
				Int3 edge = item.normal;
				for ( int n = 0; n < 4; n++, edge = Cross( t, edge ) )
				{
					if ( m_FrameDone.count( Done( edge, -t ) ) )
						continue;
					Int3 right = Cross( t, edge );
					bool bLeftDone = m_FrameDone.count( Done( edge, -right ) ) || m_FrameDone.count( Done( -t, -right ) );
					bool bRightDone = m_FrameDone.count( Done( edge, right ) ) || m_FrameDone.count( Done( -t, right ) );
					bool bNext = BarrierAt( c + edge, t, nType ), bLeft = BarrierAt( c - right, t, nType ), bRight = BarrierAt( c + right, t, nType );
					bool bAcross = BarrierAt( c, -edge, -1 );
					bool bCornerLeft = BarrierAt( c, right, -1 ), bCornerRight = BarrierAt( c, -right, -1 );
					bool bBehind = BarrierAt( c + t, -edge, -1 ), bBehindLeft = BarrierAt( c - right, -edge, -1 ), bBehindRight = BarrierAt( c + right, -edge, -1 );
					bool bSolidLeft = Solid( c + edge - right ), bSolidRight = Solid( c + edge + right );
					bool bWallLeft = Solid( c - right + t ), bWallRight = Solid( c + right + t );
					Vec angles = AxesAngles( edge, t );
					if ( !bNext || bAcross )
					{
						int nRight = bRightDone ? 7 : !bRight || bCornerRight || ( bBehind && bBehindRight && bWallRight ) ? 5 : 6;
						int nLeft = bLeftDone ? 3 : !bLeft || bCornerLeft || ( bBehind && bBehindLeft && bWallLeft ) ? 1 : 2;
						InstanceAt( item, nLeft, item.Name(), c, angles, false );
						InstanceAt( item, nRight, item.Name(), c, angles, false );
						m_FrameDone.insert( Done( edge, -t ) );
					}
					else if ( bRight && bSolidRight && !bRightDone )
						InstanceAt( item, 8, item.Name(), c, angles, false );
					else if ( bLeft && bSolidLeft && !bLeftDone )
						InstanceAt( item, 4, item.Name(), c, angles, false );
				}
			}
		}
	}
	Begin( "info_lighting", item.Name() + "-lighting" );
	m_Out += Key( "origin", ( Vec( nearest ) + Vec( 0.5f, 0.5f, 0.5f ) - Vec( t ) * 0.45f ) * CELL );
	End();
}

bool CChamberExport::Walk( Spot &spot, Int3 &d ) const
{
	int a = DirIndex( d );
	const Int3 normal = s_Dir[spot.dir];
	int n = spot.at[a % 3] + ( a < 3 ? 1 : -1 );
	if ( n >= 0 && n < 8 )
	{
		spot.at[a % 3] = n;
		return true;
	}
	const Int3 next = spot.cell + d;
	if ( Solid( next ) )
	{
		spot.at[spot.dir % 3] = spot.dir < 3 ? 0 : 7;
		spot.dir = Opposite( a );
		d = normal;
		return true;
	}
	spot.at[a % 3] = a < 3 ? 0 : 7;
	if ( Solid( next - normal ) )
	{
		spot.cell = next;
		return true;
	}
	spot.at[spot.dir % 3] = spot.dir < 3 ? 7 : 0;
	spot.cell = next - normal;
	spot.dir = a;
	d = -normal;
	return true;
}

void CChamberExport::BlockFaces()
{
	for ( const Item &item : m_Items )
	{
		if ( item.type == "ITEM_PISTON_PLATFORM" || item.type == "ITEM_RAIL_PLATFORM" )
		{
			m_Blocked.insert( { item.cell, { DirIndex( item.normal ), -1 } } );
			for ( const Int3 &c : item.voxels )
				m_Blocked.insert( { c, { DirIndex( item.normal ), -1 } } );
			continue;
		}
		if ( item.type == "ITEM_LIGHT_BRIDGE" || item.type == "ITEM_LIGHT_PANEL" )
		{
			const Int3 across = item.tangent;
			float flAt = 2 + Dot( item.local, Vec( across ) ) * 4;
			for ( int i = 0; i < 4; i++ )
			{
				if ( fabsf( i + 0.5f - flAt ) > 0.6f )
					continue;
				for ( int k = 0; k < 4; k++ )
					BlockQuarter( item.cell, item.normal, across * ( 2 * i - 3 ) + Cross( item.normal, across ) * ( 2 * k - 3 ) - item.normal * 3 );
			}
			continue;
		}
		KeyValues *pVoxels = item.pDef->pExport->FindKey( "OccupiedVoxels" );
		if ( !pVoxels )
			continue;
		FOR_EACH_TRUE_SUBKEY( pVoxels, pVoxel )
		{
			const char *pAgainst = pVoxel->GetString( "CollideAgainst", NULL );
			if ( pAgainst && !V_stristr( pAgainst, "ANTLINES" ) )
				continue;
			const Int3 c = item.cell + item.Turn( ReadInt3( pVoxel->GetString( "Pos", "0 0 0" ) ) );
			bool bAny = false;
			FOR_EACH_TRUE_SUBKEY( pVoxel, pSurface )
			{
				bAny = true;
				const Int3 normal = item.Turn( ReadInt3( pSurface->GetString( "Normal", "0 0 1" ) ) );
				const char *pPos = pSurface->GetString( "Pos", NULL );
				if ( pPos )
					BlockQuarter( c, normal, item.Turn( ReadInt3( pPos ) * 2 - Int3{ { 3, 3, 3 } } ) );
				else
					m_Blocked.insert( { c, { DirIndex( normal ), -1 } } );
			}
			for ( int d = 0; !bAny && d < 6; d++ )
				m_Blocked.insert( { c, { d, -1 } } );
		}
	}
}

void CChamberExport::BlockQuarter( const Int3 &c, const Int3 &normal, const Int3 &pos )
{
	const int dir = DirIndex( normal );
	m_Blocked.insert( { c, { dir, Quarter( dir, { { ( pos[0] + 3 ) / 2, ( pos[1] + 3 ) / 2, ( pos[2] + 3 ) / 2 } } ) } } );
}

bool CChamberExport::Usable( const Spot &spot ) const
{
	if ( Solid( spot.cell ) || !Solid( spot.cell - s_Dir[spot.dir] ) || Goo( spot.cell ) )
		return false;
	const Int3 q = { { spot.at[0] / 2, spot.at[1] / 2, spot.at[2] / 2 } };
	return !m_Blocked.count( { spot.cell, { spot.dir, -1 } } ) && !m_Blocked.count( { spot.cell, { spot.dir, Quarter( spot.dir, q ) } } );
}

const PointGroups &CChamberExport::Points( int nItem )
{
	if ( m_Points.count( nItem ) )
		return m_Points[nItem];
	PointGroups &groups = m_Points[nItem];
	const Item &item = m_Items[nItem];
	KeyValues *pPoints = item.pDef->pExport->FindKey( "ConnectionPoints" );
	std::map< int, std::vector< ConnectionPoint > > byID;
	if ( !pPoints || Solid( item.cell ) || !Solid( item.cell - item.normal ) )
		return groups;
	const Int3 shift = { { Round( Dot( item.local, Vec( item.tangent ) ) * 8 ), Round( Dot( item.local, Vec( item.Side() ) ) * 8 ), 0 } };
	FOR_EACH_TRUE_SUBKEY( pPoints, pPoint )
	{
		Int3 p = ReadInt3( pPoint->GetString( "Pos" ) ), s = ReadInt3( pPoint->GetString( "SignageOffset" ) ) - p, out = -ReadInt3( pPoint->GetString( "Dir" ) );
		const int a = out[0] ? 0 : 1, b = 1 - a;
		p = p + shift;
		const int nIn = MAX( 0, MIN( 7, p[a] ) );
		p[b] = MAX( 0, MIN( 7, p[b] ) );
		ConnectionPoint point;
		point.bUsed = false;
		Int3 side = { { 0, 0, 0 } };
		side[b] = s[b];
		point.beside = item.Turn( side );
		point.out = item.Turn( out );
		int nSteps = abs( p[a] - nIn );
		p[a] = nIn;
		const Int3 at = item.Turn( { { p[0] * 2 - 7, p[1] * 2 - 7, -7 } } );
		point.first.cell = item.cell;
		point.first.dir = DirIndex( item.normal );
		point.first.at = { { ( at[0] + 7 ) / 2, ( at[1] + 7 ) / 2, ( at[2] + 7 ) / 2 } };
		const bool bOutside = nSteps > 0;
		for ( ; nSteps > 0; nSteps-- )
			Walk( point.first, point.out );
		point.second = point.first;
		point.out2 = point.out;
		if ( bOutside )
		{
			for ( int i = 0; i < 3; i++ )
				Walk( point.second, point.out2 );
		}
		else
		{
			while ( point.second.cell == point.first.cell && point.second.dir == point.first.dir )
				Walk( point.second, point.out2 );
		}
		if ( !Usable( point.first ) )
		{
			Walk( point.first, point.out );
			Walk( point.second, point.out2 );
		}
		byID[pPoint->GetInt( "GroupID" )].push_back( point );
	}
	for ( std::pair< const int, std::vector< ConnectionPoint > > &group : byID )
		groups.push_back( group.second );
	return groups;
}

int CChamberExport::NodeAt( const Spot &spot ) const
{
	std::map< std::pair< Int3, int >, int >::const_iterator it = m_FaceNodes.find( std::make_pair( spot.cell, spot.dir ) );
	return it == m_FaceNodes.end() ? -1 : it->second + spot.at[( spot.dir + 1 ) % 3] * 8 + spot.at[( spot.dir + 2 ) % 3];
}

void CChamberExport::MakeNodes()
{
	Int3 c;
	for ( c[0] = 0; c[0] < m_Size[0]; c[0]++ )
	{
		for ( c[1] = 0; c[1] < m_Size[1]; c[1]++ )
		{
			for ( c[2] = 0; c[2] < m_Size[2]; c[2]++ )
			{
				for ( int dir = 0; dir < 6; dir++ )
				{
					if ( Solid( c ) || !Solid( c - s_Dir[dir] ) )
						continue;
					m_FaceNodes[std::make_pair( c, dir )] = m_Nodes.size();
					for ( int i = 0; i < 64; i++ )
					{
						Node node = { { c, dir, { { 0, 0, 0 } } }, 0, -1, -1, false, { false, false, false } };
						node.spot.at[( dir + 1 ) % 3] = i / 8;
						node.spot.at[( dir + 2 ) % 3] = i % 8;
						m_Nodes.push_back( node );
					}
				}
			}
		}
	}
}

void CChamberExport::Mark( int nKind, int nLink, int nSign, const Vec &a, const Vec &b, int dir, const Int3 &up )
{
	ChamberMark mark;
	mark.nKind = nKind;
	mark.nLink = nLink;
	mark.nSign = nSign;
	for ( int i = 0; i < 3; i++ )
	{
		mark.from[i] = a[i];
		mark.to[i] = b[i];
		mark.normal[i] = s_Dir[dir][i];
		mark.up[i] = up[i];
	}
	m_Marks.push_back( mark );
}

bool CChamberExport::PlaceSign( const ConnectionPoint &point, int nSteps, int nKind, int nLink, int nSign )
{
	Spot spot = point.first;
	Int3 out = point.out, u, v;
	for ( int i = 0; i < nSteps; i++ )
		Walk( spot, out );
	Spot last = spot;
	Int3 way = out;
	Walk( last, way );
	if ( last.cell != spot.cell || last.dir != spot.dir )
	{
		spot = last;
		out = way;
		Walk( last, way );
	}
	Int3 beside = point.beside;
	Walk( last, beside );
	if ( last.cell != spot.cell || last.dir != spot.dir || !Usable( spot ) || !Usable( last ) )
		return false;
	FaceAxes( spot.dir, u, v );
	const Vec center = ( spot.Pos() + last.Pos() ) * 0.5f;
	Mark( nKind, nLink, nSign, center, center, spot.dir, v );
	return true;
}

int CChamberExport::PanelKind( const Link &link ) const
{
	const Item &from = m_Items[link.nFrom], &to = m_Items[link.nTo];
	const int nCount = Count( link.nTo, link.type.c_str(), false );
	const Str &delay = from.Prop( "ITEM_PROPERTY_TIMER_DELAY" );
	if ( !delay.empty() && delay != "0" )
		return to.type == "ITEM_DROPPER_CUBE" && nCount == 1 ? -1 : MARK_TIMER;
	return nCount >= 2 || to.type == "ITEM_EXIT_DOOR" || to.type == "ITEM_COOP_EXIT_DOOR" ? MARK_PANEL : -1;
}

bool CChamberExport::Route( int nLink )
{
	const Link &link = m_Links[nLink];
	Points( link.nFrom );
	Points( link.nTo );
	PointGroups &from = m_Points[link.nFrom], &to = m_Points[link.nTo];
	for ( std::vector< ConnectionPoint > &group : to )
	{
		for ( Node &node : m_Nodes )
		{
			node.nCost = 0x7fffffff;
			node.nDir = node.nPrev = -1;
			node.bDone = false;
		}
		auto Free = [&]( const ConnectionPoint &point ) { return !point.bUsed && NodeAt( point.first ) >= 0 && NodeAt( point.second ) >= 0 && Usable( point.first ) && Usable( point.second ); };
		for ( std::vector< ConnectionPoint > &points : from )
		{
			for ( ConnectionPoint &point : points )
			{
				if ( !Free( point ) )
					continue;
				Spot spot = point.first;
				Int3 d = point.out;
				while ( !( spot == point.second ) )
				{
					Node &node = m_Nodes[NodeAt( spot )];
					node.bDone = true;
					node.nCost = 0;
					node.nDir = Opposite( DirIndex( d ) );
					Walk( spot, d );
					node.nPrev = NodeAt( spot );
				}
			}
		}
		std::vector< std::vector< int > > queue;
		auto Push = [&]( int nNode ) {
			const int nCost = m_Nodes[nNode].nCost;
			if ( (int)queue.size() <= nCost )
				queue.resize( nCost + 1 );
			queue[nCost].push_back( nNode );
		};
		for ( ConnectionPoint &point : group )
		{
			if ( !Free( point ) )
				continue;
			Spot spot = point.first;
			Int3 d = point.out;
			bool bClear = true;
			while ( bClear && !( spot == point.second ) )
			{
				bClear = !m_Nodes[NodeAt( spot )].bDone && Usable( spot );
				Walk( spot, d );
			}
			if ( !bClear || m_Nodes[NodeAt( spot )].bDone )
				continue;
			spot = point.first;
			d = point.out;
			int nPrev = -1, nCost = 0;
			for ( ;; )
			{
				const int n = NodeAt( spot );
				Node &node = m_Nodes[n];
				node.nPrev = nPrev;
				node.nCost = nCost++;
				node.nDir = DirIndex( d );
				if ( spot == point.second )
				{
					Push( n );
					break;
				}
				node.bDone = true;
				nPrev = n;
				Walk( spot, d );
			}
		}
		for ( size_t nCost = 0; nCost < queue.size(); nCost++ )
		{
			while ( !queue[nCost].empty() )
			{
				const int n = queue[nCost].back();
				queue[nCost].pop_back();
				if ( m_Nodes[n].bDone || m_Nodes[n].nCost != (int)nCost )
					continue;
				m_Nodes[n].bDone = true;
				Int3 ways[4];
				FaceAxes( m_Nodes[n].spot.dir, ways[0], ways[1] );
				ways[2] = -ways[0];
				ways[3] = -ways[1];
				for ( int i = 0; i < 4; i++ )
				{
					const int dir = DirIndex( ways[i] );
					if ( dir == Opposite( m_Nodes[n].nDir ) || m_Nodes[n].bLine[dir % 3] )
						continue;
					Spot spot = m_Nodes[n].spot;
					Int3 d = ways[i];
					Walk( spot, d );
					const int nNext = NodeAt( spot ), nNew = nCost + ( dir == m_Nodes[n].nDir ? 1 : TURN_COST );
					if ( nNext < 0 || m_Nodes[nNext].bDone || m_Nodes[nNext].nCost <= nNew || m_Nodes[nNext].bLine[DirIndex( d ) % 3] || !Usable( spot ) )
						continue;
					m_Nodes[nNext].nCost = nNew;
					m_Nodes[nNext].nDir = DirIndex( d );
					m_Nodes[nNext].nPrev = n;
					Push( nNext );
				}
			}
		}
		ConnectionPoint *pBest = NULL;
		int nBest = 0x7fffffff;
		for ( std::vector< ConnectionPoint > &points : from )
		{
			for ( ConnectionPoint &point : points )
			{
				if ( !Free( point ) )
					continue;
				const Node &node = m_Nodes[NodeAt( point.second )];
				if ( node.bDone && node.nPrev >= 0 && node.nCost > 0 && node.nCost < nBest )
				{
					nBest = node.nCost;
					pBest = &point;
				}
			}
		}
		if ( !pBest )
			continue;
		pBest->bUsed = true;

		std::vector< int > path;
		for ( int n = NodeAt( pBest->first ); n >= 0; n = m_Nodes[n].nPrev )
			path.push_back( n );
		for ( ConnectionPoint &point : group )
		{
			if ( !point.bUsed && NodeAt( point.first ) == path.back() )
			{
				point.bUsed = true;
				const int nKind = PanelKind( link );
				if ( nKind >= 0 )
					PlaceSign( point, 0, nKind, nLink, 0 );
				break;
			}
		}
		for ( size_t i = 0; i < path.size(); )
		{
			Node &a = m_Nodes[path[i]];
			const int nWas = i ? m_Nodes[path[i - 1]].nDir : -1, nFace = i ? m_Nodes[path[i - 1]].spot.dir : 0;
			const Int3 way = s_Dir[a.nDir];
			if ( !i || ( a.nDir != nWas && a.nDir != nFace && a.nDir != Opposite( nFace ) ) )
			{
				Mark( MARK_CORNER, nLink, 0, a.spot.Pos(), a.spot.Pos(), a.spot.dir, way );
				a.bLine[0] = a.bLine[1] = a.bLine[2] = true;
				i++;
				continue;
			}
			size_t k = i;
			while ( k + 1 < path.size() && m_Nodes[path[k + 1]].nDir == a.nDir && m_Nodes[path[k + 1]].spot.dir == a.spot.dir && Dot( m_Nodes[path[k + 1]].spot.cell - m_Nodes[path[k]].spot.cell, s_Dir[a.spot.dir] ) == 0 )
				k++;
			for ( size_t j = i; j <= k; j++ )
				m_Nodes[path[j]].bLine[a.nDir % 3] = true;
			const Vec p = a.spot.Pos(), q = m_Nodes[path[k]].spot.Pos();
			const Int3 along = k > i ? Round( Normalized( q - p ) ) : way;
			Mark( MARK_LINE, nLink, 0, p - Vec( along ) * 0.0625f, q + Vec( along ) * 0.0625f, a.spot.dir, along );
			i = k + 1;
		}
		return true;
	}
	return false;
}

void CChamberExport::Lines()
{
	BlockFaces();
	MakeNodes();
	int nSign = 0;
	for ( size_t i = 0; i < m_Links.size(); i++ )
	{
		const Link &link = m_Links[i];
		if ( link.type != SIGNAL && link.type != POLARITY )
			continue;
		const Item &from = m_Items[link.nFrom], &to = m_Items[link.nTo];
		const int nHide = MAX( from.pSaved->GetInt( "ConnectionVisibility" ), to.pSaved->GetInt( "ConnectionVisibility" ) );
		if ( nHide == 2 || ( from.cell == to.cell && from.normal == to.normal ) || ( !nHide && Route( i ) ) )
			continue;
		const int nKind = PanelKind( link ), nShape = nSign++ % 10;
		for ( int n = 0; n < 2; n++ )
		{
			Points( n ? link.nFrom : link.nTo );
			PointGroups &groups = m_Points[n ? link.nFrom : link.nTo];
			bool bDone = false;
			for ( std::vector< ConnectionPoint > &group : groups )
			{
				for ( ConnectionPoint &point : group )
				{
					if ( bDone || point.bUsed || !Usable( point.first ) )
						continue;
					bDone = point.bUsed = true;
					if ( !n && nKind >= 0 )
						PlaceSign( point, 0, nKind, i, 0 );
					PlaceSign( point, !n && nKind >= 0 ? 2 : 0, MARK_SIGN, i, nShape );
				}
			}
		}
	}
	for ( const Item &item : m_Items )
	{
		if ( item.type != "ITEM_EXIT_DOOR" )
			continue;
		for ( const std::vector< ConnectionPoint > &group : Points( item.nIndex ) )
		{
			const ConnectionPoint *pFree[2];
			int nFree = 0;
			for ( const ConnectionPoint &point : group )
			{
				if ( nFree < 2 && !point.bUsed && point.first.dir % 3 != 2 && Usable( point.first ) )
					pFree[nFree++] = &point;
			}
			if ( nFree < 2 )
				continue;
			if ( PlaceSign( *pFree[0], 0, MARK_EXIT, -1, 0 ) && PlaceSign( *pFree[1], 0, MARK_ARROW, -1, 0 ) )
			{
				for ( int i = 0; i < 3; i++ )
					m_Marks.back().up[i] = pFree[1]->out[i];
			}
			break;
		}
	}
}

void CChamberExport::ExportMarks()
{
	static const char *const s_Signs[] = { "shape05", "shape04", "shape01", "shape02", "signage_shape_slash", "shape03", "signage_shape_sine", "signage_shape_star", "signage_shape_circle", "signage_shape_wavy" };
	for ( const ChamberMark &mark : m_Marks )
	{
		const Vec a( mark.from[0], mark.from[1], mark.from[2] ), b( mark.to[0], mark.to[1], mark.to[2] );
		const Int3 normal = Round( Vec( mark.normal[0], mark.normal[1], mark.normal[2] ) ), up = Round( Vec( mark.up[0], mark.up[1], mark.up[2] ) ), right = Cross( up, normal );
		const Vec center = ( a + b ) * ( 0.5f * CELL );
		const Str name = mark.nLink < 0 ? "" : Indicator( m_Items[m_Links[mark.nLink].nFrom] );
		const float flLength = ( b - a ).Length() * CELL;
		switch ( mark.nKind )
		{
		case MARK_LINE:
			Overlay( "signage/indicator_lights/indicator_lights_floor", name, center, normal, right, 16, flLength, 0.25f, flLength / 16 );
			break;
		case MARK_CORNER:
			Overlay( "signage/indicator_lights/indicator_lights_corner_floor", name, center, normal, right, 16, 16, 1, 1 );
			break;
		case MARK_SIGN:
			Overlay( Str( "signage/" ) + s_Signs[mark.nSign], name, center, normal, right, 32, 32, 1, 1 );
			break;
		case MARK_EXIT:
			Overlay( "signage/signage_exit", "exitdoor_stickman", center, normal, right, 32, 32, 1, 1 );
			break;
		case MARK_ARROW:
			Overlay( "signage/signage_overlay_arrow", "exitdoor_arrow", center, normal, right, 32, 32, 1, 1 );
			break;
		}
	}
}

void CChamberExport::AddIndicators()
{
	const size_t nItems = m_Items.size();
	for ( size_t i = 0; i < nItems; i++ )
	{
		if ( Count( i, SIGNAL, true ) + Count( i, POLARITY, true ) == 0 )
			continue;
		const Str name = Indicator( m_Items[i] );
		const Int3 cell = m_Items[i].cell;
		Item &toggle = AddItem( "ITEM_INDICATOR_TOGGLE", cell, Vec() );
		toggle.props["ITEM_PROPERTY_INDICATOR_NAME"] = name;
		m_Links.push_back( { (int)i, toggle.nIndex, SIGNAL } );
	}
	for ( const ChamberMark &mark : m_Marks )
	{
		if ( mark.nKind != MARK_PANEL && mark.nKind != MARK_TIMER )
			continue;
		const bool bTimer = mark.nKind == MARK_TIMER;
		const Int3 normal = Round( Vec( mark.normal[0], mark.normal[1], mark.normal[2] ) ), up = Round( Vec( mark.up[0], mark.up[1], mark.up[2] ) );
		const Vec at( mark.from[0], mark.from[1], mark.from[2] ), inside = at + Vec( normal ) * 0.5f;
		const Int3 cell = { { (int)floorf( inside[0] ), (int)floorf( inside[1] ), (int)floorf( inside[2] ) } };
		const int nFrom = m_Links[mark.nLink].nFrom;
		const Str delay = m_Items[nFrom].Prop( "ITEM_PROPERTY_TIMER_DELAY" );
		Item &panel = AddItem( bTimer ? "ITEM_INDICATOR_PANEL_TIMER" : "ITEM_INDICATOR_PANEL", cell, AxesAngles( Cross( up, normal ), normal ) );
		panel.local = at - panel.Surface();
		panel.props["ITEM_PROPERTY_IS_PANEL_TIMER"] = bTimer ? "1" : "0";
		if ( bTimer )
			panel.props["ITEM_PROPERTY_TIMER_DELAY"] = delay;
		m_Links.push_back( { nFrom, panel.nIndex, SIGNAL } );
	}
}

void CChamberExport::PointLights()
{
	for ( int z = 0; z < m_Size[2]; z += 4 )
	{
		for ( int x = 0; x < m_Size[0]; x += 4 )
		{
			for ( int y = 0; y < m_Size[1]; y += 4 )
			{
				if ( !m_Cells[x][y][z].bSolid )
					AddItem( "ITEM_POINT_LIGHT", { { x, y, z } }, Vec() );
			}
		}
	}
}

void CChamberExport::ExportItem( Item &item )
{
	const Str &type = item.type;
	if ( type == "ITEM_BUTTON_FLOOR" )
		ExportButton( item );
	else if ( type == "ITEM_BUTTON_PEDESTAL" )
		ExportPedestal( item );
	else if ( type == "ITEM_CUBE" )
	{
		if ( item.Prop( "ITEM_PROPERTY_DROPPER_ENABLED" ) == "0" )
			Instance( item, item.Number( "ITEM_PROPERTY_CUBE_TYPE" ) );
	}
	else if ( type == "ITEM_DROPPER_CUBE" )
	{
		if ( item.Prop( "ITEM_PROPERTY_DROPPER_ENABLED" ) != "0" )
			Instance( item, 0 );
	}
	else if ( type == "ITEM_TBEAM" )
	{
		Instance( item, 0 );
		Frame( item, SurfaceWhite( item ) ? 1 : 2 );
	}
	else if ( type == "ITEM_CATAPULT" )
		ExportCatapult( item, Other( item.nIndex, "CONNECTION_CATAPULT_TARGET" ) );
	else if ( type == "ITEM_BARRIER_HAZARD" )
		ExportHazard( item );
	else if ( type == "ITEM_BARRIER" )
		ExportBarrier( item );
	else if ( type == "ITEM_RAIL_PLATFORM" )
		ExportRail( item );
	else if ( type == "ITEM_PANEL_ANGLED" || type == "ITEM_PANEL_CLEAR" )
		ExportAngledPanel( item );
	else if ( type == "ITEM_PANEL_FLIP" )
		ExportFlipPanel( item );
	else if ( type == "ITEM_PAINT_SPLAT" )
	{
		if ( item.Prop( "ITEM_PROPERTY_DROPPER_ENABLED" ) == "0" )
			Instance( item, 0 );
	}
	else if ( type == "ITEM_DROPPER_PAINT" )
		ExportPaintDropper( item );
	else if ( type == "ITEM_ENTRY_DOOR" || type == "ITEM_EXIT_DOOR" || type == "ITEM_COOP_ENTRY_DOOR" || type == "ITEM_COOP_EXIT_DOOR" )
		ExportDoor( item );
	else
		Instance( item, 0 );
	ItemOverlays( item );
}

void CChamberExport::FillGoo()
{
	for ( const Item &item : m_Items )
	{
		if ( item.type != "ITEM_GOO" || !Inside( item.cell ) )
			continue;
		std::vector< Int3 > open( 1, item.cell );
		while ( !open.empty() )
		{
			Int3 c = open.back();
			open.pop_back();
			if ( Solid( c ) || c[2] > item.cell[2] )
				continue;
			int &nGoo = m_Cells[c[0]][c[1]][c[2]].nGoo;
			if ( nGoo && !( c[2] < item.cell[2] && nGoo == 2 ) )
				continue;
			nGoo = c[2] == item.cell[2] ? 2 : 1;
			for ( int i = 0; i < 6; i++ )
			{
				Int3 next = c;
				next[i / 2] += i & 1 ? 1 : -1;
				open.push_back( next );
			}
		}
	}
}

bool CChamberExport::Marks( std::vector< ChamberMark > &marks )
{
	if ( !Read() )
		return false;
	FillGoo();
	Lines();
	marks.swap( m_Marks );
	return true;
}

bool CChamberExport::Run( CUtlBuffer &vmf )
{
	s_Why.clear();
	if ( !Read() )
		return false;
	m_nNextID = 10 + 3 * ( MAX( m_Size[0], MAX( m_Size[1], m_Size[2] ) ) <= 25 ? 27 * 27 * 27 : ( MAX_CELLS + 1 ) * ( MAX_CELLS + 1 ) * ( MAX_CELLS + 1 ) ) - 6;
	FillGoo();
	Lines();

	m_Out = "versioninfo\n{\n\t\"editorversion\" \"400\"\n\t\"editorbuild\" \"5304\"\n\t\"mapversion\" \"1\"\n\t\"formatversion\" \"100\"\n\t\"prefab\" \"0\"\n}\nvisgroups\n{\n}\nviewsettings\n{\n\t\"bSnapToGrid\" \"1\"\n\t\"bShowGrid\" \"1\"\n\t\"bShowLogicalGrid\" \"0\"\n\t\"nGridSpacing\" \"16\"\n\t\"bShow3DGrid\" \"0\"\n}\n";
	World();
	GooTriggers();
	size_t nSaved = m_Items.size();
	PointLights();

	for ( size_t i = 0; i < nSaved; i++ )
	{
		Item &item = m_Items[i];
		if ( item.props.count( "ITEM_PROPERTY_CONNECTION_COUNT" ) )
			item.props["ITEM_PROPERTY_CONNECTION_COUNT"] = Fmt( "%d", Count( i, "CONNECTION_STANDARD", false ) );
		if ( item.type == "ITEM_TBEAM" )
			item.props["ITEM_PROPERTY_CONNECTION_COUNT_POLARITY"] = Fmt( "%d", Count( i, "CONNECTION_TBEAM_POLARITY", false ) );
		else if ( item.type == "ITEM_BUTTON_PEDESTAL" )
		{
			bool bTimer = false;
			for ( const ChamberMark &mark : m_Marks )
				bTimer |= mark.nKind == MARK_TIMER && m_Links[mark.nLink].nFrom == (int)i;
			item.props["ITEM_PROPERTY_TIMER_SOUND"] = bTimer ? "1" : "0";
		}
		else if ( item.type == "ITEM_PISTON_PLATFORM" )
			item.props["ITEM_PROPERTY_PISTON_ALLOW_AUTO_TRIGGER"] = item.normal[2] == 1 ? "1" : "0";
		else if ( item.type == "ITEM_DROPPER_CUBE" )
		{
			int nCube = item.Number( "ITEM_PROPERTY_CUBE_TYPE" );
			for ( const char *pKey : { "ITEM_PROPERTY_AUTO_RESPAWN_CUBE", "ITEM_PROPERTY_AUTO_DROP_CUBE" } )
				item.props[pKey] = item.Prop( pKey ) == "1" ? "0" : "1";
			item.props["ITEM_PROPERTY_DROPPER_FALL_STRAIGHT_DOWN"] = nCube == 4 ? "0" : "1";
			item.props["ITEM_PROPERTY_CUBE_TYPE"] = nCube == 4 ? "6" : Fmt( "%d", nCube );
		}
		else if ( item.type == "ITEM_PAINT_SPLAT" || item.type == "ITEM_DROPPER_PAINT" )
		{
			int nPaint = item.Number( "ITEM_PROPERTY_PAINT_TYPE" );
			item.props["ITEM_PROPERTY_PAINT_EXPORT_TYPE"] = Fmt( "%d", nPaint > 0 ? nPaint + 1 : nPaint );
			if ( item.type == "ITEM_DROPPER_PAINT" )
			{
				if ( const Item *pSplat = Other( i, "CONNECTION_PAINT_DROPPER" ) )
				{
					Int3 cell = pSplat->cell;
					Vec angles = pSplat->angles;
					AddItem( "ITEM_PLACEMENT_HELPER", cell, angles );
				}
			}
		}
	}
	AddIndicators();
	for ( size_t i = 0; i < m_Items.size(); i++ )
		ExportItem( m_Items[i] );
	ExportMarks();
	for ( const Item &item : m_Items )
	{
		if ( item.type == "ITEM_BARRIER" )
			BarrierFrames( item );
	}
	m_Out += "cameras\n{\n\t\"activecamera\" \"-1\"\n}\ncordons\n{\n\t\"active\" \"0\"\n}\n";
	vmf.Put( m_Out.data(), m_Out.size() );
	return true;
}

}

const char *ChamberExportError() { return s_Why.c_str(); }

const char *ChamberPropertyKey( const char *pName )
{
	for ( int i = 0; i < ARRAYSIZE( s_Properties ); i++ )
		if ( !V_stricmp( s_Properties[i].pName, pName ) )
			return s_Properties[i].pKey;
	return NULL;
}

void ChamberMarks( KeyValues *pChamber, KeyValues *pItemData, std::vector< ChamberMark > &marks )
{
	marks.clear();
	CChamberExport *pExport = new CChamberExport( pChamber, pItemData );
	pExport->Marks( marks );
	delete pExport;
}

void ChamberBudget( KeyValues *pChamber, KeyValues *pItemData, int nCounts[BUDGET_COUNT] )
{
	CUtlBuffer vmf;
	CChamberExport *pExport = new CChamberExport( pChamber, pItemData );
	pExport->Run( vmf );
	for ( int i = 0; i < BUDGET_COUNT; i++ )
		nCounts[i] = pExport->m_nCounts[i];
	delete pExport;
}

bool ExportChamber( KeyValues *pChamber, KeyValues *pItemData, CUtlBuffer &vmf )
{
	CChamberExport *pExport = new CChamberExport( pChamber, pItemData );
	bool bOK = pExport->Run( vmf );
	delete pExport;
	return bOK;
}
