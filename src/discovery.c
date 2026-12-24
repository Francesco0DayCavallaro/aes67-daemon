#include "discovery.h"
#include "net.h"
#include "log.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#if defined(_WIN32)
#include <windows.h>
#endif

#define MDNS_GROUP "224.0.0.251"
#define MDNS_PORT 5353
#define SERVICE_TYPE "_aes67._udp.local"

/* ---------------- mDNS packet builder/parser ---------------- */

static void mdns_put_u16(uint8_t *buf, size_t *pos, uint16_t val) {
    val = htons(val);
    memcpy(buf + *pos, &val, 2);
    *pos += 2;
}

static void mdns_put_u32(uint8_t *buf, size_t *pos, uint32_t val) {
    val = htonl(val);
    memcpy(buf + *pos, &val, 4);
    *pos += 4;
}

/* Encode a DNS name in label format (e.g. "foo.local" -> \x03foo\x05local\x00) */
static size_t mdns_encode_name(uint8_t *buf, size_t buf_len, const char *name) {
    size_t pos = 0;
    const char *p = name;
    while (*p) {
        const char *dot = strchr(p, '.');
        size_t label_len = dot ? (size_t)(dot - p) : strlen(p);
        if (pos + 1 + label_len > buf_len) return 0;
        buf[pos++] = (uint8_t)label_len;
        memcpy(buf + pos, p, label_len);
        pos += label_len;
        if (!dot) break;
        p = dot + 1;
    }
    if (pos + 1 > buf_len) return 0;
    buf[pos++] = 0; /* root label */
    return pos;
}

/* Decode a DNS name from label format */
static size_t mdns_decode_name(const uint8_t *buf, size_t pos, size_t buf_len,
                               char *out, size_t out_len) {
    size_t out_pos = 0;
    int first = 1;
    while (pos < buf_len) {
        uint8_t len = buf[pos++];
        if (len == 0) break;
        if ((len & 0xC0) == 0xC0) { /* pointer */
            if (pos + 1 > buf_len) return 0;
            uint16_t ptr = ((uint16_t)(len & 0x3F) << 8) | buf[pos++];
            /* recursive decode from pointer. The return value is a buffer
             * offset; the number of chars written is sub - ptr. Do not add
             * the buffer offset to out_pos. */
            size_t sub = mdns_decode_name(buf, ptr, buf_len,
                                          out + out_pos, out_len - out_pos);
            if (sub == 0 || sub < ptr) return 0;
            out_pos += (sub - ptr);
            break;
        }
        if (!first) {
            if (out_pos + 1 >= out_len) return 0;
            out[out_pos++] = '.';
        }
        if (pos + len > buf_len || out_pos + len >= out_len) return 0;
        memcpy(out + out_pos, buf + pos, len);
        out_pos += len;
        pos += len;
        first = 0;
    }
    if (out_pos >= out_len) return 0;
    out[out_pos] = '\0';
    return pos;
}

struct discovery_t {
    char instance_name[256];
    char domain[256];
    uint16_t rtp_port;
    uint16_t control_port;
    int running;
#if defined(_WIN32)
    HANDLE thread;
    SOCKET sock;
#endif
    discovery_peer_cb cb;
    void *user_data;
};

discovery_t *discovery_init(const char *instance_name, const char *domain,
                            uint16_t rtp_port, uint16_t control_port) {
    discovery_t *d = (discovery_t *)calloc(1, sizeof(discovery_t));
    if (!d) return 0;
    strncpy_s(d->instance_name, sizeof(d->instance_name),
              instance_name ? instance_name : "aes67-device", _TRUNCATE);
    strncpy_s(d->domain, sizeof(d->domain),
              domain ? domain : "Default", _TRUNCATE);
    d->rtp_port = rtp_port;
    d->control_port = control_port;
    d->running = 0;
    d->cb = 0;
    d->user_data = 0;
#if defined(_WIN32)
    d->sock = INVALID_SOCKET;
    d->thread = 0;
#endif
    return d;
}

void discovery_shutdown(discovery_t *d) {
    if (!d) return;
    d->running = 0;
#if defined(_WIN32)
    /* Close the socket first so the blocked recvfrom() wakes up and the
     * thread can exit, then join it before freeing the state. */
    if (d->sock != INVALID_SOCKET) closesocket(d->sock);
    if (d->thread) {
        WaitForSingleObject(d->thread, 5000);
        CloseHandle(d->thread);
    }
#endif
    free(d);
}

