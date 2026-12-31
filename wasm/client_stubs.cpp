#include <math.h>
#include <sys/time.h>

#include "tier0/platform.h"
#include "xbox/xboxstubs.h"
#include "../engine/audio/private/snd_stubs.h"

class IVoiceRecord;
class IMixerControls;

IMixerControls *g_pMixerControls = NULL;
void *steamapicontext = NULL;

void InitMixerControls() {}
void ShutdownMixerControls() {}
IVoiceRecord *CreateVoiceRecord_DSound( int nSampleRate ) { return NULL; }
CEngineVoiceStub *Audio_GetEngineVoiceStub()
{
	static CEngineVoiceStub s_EngineVoiceStub;
	return &s_EngineVoiceStub;
}

float FastCos( float x )
{
	return cosf( x );
}

extern "C" int futimes( int fd, const struct timeval tv[2] )
{
	(void)fd;
	(void)tv;
	return 0;
}
