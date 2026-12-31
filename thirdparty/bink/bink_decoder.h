#ifndef BINK_DECODER_H
#define BINK_DECODER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BinkVideo BinkVideo;
typedef struct BinkAudio BinkAudio;
typedef void (*BinkAudioSink)(void *user, const float *left, const float *right, int count);

BinkVideo *BinkVideo_Create(int width, int height);
void BinkVideo_Destroy(BinkVideo *video);
int BinkVideo_Decode(BinkVideo *video, const uint8_t *data, int size);
/* the last decoded picture: 0 is Y, 1 is Cr, 2 is Cb */
const uint8_t *BinkVideo_Plane(const BinkVideo *video, int plane, int *stride);

BinkAudio *BinkAudio_Create(int sample_rate, int channels);
void BinkAudio_Destroy(BinkAudio *audio);
/* forget the previous block after a seek */
void BinkAudio_Reset(BinkAudio *audio);
int BinkAudio_Decode(BinkAudio *audio, const uint8_t *data, int size, BinkAudioSink sink, void *user);

#ifdef __cplusplus
}
#endif

#endif