char *discovery_generate_sdp(uint16_t rtp_port, const char *multicast_group) {
    size_t cap = 512;
    char *sdp = (char *)malloc(cap);
    if (!sdp) return 0;
    int n = snprintf(sdp, cap,
        "v=0\r\n"
        "o=- 0 0 IN IP4 0.0.0.0\r\n"
        "s=AES67 Stream\r\n"
        "c=IN IP4 %s\r\n"
        "t=0 0\r\n"
        "m=audio %u RTP/AVP 98\r\n"
        "a=rtpmap:98 L24/48000/2\r\n"
        "a=ptime:1\r\n",
        multicast_group ? multicast_group : "239.69.1.1", rtp_port);
    if (n < 0 || (size_t)n >= cap) {
        free(sdp);
        return 0;
    }
    return sdp;
}

int discovery_parse_sdp(const char *sdp, char *group_out, size_t group_len,
                        uint16_t *port_out) {
    if (!sdp || !group_out || !port_out) return -1;
    const char *c_line = strstr(sdp, "c=IN IP4 ");
    if (c_line) {
        c_line += 9;
        size_t i = 0;
        while (*c_line && *c_line != '\r' && *c_line != '\n' && i + 1 < group_len) {
            group_out[i++] = *c_line++;
        }
        group_out[i] = '\0';
    } else {
        strncpy_s(group_out, group_len, "239.69.1.1", _TRUNCATE);
    }

    const char *m_line = strstr(sdp, "m=audio ");
    if (m_line) {
        m_line += 8;
        *port_out = (uint16_t)atoi(m_line);
    } else {
        *port_out = 5004;
    }
    return 0;
}

/* Build a multicast DNS query for _aes67._udp.local PTR */
static int discovery_build_query(uint8_t *buf, size_t buf_len, size_t *out_len) {
    memset(buf, 0, buf_len);
    size_t pos = 0;
    /* Header: ID=0, flags=0x0100 (standard query), QDCOUNT=1 */
    mdns_put_u16(buf, &pos, 0);           /* ID */
    mdns_put_u16(buf, &pos, 0x0100);      /* flags */
    mdns_put_u16(buf, &pos, 1);           /* QDCOUNT */
    mdns_put_u16(buf, &pos, 0);           /* ANCOUNT */
    mdns_put_u16(buf, &pos, 0);           /* NSCOUNT */
    mdns_put_u16(buf, &pos, 0);           /* ARCOUNT */

    /* Question: _aes67._udp.local PTR */
    size_t name_len = mdns_encode_name(buf + pos, buf_len - pos, SERVICE_TYPE);
    if (name_len == 0) return -1;
    pos += name_len;
    mdns_put_u16(buf, &pos, 12);          /* QTYPE = PTR */
    mdns_put_u16(buf, &pos, 1);           /* QCLASS = IN (with unicast response bit) */

    *out_len = pos;
    return 0;
}

/* Build a multicast DNS response announcing our service */
static int discovery_build_response(discovery_t *d, const char *sdp,
                                    uint8_t *buf, size_t buf_len, size_t *out_len) {
    memset(buf, 0, buf_len);
    size_t pos = 0;
    /* Header: ID=0, flags=0x8400 (response, authoritative), QDCOUNT=0, ANCOUNT=1 */
    mdns_put_u16(buf, &pos, 0);           /* ID */
    mdns_put_u16(buf, &pos, 0x8400);      /* flags: QR=1, AA=1 */
    mdns_put_u16(buf, &pos, 0);           /* QDCOUNT */
    mdns_put_u16(buf, &pos, 1);           /* ANCOUNT */
    mdns_put_u16(buf, &pos, 0);           /* NSCOUNT */
    mdns_put_u16(buf, &pos, 0);           /* ARCOUNT */

    /* Answer: PTR record _aes67._udp.local -> instance.domain.local */
    /* Name: _aes67._udp.local (use pointer compression to itself would be ideal, but write full) */
    size_t name_len = mdns_encode_name(buf + pos, buf_len - pos, SERVICE_TYPE);
    if (name_len == 0) return -1;
    pos += name_len;
    mdns_put_u16(buf, &pos, 12);          /* TYPE PTR */
    mdns_put_u16(buf, &pos, 1);           /* CLASS IN */
    mdns_put_u32(buf, &pos, 3600);        /* TTL */
    size_t rdlength_pos = pos;
    pos += 2;                             /* RDLENGTH placeholder */

    /* RDATA: domain name instance.domain.local */
    char target[512];
    snprintf(target, sizeof(target), "%s.%s.local", d->instance_name, d->domain);
    size_t target_len = mdns_encode_name(buf + pos, buf_len - pos, target);
    if (target_len == 0) return -1;
    pos += target_len;

    /* RDLENGTH in network byte order. */
    mdns_put_u16(buf, &rdlength_pos, (uint16_t)target_len);

    *out_len = pos;
    return 0;
}

