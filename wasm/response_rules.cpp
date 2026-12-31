// stands in for valve's responserules_runtime library, which has no source in this tree

#include "cbase.h"
#include "ai_criteria.h"
#include "fmtstr.h"
#include "responserules/response_types.h"
#include "../../common/responserules/response_types_internal.h"
#include "soundflags.h"
#include "stringpool.h"
#include "vstdlib/random.h"

ConVar rr_debugresponses( "rr_debugresponses", "0" );

const char *SplitContext( const char *raw, char *key, int keylen, char *value, int valuelen, float *duration, const char *entireContext )
{
	char item[256];
	const char *pEnd = V_strnchr( raw, ',', V_strlen( raw ) );
	V_strncpy( item, raw, pEnd ? MIN( (int)sizeof( item ), pEnd - raw + 1 ) : sizeof( item ) );
	key[0] = value[0] = 0;
	if ( duration )
		*duration = 0.0f;

	char *pValue = strchr( item, ':' );
	if ( pValue )
	{
		*pValue++ = 0;
		char *pDuration = strchr( pValue, ':' );
		if ( pDuration )
		{
			*pDuration++ = 0;
			if ( duration )
				*duration = atof( pDuration );
		}
		V_strncpy( value, pValue, valuelen );
	}
	V_strncpy( key, item, keylen );
	return pEnd ? pEnd + 1 : NULL;
}

