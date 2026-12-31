#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

#include "tier0/platform.h"
#include "tier1/interface.h"
#include "tier1/strtools.h"
#include "appframework/iappsystem.h"
#include "localize/ilocalize.h"
#include "filesystem.h"
#include "tier1/KeyValues.h"
#include "tier1/utlbuffer.h"
#include "interfaces/interfaces.h"

class CWasmLocalize : public CBaseAppSystem<ILocalize>
{
public:
	virtual bool AddFile( const char *fileName, const char *pPathID = NULL, bool bIncludeFallbackSearchPaths = false )
	{
		if ( !fileName || !fileName[0] || !g_pFullFileSystem )
			return false;

		std::string name = fileName;
		size_t language = name.find( "%language%" );
		if ( language != std::string::npos )
			name.replace( language, 10, "english" );

		// each dlc has its own copy holding only what it adds, the first path has priority
		std::vector<std::string> layers;
		if ( !V_IsAbsolutePath( name.c_str() ) )
		{
			char paths[4096];
			g_pFullFileSystem->GetSearchPath( pPathID ? pPathID : "GAME", false, paths, sizeof( paths ) );
			for ( char *next = NULL, *path = strtok_r( paths, ";", &next ); path; path = strtok_r( NULL, ";", &next ) )
				layers.insert( layers.begin(), path + name );
		}

		bool found = false;
		for ( const std::string &layer : layers )
			found |= LoadFile( layer.c_str(), NULL );
		if ( !found && !LoadFile( name.c_str(), pPathID ) )
			return false;
		m_Files.push_back( name );
		return true;
	}

	virtual void RemoveAll()
	{
		m_Strings.clear();
		m_Names.clear();
		m_Lookup.clear();
	}

	virtual wchar_t *Find( const char *tokenName )
	{
		LocalizeStringIndex_t idx = FindIndex( tokenName );
		if ( idx == LOCALIZE_INVALID_STRING_INDEX )
			return NULL;
		return const_cast<wchar_t *>( m_Strings[idx].c_str() );
	}

	virtual const wchar_t *FindSafe( const char *tokenName )
	{
		wchar_t *p = Find( tokenName );
		if ( p ) return p;
		static wchar_t s_fallback[512];
		if ( !tokenName )
		{
			s_fallback[0] = 0;
			return s_fallback;
		}
		ConvertANSIToUnicode( tokenName, s_fallback, sizeof( s_fallback ) );
		return s_fallback;
	}

	virtual int ConvertANSIToUnicode( const char *ansi, wchar_t *unicode, int unicodeBufferSizeInBytes )
	{
		if ( !unicode || unicodeBufferSizeInBytes <= 0 )
			return 0;
		int maxChars = unicodeBufferSizeInBytes / (int)sizeof( wchar_t );
		if ( maxChars <= 0 )
			return 0;
		if ( !ansi )
		{
			unicode[0] = 0;
			return 1;
		}
		V_UTF8ToUnicode( ansi, unicode, unicodeBufferSizeInBytes );
		unicode[maxChars - 1] = 0;
		return (int)wcslen( unicode ) + 1;
	}

	virtual int ConvertUnicodeToANSI( const wchar_t *unicode, char *ansi, int ansiBufferSize )
	{
		if ( !ansi || ansiBufferSize <= 0 )
			return 0;
		if ( !unicode )
		{
			ansi[0] = 0;
			return 1;
		}
		V_UnicodeToUTF8( unicode, ansi, ansiBufferSize );
		ansi[ansiBufferSize - 1] = 0;
		return V_strlen( ansi ) + 1;
	}

	virtual LocalizeStringIndex_t FindIndex( const char *tokenName )
	{
		if ( !tokenName || !tokenName[0] )
			return LOCALIZE_INVALID_STRING_INDEX;
		if ( tokenName[0] == '#' )
			++tokenName;
		std::string key = tokenName;
		for ( char &c : key )
			if ( c >= 'A' && c <= 'Z' ) c = (char)( c - 'A' + 'a' );
		auto it = m_Lookup.find( key );
		return ( it != m_Lookup.end() ) ? it->second : LOCALIZE_INVALID_STRING_INDEX;
	}

