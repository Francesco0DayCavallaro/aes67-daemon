#include "net.h"
#include "log.h"

#if defined(_WIN32)
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#endif

#include <stdlib.h>
#include <string.h>

struct net_socket_t {
#if defined(_WIN32)
    SOCKET socket;
#else
    int socket;
#endif
    int is_multicast;
    /* Last SO_RCVTIMEO applied (ms), so we don't reset it on every recv. */
    int rcv_timeout_ms;
};

int net_init(void) {
#if defined(_WIN32)
    WSADATA wsa;
    int rc = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (rc != 0) {
        log_printf(LOG_ERROR, "WSAStartup failed: %d", rc);
        return -1;
    }
#endif
    return 0;
}

void net_cleanup(void) {
#if defined(_WIN32)
    WSACleanup();
#endif
}

net_socket_t *net_udp_create(const char *interface_ip, uint16_t port,
                             const char *group, uint8_t ttl,
                             size_t rx_buffer, size_t tx_buffer) {
#if defined(_WIN32)
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        log_printf(LOG_ERROR, "socket() failed: %d", WSAGetLastError());
        return 0;
    }

    /* Allow address reuse */
    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));

    /* Bind */
    struct sockaddr_in bind_addr;
    memset(&bind_addr, 0, sizeof(bind_addr));
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(port);
    if (interface_ip && interface_ip[0] != '\0' &&
        strcmp(interface_ip, "0.0.0.0") != 0) {
        bind_addr.sin_addr.s_addr = inet_addr(interface_ip);
    } else {
        bind_addr.sin_addr.s_addr = INADDR_ANY;
    }
    if (bind(s, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) == SOCKET_ERROR) {
        log_printf(LOG_ERROR, "bind() failed: %d", WSAGetLastError());
        closesocket(s);
        return 0;
    }

    /* Join multicast group */
    if (group && group[0] != '\0') {
        struct ip_mreq mreq;
        mreq.imr_multiaddr.s_addr = inet_addr(group);
        if (interface_ip && interface_ip[0] != '\0' &&
            strcmp(interface_ip, "0.0.0.0") != 0) {
            mreq.imr_interface.s_addr = inet_addr(interface_ip);
        } else {
            mreq.imr_interface.s_addr = INADDR_ANY;
        }
        if (setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP,
                       (const char *)&mreq, sizeof(mreq)) == SOCKET_ERROR) {
            log_printf(LOG_ERROR, "IP_ADD_MEMBERSHIP failed: %d", WSAGetLastError());
            closesocket(s);
            return 0;
        }
    }

    /* Set multicast TTL */
    if (setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL,
                   (const char *)&ttl, sizeof(ttl)) == SOCKET_ERROR) {
        log_printf(LOG_WARN, "IP_MULTICAST_TTL failed: %d", WSAGetLastError());
    }

    /* Set buffer sizes */
    int rb = (int)rx_buffer;
    int tb = (int)tx_buffer;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&rb, sizeof(rb));
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char *)&tb, sizeof(tb));

    net_socket_t *ns = (net_socket_t *)calloc(1, sizeof(net_socket_t));
    if (!ns) {
        closesocket(s);
        return 0;
    }
    ns->socket = s;
    ns->is_multicast = (group && group[0] != '\0') ? 1 : 0;
    return ns;
#else
    (void)interface_ip; (void)port; (void)group; (void)ttl;
    (void)rx_buffer; (void)tx_buffer;
    return 0;
#endif
}

int net_send(net_socket_t *sock, const void *data, size_t len,
             const void *dest_addr, size_t dest_addr_len) {
#if defined(_WIN32)
    if (!sock || !data || !dest_addr) {
        log_printf(LOG_WARN, "net_send: NULL argument");
        return -1;
    }
    int sent = sendto(sock->socket, (const char *)data, (int)len, 0,
                      (const struct sockaddr *)dest_addr, (int)dest_addr_len);
    if (sent == SOCKET_ERROR) {
        log_printf(LOG_WARN, "sendto() failed: %d", WSAGetLastError());
        return -1;
    }
    return sent;
#else
    (void)sock; (void)data; (void)len; (void)dest_addr; (void)dest_addr_len;
    return -1;
#endif
}

int net_recv(net_socket_t *sock, void *buf, size_t len,
             void *src_addr, size_t *src_addr_len, int timeout_ms) {
#if defined(_WIN32)
    if (!sock || !buf) {
        log_printf(LOG_WARN, "net_recv: NULL argument");
        return -1;
    }
    /* Only reset SO_RCVTIMEO when the requested timeout actually changes;
     * timeout_ms <= 0 means blocking (leave any prior setting untouched). */
    if (timeout_ms > 0 && timeout_ms != sock->rcv_timeout_ms) {
        struct timeval tv;
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        if (setsockopt(sock->socket, SOL_SOCKET, SO_RCVTIMEO,
                       (const char *)&tv, sizeof(tv)) == 0) {
            sock->rcv_timeout_ms = timeout_ms;
        }
    }
    int fromlen = (int)(src_addr_len ? *src_addr_len : 0);
    int rc = recvfrom(sock->socket, (char *)buf, (int)len, 0,
                      (struct sockaddr *)src_addr, src_addr ? &fromlen : 0);
    if (rc == SOCKET_ERROR) {
        int err = WSAGetLastError();
        if (err == WSAETIMEDOUT) return 0; /* timeout, no data */
        log_printf(LOG_WARN, "recvfrom() failed: %d", err);
        return -1;
    }
    if (src_addr_len) *src_addr_len = (size_t)fromlen;
    return rc;
#else
    (void)sock; (void)buf; (void)len; (void)src_addr; (void)src_addr_len; (void)timeout_ms;
    return -1;
#endif
}

void net_close(net_socket_t *sock) {
    if (!sock) return;
#if defined(_WIN32)
    closesocket(sock->socket);
#endif
    free(sock);
}

int net_addr_from_string(const char *ip_str, uint16_t port, void *addr, size_t *addr_len) {
#if defined(_WIN32)
    if (!ip_str || !addr || !addr_len) {
        log_printf(LOG_WARN, "net_addr_from_string: NULL argument");
        return -1;
    }
    struct sockaddr_in *sin = (struct sockaddr_in *)addr;
    memset(sin, 0, sizeof(*sin));
    sin->sin_family = AF_INET;
    sin->sin_port = htons(port);
    if (inet_pton(AF_INET, ip_str, &sin->sin_addr) <= 0) {
        return -1;
    }
    *addr_len = sizeof(*sin);
    return 0;
#else
    (void)ip_str; (void)port; (void)addr; (void)addr_len;
    return -1;
#endif
}
