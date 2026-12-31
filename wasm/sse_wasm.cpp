#include <math.h>
#include <float.h>
#include "basetypes.h"
#include "tier0/dbg.h"
#include "mathlib/mathlib.h"
#include "mathlib/vector.h"
#include "sse.h"

float _SSE_Sqrt( float x )
{
	return sqrtf( x );
}

float _SSE_RSqrtAccurate( float a )
{
	return 1.0f / sqrtf( a );
}

float _SSE_RSqrtFast( float x )
{
	return 1.0f / sqrtf( x );
}

float FASTCALL _SSE_VectorNormalize( Vector &vec )
{
	float radius = sqrtf( vec.x * vec.x + vec.y * vec.y + vec.z * vec.z );
	float iradius = 1.0f / ( radius + FLT_EPSILON );
	vec.x *= iradius;
	vec.y *= iradius;
	vec.z *= iradius;
	return radius;
}

void FASTCALL _SSE_VectorNormalizeFast( Vector &vec )
{
	float iradius = 1.0f / ( sqrtf( vec.x * vec.x + vec.y * vec.y + vec.z * vec.z ) + FLT_EPSILON );
	vec.x *= iradius;
	vec.y *= iradius;
	vec.z *= iradius;
}

float _SSE_InvRSquared( const float *v )
{
	float r2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
	return 1.0f / ( r2 < 1.0f ? 1.0f : r2 );
}

void _SSE_SinCos( float x, float *s, float *c )
{
	*s = sinf( x );
	*c = cosf( x );
}

float _SSE_cos( float x )
{
	return cosf( x );
}

void _SSE2_SinCos( float x, float *s, float *c )
{
	*s = sinf( x );
	*c = cosf( x );
}

float _SSE2_cos( float x )
{
	return cosf( x );
}

void VectorTransformSSE( const float *in1, const matrix3x4_t &in2, float *out1 )
{
	Assert( in1 != out1 );
	out1[0] = in1[0] * in2[0][0] + in1[1] * in2[0][1] + in1[2] * in2[0][2] + in2[0][3];
	out1[1] = in1[0] * in2[1][0] + in1[1] * in2[1][1] + in1[2] * in2[1][2] + in2[1][3];
	out1[2] = in1[0] * in2[2][0] + in1[1] * in2[2][1] + in1[2] * in2[2][2] + in2[2][3];
}

void VectorRotateSSE( const float *in1, const matrix3x4_t &in2, float *out1 )
{
	Assert( in1 != out1 );
	out1[0] = in1[0] * in2[0][0] + in1[1] * in2[0][1] + in1[2] * in2[0][2];
	out1[1] = in1[0] * in2[1][0] + in1[1] * in2[1][1] + in1[2] * in2[1][2];
	out1[2] = in1[0] * in2[2][0] + in1[1] * in2[2][1] + in1[2] * in2[2][2];
}
