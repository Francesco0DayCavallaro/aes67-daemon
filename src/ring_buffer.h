#ifndef RING_BUFFER_H
#define RING_BUFFER_H

#include <stdint.h>
#include <stddef.h>
#include <stdatomic.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int32_t *buffer;            /* interleaved i32 samples, capacity_frames * channels */
    size_t capacity_frames;
    _Atomic size_t write_index;
    _Atomic size_t read_index;
    _Atomic size_t count;           /* frame attualmente occupati (risolve pieno-vs-vuoto) */
    size_t channels;
    _Atomic size_t overruns;
    _Atomic size_t underruns;
    _Atomic int initialized;
    size_t target_fill_frames;
} ring_buffer_t;

ring_buffer_t *rb_create(size_t capacity_frames, size_t channels);
void rb_destroy(ring_buffer_t *rb);

/* Write frames (interleaved i32). Returns frames actually written. */
size_t rb_write(ring_buffer_t *rb, const int32_t *frames, size_t frame_count);

/* Read frames (interleaved i32). Returns frames actually read. Underrun zones zeroed. */
size_t rb_read(ring_buffer_t *rb, int32_t *frames, size_t frame_count);

size_t rb_available_read(const ring_buffer_t *rb);
size_t rb_available_write(const ring_buffer_t *rb);

/* Try to write exactly needed frames; fail if not enough space. */
int rb_try_write_exact(ring_buffer_t *rb, const int32_t *frames, size_t frame_count);

/* Try to read exactly needed frames; fail if not enough data. */
int rb_try_read_exact(ring_buffer_t *rb, int32_t *frames, size_t frame_count);

void rb_clear(ring_buffer_t *rb);
float rb_fill_ratio(const ring_buffer_t *rb);
size_t rb_latency_frames(const ring_buffer_t *rb);
float rb_latency_ms(const ring_buffer_t *rb, uint32_t sample_rate);
size_t rb_overruns(const ring_buffer_t *rb);
size_t rb_underruns(const ring_buffer_t *rb);
void rb_reset_stats(ring_buffer_t *rb);
void rb_mark_initialized(ring_buffer_t *rb);
int rb_is_ready(const ring_buffer_t *rb);

#ifdef __cplusplus
}
#endif

#endif /* RING_BUFFER_H */
