#include "discovery.h"

/* mdns_encode_name/mdns_decode_name sono static in discovery.c: includiamo
 * l'implementazione per testarli direttamente (come fa test_control_tcp.c). */
#include "discovery.c"

#include <stdio.h>
#include <string.h>

static int g_tests_passed = 0;
static int g_tests_failed = 0;

#define TEST(name) printf("  TEST: %s ... ", name)
#define PASS() do { printf("PASS\n"); g_tests_passed++; } while (0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); g_tests_failed++; } while (0)
#define ASSERT(cond, msg) do { if (!(cond)) { FAIL(msg); return; } } while (0)

static void test_sdp_generate(void) {
    TEST("SDP generate");
    char *sdp = discovery_generate_sdp(5004, "239.69.1.1");
    ASSERT(sdp != 0, "sdp not null");
    ASSERT(strstr(sdp, "m=audio 5004 RTP/AVP 98") != 0, "media line with port 5004");
    ASSERT(strstr(sdp, "a=rtpmap:98 L24/48000/2") != 0, "rtpmap L24/48000/2");
    ASSERT(strstr(sdp, "c=IN IP4 239.69.1.1") != 0, "connection address");
    free(sdp);
    PASS();
}

static void test_sdp_parse(void) {
    TEST("SDP parse");
    const char *sdp =
        "v=0\r\n"
        "o=- 0 0 IN IP4 0.0.0.0\r\n"
        "s=AES67 Stream\r\n"
        "c=IN IP4 239.69.2.5\r\n"
        "t=0 0\r\n"
        "m=audio 5006 RTP/AVP 98\r\n"
        "a=rtpmap:98 L24/48000/2\r\n";
    char group[64] = {0};
    uint16_t port = 0;
    int rc = discovery_parse_sdp(sdp, group, sizeof(group), &port);
    ASSERT(rc == 0, "parse returns 0");
    ASSERT(strcmp(group, "239.69.2.5") == 0, "group parsed");
    ASSERT(port == 5006, "port parsed");
    PASS();
}

static void test_sdp_parse_defaults(void) {
    TEST("SDP parse defaults when missing fields");
    const char *sdp = "v=0\r\ns=test\r\nt=0 0\r\n";
    char group[64] = {0};
    uint16_t port = 0;
    int rc = discovery_parse_sdp(sdp, group, sizeof(group), &port);
    ASSERT(rc == 0, "parse returns 0 even with missing fields");
    ASSERT(port == 5004, "default port 5004");
    ASSERT(strcmp(group, "239.69.1.1") == 0, "default group");
    PASS();
}

static void test_mdns_name_encode_decode(void) {
    TEST("mDNS name encode/decode roundtrip");
    uint8_t buf[256];
    size_t len = mdns_encode_name(buf, sizeof(buf), "_aes67._udp.local");
    ASSERT(len > 0, "encode produced output");
    ASSERT(buf[0] == 6, "first label length 6 (_aes67)");
    ASSERT(buf[7] == 4, "second label length 4 (_udp)");
    ASSERT(buf[12] == 5, "third label length 5 (local)");
    ASSERT(buf[18] == 0, "root label");

    char out[256] = {0};
    size_t end = mdns_decode_name(buf, 0, len, out, sizeof(out));
    ASSERT(end > 0, "decode consumed bytes");
    ASSERT(strcmp(out, "_aes67._udp.local") == 0, "roundtrip name matches");
    PASS();
}

static void test_mdns_name_encode_compression(void) {
    TEST("mDNS name encode with dots");
    uint8_t buf[256];
    size_t len = mdns_encode_name(buf, sizeof(buf), "mydevice.Default.local");
    ASSERT(len > 0, "encode produced output");
    ASSERT(buf[0] == 8, "first label length 8 (mydevice)");
    ASSERT(buf[9] == 7, "second label length 7 (Default)");
    ASSERT(buf[17] == 5, "third label length 5 (local)");
    ASSERT(buf[23] == 0, "root label");

    char out[256] = {0};
    mdns_decode_name(buf, 0, len, out, sizeof(out));
    ASSERT(strcmp(out, "mydevice.Default.local") == 0, "roundtrip name matches");
    PASS();
}

int main(void) {
    printf("discovery tests\n");
    test_sdp_generate();
    test_sdp_parse();
    test_sdp_parse_defaults();
    test_mdns_name_encode_decode();
    test_mdns_name_encode_compression();
    printf("\n%d passed, %d failed\n", g_tests_passed, g_tests_failed);
    return g_tests_failed == 0 ? 0 : 1;
}
