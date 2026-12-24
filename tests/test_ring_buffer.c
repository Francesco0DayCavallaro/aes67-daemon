#include "ring_buffer.h"

#include <stdio.h>
#include <string.h>

static int g_tests_passed = 0;
static int g_tests_failed = 0;

#define TEST(name) printf("  TEST: %s ... ", name)
#define PASS() do { printf("PASS\n"); g_tests_passed++; } while (0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); g_tests_failed++; } while (0)
#define ASSERT(cond, msg) do { if (!(cond)) { FAIL(msg); return; } } while (0)

static void test_basic_write_read(void) {
    TEST("basic write/read");
    ring_buffer_t *rb = rb_create(1024, 2);
    ASSERT(rb != 0, "create");
    int32_t data[200];
    for (int i = 0; i < 200; i++) data[i] = (int32_t)i;
    size_t written = rb_write(rb, data, 100); /* 100 frames stereo */
    ASSERT(written == 100, "write count");
    int32_t out[400]; /* room for the 200 frames requested */
    memset(out, 0, sizeof(out));
    size_t read = rb_read(rb, out, 200); /* 100 frames available of 200 requested */
    ASSERT(read == 100, "read count");
    ASSERT(memcmp(data, out, 200 * sizeof(int32_t)) == 0, "data equality");
    rb_destroy(rb);
    PASS();
}

static void test_wraparound(void) {
    TEST("wraparound");
    ring_buffer_t *rb = rb_create(16, 2);
    int32_t data[32];
    for (int i = 0; i < 32; i++) data[i] = (int32_t)(i + 100);
    rb_write(rb, data, 16); /* fill buffer */
    int32_t data2[32];
    for (int i = 0; i < 32; i++) data2[i] = (int32_t)(i + 200);
    rb_write(rb, data2, 16); /* overwrite */
    int32_t out[64]; /* room for the 32 frames requested */
    memset(out, 0, sizeof(out));
    rb_read(rb, out, 32);
    ASSERT(memcmp(out, data2, 32 * sizeof(int32_t)) == 0, "wraparound data");
    rb_destroy(rb);
    PASS();
}

static void test_overrun_underrun(void) {
    TEST("overrun/underrun counters");
    ring_buffer_t *rb = rb_create(10, 2);
    int32_t data[20];
    for (int i = 0; i < 20; i++) data[i] = (int32_t)i;
    rb_write(rb, data, 10); /* fill exactly */
    ASSERT(rb_overruns(rb) == 0, "no overrun yet");
    rb_write(rb, data, 10); /* overrun */
    ASSERT(rb_overruns(rb) == 1, "overrun counted");

    int32_t out[40]; /* room for the 20 frames requested */
    rb_read(rb, out, 20); /* read all (10 available of 20 requested) */
    ASSERT(rb_underruns(rb) == 0, "no underrun yet");
    rb_read(rb, out, 20); /* underrun - should zero */
    ASSERT(rb_underruns(rb) == 1, "underrun counted");
    /* Verify zeros on underrun */
    int all_zero = 1;
    for (int i = 0; i < 20; i++) if (out[i] != 0) all_zero = 0;
    ASSERT(all_zero, "underrun zeros output");
    rb_destroy(rb);
    PASS();
}

static void test_try_write_exact(void) {
    TEST("try_write_exact");
    ring_buffer_t *rb = rb_create(10, 2);
    int32_t data[20];
    for (int i = 0; i < 20; i++) data[i] = (int32_t)i;
    ASSERT(rb_try_write_exact(rb, data, 10) == 0, "first write ok");
    ASSERT(rb_try_write_exact(rb, data, 10) != 0, "second write fails (buffer full)");
    rb_destroy(rb);
    PASS();
}

static void test_try_read_exact(void) {
    TEST("try_read_exact");
    ring_buffer_t *rb = rb_create(10, 2);
    int32_t data[20];
    for (int i = 0; i < 20; i++) data[i] = (int32_t)i;
    rb_try_write_exact(rb, data, 10);
    int32_t out[20];
    ASSERT(rb_try_read_exact(rb, out, 10) == 0, "read exact ok");
    ASSERT(rb_try_read_exact(rb, out, 10) != 0, "read exact fails (empty)");
    rb_destroy(rb);
    PASS();
}

static void test_available_counts(void) {
    TEST("available read/write");
    ring_buffer_t *rb = rb_create(100, 2);
    ASSERT(rb_available_read(rb) == 0, "empty: read=0");
    ASSERT(rb_available_write(rb) == 100, "empty: write=100");
    int32_t data[200];
    rb_write(rb, data, 30);
    ASSERT(rb_available_read(rb) == 30, "after write: read=30");
    ASSERT(rb_available_write(rb) == 70, "after write: write=70");
    rb_destroy(rb);
    PASS();
}

static void test_fill_ratio_and_latency(void) {
    TEST("fill ratio and latency");
    ring_buffer_t *rb = rb_create(1000, 2);
    int32_t data[2000];
    rb_write(rb, data, 250);
    float ratio = rb_fill_ratio(rb);
    ASSERT(ratio > 0.24f && ratio < 0.26f, "fill ratio ~0.25");
    size_t lat = rb_latency_frames(rb);
    ASSERT(lat == 250, "latency frames");
    float lat_ms = rb_latency_ms(rb, 48000);
    ASSERT(lat_ms > 5.1f && lat_ms < 5.3f, "latency ~5.2ms @48k");
    rb_destroy(rb);
    PASS();
}

static void test_clear_and_ready(void) {
    TEST("clear and is_ready");
    ring_buffer_t *rb = rb_create(100, 2);
    ASSERT(rb_is_ready(rb) == 0, "not ready initially");
    rb_mark_initialized(rb);
    ASSERT(rb_is_ready(rb) == 1, "ready after mark");
    rb_clear(rb);
    ASSERT(rb_is_ready(rb) == 0, "not ready after clear");
    ASSERT(rb_available_read(rb) == 0, "empty after clear");
    rb_destroy(rb);
    PASS();
}

int main(void) {
    test_basic_write_read();
    test_wraparound();
    test_overrun_underrun();
    test_try_write_exact();
    test_try_read_exact();
    test_available_counts();
    test_fill_ratio_and_latency();
    test_clear_and_ready();

    printf("\n=== Results: %d passed, %d failed ===\n", g_tests_passed, g_tests_failed);
    return g_tests_failed > 0 ? 1 : 0;
}
