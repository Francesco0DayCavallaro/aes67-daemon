#include "control.h"

/* Include the implementation so we can test the static command handler.
 * Resolves via -Isrc when compiling from the repo root. */
#include "control_tcp.c"

#include <stdio.h>
#include <string.h>

static int g_tests_passed = 0;
static int g_tests_failed = 0;

#define TEST(name) printf("  TEST: %s ... ", name)
#define PASS() do { printf("PASS\n"); g_tests_passed++; } while (0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); g_tests_failed++; } while (0)
#define ASSERT(cond, msg) do { if (!(cond)) { FAIL(msg); return; } } while (0)

static control_t *g_c = 0;

static void test_route_add(void) {
    TEST("ROUTE_ADD via TCP handler");
    char resp[512] = {0};
    tcp_handle_command(g_c, "ROUTE_ADD src1 2 dst1 2", resp, sizeof(resp));
    ASSERT(strstr(resp, "OK") != 0, "expected OK");
    ASSERT(strstr(resp, "src1") != 0 && strstr(resp, "dst1") != 0, "expected route names");
    PASS();
}

static void test_route_add_duplicate(void) {
    TEST("ROUTE_ADD duplicate rejected");
    char resp[512] = {0};
    tcp_handle_command(g_c, "ROUTE_ADD src1 2 dst1 2", resp, sizeof(resp));
    ASSERT(strstr(resp, "ERR") != 0, "expected ERR for duplicate");
    PASS();
}

static void test_route_add_bad_args(void) {
    TEST("ROUTE_ADD bad arg count");
    char resp[512] = {0};
    tcp_handle_command(g_c, "ROUTE_ADD src1 2", resp, sizeof(resp));
    ASSERT(strstr(resp, "ERR") != 0, "expected ERR for too few args");
    PASS();
}

static void test_route_remove(void) {
    TEST("ROUTE_REMOVE via TCP handler");
    /* add a fresh route first */
    control_route_add(g_c, "tmp_src", 1, "tmp_dst", 1);
    char resp[512] = {0};
    tcp_handle_command(g_c, "ROUTE_REMOVE tmp_src tmp_dst", resp, sizeof(resp));
    ASSERT(strstr(resp, "OK") != 0, "expected OK");
    PASS();
}

static void test_route_remove_missing(void) {
    TEST("ROUTE_REMOVE missing route");
    char resp[512] = {0};
    tcp_handle_command(g_c, "ROUTE_REMOVE nope nope", resp, sizeof(resp));
    ASSERT(strstr(resp, "ERR") != 0, "expected ERR for missing route");
    PASS();
}

static void test_subscribe_unsubscribe(void) {
    TEST("SUBSCRIBE / UNSUBSCRIBE via TCP handler");
    char resp[512] = {0};
    tcp_handle_command(g_c, "SUBSCRIBE src1 239.69.1.1 5004", resp, sizeof(resp));
    ASSERT(strstr(resp, "OK") != 0, "expected OK for subscribe");

    tcp_handle_command(g_c, "UNSUBSCRIBE src1", resp, sizeof(resp));
    ASSERT(strstr(resp, "OK") != 0, "expected OK for unsubscribe");
    PASS();
}

static void test_list(void) {
    TEST("LIST via TCP handler");
    control_route_add(g_c, "list_src", 1, "list_dst", 1);
    char resp[512] = {0};
    tcp_handle_command(g_c, "LIST", resp, sizeof(resp));
    ASSERT(strstr(resp, "OK") != 0, "expected OK");
    ASSERT(strstr(resp, "routes=") != 0, "expected route count");
    PASS();
}

static void test_help(void) {
    TEST("HELP via TCP handler");
    char resp[512] = {0};
    tcp_handle_command(g_c, "HELP", resp, sizeof(resp));
    ASSERT(strstr(resp, "OK") != 0, "expected OK");
    ASSERT(strstr(resp, "ROUTE_ADD") != 0, "expected ROUTE_ADD in help");
    PASS();
}

static void test_unknown_command(void) {
    TEST("unknown command rejected");
    char resp[512] = {0};
    tcp_handle_command(g_c, "FOOBAR", resp, sizeof(resp));
    ASSERT(strstr(resp, "ERR") != 0, "expected ERR");
    PASS();
}

static void test_empty_command(void) {
    TEST("empty command rejected");
    char resp[512] = {0};
    tcp_handle_command(g_c, "", resp, sizeof(resp));
    ASSERT(strstr(resp, "ERR") != 0, "expected ERR for empty");
    PASS();
}

static void test_quit(void) {
    TEST("QUIT via TCP handler");
    char resp[512] = {0};
    tcp_handle_command(g_c, "QUIT", resp, sizeof(resp));
    ASSERT(strstr(resp, "OK") != 0, "expected OK");
    PASS();
}

int main(void) {
    printf("control_tcp tests\n");
    g_c = control_init("test-device", "TestDomain");

    test_route_add();
    test_route_add_duplicate();
    test_route_add_bad_args();
    test_route_remove();
    test_route_remove_missing();
    test_subscribe_unsubscribe();
    test_list();
    test_help();
    test_unknown_command();
    test_empty_command();
    test_quit();

    control_shutdown(g_c);

    printf("\n%d passed, %d failed\n", g_tests_passed, g_tests_failed);
    return g_tests_failed == 0 ? 0 : 1;
}
