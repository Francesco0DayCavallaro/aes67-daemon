#include "control_tcp.h"
#include "log.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

#if defined(_WIN32)
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#endif

#define CTRL_TCP_PORT 8700
#define CTRL_TCP_BACKLOG 8
#define CTRL_TCP_BUF_SIZE 1024

static volatile int g_tcp_running = 0;
static uint16_t g_tcp_port = CTRL_TCP_PORT;
#if defined(_WIN32)
static SOCKET g_listen_sock = INVALID_SOCKET;
static HANDLE g_tcp_thread = 0;
#endif

/* Send a text response to the client. */
static void tcp_send_line(SOCKET s, const char *line) {
    if (s == INVALID_SOCKET || !line) return;
    size_t len = strlen(line);
    char buf[CTRL_TCP_BUF_SIZE];
    if (len + 2 >= sizeof(buf)) return;
    memcpy(buf, line, len);
    buf[len] = '\r';
    buf[len + 1] = '\n';
    send(s, buf, (int)(len + 2), 0);
}

/* Append a formatted string to out[*pos], never writing past out_len - 1.
 * Returns 0 on success, non-zero if the output was truncated. */
static int appendf(char *out, size_t *pos, size_t out_len, const char *fmt, ...) {
    if (!out || !pos || out_len == 0 || *pos >= out_len) return -1;
    va_list ap;
    va_start(ap, fmt);
    int written = vsnprintf(out + *pos, out_len - *pos, fmt, ap);
    va_end(ap);
    if (written < 0 || (size_t)written >= out_len - *pos) return -1;
    *pos += (size_t)written;
    return 0;
}

/* Handle a single command line against the control plane. Writes response into out. */
static void tcp_handle_command(control_t *c, const char *cmd, char *out, size_t out_len) {
    if (!c || !cmd || !out) return;
    out[0] = '\0';

    char op[64] = {0};
    char a1[256] = {0}, a2[256] = {0}, a3[256] = {0}, a4[256] = {0};

    int n = sscanf(cmd, "%63s %255s %255s %255s %255s", op, a1, a2, a3, a4);

    if (n <= 0) {
        snprintf(out, out_len, "ERR empty command");
        return;
    }

    if (strcmp(op, "ROUTE_ADD") == 0) {
        if (n < 5) {
            snprintf(out, out_len, "ERR usage: ROUTE_ADD <source> <src_ch> <dest> <dest_ch>");
            return;
        }
        uint32_t src_ch = (uint32_t)atoi(a2);
        uint32_t dst_ch = (uint32_t)atoi(a4);
        if (control_route_add(c, a1, src_ch, a3, dst_ch) == 0) {
            snprintf(out, out_len, "OK route added %s -> %s", a1, a3);
        } else {
            snprintf(out, out_len, "ERR route add failed %s -> %s", a1, a3);
        }
    } else if (strcmp(op, "ROUTE_REMOVE") == 0) {
        if (n < 3) {
            snprintf(out, out_len, "ERR usage: ROUTE_REMOVE <source> <dest>");
            return;
        }
        if (control_route_remove(c, a1, a2) == 0) {
            snprintf(out, out_len, "OK route removed %s -> %s", a1, a2);
        } else {
            snprintf(out, out_len, "ERR route not found %s -> %s", a1, a2);
        }
    } else if (strcmp(op, "SUBSCRIBE") == 0) {
        if (n < 4) {
            snprintf(out, out_len, "ERR usage: SUBSCRIBE <source> <multicast_group> <rtp_port>");
            return;
        }
        uint16_t port = (uint16_t)atoi(a3);
        if (control_subscribe(c, a1, a2, port) == 0) {
            snprintf(out, out_len, "OK subscribed to %s at %s:%u", a1, a2, port);
        } else {
            snprintf(out, out_len, "ERR subscribe failed %s", a1);
        }
    } else if (strcmp(op, "UNSUBSCRIBE") == 0) {
        if (n < 2) {
            snprintf(out, out_len, "ERR usage: UNSUBSCRIBE <source>");
            return;
        }
        if (control_unsubscribe(c, a1) == 0) {
            snprintf(out, out_len, "OK unsubscribed from %s", a1);
        } else {
            snprintf(out, out_len, "ERR not subscribed to %s", a1);
        }
    } else if (strcmp(op, "LIST") == 0) {
        size_t pos = 0;
        if (appendf(out, &pos, out_len, "OK routes=%zu subs=%zu",
                    control_route_count(c), control_subscription_count(c)) != 0)
            return;
        for (size_t i = 0; i < control_route_count(c); i++) {
            const control_route_t *r = control_route_at(c, i);
            if (!r) break;
            if (appendf(out, &pos, out_len, "; %s(%u)->%s(%u)",
                        r->source_name, r->source_channels,
                        r->dest_name, r->dest_channels) != 0)
                break;
        }
        for (size_t i = 0; i < control_subscription_count(c); i++) {
            const control_subscription_t *s = control_subscription_at(c, i);
            if (!s) break;
            if (appendf(out, &pos, out_len,
                        "; SUB %s at %s:%u [%s]",
                        s->source_name, s->multicast_group, s->rtp_port,
                        s->subscribed ? "subscribed" : "unsubscribed") != 0)
                break;
        }
    } else if (strcmp(op, "QUIT") == 0 || strcmp(op, "EXIT") == 0) {
        snprintf(out, out_len, "OK bye");
    } else if (strcmp(op, "HELP") == 0 || strcmp(op, "?") == 0) {
        snprintf(out, out_len,
                 "OK commands: ROUTE_ADD <src> <ch> <dst> <ch> | ROUTE_REMOVE <src> <dst> | "
                 "SUBSCRIBE <src> <group> <port> | UNSUBSCRIBE <src> | LIST | QUIT | HELP");
    } else {
        snprintf(out, out_len, "ERR unknown command: %s", op);
    }
}