	virtual const char *GetNameByIndex( LocalizeStringIndex_t index )
	{
		if ( index >= m_Names.size() ) return NULL;
		return m_Names[index].c_str();
	}

	virtual wchar_t *GetValueByIndex( LocalizeStringIndex_t index )
	{
		if ( index >= m_Strings.size() ) return NULL;
		return const_cast<wchar_t *>( m_Strings[index].c_str() );
	}

	virtual LocalizeStringIndex_t GetFirstStringIndex()
	{
		return m_Strings.empty() ? LOCALIZE_INVALID_STRING_INDEX : 0;
	}

	virtual LocalizeStringIndex_t GetNextStringIndex( LocalizeStringIndex_t index )
	{
		if ( index + 1 >= m_Strings.size() )
			return LOCALIZE_INVALID_STRING_INDEX;
		return index + 1;
	}

	virtual void AddString( const char *tokenName, wchar_t *unicodeString, const char *fileName )
	{
		if ( !tokenName || !unicodeString )
			return;
		if ( tokenName[0] == '#' )
			++tokenName;
		std::string key = tokenName;
		for ( char &c : key )
			if ( c >= 'A' && c <= 'Z' ) c = (char)( c - 'A' + 'a' );
		auto it = m_Lookup.find( key );
		if ( it != m_Lookup.end() )
		{
			m_Strings[it->second] = unicodeString;
			return;
		}
		LocalizeStringIndex_t idx = (LocalizeStringIndex_t)m_Strings.size();
		m_Names.push_back( tokenName );
		m_Strings.push_back( unicodeString );
		m_Lookup[key] = idx;
	}

	virtual void SetValueByIndex( LocalizeStringIndex_t index, wchar_t *newValue )
	{
		if ( index < m_Strings.size() && newValue )
			m_Strings[index] = newValue;
	}

	virtual bool SaveToFile( const char *fileName ) { return false; }
	virtual int GetLocalizationFileCount() { return (int)m_Files.size(); }
	virtual const char *GetLocalizationFileName( int index )
	{
		if ( index < 0 || index >= (int)m_Files.size() ) return "";
		return m_Files[index].c_str();
	}
	virtual const char *GetFileNameByIndex( LocalizeStringIndex_t index ) { return ""; }
	virtual void ReloadLocalizationFiles() {}

	virtual void ConstructString( wchar_t *unicodeOutput, int unicodeBufferSizeInBytes, const char *tokenName, KeyValues *localizationVariables )
	{
		const wchar_t *fmt = FindSafe( tokenName );
		ConstructStringKeyValuesInternal( unicodeOutput, unicodeBufferSizeInBytes, fmt, localizationVariables );
	}

	virtual void ConstructString( wchar_t *unicodeOutput, int unicodeBufferSizeInBytes, LocalizeStringIndex_t unlocalizedTextSymbol, KeyValues *localizationVariables )
	{
		wchar_t *fmt = GetValueByIndex( unlocalizedTextSymbol );
		ConstructStringKeyValuesInternal( unicodeOutput, unicodeBufferSizeInBytes, fmt ? fmt : L"", localizationVariables );
	}

	virtual void SetTextQuery( ILocalizeTextQuery *pQuery ) {}
	virtual void InstallChangeCallback( ILocalizationChangeCallback *pCallback ) {}
	virtual void RemoveChangeCallback( ILocalizationChangeCallback *pCallback ) {}
	virtual wchar_t *GetAsianFrequencySequence( const char *pLanguage ) { return const_cast<wchar_t *>( L"" ); }

