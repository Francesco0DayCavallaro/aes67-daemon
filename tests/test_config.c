#include "config.h"
#include "log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int g_tests_passed = 0;
static int g_tests_failed = 0;

#define TEST(name) printf("  TEST: %s ... ", name)
#define PASS() do { printf("PASS\n"); g_tests_passed++; } while (0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); g_tests_failed++; } while (0)
#define ASSERT(cond, msg) do { if (!(cond)) { FAIL(msg); return; } } while (0)

static void test_defaults(void) {
    TEST("defaults");
    config_t c = config_defaults();
    ASSERT(c.audio.sample_rate == 48000, "sample_rate");
    ASSERT(c.audio.bit_depth == 24, "bit_depth");
    ASSERT(c.audio.channels == 2, "channels");
    ASSERT(c.audio.samples_per_packet == 48, "samples_per_packet");
    ASSERT(strcmp(c.network.multicast_group, "239.69.1.1") == 0, "multicast_group");
    ASSERT(c.network.rtp_port == 5004, "rtp_port");
    ASSERT(c.network.rtcp_port == 5005, "rtcp_port");
    ASSERT(c.network.ttl == 32, "ttl");
    ASSERT(c.network.enable_rtcp == 1, "enable_rtcp");
    ASSERT(c.ptp.enabled == 1, "ptp enabled");
    ASSERT(c.ptp.domain == 0, "ptp domain");
    ASSERT(c.ptp.ptp_event_port == 319, "ptp event port");
    ASSERT(c.ptp.ptp_general_port == 320, "ptp general port");
    ASSERT(c.asio.use_asio == 0, "asio use_asio");
    ASSERT(c.asio.buffer_size == 256, "asio buffer_size");
    ASSERT(strcmp(c.logging.level, "info") == 0, "logging level");
    ASSERT(strcmp(c.control.device_name, "aes67-device") == 0, "device_name");
    ASSERT(strcmp(c.control.domain_name, "Default") == 0, "domain_name");
    ASSERT(c.control.offset_ms == -5, "offset_ms");
    PASS();
}

static void test_missing_file_uses_defaults(void) {
    TEST("missing file uses defaults");
    log_init(0, LOG_ERROR); /* suppress warnings */
    config_t c = config_load("nonexistent_file_12345.json");
    log_shutdown();
    ASSERT(c.audio.sample_rate == 48000, "sample_rate default");
    ASSERT(c.network.rtp_port == 5004, "rtp_port default");
    ASSERT(strcmp(c.network.multicast_group, "239.69.1.1") == 0, "multicast default");
    PASS();
}

static void test_save_and_load_roundtrip(void) {
    TEST("save and load roundtrip");
    config_t c = config_defaults();
    c.control.offset_ms = -10;
    c.audio.target_latency_ms = 10;
    c.network.ttl = 64;

    const char *path = "test_config_roundtrip.json";
    int ret = config_save(&c, path);
    ASSERT(ret == 0, "save returns 0");

    config_t c2 = config_load(path);
    ASSERT(c2.audio.sample_rate == c.audio.sample_rate, "roundtrip sample_rate");
    ASSERT(c2.audio.bit_depth == c.audio.bit_depth, "roundtrip bit_depth");
    ASSERT(c2.audio.channels == c.audio.channels, "roundtrip channels");
    ASSERT(c2.audio.samples_per_packet == c.audio.samples_per_packet, "roundtrip samples_per_packet");
    ASSERT(c2.network.rtp_port == c.network.rtp_port, "roundtrip rtp_port");
    ASSERT(c2.network.rtcp_port == c.network.rtcp_port, "roundtrip rtcp_port");
    ASSERT(c2.network.ttl == c.network.ttl, "roundtrip ttl");
    ASSERT(c2.control.offset_ms == c.control.offset_ms, "roundtrip offset_ms");
    ASSERT(c2.audio.target_latency_ms == c.audio.target_latency_ms, "roundtrip target_latency_ms");
    ASSERT(strcmp(c2.control.device_name, c.control.device_name) == 0, "roundtrip device_name");

    remove(path);
    PASS();
}

static void test_validation_ok(void) {
    TEST("validation ok");
    config_t c = config_defaults();
    char err[256] = {0};
    int ret = config_validate(&c, err, sizeof(err));
    ASSERT(ret == 0, "valid config passes");
    PASS();
}

static void test_validation_bad_sample_rate(void) {
    TEST("validation bad sample rate");
    config_t c = config_defaults();
    c.audio.sample_rate = 44100;
    char err[256] = {0};
    int ret = config_validate(&c, err, sizeof(err));
    ASSERT(ret != 0, "bad sample rate rejected");
    PASS();
}

static void test_validation_bad_port(void) {
    TEST("validation bad port");
    config_t c = config_defaults();
    c.network.rtp_port = 0;
    char err[256] = {0};
    int ret = config_validate(&c, err, sizeof(err));
    ASSERT(ret != 0, "port 0 rejected");
    PASS();
}

static void test_validation_bad_offset(void) {
    TEST("validation bad offset");
    config_t c = config_defaults();
    c.control.offset_ms = -2000;
    char err[256] = {0};
    int ret = config_validate(&c, err, sizeof(err));
    ASSERT(ret != 0, "offset -2000 rejected");
    PASS();
}

int main(void) {
    log_init(0, LOG_ERROR);

    test_defaults();
    test_missing_file_uses_defaults();
    test_save_and_load_roundtrip();
    test_validation_ok();
    test_validation_bad_sample_rate();
    test_validation_bad_port();
    test_validation_bad_offset();

    log_shutdown();

    printf("\n=== Results: %d passed, %d failed ===\n", g_tests_passed, g_tests_failed);
    return g_tests_failed > 0 ? 1 : 0;
}
