#ifndef AUDIO_H
#define AUDIO_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct audio_device_t audio_device_t;

/* Open a WASAPI capture device. device_id may be NULL for default. */
audio_device_t *audio_open_capture(const char *device_id,
                                   uint32_t sample_rate,
                                   uint16_t channels,
                                   uint16_t bit_depth,
                                   size_t buffer_frames);

/* Open a WASAPI playback (render) device. */
audio_device_t *audio_open_playback(const char *device_id,
                                    uint32_t sample_rate,
                                    uint16_t channels,
                                    uint16_t bit_depth,
                                    size_t buffer_frames);

void audio_close(audio_device_t *dev);

/* Start the audio stream (capture callback begins filling ring buffer). */
int audio_start(audio_device_t *dev);

/* Stop the audio stream. */
int audio_stop(audio_device_t *dev);

/* Push captured frames into the ring buffer (called from capture callback thread). */
int audio_capture_push(audio_device_t *dev, const int32_t *frames, size_t frame_count);

/* Pull frames from the ring buffer for playback (called from playback scheduler thread). */
int audio_playback_pull(audio_device_t *dev, int32_t *frames, size_t frame_count);

/* Read captured frames from the capture device ring buffer. */
int audio_capture_read(audio_device_t *dev, int32_t *frames, size_t frame_count);

/* Enumerate WASAPI devices. Returns count, fills array (caller frees). */
int audio_enumerate_devices(int is_capture, char ***names_out, char ***ids_out);
void audio_free_device_names(char **names, char **ids, int count);

#ifdef __cplusplus
}
#endif

#endif /* AUDIO_H */