	virtual const char *FindAsUTF8( const char *pchTokenName )
	{
		if ( !pchTokenName ) return "";
		wchar_t *w = Find( pchTokenName );
		if ( !w ) return pchTokenName;
		static char s_utf8[512];
		ConvertUnicodeToANSI( w, s_utf8, sizeof( s_utf8 ) );
		return s_utf8;
	}

protected:
	template< class T >
	static void CopyOut( T *out, int outBytes, const std::basic_string<T> &text )
	{
		const size_t maxChars = outBytes > 0 ? outBytes / sizeof( T ) : 0;
		if ( !out || !maxChars )
			return;
		const size_t length = text.size() < maxChars - 1 ? text.size() : maxChars - 1;
		memcpy( out, text.data(), length * sizeof( T ) );
		out[length] = 0;
	}

	template< class T >
	static void FormatVArgs( T *out, int outBytes, const T *fmt, int numParams, va_list argList )
	{
		const T *params[9] = {};
		for ( int i = 0; i < numParams && i < 9; ++i )
			params[i] = va_arg( argList, const T * );

		std::basic_string<T> text;
		for ( const T *p = fmt; p && *p; ++p )
		{
			if ( p[0] == '%' && p[1] == 's' && p[2] >= '1' && p[2] <= '9' )
			{
				const T *param = params[p[2] - '1'];
				if ( param )
					text += param;
				p += 2;
				continue;
			}
			if ( p[0] == '%' && p[1] == '%' )
				++p;
			text += *p;
		}
		CopyOut( out, outBytes, text );
	}

	static void AppendVariable( std::string &text, KeyValues *kv, const char *name ) { text += kv->GetString( name ); }
	void AppendVariable( std::wstring &text, KeyValues *kv, const char *name )
	{
		const wchar_t *found = NULL;
		if ( kv->GetDataType( name ) == KeyValues::TYPE_STRING && kv->GetString( name )[0] == '#' )
			found = Find( kv->GetString( name ) );
		text += found ? found : kv->GetWString( name );
	}

	template< class T >
	void FormatKeyValues( T *out, int outBytes, const T *fmt, KeyValues *kv )
	{
		std::basic_string<T> text;
		for ( const T *p = fmt; p && *p; ++p )
		{
			if ( *p == '%' && kv )
			{
				std::string name;
				const T *end = p + 1;
				for ( ; *end && *end != '%' && *end < 128; ++end )
					name += (char)*end;
				if ( *end == '%' && kv->FindKey( name.c_str() ) )
				{
					AppendVariable( text, kv, name.c_str() );
					p = end;
					continue;
				}
			}
			text += *p;
		}
		CopyOut( out, outBytes, text );
	}

	virtual void ConstructStringVArgsInternal( char *out, int outBytes, const char *fmt, int numParams, va_list argList ) { FormatVArgs( out, outBytes, fmt, numParams, argList ); }
	virtual void ConstructStringVArgsInternal( wchar_t *out, int outBytes, const wchar_t *fmt, int numParams, va_list argList ) { FormatVArgs( out, outBytes, fmt, numParams, argList ); }
	virtual void ConstructStringKeyValuesInternal( char *out, int outBytes, const char *fmt, KeyValues *kv ) { FormatKeyValues( out, outBytes, fmt, kv ); }
	virtual void ConstructStringKeyValuesInternal( wchar_t *out, int outBytes, const wchar_t *fmt, KeyValues *kv ) { FormatKeyValues( out, outBytes, fmt, kv ); }

private:
	static std::wstring Decode( const uint8 *data, int size )
	{
		std::wstring text;
		if ( size >= 2 && data[0] == 0xFF && data[1] == 0xFE )
		{
			for ( int i = 2; i + 1 < size; i += 2 )
				text += (wchar_t)( data[i] | data[i + 1] << 8 );
			return text;
		}
		if ( size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF )
		{
			data += 3;
			size -= 3;
		}
		std::string utf8( (const char *)data, size );
		text.resize( utf8.size() + 1 );
		V_UTF8ToUnicode( utf8.c_str(), &text[0], text.size() * sizeof( wchar_t ) );
		text.resize( wcslen( text.c_str() ) );
		return text;
	}