static DWORD WINAPI discovery_thread_proc(LPVOID param) {
    discovery_t *d = (discovery_t *)param;

#if defined(_WIN32)
    /* Winsock is initialized by net_init(); discovery only uses the socket. */
    d->sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (d->sock == INVALID_SOCKET) {
        log_printf(LOG_ERROR, "mDNS socket failed: %d", WSAGetLastError());
        return 1;
    }

    int opt = 1;
    setsockopt(d->sock, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));

    struct sockaddr_in bind_addr;
    memset(&bind_addr, 0, sizeof(bind_addr));
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(MDNS_PORT);
    bind_addr.sin_addr.s_addr = INADDR_ANY;
    if (bind(d->sock, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) == SOCKET_ERROR) {
        log_printf(LOG_ERROR, "mDNS bind failed: %d", WSAGetLastError());
        closesocket(d->sock);
        d->sock = INVALID_SOCKET;
        return 1;
    }

    /* Join multicast group */
    struct ip_mreq mreq;
    mreq.imr_multiaddr.s_addr = inet_addr(MDNS_GROUP);
    mreq.imr_interface.s_addr = INADDR_ANY;
    if (setsockopt(d->sock, IPPROTO_IP, IP_ADD_MEMBERSHIP,
                   (const char *)&mreq, sizeof(mreq)) == SOCKET_ERROR) {
        log_printf(LOG_WARN, "mDNS join multicast failed: %d", WSAGetLastError());
    }

    /* Set multicast TTL */
    uint8_t ttl = 1;
    setsockopt(d->sock, IPPROTO_IP, IP_MULTICAST_TTL,
               (const char *)&ttl, sizeof(ttl));

    /* Announce our service */
    discovery_announce(d);

    /* Listen loop */
    uint8_t buf[1500];
    while (d->running) {
        struct sockaddr_in src;
        int src_len = sizeof(src);
        int rc = recvfrom(d->sock, (char *)buf, sizeof(buf), 0,
                          (struct sockaddr *)&src, &src_len);
        if (rc <= 0) continue;

        /* Parse DNS header */
        if (rc < 12) continue;
        uint16_t flags_raw, qdcount_raw, ancount_raw;
        memcpy(&flags_raw, buf + 2, 2);
        memcpy(&qdcount_raw, buf + 4, 2);
        memcpy(&ancount_raw, buf + 6, 2);
        uint16_t flags = ntohs(flags_raw);
        uint16_t qdcount = ntohs(qdcount_raw);
        uint16_t ancount = ntohs(ancount_raw);

        int is_query = (flags & 0x8000) == 0; /* QR=0 = query */

        if (is_query && qdcount > 0) {
            /* Check if it's a query for our service */
            size_t pos = 12;
            char query_name[256] = {0};
            if (mdns_decode_name(buf, pos, (size_t)rc, query_name, sizeof(query_name)) == 0)
                continue;

            if (strcmp(query_name, SERVICE_TYPE) == 0) {
                /* Send response */
                char *sdp = discovery_generate_sdp(d->rtp_port, "239.69.1.1");
                uint8_t resp[1500];
                size_t resp_len = 0;
                if (sdp && discovery_build_response(d, sdp, resp, sizeof(resp), &resp_len) == 0) {
                    struct sockaddr_in dest;
                    memset(&dest, 0, sizeof(dest));
                    dest.sin_family = AF_INET;
                    dest.sin_port = src.sin_port;
                    dest.sin_addr = src.sin_addr;
                    sendto(d->sock, (const char *)resp, (int)resp_len, 0,
                           (struct sockaddr *)&dest, sizeof(dest));
                }
                free(sdp);
            }
        } else if (!is_query && ancount > 0) {
            /* Response from another daemon - parse PTR answer(s). */
            size_t pos = 12;

            /* Skip question section (each: name + QTYPE(2) + QCLASS(2)). */
            for (uint16_t i = 0; i < qdcount; i++) {
                char dummy[256] = {0};
                size_t new_pos = mdns_decode_name(buf, pos, (size_t)rc, dummy, sizeof(dummy));
                if (new_pos == 0) break;
                pos = new_pos;
                if (pos + 4 > (size_t)rc) break; /* QTYPE + QCLASS */
                pos += 4;
            }

            /* Parse answer records. */
            for (uint16_t i = 0; i < ancount; i++) {
                char name[256] = {0};
                size_t new_pos = mdns_decode_name(buf, pos, (size_t)rc, name, sizeof(name));
                if (new_pos == 0) break;
                pos = new_pos;
                if (pos + 10 > (size_t)rc) break;
                uint16_t type_raw, cls_raw, rdlen_raw;
                uint32_t ttl_raw;
                memcpy(&type_raw, buf + pos, 2); pos += 2;
                memcpy(&cls_raw, buf + pos, 2); pos += 2;
                memcpy(&ttl_raw, buf + pos, 4); pos += 4;
                memcpy(&rdlen_raw, buf + pos, 2); pos += 2;
                uint16_t type = ntohs(type_raw);
                uint16_t cls = ntohs(cls_raw);
                (void)cls;
                uint32_t ttl = ntohl(ttl_raw);
                (void)ttl;
                uint16_t rdlen = ntohs(rdlen_raw);
                if (type == 12 && pos + rdlen <= (size_t)rc) { /* PTR */
                    char target[256] = {0};
                    mdns_decode_name(buf, pos, (size_t)rc, target, sizeof(target));
                    if (d->cb) {
                        d->cb(target, d->domain, "", d->user_data);
                    }
                }
                pos += rdlen;
            }
        }
    }

    if (d->sock != INVALID_SOCKET) closesocket(d->sock);
    d->sock = INVALID_SOCKET;
    return 0;
