#pragma once

// helpers this branch lacks, same as compat_asw.h

#include "tier0/memalloc.h"

#define AssertMsg_Internal( ... )

template< typename T >
[[nodiscard]] constexpr T Min( const T a, const T b ) { return a < b ? a : b; }

template< typename T >
[[nodiscard]] constexpr T Max( const T a, const T b ) { return a > b ? a : b; }

template< typename T >
[[nodiscard]] constexpr T Clamp( const T val, const T minVal, const T maxVal ) { return Min( Max( val, minVal ), maxVal ); }

constexpr bool V_isdigit( char c ) { return c >= '0' && c <= '9'; }

inline void MemAlloc_Free( void *pMemBlock ) { g_pMemAlloc->Free( pMemBlock ); }