	bool LoadFile( const char *path, const char *pathID )
	{
		CUtlBuffer buf;
		if ( !g_pFullFileSystem->ReadFile( path, pathID, buf ) )
			return false;
		ParseFile( (const uint8 *)buf.Base(), buf.TellMaxPut(), path );
		return true;
	}

	enum TokenType { TOKEN_END, TOKEN_STRING, TOKEN_BRACE, TOKEN_CONDITION };

	static TokenType NextToken( const std::wstring &text, size_t &pos, std::wstring &token )
	{
		token.clear();
		for ( ;; )
		{
			while ( pos < text.size() && text[pos] <= ' ' )
				++pos;
			if ( text.compare( pos, 2, L"//" ) != 0 )
				break;
			while ( pos < text.size() && text[pos] != '\n' )
				++pos;
		}
		if ( pos >= text.size() )
			return TOKEN_END;

		const wchar_t first = text[pos];
		if ( first == '{' || first == '}' )
		{
			token = first;
			++pos;
			return TOKEN_BRACE;
		}
		if ( first == '[' )
		{
			while ( pos < text.size() && text[pos] != ']' )
				token += text[pos++];
			++pos;
			return TOKEN_CONDITION;
		}
		if ( first != '"' )
		{
			while ( pos < text.size() && text[pos] > ' ' && text[pos] != '{' && text[pos] != '}' && text[pos] != '"' )
				token += text[pos++];
			return TOKEN_STRING;
		}
		for ( ++pos; pos < text.size() && text[pos] != '"'; ++pos )
		{
			if ( text[pos] != '\\' || pos + 1 >= text.size() )
			{
				token += text[pos];
				continue;
			}
			const wchar_t escaped = text[++pos];
			if ( escaped == 'n' )
				token += '\n';
			else if ( escaped == 't' )
				token += '\t';
			else if ( escaped == '"' || escaped == '\\' )
				token += escaped;
			else
			{
				token += '\\';
				token += escaped;
			}
		}
		++pos;
		return TOKEN_STRING;
	}

	static bool ConditionHolds( const std::wstring &condition )
	{
		const bool negated = condition.find( '!' ) != std::wstring::npos;
		const bool pc = condition.find( L"$WIN32" ) != std::wstring::npos || condition.find( L"$LINUX" ) != std::wstring::npos;
		return pc != negated;
	}

	void ParseFile( const uint8 *data, int size, const char *fileName )
	{
		const std::wstring text = Decode( data, size );
		size_t pos = 0;
		std::wstring key, value, token;
		int depth = 0;
		TokenType type = NextToken( text, pos, key );
		while ( type != TOKEN_END )
		{
			if ( type == TOKEN_BRACE )
				depth += key[0] == '{' ? 1 : -1;
			if ( type != TOKEN_STRING )
			{
				type = NextToken( text, pos, key );
				continue;
			}
			type = NextToken( text, pos, value );
			if ( type != TOKEN_STRING )
			{
				key = value;
				continue;
			}
			type = NextToken( text, pos, token );
			bool wanted = true;
			if ( type == TOKEN_CONDITION )
			{
				wanted = ConditionHolds( token );
				type = NextToken( text, pos, token );
			}
			if ( wanted && depth >= 2 )
			{
				char name[512];
				V_UnicodeToUTF8( key.c_str(), name, sizeof( name ) );
				AddString( name, const_cast<wchar_t *>( value.c_str() ), fileName );
			}
			key = token;
		}
	}

	std::vector<std::string> m_Files;
	std::vector<std::string> m_Names;
	std::deque<std::wstring> m_Strings;	// Find hands out pointers into these
	std::unordered_map<std::string, LocalizeStringIndex_t> m_Lookup;
};

static CWasmLocalize g_WasmLocalize;
EXPOSE_SINGLE_INTERFACE_GLOBALVAR( CWasmLocalize, ILocalize, LOCALIZE_INTERFACE_VERSION, g_WasmLocalize );