namespace ResponseRules
{

IEngineEmulator *IEngineEmulator::Get() { return s_pSingleton; }

static CUtlSymbolTable &ConceptSymbols()
{
	static CUtlSymbolTable s_Table( 0, 64, true );
	return s_Table;
}
CRR_Concept::CRR_Concept( const char *pName ) : m_iConcept( ConceptSymbols().AddString( pName ) ) {}
const char *CRR_Concept::GetStringConcept() const { return GetStringForGenericId( m_iConcept ); }
const char *CRR_Concept::GetStringForGenericId( tGenericId id ) { return ConceptSymbols().String( id ); }

CUtlSymbolTable CriteriaSet::sm_CriteriaSymbols( 1024, 1024, true );
CriteriaSet::CriteriaSet() : m_Lookup( 0, 0, CritEntry_t::LessFunc ), m_nNumPrefixedContexts( 0 ), m_bOverrideOnAppend( true ) {}
CriteriaSet::CritSymbol_t CriteriaSet::ComputeCriteriaSymbol( const char *pName ) { return sm_CriteriaSymbols.AddString( pName ); }
int CriteriaSet::GetCount() const { return m_Lookup.Count(); }
const char *CriteriaSet::GetName( int i ) const { return IsValidIndex( i ) ? SymbolToStr( m_Lookup[i].criterianame ) : ""; }
const char *CriteriaSet::GetValue( int i ) const { return IsValidIndex( i ) ? m_Lookup[i].value : ""; }
float CriteriaSet::GetWeight( int i ) const { return IsValidIndex( i ) ? m_Lookup[i].weight : 1.0f; }

int CriteriaSet::FindCriterionIndex( CritSymbol_t name ) const
{
	CritEntry_t search;
	search.criterianame = name;
	int i = m_Lookup.Find( search );
	return i == m_Lookup.InvalidIndex() ? -1 : i;
}
int CriteriaSet::FindCriterionIndex( const char *pName ) const { return FindCriterionIndex( ComputeCriteriaSymbol( pName ) ); }

void CriteriaSet::AppendCriteria( CritSymbol_t name, const char *pValue, float flWeight )
{
	int i = FindCriterionIndex( name );
	if ( i == -1 )
	{
		CritEntry_t entry;
		entry.criterianame = name;
		i = m_Lookup.Insert( entry );
		if ( SymbolToStr( name )[0] == kAPPLYTOWORLDPREFIX )
			++m_nNumPrefixedContexts;
	}
	else if ( !m_bOverrideOnAppend )
	{
		return;
	}
	m_Lookup[i].SetValue( pValue );
	m_Lookup[i].weight = flWeight;
}
void CriteriaSet::AppendCriteria( const char *pName, const char *pValue, float flWeight ) { AppendCriteria( ComputeCriteriaSymbol( pName ), pValue, flWeight ); }
void CriteriaSet::AppendCriteria( const char *pName, float flValue, float flWeight ) { AppendCriteria( pName, CFmtStr( "%g", flValue ), flWeight ); }

void CriteriaSet::RemoveCriteria( int i, bool bTestForPrefix )
{
	if ( !IsValidIndex( i ) )
		return;
	if ( bTestForPrefix && GetName( i )[0] == kAPPLYTOWORLDPREFIX )
		--m_nNumPrefixedContexts;
	m_Lookup.RemoveAt( i );
}
void CriteriaSet::RemoveCriteria( const char *pName ) { RemoveCriteria( FindCriterionIndex( pName ), true ); }

void CriteriaSet::Merge( const CriteriaSet *pOther )
{
	if ( !pOther )
		return;
	for ( int i = pOther->Head(); i != pOther->m_Lookup.InvalidIndex(); i = pOther->Next( i ) )
		AppendCriteria( pOther->m_Lookup[i].criterianame, pOther->m_Lookup[i].value, pOther->m_Lookup[i].weight );
}
void CriteriaSet::Merge( const char *pModifiers )
{
	char key[128], value[128];
	while ( pModifiers && pModifiers[0] )
	{
		pModifiers = SplitContext( pModifiers, key, sizeof( key ), value, sizeof( value ), NULL, pModifiers );
		if ( key[0] )
			AppendCriteria( key, value, 1.0f );
	}
}

void CriteriaSet::WriteToEntity( CBaseEntity *pEntity )
{
	for ( int i = Head(); i != m_Lookup.InvalidIndex(); i = Next( i ) )
		pEntity->AddContext( GetName( i ), GetValue( i ), 0 );
}

void CriteriaSet::Reset()
{
	m_Lookup.Purge();
	m_nNumPrefixedContexts = 0;
}

void CriteriaSet::Describe() const
{
	for ( int i = Head(); i != m_Lookup.InvalidIndex(); i = Next( i ) )
		Msg( "  %20s = '%s' (weight %g)\n", GetName( i ), GetValue( i ), GetWeight( i ) );
}

int CriteriaSet::InterceptWorldSetContexts( CriteriaSet *RESTRICT pFrom, CriteriaSet *RESTRICT pSetOnWorld )
{
	pSetOnWorld->Reset();
	if ( !pFrom->m_nNumPrefixedContexts )
		return 0;
	for ( int i = pFrom->Head(); i != pFrom->m_Lookup.InvalidIndex(); i = pFrom->Next( i ) )
	{
		if ( pFrom->GetName( i )[0] == kAPPLYTOWORLDPREFIX )
			pSetOnWorld->AppendCriteria( pFrom->GetName( i ) + 1, pFrom->GetValue( i ), pFrom->GetWeight( i ) );
	}
	for ( int i = pSetOnWorld->Head(); i != pSetOnWorld->m_Lookup.InvalidIndex(); i = pSetOnWorld->Next( i ) )
	{
		pFrom->RemoveCriteria( CFmtStr( "%c%s", kAPPLYTOWORLDPREFIX, pSetOnWorld->GetName( i ) ) );
		pFrom->AppendCriteria( CFmtStr( "world%s", pSetOnWorld->GetName( i ) ), pSetOnWorld->GetValue( i ), pSetOnWorld->GetWeight( i ) );
	}
	return pSetOnWorld->GetCount();
}

CRR_Response::CRR_Response() : m_fMatchScore( 0 ), m_szContext( NULL ) { Invalidate(); }
CRR_Response::CRR_Response( const CRR_Response &from ) : m_szContext( NULL ) { *this = from; }
CRR_Response::~CRR_Response() { delete[] m_szContext; }

CRR_Response &CRR_Response::operator=( const CRR_Response &from )
{
	if ( this == &from )
		return *this;
	m_Type = from.m_Type;
	V_memcpy( m_szResponseName, from.m_szResponseName, sizeof( m_szResponseName ) );
	V_memcpy( m_szMatchingRule, from.m_szMatchingRule, sizeof( m_szMatchingRule ) );
	m_Params = from.m_Params;
	m_fMatchScore = from.m_fMatchScore;
	m_bApplyContextToWorld = from.m_bApplyContextToWorld;
	SetContext( from.m_szContext );
	return *this;
}

void CRR_Response::SetContext( const char *pContext )
{
	char *pCopy = NULL;
	if ( pContext )
	{
		int nSize = V_strlen( pContext ) + 1;
		pCopy = new char[nSize];
		V_memcpy( pCopy, pContext, nSize );
	}
	delete[] m_szContext;
	m_szContext = pCopy;
}

void CRR_Response::Invalidate()
{
	m_Type = RESPONSE_NONE;
	m_szResponseName[0] = m_szMatchingRule[0] = 0;
	m_bApplyContextToWorld = false;
	m_Params = ResponseParams();
	m_Params.m_pFollowup = NULL;
	SetContext( NULL );
}

static float RandomIn( const responseparams_interval_t &range )
{
	interval_t i;
	range.ToInterval( i );
	return i.start + ( i.range > 0 ? RandomFloat( 0.0f, i.range ) : 0.0f );
}
void CRR_Response::GetResponse( char *buf, size_t buflen ) const { V_strncpy( buf, m_szResponseName, buflen ); }
void CRR_Response::GetName( char *buf, size_t buflen ) const { V_strncpy( buf, m_szResponseName, buflen ); }
soundlevel_t CRR_Response::GetSoundLevel() const { return ( m_Params.flags & ResponseParams::RG_SOUNDLEVEL ) ? (soundlevel_t)m_Params.soundlevel : SNDLVL_TALKING; }
float CRR_Response::GetRespeakDelay() const { return ( m_Params.flags & ResponseParams::RG_RESPEAKDELAY ) ? RandomIn( m_Params.respeakdelay ) : 0.0f; }
float CRR_Response::GetWeaponDelay() const { return ( m_Params.flags & ResponseParams::RG_WEAPONDELAY ) ? RandomIn( m_Params.weapondelay ) : 0.0f; }
float CRR_Response::GetDelay() const { return ( m_Params.flags & ResponseParams::RG_DELAYAFTERSPEAK ) ? RandomIn( m_Params.delay ) : 0.0f; }
float CRR_Response::GetPreDelay() const { return ( m_Params.flags & ResponseParams::RG_DELAYBEFORESPEAK ) ? RandomIn( m_Params.predelay ) : 0.0f; }
bool CRR_Response::GetSpeakOnce() const { return ( m_Params.flags & ResponseParams::RG_SPEAKONCE ) != 0; }
bool CRR_Response::ShouldntUseScene() const { return ( m_Params.flags & ResponseParams::RG_DONT_USE_SCENE ) != 0; }
bool CRR_Response::ShouldBreakOnNonIdle() const { return ( m_Params.flags & ResponseParams::RG_STOP_ON_NONIDLE ) != 0; }

int CRR_Response::GetOdds() const { return ( m_Params.flags & ResponseParams::RG_ODDS ) ? m_Params.odds : 100; }

void CRR_Response::Init( ResponseType_t type, const char *pName, const ResponseParams &params, const char *pRule, const char *pContext, bool bApplyContextToWorld )
{
	m_Type = type;
	V_strncpy( m_szResponseName, pName ? pName : "", sizeof( m_szResponseName ) );
	V_strncpy( m_szMatchingRule, pRule ? pRule : "", sizeof( m_szMatchingRule ) );
	m_Params = params;
	m_bApplyContextToWorld = bApplyContextToWorld;
	SetContext( pContext );
}

const char *ResponseCopyString( const char *pString )
{
	static CStringPool s_Strings;
	return pString ? s_Strings.Allocate( pString ) : NULL;
}

ParserResponse::ParserResponse() : value( NULL ), depletioncount( 0 ), type( RESPONSE_NONE ), first( 0 ), last( 0 ) { params.m_pFollowup = NULL; weight.SetFloat( 1.0f ); }
ParserResponse::ParserResponse( const ParserResponse &src ) { *this = src; }
ParserResponse &ParserResponse::operator=( const ParserResponse &src )
{
	V_memcpy( (void *)this, &src, sizeof( *this ) );
	return *this;
}
ParserResponse::~ParserResponse() {}

Matcher::Matcher() : maxval( 0 ), minval( 0 ), valid( false ), isnumeric( false ), notequal( false ), usemin( false ), minequals( false ), usemax( false ), maxequals( false ) {}

Criteria::Criteria() : value( NULL ), required( false ) { weight.SetFloat( 1.0f ); }
Criteria::Criteria( const Criteria &src ) { *this = src; }
Criteria &Criteria::operator=( const Criteria &src )
{
	nameSym = src.nameSym;
	value = src.value;
	weight = src.weight;
	required = src.required;
	matcher = src.matcher;
	subcriteria.RemoveAll();
	for ( int i = 0; i < src.subcriteria.Count(); i++ )
		subcriteria.AddToTail( src.subcriteria[i] );
	return *this;
}
Criteria::~Criteria() {}

Rule::Rule() : m_szContext( NULL ), m_nForceWeight( 0 ), m_bApplyContextToWorld( false ), m_bMatchOnce( false ), m_bEnabled( true ) {}
Rule::~Rule() {}
void Rule::SetContext( const char *pContext ) { m_szContext = ResponseCopyString( pContext ); }

ResponseRulePartition::ResponseRulePartition() {}
ResponseRulePartition::~ResponseRulePartition() { RemoveAll(); }
void ResponseRulePartition::RemoveAll()
{
	for ( int i = 0; i < N_RESPONSE_PARTITIONS; i++ )
	{
		for ( int j = 0; j < (int)m_RuleParts[i].Count(); j++ )
			delete m_RuleParts[i][j];
		m_RuleParts[i].RemoveAll();
	}
}
ResponseRulePartition::tRuleDict &ResponseRulePartition::GetDictForRule( CResponseSystem *, Rule * ) { return m_RuleParts[0]; }
const char *ResponseRulePartition::GetElementName( const tIndex &i ) const { return m_RuleParts[BucketFromIdx( i )].GetElementName( PartFromIdx( i ) ); }

CResponseSystem::CResponseSystem() : m_bUnget( false ), m_bCustomManagable( false ) { token[0] = 0; }
CResponseSystem::~CResponseSystem() {}

void CResponseSystem::ResponseWarning( const char *pFormat, ... )
{
	char text[1024], file[MAX_PATH] = "";
	va_list args;
	va_start( args, pFormat );
	V_vsnprintf( text, sizeof( text ), pFormat, args );
	va_end( args );
	if ( m_ScriptStack.Count() )
		IEngineEmulator::Get()->GetFilesystem()->String( m_ScriptStack[0].name, file, sizeof( file ) );
	Warning( "%s: %s", file, text );
}

void CResponseSystem::LoadRuleSet( const char *pName )
{
	IEngineEmulator *pHost = IEngineEmulator::Get();
	int nLength = 0;
	byte *pBuffer = pHost->LoadFileForMe( pName, &nLength );
	if ( !pBuffer || !nLength )
	{
		Warning( "CResponseSystem: could not load %s\n", pName );
		if ( pBuffer )
			pHost->FreeFile( pBuffer );
		return;
	}
	m_IncludedFiles.Allocate( pName );
	LoadFromBuffer( pName, (const char *)pBuffer );
	pHost->FreeFile( pBuffer );
}

void CResponseSystem::LoadFromBuffer( const char *pName, const char *pBuffer )
{
	ScriptEntry entry;
	entry.buffer = (unsigned char *)pBuffer;
	entry.name = IEngineEmulator::Get()->GetFilesystem()->FindOrAddFileName( pName );
	entry.currenttoken = pBuffer;
	entry.tokencount = 0;
	m_ScriptStack.AddToHead( entry );

	while ( ParseToken() )
	{
		if ( !V_strcmp( token, "#include" ) )
			ParseInclude();
		else if ( !V_strcmp( token, "response" ) )
			ParseResponse();
		else if ( !V_strcmp( token, "criterion" ) || !V_strcmp( token, "criteria" ) )
			ParseCriterion();
		else if ( !V_strcmp( token, "rule" ) )
			ParseRule();
		else if ( !V_strcmp( token, "enumeration" ) )
			ParseEnumeration();
		else
			ResponseWarning( "unknown entry '%s'\n", token );
	}

	m_bUnget = false;
	m_ScriptStack.Remove( 0 );
}

void CResponseSystem::ParseInclude()
{
	ParseToken();
	char path[MAX_PATH];
	V_snprintf( path, sizeof( path ), "scripts/%s", token );
	if ( !m_IncludedFiles.Find( path ) )
		LoadRuleSet( path );
}

void CResponseSystem::ParseEnumeration()
{
	ParseToken();
	char name[128];
	V_strncpy( name, token, sizeof( name ) );
	ParseToken();
	if ( V_strcmp( token, "{" ) )
	{
		ResponseWarning( "expected '{' in enumeration %s\n", name );
		return;
	}
	while ( ParseToken() && V_strcmp( token, "}" ) )
	{
		CFmtStr key( "[%s::%s]", name, token );
		ParseToken();
		Enumeration entry = { (float)atof( token ) };
		if ( m_Enumerations.Find( key ) == m_Enumerations.InvalidIndex() )
			m_Enumerations.Insert( key, entry );
	}
}

float CResponseSystem::LookupEnumeration( const char *pName, bool &bFound )
{
	const int i = m_Enumerations.Find( pName );
	bFound = i != m_Enumerations.InvalidIndex();
	return bFound ? m_Enumerations[i].value : 0.0f;
}

void CResponseSystem::ComputeMatcher( Criteria *pCriteria, Matcher &matcher )
{
	matcher = Matcher();
	const char *p = pCriteria->value;
	bool bRange = false;
	do
	{
		const bool bNot = p[0] == '!', bLess = p[0] == '<', bGreater = p[0] == '>';
		if ( bNot || bLess || bGreater )
			++p;
		const bool bEquals = p[0] == '=';
		if ( bEquals )
			++p;

		char item[128];
		const char *pEnd = strchr( p, ',' );
		V_strncpy( item, p, pEnd ? MIN( (int)sizeof( item ), (int)( pEnd - p ) + 1 ) : (int)sizeof( item ) );

		bool bNumeric = false;
		float flValue = 0.0f;
		if ( item[0] == '[' )
		{
			flValue = LookupEnumeration( item, bNumeric );
			if ( !bNumeric )
				ResponseWarning( "unknown enumeration '%s'\n", item );
		}
		else
		{
			char *pStop = item;
			flValue = strtod( item, &pStop );
			bNumeric = pStop != item && !*pStop;
		}

		if ( bLess )
		{
			matcher.usemax = bRange = true;
			matcher.maxequals = bEquals;
			matcher.maxval = flValue;
		}
		else if ( bGreater )
		{
			matcher.usemin = bRange = true;
			matcher.minequals = bEquals;
			matcher.minval = flValue;
		}
		else
		{
			matcher.notequal = bNot;
			matcher.isnumeric = bNumeric;
			if ( bNumeric )
				matcher.minval = flValue;
			else
				pCriteria->value = ResponseCopyString( p );
			break;
		}
		p = pEnd ? pEnd + 1 : NULL;
	} while ( p );
	matcher.valid = true;
}

bool CResponseSystem::Compare( const char *pValue, Criteria *pCriteria, bool )
{
	const Matcher &m = pCriteria->matcher;
	bool bFound = false;
	float flValue = pValue[0] == '[' ? LookupEnumeration( pValue, bFound ) : 0.0f;
	if ( !bFound )
		flValue = atof( pValue );

	if ( m.usemin || m.usemax )
	{
		if ( m.usemin && !( m.minequals ? flValue >= m.minval : flValue > m.minval ) )
			return false;
		return !m.usemax || ( m.maxequals ? flValue <= m.maxval : flValue < m.maxval );
	}

	bool bEqual;
	if ( m.isnumeric )
		// a missing key is not zero
		bEqual = pValue[0] && flValue == m.minval;
	else
		bEqual = !V_stricmp( pValue, pCriteria->value );
	return bEqual != m.notequal;
}

int CResponseSystem::ParseOneCriterion( const char *pName )
{
	Criteria criteria;
	ParseToken();
	criteria.nameSym = CriteriaSet::ComputeCriteriaSymbol( token );
	ParseToken();
	criteria.value = ResponseCopyString( token );
	while ( TokenWaiting() && ParseToken() )
	{
		if ( !V_strcmp( token, "weight" ) )
		{
			ParseToken();
			criteria.weight.SetFloat( atof( token ) );
		}
		else if ( !V_strcmp( token, "required" ) )
		{
			criteria.required = true;
		}
		else
		{
			Unget();
			break;
		}
	}
	ComputeMatcher( &criteria, criteria.matcher );

	const int i = m_Criteria.Find( pName );
	return i != m_Criteria.InvalidIndex() ? i : m_Criteria.Insert( pName, criteria );
}

void CResponseSystem::ParseCriterion()
{
	ParseToken();
	char name[128];
	V_strncpy( name, token, sizeof( name ) );
	ParseOneCriterion( name );
}

// colons are tokens of their own, puts key:value,key:value back together
static const char *ParseContexts( CResponseSystem *pSystem, char *pOut, int nSize )
{
	pSystem->ParseToken();
	V_strncpy( pOut, pSystem->token, nSize );
	while ( pSystem->TokenWaiting() && pSystem->ParseToken() )
	{
		if ( V_strcmp( pSystem->token, ":" ) )
		{
			pSystem->Unget();
			break;
		}
		pSystem->ParseToken();
		V_strncat( pOut, ":", nSize );
		V_strncat( pOut, pSystem->token, nSize );
	}
	return pOut;
}

static bool ParseResponseParam( CResponseSystem *pSystem, ResponseParams &params )
{
	const char *pToken = pSystem->token;
	const auto Interval = [&]( responseparams_interval_t &out, int nFlag )
	{
		pSystem->ParseToken();
		out.FromInterval( ReadInterval( pToken ) );
		params.flags |= nFlag;
	};

	if ( !V_strcmp( pToken, "nodelay" ) || !V_strcmp( pToken, "defaultdelay" ) )
	{
		const bool bDefault = pToken[0] == 'd';
		params.delay.start = bDefault ? AIS_DEF_MIN_DELAY : 0.0f;
		params.delay.range = bDefault ? AIS_DEF_MAX_DELAY - AIS_DEF_MIN_DELAY : 0.0f;
		params.flags |= ResponseParams::RG_DELAYAFTERSPEAK;
	}
	else if ( !V_strcmp( pToken, "delay" ) )
		Interval( params.delay, ResponseParams::RG_DELAYAFTERSPEAK );
	else if ( !V_strcmp( pToken, "predelay" ) )
		Interval( params.predelay, ResponseParams::RG_DELAYBEFORESPEAK );
	else if ( !V_strcmp( pToken, "respeakdelay" ) )
		Interval( params.respeakdelay, ResponseParams::RG_RESPEAKDELAY );
	else if ( !V_strcmp( pToken, "weapondelay" ) )
		Interval( params.weapondelay, ResponseParams::RG_WEAPONDELAY );
	else if ( !V_strcmp( pToken, "speakonce" ) )
		params.flags |= ResponseParams::RG_SPEAKONCE;
	else if ( !V_strcmp( pToken, "noscene" ) )
		params.flags |= ResponseParams::RG_DONT_USE_SCENE;
	else if ( !V_strcmp( pToken, "stop_on_nonidle" ) )
		params.flags |= ResponseParams::RG_STOP_ON_NONIDLE;
	else if ( !V_strcmp( pToken, "odds" ) )
	{
		pSystem->ParseToken();
		params.odds = clamp( atoi( pToken ), 0, 100 );
		params.flags |= ResponseParams::RG_ODDS;
	}
	else if ( !V_strcmp( pToken, "soundlevel" ) )
	{
		pSystem->ParseToken();
		params.soundlevel = (byte)TextToSoundLevel( pToken );
		params.flags |= ResponseParams::RG_SOUNDLEVEL;
	}
	else
		return false;
	return true;
}

static ResponseType_t ResponseTypeFromName( const char *pName )
{
	static const char *const s_pNames[] = { "", "speak", "sentence", "scene", "response", "print", "entityio" };
	for ( int i = RESPONSE_SPEAK; i < NUM_RESPONSES; i++ )
	{
		if ( !V_strcmp( pName, s_pNames[i] ) )
			return (ResponseType_t)i;
	}
	return RESPONSE_NONE;
}

void CResponseSystem::ParseOneResponse( const char *pGroupName, ResponseGroup &group, ResponseParams *pDefaults )
{
	ParserResponse response;
	if ( pDefaults )
		response.params = *pDefaults;
	response.type = ResponseTypeFromName( token );
	if ( response.type == RESPONSE_NONE )
	{
		ResponseWarning( "response group %s: unknown entry '%s'\n", pGroupName, token );
		return;
	}
	ParseToken();
	response.value = ResponseCopyString( token );

	while ( TokenWaiting() && ParseToken() )
	{
		if ( ParseResponseParam( this, response.params ) )
			continue;
		if ( !V_strcmp( token, "weight" ) )
		{
			ParseToken();
			response.weight.SetFloat( atof( token ) );
		}
		else if ( !V_strcmp( token, "displayfirst" ) )
		{
			response.first = 1;
			group.m_bHasFirst = true;
		}
		else if ( !V_strcmp( token, "displaylast" ) )
		{
			response.last = 1;
			group.m_bHasLast = true;
		}
		else if ( !V_strcmp( token, "then" ) )
		{
			char contexts[256];
			ParseToken();
			response.m_followup.followup_target = ResponseCopyString( token );
			ParseToken();
			response.m_followup.followup_concept = ResponseCopyString( token );
			response.m_followup.followup_contexts = ResponseCopyString( ParseContexts( this, contexts, sizeof( contexts ) ) );
			if ( m_bUnget || TokenWaiting() )
			{
				ParseToken();
				response.m_followup.followup_delay = atof( token );
			}
		}
		else
		{
			Unget();
			break;
		}
	}
	group.group.AddToTail( response );
}

void CResponseSystem::ParseResponse()
{
	ParseToken();
	char name[128];
	V_strncpy( name, token, sizeof( name ) );

	ResponseGroup group;
	ResponseParams defaults;
	defaults.m_pFollowup = NULL;
	while ( ParseToken() )
	{
		if ( !V_strcmp( token, "{" ) )
		{
			while ( ParseToken() && V_strcmp( token, "}" ) )
			{
				if ( !V_strcmp( token, "permitrepeats" ) )
					group.m_bDepleteBeforeRepeat = false;
				else if ( !V_strcmp( token, "sequential" ) )
					group.SetSequential( true );
				else if ( !V_strcmp( token, "norepeat" ) )
					group.SetNoRepeat( true );
				else
					ParseOneResponse( name, group, &defaults );
			}
			break;
		}
		if ( ParseResponseParam( this, defaults ) )
			continue;
		if ( V_strcmp( token, "response" ) && ResponseTypeFromName( token ) != RESPONSE_NONE )
			ParseOneResponse( name, group, &defaults );
		else
			Unget();
		break;
	}

	if ( m_Responses.Find( name ) == m_Responses.InvalidIndex() )
		m_Responses.Insert( name, group );
	else
		ResponseWarning( "response %s is already defined\n", name );
}

void CResponseSystem::ParseRule()
{
	ParseToken();
	char name[128];
	V_strncpy( name, token, sizeof( name ) );
	ParseToken();
	if ( V_strcmp( token, "{" ) )
	{
		ResponseWarning( "expected '{' in rule %s\n", name );
		return;
	}

	Rule *pRule = new Rule;
	bool bValid = true;
	while ( ParseToken() && V_strcmp( token, "}" ) )
	{
		if ( !V_strcmp( token, "matchonce" ) )
			pRule->m_bMatchOnce = true;
		else if ( !V_strcmp( token, "applycontexttoworld" ) )
			pRule->m_bApplyContextToWorld = true;
		else if ( !V_strcmp( token, "applycontext" ) )
		{
			char contexts[256];
			pRule->SetContext( ParseContexts( this, contexts, sizeof( contexts ) ) );
		}
		else if ( !V_strcmp( token, "criteria" ) || !V_strcmp( token, "response" ) )
		{
			const bool bCriteria = token[0] == 'c';
			while ( TokenWaiting() && ParseToken() )
			{
				const int i = bCriteria ? m_Criteria.Find( token ) : m_Responses.Find( token );
				if ( i == -1 )
				{
					ResponseWarning( "rule %s: no such %s '%s'\n", name, bCriteria ? "criterion" : "response", token );
					bValid = false;
				}
				else if ( bCriteria )
					pRule->m_Criteria.AddToTail( i );
				else
					pRule->m_Responses.AddToTail( i );
			}
		}
		else
		{
			Unget();
			pRule->m_Criteria.AddToTail( ParseOneCriterion( CFmtStr( "%s_unnamed%d", name, m_Criteria.Count() ) ) );
		}
	}

	if ( bValid )
		m_RulePartitions.GetDictForRule( this, pRule ).Insert( name, pRule );
	else
		delete pRule;
}

ResponseRulePartition::tIndex CResponseSystem::FindBestMatchingRule( const CriteriaSet &set, bool bVerbose, float &flBestScore )
{
	ResponseRulePartition::tIndex best = ResponseRulePartition::InvalidIdx();
	int nTied = 0;
	flBestScore = 0.0f;
	for ( ResponseRulePartition::tIndex i = m_RulePartitions.First(); m_RulePartitions.IsValid( i ); i = m_RulePartitions.Next( i ) )
	{
		Rule &rule = m_RulePartitions[i];
		if ( !rule.IsEnabled() )
			continue;

		float flScore = 0.0f;
		for ( int j = 0; j < rule.m_Criteria.Count(); j++ )
		{
			Criteria &criteria = m_Criteria[rule.m_Criteria[j]];
			const int nFound = set.FindCriterionIndex( criteria.nameSym );
			if ( Compare( set.GetValue( nFound ), &criteria ) )
				flScore += criteria.weight.GetFloat() * set.GetWeight( nFound );
			else if ( criteria.required )
			{
				flScore = 0.0f;
				break;
			}
		}

		if ( flScore <= 0.0f || flScore < flBestScore )
			continue;
		if ( bVerbose )
			Msg( "  rule %s scores %g\n", m_RulePartitions.GetElementName( i ), flScore );
		nTied = flScore == flBestScore ? nTied + 1 : 1;
		flBestScore = flScore;
		if ( IEngineEmulator::Get()->GetRandomStream()->RandomInt( 1, nTied ) == 1 )
			best = i;
	}
	return best;
}

int CResponseSystem::SelectWeightedResponseFromResponseGroup( ResponseGroup *pGroup, IResponseFilter *pFilter )
{
	for ( int nTry = 0; nTry < 2; nTry++ )
	{
		int nPick = -1, nLast = -1;
		float flTotal = 0.0f;
		for ( int i = 0; i < pGroup->group.Count(); i++ )
		{
			ParserResponse &response = pGroup->group[i];
			if ( pGroup->ShouldCheckRepeats() && response.depletioncount == pGroup->GetDepletionCount() )
				continue;
			if ( pFilter && !pFilter->IsValidResponse( response.GetType(), response.value ) )
				continue;
			if ( response.first || pGroup->IsSequential() )
			{
				nPick = i;
				break;
			}
			if ( response.last )
			{
				nLast = i;
				continue;
			}
			const float flWeight = response.weight.GetFloat();
			flTotal += flWeight;
			if ( nPick == -1 || IEngineEmulator::Get()->GetRandomStream()->RandomFloat( 0.0f, flTotal ) < flWeight )
				nPick = i;
		}
		if ( nPick == -1 )
			nPick = nLast;
		if ( nPick != -1 )
		{
			pGroup->MarkResponseUsed( nPick );
			return nPick;
		}
		if ( pGroup->IsNoRepeat() )
		{
			pGroup->SetEnabled( false );
			return -1;
		}
		pGroup->ResetDepletionCount();
	}
	return -1;
}

bool CResponseSystem::ResolveResponse( ResponseSearchResult &result, int nDepth, const char *pName, bool bVerbose, IResponseFilter *pFilter )
{
	const int i = m_Responses.Find( pName );
	if ( nDepth > 10 || i == m_Responses.InvalidIndex() || !m_Responses[i].IsEnabled() )
		return false;
	ResponseGroup *pGroup = &m_Responses[i];
	const int nPick = SelectWeightedResponseFromResponseGroup( pGroup, pFilter );
	if ( nPick == -1 )
		return false;
	if ( pGroup->group[nPick].type == RESPONSE_RESPONSE )
		return ResolveResponse( result, nDepth + 1, pGroup->group[nPick].value, bVerbose, pFilter );
	result.group = pGroup;
	result.action = &pGroup->group[nPick];
	return true;
}

bool CResponseSystem::GetBestResponse( ResponseSearchResult &result, Rule *pRule, bool bVerbose, IResponseFilter *pFilter )
{
	const int nCount = pRule->m_Responses.Count();
	const int nStart = nCount ? IEngineEmulator::Get()->GetRandomStream()->RandomInt( 0, nCount - 1 ) : 0;
	for ( int i = 0; i < nCount; i++ )
	{
		if ( ResolveResponse( result, 0, m_Responses.GetElementName( pRule->m_Responses[( nStart + i ) % nCount] ), bVerbose, pFilter ) )
			return true;
	}
	return false;
}

bool CResponseSystem::FindBestResponse( const CriteriaSet &set, CRR_Response &response, IResponseFilter *pFilter )
{
	response.Invalidate();
	const bool bVerbose = rr_debugresponses.GetBool();
	if ( bVerbose )
		set.Describe();

	float flScore;
	const ResponseRulePartition::tIndex best = FindBestMatchingRule( set, bVerbose, flScore );
	if ( !m_RulePartitions.IsValid( best ) )
		return false;

	Rule &rule = m_RulePartitions[best];
	ResponseSearchResult result;
	if ( !GetBestResponse( result, &rule, bVerbose, pFilter ) )
		return false;
	if ( rule.IsMatchOnce() )
		rule.Disable();

	ResponseParams params = result.action->params;
	params.m_pFollowup = result.action->m_followup.IsValid() ? &result.action->m_followup : NULL;
	if ( ( params.flags & ResponseParams::RG_ODDS ) && IEngineEmulator::Get()->GetRandomStream()->RandomInt( 1, 100 ) > params.odds )
		return false;

	response.Init( result.action->GetType(), result.action->value, params, m_RulePartitions.GetElementName( best ), rule.GetContext(), rule.IsApplyContextToWorld() );
	response.SetMatchScore( flScore );
	if ( bVerbose )
		Msg( "  picked %s from rule %s\n", response.m_szResponseName, response.m_szMatchingRule );
	return true;
}

void CResponseSystem::ResetResponseGroups()
{
	for ( int i = 0; i < (int)m_Responses.Count(); i++ )
		m_Responses[i].Reset();
}

void CResponseSystem::Clear()
{
	m_Responses.RemoveAll();
	m_Criteria.RemoveAll();
	m_RulePartitions.RemoveAll();
	m_Enumerations.RemoveAll();
	m_IncludedFiles.FreeAll();
}

void CResponseSystem::GetAllResponses( CUtlVector<CRR_Response> * ) {}
void CResponseSystem::DumpRules() {}
float CResponseSystem::LookForCriteria( const CriteriaSet &, int ) { return 0.0f; }
void CResponseSystem::CopyRuleFrom( Rule *, ResponseRulePartition::tIndex, CResponseSystem * ) {}

}