#endif
    return 0;
}

int discovery_announce(discovery_t *d) {
    if (!d) return -1;
    log_printf(LOG_INFO, "mDNS-SD announce: %s.%s.local RTP=%u Control=%u",
               d->instance_name, d->domain, d->rtp_port, d->control_port);

#if defined(_WIN32)
    /* Quick announce: send response to multicast (Winsock owned by net_init). */
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        log_printf(LOG_ERROR, "mDNS announce socket failed: %d", WSAGetLastError());
        return -1;
    }

    char *sdp = discovery_generate_sdp(d->rtp_port, "239.69.1.1");
    uint8_t resp[1500];
    size_t resp_len = 0;
    if (sdp && discovery_build_response(d, sdp, resp, sizeof(resp), &resp_len) == 0) {
        struct sockaddr_in dest;
        memset(&dest, 0, sizeof(dest));
        dest.sin_family = AF_INET;
        dest.sin_port = htons(MDNS_PORT);
        dest.sin_addr.s_addr = inet_addr(MDNS_GROUP);
        sendto(s, (const char *)resp, (int)resp_len, 0,
               (struct sockaddr *)&dest, sizeof(dest));
    }
    free(sdp);
    closesocket(s);
#endif
    return 0;
}

int discovery_browse(discovery_t *d, discovery_peer_cb cb, void *user_data) {
    if (!d || !cb) return -1;
    d->cb = cb;
    d->user_data = user_data;
    d->running = 1;

#if defined(_WIN32)
    d->thread = CreateThread(0, 0, discovery_thread_proc, d, 0, 0);
    if (!d->thread) {
        d->running = 0;
        log_printf(LOG_ERROR, "CreateThread failed for mDNS browse");
        return -1;
    }
#endif

    log_printf(LOG_INFO, "mDNS-SD browse started for %s", SERVICE_TYPE);
    return 0;
}
