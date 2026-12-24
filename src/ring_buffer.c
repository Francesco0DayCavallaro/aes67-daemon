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
    atomic_store(&rb->count, 0);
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
    if (!rb) return 0;
    return atomic_load_explicit(&rb->count, memory_order_acquire);
}

size_t rb_available_write(const ring_buffer_t *rb) {
    if (!rb) return 0;
    size_t count = atomic_load_explicit(&rb->count, memory_order_acquire);
    return (count >= rb->capacity_frames) ? 0 : (rb->capacity_frames - count);
}

static void rb_write_internal(ring_buffer_t *rb, const int32_t *frames, size_t frame_count) {
    size_t write_idx = atomic_load_explicit(&rb->write_index, memory_order_acquire);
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
    atomic_store_explicit(&rb->write_index, new_write, memory_order_release);
}

size_t rb_write(ring_buffer_t *rb, const int32_t *frames, size_t frame_count) {
    if (!rb || !frames) return 0;
    size_t to_write = frame_count;

    if (to_write > rb->capacity_frames) {
        /* Frames that can never fit are dropped from the front. */
        frames += (to_write - rb->capacity_frames) * rb->channels;
        to_write = rb->capacity_frames;
        atomic_fetch_add(&rb->overruns, 1);
    }

    size_t available = rb_available_write(rb);
    if (to_write > available) {
        /* Overrun: drop oldest frames to make room for the new ones,
         * keeping the buffer full. */
        atomic_fetch_add(&rb->overruns, 1);
        size_t drop = to_write - available;
        size_t read_idx = atomic_load_explicit(&rb->read_index, memory_order_acquire);
        read_idx = (read_idx + drop) % rb->capacity_frames;
        atomic_store_explicit(&rb->read_index, read_idx, memory_order_release);
        atomic_store_explicit(&rb->count, rb->capacity_frames, memory_order_release);
    } else {
        atomic_fetch_add_explicit(&rb->count, to_write, memory_order_release);
    }

    if (to_write > 0) {
        rb_write_internal(rb, frames, to_write);
        size_t write_idx = atomic_load_explicit(&rb->write_index, memory_order_acquire);
        write_idx = (write_idx + to_write) % rb->capacity_frames;
        atomic_store_explicit(&rb->write_index, write_idx, memory_order_release);
    }

    return to_write;
}

static void rb_read_internal(ring_buffer_t *rb, int32_t *frames, size_t frame_count) {
    size_t read_idx = atomic_load_explicit(&rb->read_index, memory_order_acquire);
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
    atomic_store_explicit(&rb->read_index, new_read, memory_order_release);
}

size_t rb_read(ring_buffer_t *rb, int32_t *frames, size_t frame_count) {
    if (!rb || !frames) return 0;
    size_t available = rb_available_read(rb);
    size_t frames_to_read = frame_count;

    if (frames_to_read > available) {
        frames_to_read = available;
    }
    /* Underrun only when the consumer asked for data and none was available. */
    if (frame_count > 0 && available == 0) {
        atomic_fetch_add(&rb->underruns, 1);
    }

    if (frames_to_read > 0) {
        rb_read_internal(rb, frames, frames_to_read);
        atomic_fetch_sub_explicit(&rb->count, frames_to_read, memory_order_release);
    }

    /* Zero the remainder on underrun */
    size_t frame_stride = rb->channels;
    for (size_t i = frames_to_read * frame_stride; i < frame_count * frame_stride; i++) {
        frames[i] = 0;
    }

    return frames_to_read;
}

int rb_try_write_exact(ring_buffer_t *rb, const int32_t *frames, size_t frame_count) {
    if (!rb || !frames) return -1;
    if (rb_available_write(rb) < frame_count) {
        atomic_fetch_add(&rb->overruns, 1);
        return -1;
    }
    rb_write_internal(rb, frames, frame_count);
    atomic_fetch_add_explicit(&rb->count, frame_count, memory_order_release);
    return 0;
}

int rb_try_read_exact(ring_buffer_t *rb, int32_t *frames, size_t frame_count) {
    if (!rb || !frames) return -1;
    if (rb_available_read(rb) < frame_count) {
        atomic_fetch_add(&rb->underruns, 1);
        return -1;
    }
    rb_read_internal(rb, frames, frame_count);
    atomic_fetch_sub_explicit(&rb->count, frame_count, memory_order_release);
    return 0;
}

void rb_clear(ring_buffer_t *rb) {
    if (!rb) return;
    atomic_store_explicit(&rb->write_index, 0, memory_order_release);
    atomic_store_explicit(&rb->read_index, 0, memory_order_release);
    atomic_store_explicit(&rb->count, 0, memory_order_release);
    atomic_store_explicit(&rb->initialized, 0, memory_order_release);
}

float rb_fill_ratio(const ring_buffer_t *rb) {
    if (!rb) return 0.0f;
    size_t cap = rb->capacity_frames;
    if (cap == 0) return 0.0f;
    return (float)atomic_load_explicit(&rb->count, memory_order_acquire) / (float)cap;
}

size_t rb_latency_frames(const ring_buffer_t *rb) {
    if (!rb) return 0;
    return atomic_load_explicit(&rb->count, memory_order_acquire);
}

float rb_latency_ms(const ring_buffer_t *rb, uint32_t sample_rate) {
    if (!rb || sample_rate == 0) return 0.0f;
    return (float)rb_available_read(rb) * 1000.0f / (float)sample_rate;
}

size_t rb_overruns(const ring_buffer_t *rb) {
    if (!rb) return 0;
    return atomic_load_explicit(&rb->overruns, memory_order_acquire);
}

size_t rb_underruns(const ring_buffer_t *rb) {
    if (!rb) return 0;
    return atomic_load_explicit(&rb->underruns, memory_order_acquire);
}

void rb_reset_stats(ring_buffer_t *rb) {
    if (!rb) return;
    atomic_store_explicit(&rb->overruns, 0, memory_order_release);
    atomic_store_explicit(&rb->underruns, 0, memory_order_release);
}

void rb_mark_initialized(ring_buffer_t *rb) {
    if (!rb) return;
    atomic_store_explicit(&rb->initialized, 1, memory_order_release);
}

int rb_is_ready(const ring_buffer_t *rb) {
    if (!rb) return 0;
    return atomic_load_explicit(&rb->initialized, memory_order_acquire) ||
           atomic_load_explicit(&rb->count, memory_order_acquire) >= rb->target_fill_frames;
}