#if defined(_WIN32)
static DWORD WINAPI control_tcp_thread_proc(LPVOID param) {
    control_t *c = (control_t *)param;

    g_listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (g_listen_sock == INVALID_SOCKET) {
        log_printf(LOG_ERROR, "control TCP: socket failed: %d", WSAGetLastError());
        g_tcp_running = 0;
        return 1;
    }

    int opt = 1;
    setsockopt(g_listen_sock, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(g_tcp_port);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(g_listen_sock, (struct sockaddr *)&addr, sizeof(addr)) == SOCKET_ERROR) {
        log_printf(LOG_ERROR, "control TCP: bind port %u failed: %d", g_tcp_port, WSAGetLastError());
        closesocket(g_listen_sock);
        g_listen_sock = INVALID_SOCKET;
        g_tcp_running = 0;
        return 1;
    }

    if (listen(g_listen_sock, CTRL_TCP_BACKLOG) == SOCKET_ERROR) {
        log_printf(LOG_ERROR, "control TCP: listen failed: %d", WSAGetLastError());
        closesocket(g_listen_sock);
        g_listen_sock = INVALID_SOCKET;
        g_tcp_running = 0;
        return 1;
    }

    log_printf(LOG_INFO, "Control TCP channel listening on port %u", g_tcp_port);

    /* Non-blocking accept so we can check g_tcp_running */
    u_long nonblock = 1;
    ioctlsocket(g_listen_sock, FIONBIO, &nonblock);

    while (g_tcp_running) {
        struct sockaddr_in client_addr;
        int client_len = sizeof(client_addr);
        SOCKET client = accept(g_listen_sock, (struct sockaddr *)&client_addr, &client_len);
        if (client == INVALID_SOCKET) {
            int err = WSAGetLastError();
            if (err == WSAEWOULDBLOCK) {
                Sleep(50);
                continue;
            }
            log_printf(LOG_WARN, "control TCP: accept error: %d", err);
            continue;
        }

        log_printf(LOG_INFO, "control TCP: client connected");

        char buf[CTRL_TCP_BUF_SIZE];
        int buf_pos = 0;
        int client_connected = 1;

        while (g_tcp_running && client_connected) {
            fd_set fds;
            FD_ZERO(&fds);
            FD_SET(client, &fds);
            struct timeval tv = {0, 200000}; /* 200 ms */
            int sel = select(0, &fds, 0, 0, &tv);
            if (sel <= 0) continue;

            int rc = recv(client, buf + buf_pos, CTRL_TCP_BUF_SIZE - 1 - buf_pos, 0);
            if (rc <= 0) {
                client_connected = 0;
                break;
            }
            buf_pos += rc;
            buf[buf_pos] = '\0';

            /* Process complete lines */
            char *line_start = buf;
            char *nl;
            while ((nl = strchr(line_start, '\n')) != 0) {
                *nl = '\0';
                char *cr = strchr(line_start, '\r');
                if (cr) *cr = '\0';

                /* Skip empty lines */
                if (line_start[0] != '\0') {
                    char resp[CTRL_TCP_BUF_SIZE] = {0};
                    tcp_handle_command(c, line_start, resp, sizeof(resp));
                    tcp_send_line(client, resp);
                    log_printf(LOG_DEBUG, "control TCP: %s -> %s", line_start, resp);
                }

                line_start = nl + 1;
            }

            /* Shift remaining partial line to front */
            size_t remaining = (size_t)(buf + buf_pos - line_start);
            if (remaining > 0) memmove(buf, line_start, remaining);
            buf_pos = (int)remaining;
            buf[buf_pos] = '\0';
        }

        closesocket(client);
        log_printf(LOG_INFO, "control TCP: client disconnected");
    }

    if (g_listen_sock != INVALID_SOCKET) closesocket(g_listen_sock);
    g_listen_sock = INVALID_SOCKET;
    return 0;
}
#endif

int control_tcp_start(control_t *c, uint16_t port) {
    if (!c) return -1;
    if (g_tcp_running) return 0;
    g_tcp_port = port;

#if defined(_WIN32)
    g_tcp_running = 1;
    g_tcp_thread = CreateThread(0, 0, control_tcp_thread_proc, c, 0, 0);
    if (!g_tcp_thread) {
        g_tcp_running = 0;
        log_printf(LOG_ERROR, "control TCP: CreateThread failed");
        return -1;
    }
#endif
    log_printf(LOG_INFO, "Control TCP channel started (port %u)", g_tcp_port);
    return 0;
}

void control_tcp_stop(void) {
    g_tcp_running = 0;
#if defined(_WIN32)
    if (g_tcp_thread) {
        /* Signal the stop flag, then wait for the thread to leave its
         * non-blocking accept loop and close the listen socket itself. */
        if (WaitForSingleObject(g_tcp_thread, 5000) == WAIT_TIMEOUT) {
            log_printf(LOG_WARN, "control TCP: thread did not exit in time");
        }
        CloseHandle(g_tcp_thread);
        g_tcp_thread = 0;
    }
    if (g_listen_sock != INVALID_SOCKET) {
        closesocket(g_listen_sock);
        g_listen_sock = INVALID_SOCKET;
    }
#endif
}
