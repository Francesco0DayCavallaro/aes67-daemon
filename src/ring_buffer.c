#include "ring_buffer.h"

#include <stdlib.h>
#include <string.h>

ring_buffer_t *rb_create(size_t capacity_frames, size_t channels) {
    ring_buffer_t *rb = (ring_buffer_t *)calloc(1, sizeof(ring_buffer_t));
    if (!rb) return 0;

    size_t total_samples = capacity_frames * channels;
    rb->buffer = (int32_t *)calloc(total_samples, sizeof(int32_t));
    if (!rb->buffer) {
        free(rb);
        return 0;
    }

    rb->capacity_frames = capacity_frames;
    rb->channels = channels;
    rb->target_fill_frames = capacity_frames / 4; /* 25% fill before consumer starts */
    atomic_store(&rb->write_index, 0);
    atomic_store(&rb->read_index, 0);
    atomic_store(&rb->overruns, 0);
    atomic_store(&rb->underruns, 0);
    atomic_store(&rb->initialized, 0);

    return rb;
}

void rb_destroy(ring_buffer_t *rb) {
    if (!rb) return;
    free(rb->buffer);
    free(rb);
}

size_t rb_available_read(const ring_buffer_t *rb) {
    size_t write = atomic_load(&rb->write_index);
    size_t read = atomic_load(&rb->read_index);
    return (write >= read) ? (write - read) : (rb->capacity_frames - read + write);
}

size_t rb_available_write(const ring_buffer_t *rb) {
    size_t used = rb_available_read(rb);
    return (used >= rb->capacity_frames) ? 0 : (rb->capacity_frames - used);
}

static void rb_write_internal(ring_buffer_t *rb, const int32_t *frames, size_t frame_count) {
    size_t write_idx = atomic_load(&rb->write_index);
    size_t frame_stride = rb->channels;
    size_t total_samples = frame_count * frame_stride;

    size_t first_part = (rb->capacity_frames - write_idx);
    if (first_part > frame_count) first_part = frame_count;
    size_t first_samples = first_part * frame_stride;

    size_t write_offset = write_idx * frame_stride;
    memcpy(rb->buffer + write_offset, frames, first_samples * sizeof(int32_t));

    if (first_samples < total_samples) {
        size_t second_samples = total_samples - first_samples;
        memcpy(rb->buffer, frames + first_samples, second_samples * sizeof(int32_t));
    }

    size_t new_write = (write_idx + frame_count) % rb->capacity_frames;
    atomic_store(&rb->write_index, new_write);
}

size_t rb_write(ring_buffer_t *rb, const int32_t *frames, size_t frame_count) {
    size_t available = rb_available_write(rb);
    size_t frames_to_write = frame_count;

    if (frames_to_write > available) {
        atomic_fetch_add(&rb->overruns, 1);
        frames_to_write = available;
    }

    if (frames_to_write > 0) {
        rb_write_internal(rb, frames, frames_to_write);
    }

    return frames_to_write;
}

static void rb_read_internal(ring_buffer_t *rb, int32_t *frames, size_t frame_count) {
    size_t read_idx = atomic_load(&rb->read_index);
    size_t frame_stride = rb->channels;
    size_t total_samples = frame_count * frame_stride;

    size_t first_part = (rb->capacity_frames - read_idx);
    if (first_part > frame_count) first_part = frame_count;
    size_t first_samples = first_part * frame_stride;

    size_t read_offset = read_idx * frame_stride;
    memcpy(frames, rb->buffer + read_offset, first_samples * sizeof(int32_t));

    if (first_samples < total_samples) {
        size_t second_samples = total_samples - first_samples;
        memcpy(frames + first_samples, rb->buffer, second_samples * sizeof(int32_t));
    }

    size_t new_read = (read_idx + frame_count) % rb->capacity_frames;
    atomic_store(&rb->read_index, new_read);
}

size_t rb_read(ring_buffer_t *rb, int32_t *frames, size_t frame_count) {
    size_t available = rb_available_read(rb);
    size_t frames_to_read = frame_count;

    if (frames_to_read > available) {
        atomic_fetch_add(&rb->underruns, 1);
        frames_to_read = available;
    }

    if (frames_to_read > 0) {
        rb_read_internal(rb, frames, frames_to_read);
    }

    /* Zero the remainder on underrun */
    size_t frame_stride = rb->channels;
    for (size_t i = frames_to_read * frame_stride; i < frame_count * frame_stride; i++) {
        frames[i] = 0;
    }

    return frames_to_read;
}

int rb_try_write_exact(ring_buffer_t *rb, const int32_t *frames, size_t frame_count) {
    if (rb_available_write(rb) < frame_count) {
        atomic_fetch_add(&rb->overruns, 1);
        return -1;
    }
    rb_write_internal(rb, frames, frame_count);
    return 0;
}

int rb_try_read_exact(ring_buffer_t *rb, int32_t *frames, size_t frame_count) {
    if (rb_available_read(rb) < frame_count) {
        atomic_fetch_add(&rb->underruns, 1);
        return -1;
    }
    rb_read_internal(rb, frames, frame_count);
    return 0;
}

void rb_clear(ring_buffer_t *rb) {
    atomic_store(&rb->write_index, 0);
    atomic_store(&rb->read_index, 0);
    atomic_store(&rb->initialized, 0);
}

float rb_fill_ratio(const ring_buffer_t *rb) {
    size_t cap = rb->capacity_frames;
    if (cap == 0) return 0.0f;
    return (float)rb_available_read(rb) / (float)cap;
}

size_t rb_latency_frames(const ring_buffer_t *rb) {
    return rb_available_read(rb);
}

float rb_latency_ms(const ring_buffer_t *rb, uint32_t sample_rate) {
    if (sample_rate == 0) return 0.0f;
    return (float)rb_available_read(rb) * 1000.0f / (float)sample_rate;
}

size_t rb_overruns(const ring_buffer_t *rb) {
    return atomic_load(&rb->overruns);
}

size_t rb_underruns(const ring_buffer_t *rb) {
    return atomic_load(&rb->underruns);
}

void rb_reset_stats(ring_buffer_t *rb) {
    atomic_store(&rb->overruns, 0);
    atomic_store(&rb->underruns, 0);
}

void rb_mark_initialized(ring_buffer_t *rb) {
    atomic_store(&rb->initialized, 1);
}

int rb_is_ready(const ring_buffer_t *rb) {
    return atomic_load(&rb->initialized) || rb_available_read(rb) >= rb->target_fill_frames;
}
