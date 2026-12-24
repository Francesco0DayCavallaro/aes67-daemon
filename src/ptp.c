#include "ptp.h"
#include "log.h"
#include "net.h"

#if defined(_WIN32)
#include <winsock2.h>
#include <windows.h>
#endif

#include <stdlib.h>
#include <string.h>
#include <math.h>

/* PTPv2 header (IEEE 1588-2008), 34 byte common header.
 * Byte 0: high nibble = transportSpecific, low nibble = messageType. */
#pragma pack(push,1)
typedef struct {
    uint8_t transport_specific;   /* 4 bits transportSpecific | 4 bits messageType */
    uint8_t version_ptp;          /* versionPTP = 2 */
    uint16_t message_length;      /* messageLength */
    uint8_t domain_number;        /* domainNumber */
    uint8_t reserved1;            /* reserved */
    uint8_t flag_field[2];        /* flagField */
    int64_t correction_field;     /* correctionField (nanoseconds) */
    uint32_t reserved2;           /* reserved */
    uint8_t source_port_identity[10]; /* sourcePortIdentity */
    uint16_t sequence_id;         /* sequenceId */
    uint8_t control_field;        /* controlField */
    uint8_t log_message_interval; /* logMessageInterval */
} ptp_header_t;
#pragma pack(pop)

/* Sync message: follows PTP header, then originTimestamp (10 bytes) */
#pragma pack(push,1)
typedef struct {
    ptp_header_t hdr;
    uint8_t origin_timestamp[10]; /* 48-bit seconds + 32-bit nanoseconds */
} ptp_sync_msg_t;

/* Follow-Up: preciseOriginTimestamp (10 bytes) */
#pragma pack(push,1)
typedef struct {
    ptp_header_t hdr;
    uint8_t precise_origin_timestamp[10];
} ptp_follow_up_msg_t;

/* Delay_Req: same as Sync (originTimestamp is egress time) */
#pragma pack(push,1)
typedef struct {
    ptp_header_t hdr;
    uint8_t origin_timestamp[10];
} ptp_delay_req_msg_t;

/* Delay_Resp: receiveTimestamp (10 bytes) + requestingPortIdentity (10 bytes) */
#pragma pack(push,1)
typedef struct {
    ptp_header_t hdr;
    uint8_t receive_timestamp[10];
    uint8_t requesting_port_identity[10];
} ptp_delay_resp_msg_t;
#pragma pack(pop)

static const int64_t NTP_TO_PTP_OFFSET = 2208988800LL; /* 1970->1900 seconds */

/* Event messages (Sync, Delay_Req, ...) use UDP port 319.
 * General messages (Follow-Up, Delay_Resp, Announce, ...) use UDP port 320. */
#define PTP_EVENT_PORT   319
#define PTP_GENERAL_PORT 320
#define PTP_MULTICAST_ADDR "224.0.0.107"

struct ptp_clock_impl {
    ptp_clock_t pub;
    char interface_ip[16];
    uint8_t domain;
    int64_t local_timebase_offset_ns; /* offset to convert local->PTP timebase */
    int64_t master_offset_ns;         /* offset from master (low-pass filtered) */
    int64_t mean_path_delay_ns;       /* mean path delay (low-pass filtered) */
    int64_t last_sync_arrival_ns;     /* local (monotonic) time when Sync arrived */
    int64_t last_sync_origin_ns;      /* precise origin from Follow-Up (master timebase) */
    int64_t last_delay_req_send_ns;   /* local (monotonic) time when Delay_Req sent */
    int64_t last_delay_resp_receive_ns;/* local (monotonic) time when Delay_Resp received */
    uint16_t sync_sequence;
    uint16_t delay_req_sequence;
    uint16_t last_sync_sequence;      /* last Sync sequence processed (dup detection) */
    int synchronized;
    int is_master;
#if defined(_WIN32)
    HANDLE tx_thread;
    HANDLE rx_thread;
    SOCKET event_sock;
    SOCKET general_sock;
    CRITICAL_SECTION cs;
    volatile int running;
#endif
};

static int64_t monotonic_ns(void) {
#if defined(_WIN32)
    LARGE_INTEGER freq, cnt;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&cnt);
    return (int64_t)((double)cnt.QuadPart * 1e9 / (double)freq.QuadPart);
#else
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
#endif
}

/* Convert 10-byte PTP timestamp to nanoseconds */
static int64_t ptp_timestamp_to_ns(const uint8_t *ts) {
    /* Bytes 0-5: 48-bit seconds, bytes 6-9: 32-bit nanoseconds */
    uint64_t sec = 0;
    for (int i = 0; i < 6; i++) {
        sec = (sec << 8) | ts[i];
    }
    uint32_t nano = 0;
    memcpy(&nano, ts + 6, 4);
    nano = ntohl(nano);
    return (int64_t)sec * 1000000000LL + (int64_t)nano;
}

/* Convert nanoseconds to 10-byte PTP timestamp */
static void ns_to_ptp_timestamp(int64_t ns, uint8_t *ts) {
    uint64_t sec = (uint64_t)(ns / 1000000000LL);
    uint32_t nano = (uint32_t)(ns % 1000000000LL);
    nano = htonl(nano);
    for (int i = 5; i >= 0; i--) {
        ts[i] = (uint8_t)(sec & 0xFF);
        sec >>= 8;
    }
    memcpy(ts + 6, &nano, 4);
}

#if defined(_WIN32)
static void ptp_lock(struct ptp_clock_impl *impl) {
    EnterCriticalSection(&impl->cs);
}
static void ptp_unlock(struct ptp_clock_impl *impl) {
    LeaveCriticalSection(&impl->cs);
}
#else
static void ptp_lock(struct ptp_clock_impl *impl) { (void)impl; }
static void ptp_unlock(struct ptp_clock_impl *impl) { (void)impl; }
#endif

ptp_clock_t *ptp_init(const char *interface_ip, uint8_t domain) {
    struct ptp_clock_impl *impl = (struct ptp_clock_impl *)calloc(1, sizeof(struct ptp_clock_impl));
    if (!impl) return 0;
    impl->pub.domain_number = domain;
    impl->pub.synchronized = 0;
    impl->pub.offset_ns = 0;
    impl->pub.delay_ns = 0;
    impl->local_timebase_offset_ns = 0;
    impl->master_offset_ns = 0;
    impl->mean_path_delay_ns = 0;
    impl->last_sync_arrival_ns = 0;
    impl->last_sync_origin_ns = 0;
    impl->last_delay_req_send_ns = 0;
    impl->last_delay_resp_receive_ns = 0;
    impl->sync_sequence = 0;
    impl->delay_req_sequence = 0;
    impl->last_sync_sequence = 0;
    impl->synchronized = 0;
    impl->is_master = 0;
#if defined(_WIN32)
    impl->event_sock = INVALID_SOCKET;
    impl->general_sock = INVALID_SOCKET;
    impl->running = 0;
    InitializeCriticalSection(&impl->cs);
#endif
    if (interface_ip) {
        strncpy_s(impl->interface_ip, sizeof(impl->interface_ip), interface_ip, _TRUNCATE);
    } else {
        strcpy_s(impl->interface_ip, sizeof(impl->interface_ip), "0.0.0.0");
    }
    impl->domain = domain;
    log_printf(LOG_INFO, "PTPv2 initialized: domain=%u, interface=%s",
               domain, impl->interface_ip);
    return &impl->pub;
}

void ptp_shutdown(ptp_clock_t *ptp) {
    if (!ptp) return;
    struct ptp_clock_impl *impl = (struct ptp_clock_impl *)ptp;
#if defined(_WIN32)
    impl->running = 0;
    if (impl->event_sock != INVALID_SOCKET) closesocket(impl->event_sock);
    if (impl->general_sock != INVALID_SOCKET) closesocket(impl->general_sock);
    if (impl->tx_thread) CloseHandle(impl->tx_thread);
    if (impl->rx_thread) CloseHandle(impl->rx_thread);
    DeleteCriticalSection(&impl->cs);
#endif
    free(impl);
}

/* Current disciplined time: monotonic local base + PTP offset. */
int64_t ptp_now_ns(const ptp_clock_t *ptp) {
    const struct ptp_clock_impl *impl = (const struct ptp_clock_impl *)ptp;
    /* offset_ns e' letto sotto lock tramite una copia; qui accettiamo una lettura
     * non bloccante su campo non atomico solo per la stima dell'orario disciplinato. */
    return monotonic_ns() + impl->pub.offset_ns;
}

/* Build a PTP common header.
 * messageType goes in the LOW 4 bits of transport_specific (per IEEE 1588). */
static void ptp_build_header(ptp_header_t *hdr, uint8_t message_type,
                             uint16_t length, uint8_t domain,
                             uint16_t sequence_id, int8_t log_interval) {
    memset(hdr, 0, sizeof(*hdr));
    hdr->transport_specific = (uint8_t)(message_type & 0x0F); /* low nibble = messageType */
    hdr->version_ptp = 2;
    hdr->message_length = htons(length);
    hdr->domain_number = domain;
    hdr->control_field = message_type; /* simplified: control = message type */
    hdr->log_message_interval = (uint8_t)log_interval;
    hdr->sequence_id = htons(sequence_id);
}

/* Send Sync message (master mode) -> event port 319. */
int ptp_send_sync(ptp_clock_t *ptp, void *socket) {
    struct ptp_clock_impl *impl = (struct ptp_clock_impl *)ptp;
    if (!impl->is_master) return -1;

#if defined(_WIN32)
    SOCKET s = impl->event_sock;
#else
    (void)socket; return -1;
#endif

    ptp_sync_msg_t msg;
    ptp_lock(impl);
    uint16_t seq = impl->sync_sequence++;
    ptp_unlock(impl);

    ptp_build_header(&msg.hdr, PTP_SYNC, sizeof(ptp_sync_msg_t), impl->domain,
                     seq, 0);

    int64_t now = ptp_now_ns(ptp);
    ns_to_ptp_timestamp(now, msg.origin_timestamp);

    struct sockaddr_in dest;
    memset(&dest, 0, sizeof(dest));
    dest.sin_family = AF_INET;
    dest.sin_port = htons(PTP_EVENT_PORT);
    dest.sin_addr.s_addr = inet_addr(PTP_MULTICAST_ADDR); /* PTP multicast */

    int sent = sendto(s, (const char *)&msg, sizeof(msg), 0,
                      (struct sockaddr *)&dest, sizeof(dest));
    if (sent == SOCKET_ERROR) {
        log_printf(LOG_WARN, "PTP Sync sendto failed: %d", WSAGetLastError());
        return -1;
    }

    impl->pub.last_sync_ts_ns = now;
    log_printf(LOG_DEBUG, "PTP Sync sent seq=%u", msg.hdr.sequence_id);
    return 0;
}

/* Send Follow-Up (master mode, after Sync) -> general port 320. */
int ptp_send_follow_up(ptp_clock_t *ptp, void *socket, uint16_t sequence_id,
                        int64_t precise_origin_ns) {
    struct ptp_clock_impl *impl = (struct ptp_clock_impl *)ptp;
    if (!impl->is_master) return -1;

#if defined(_WIN32)
    SOCKET s = impl->general_sock;
#else
    (void)socket; return -1;
#endif

    ptp_follow_up_msg_t msg;
    ptp_build_header(&msg.hdr, PTP_FOLLOW_UP, sizeof(ptp_follow_up_msg_t),
                     impl->domain, sequence_id, 0);
    ns_to_ptp_timestamp(precise_origin_ns, msg.precise_origin_timestamp);

    struct sockaddr_in dest;
    memset(&dest, 0, sizeof(dest));
    dest.sin_family = AF_INET;
    dest.sin_port = htons(PTP_GENERAL_PORT);
    dest.sin_addr.s_addr = inet_addr(PTP_MULTICAST_ADDR);

    int sent = sendto(s, (const char *)&msg, sizeof(msg), 0,
                      (struct sockaddr *)&dest, sizeof(dest));
    if (sent == SOCKET_ERROR) {
        log_printf(LOG_WARN, "PTP Follow-Up sendto failed: %d", WSAGetLastError());
        return -1;
    }
    return 0;
}

/* Send Delay_Req (slave mode) -> event port 319. */
int ptp_send_delay_req(ptp_clock_t *ptp, void *socket) {
    struct ptp_clock_impl *impl = (struct ptp_clock_impl *)ptp;
    if (impl->is_master) return -1;

#if defined(_WIN32)
    SOCKET s = impl->event_sock;
#else
    (void)socket; return -1;
#endif

    ptp_delay_req_msg_t msg;
    ptp_lock(impl);
    uint16_t seq = impl->delay_req_sequence++;
    int64_t now = monotonic_ns(); /* single monotonic timebase: local egress time */
    impl->last_delay_req_send_ns = now;
    ptp_unlock(impl);

    ptp_build_header(&msg.hdr, PTP_DELAY_REQ, sizeof(ptp_delay_req_msg_t),
                     impl->domain, seq, 0);
    ns_to_ptp_timestamp(now, msg.origin_timestamp);

    struct sockaddr_in dest;
    memset(&dest, 0, sizeof(dest));
    dest.sin_family = AF_INET;
    dest.sin_port = htons(PTP_EVENT_PORT);
    dest.sin_addr.s_addr = inet_addr(PTP_MULTICAST_ADDR);

    int sent = sendto(s, (const char *)&msg, sizeof(msg), 0,
                      (struct sockaddr *)&dest, sizeof(dest));
    if (sent == SOCKET_ERROR) {
        log_printf(LOG_WARN, "PTP Delay_Req sendto failed: %d", WSAGetLastError());
        return -1;
    }

    log_printf(LOG_DEBUG, "PTP Delay_Req sent seq=%u", msg.hdr.sequence_id);
    return 0;
}

/* Handle incoming PTP event message (slave mode).
 * All shared clock state is protected by impl->cs. */
void ptp_handle_event(ptp_clock_t *ptp, const uint8_t *data, size_t len) {
    if (!ptp || !data || len < sizeof(ptp_header_t)) return;
    struct ptp_clock_impl *impl = (struct ptp_clock_impl *)ptp;
    if (impl->is_master) return; /* slave only processes incoming */

    const ptp_header_t *hdr = (const ptp_header_t *)data;
    /* messageType is in the LOW 4 bits of transport_specific. */
    uint8_t msg_type = hdr->transport_specific & 0x0F;
    uint16_t sequence_id = ntohs(hdr->sequence_id);
    uint8_t domain = hdr->domain_number;

    if (domain != impl->domain) return;

    int64_t now = monotonic_ns(); /* single monotonic timebase */

    ptp_lock(impl);

    switch (msg_type) {
        case PTP_SYNC: {
            if (len < sizeof(ptp_sync_msg_t)) break;
            const ptp_sync_msg_t *sync = (const ptp_sync_msg_t *)data;

            /* Drop duplicate Syncs */
            if (sequence_id == impl->last_sync_sequence) break;
            impl->last_sync_sequence = sequence_id;

            impl->last_sync_arrival_ns = now;
            /* The origin timestamp will be refined by Follow-Up */
            impl->pub.last_sync_ts_ns = now;
            log_printf(LOG_DEBUG, "PTP Sync received seq=%u", sequence_id);
            break;
        }
        case PTP_FOLLOW_UP: {
            if (len < sizeof(ptp_follow_up_msg_t)) break;
            const ptp_follow_up_msg_t *fu = (const ptp_follow_up_msg_t *)data;
            int64_t origin_ns = ptp_timestamp_to_ns(fu->precise_origin_timestamp);
            impl->last_sync_origin_ns = origin_ns;

            /* Raw offset: master time - slave local time at Sync arrival. */
            int64_t raw_offset = origin_ns - impl->last_sync_arrival_ns;

            /* First-order low-pass / slew: move master_offset toward raw_offset
             * by 1/8 per Sync instead of a hard step. */
            impl->master_offset_ns += (raw_offset - impl->master_offset_ns) / 8;

            /* Presentation offset = master offset minus one-way path delay. */
            impl->pub.offset_ns = impl->master_offset_ns - impl->mean_path_delay_ns;
            impl->pub.synchronized = 1;

            log_printf(LOG_INFO, "PTP synchronized: offset_ns=%lld, delay_ns=%lld",
                       (long long)impl->pub.offset_ns, (long long)impl->mean_path_delay_ns);
            break;
        }
        case PTP_DELAY_RESP: {
            if (len < sizeof(ptp_delay_resp_msg_t)) break;
            const ptp_delay_resp_msg_t *dr = (const ptp_delay_resp_msg_t *)data;

            if (impl->last_delay_req_send_ns > 0) {
                impl->last_delay_resp_receive_ns = now;

                /* Round-trip in the slave-local monotonic timebase. */
                int64_t round_trip = now - impl->last_delay_req_send_ns;
                if (round_trip < 0) round_trip = 0;

                /* Low-pass filter on one-way delay. */
                int64_t one_way = round_trip / 2;
                impl->mean_path_delay_ns = (impl->mean_path_delay_ns * 7 + one_way) / 8;
                impl->pub.delay_ns = impl->mean_path_delay_ns;

                /* Corrected offset: raw offset minus one-way path delay. */
                int64_t raw_offset = impl->last_sync_origin_ns - impl->last_sync_arrival_ns;
                int64_t corrected_offset = raw_offset - impl->mean_path_delay_ns;
                impl->pub.offset_ns = corrected_offset;

                log_printf(LOG_DEBUG, "PTP delay_ns=%lld, corrected_offset=%lld",
                           (long long)impl->pub.delay_ns, (long long)corrected_offset);
            }
            break;
        }
        default:
            break;
    }

    ptp_unlock(impl);
}

int ptp_is_synchronized(const ptp_clock_t *ptp) {
    if (!ptp) return 0;
    const struct ptp_clock_impl *impl = (const struct ptp_clock_impl *)ptp;
#if defined(_WIN32)
    ptp_lock((struct ptp_clock_impl *)impl); /* cast away const: cs is a lock, not data */
    int s = impl->pub.synchronized;
    ptp_unlock((struct ptp_clock_impl *)impl);
    return s;
#else
    return impl->pub.synchronized;
#endif
}

int64_t ptp_get_offset_ns(const ptp_clock_t *ptp) {
    if (!ptp) return 0;
    const struct ptp_clock_impl *impl = (const struct ptp_clock_impl *)ptp;
#if defined(_WIN32)
    ptp_lock((struct ptp_clock_impl *)impl);
    int64_t o = impl->pub.offset_ns;
    ptp_unlock((struct ptp_clock_impl *)impl);
    return o;
#else
    return impl->pub.offset_ns;
#endif
}

int64_t ptp_get_delay_ns(const ptp_clock_t *ptp) {
    if (!ptp) return 0;
    const struct ptp_clock_impl *impl = (const struct ptp_clock_impl *)ptp;
#if defined(_WIN32)
    ptp_lock((struct ptp_clock_impl *)impl);
    int64_t d = impl->pub.delay_ns;
    ptp_unlock((struct ptp_clock_impl *)impl);
    return d;
#else
    return impl->pub.delay_ns;
#endif
}

/* RX thread proc: listen for Sync/Follow-Up on event port (319) and
 * Follow-Up/Delay_Resp on general port (320) via select(). */
static DWORD WINAPI ptp_rx_thread_proc(LPVOID param) {
    ptp_clock_t *clk = (ptp_clock_t *)param;
    struct ptp_clock_impl *impl = (struct ptp_clock_impl *)clk;
    uint8_t buf[256];
    while (impl->running) {
        fd_set rfds;
        FD_ZERO(&rfds);
        SOCKET max_sock = INVALID_SOCKET;
        if (impl->event_sock != INVALID_SOCKET) {
            FD_SET(impl->event_sock, &rfds);
            max_sock = impl->event_sock;
        }
        if (impl->general_sock != INVALID_SOCKET) {
            FD_SET(impl->general_sock, &rfds);
            if (impl->general_sock > max_sock) max_sock = impl->general_sock;
        }
        if (max_sock == INVALID_SOCKET) { Sleep(100); continue; }

        struct timeval timeout;
        timeout.tv_sec = 0;
        timeout.tv_usec = 100000; /* 100 ms */
        int rc = select((int)(max_sock + 1), &rfds, 0, 0, &timeout);
        if (rc == SOCKET_ERROR || rc == 0) continue;

        if (impl->event_sock != INVALID_SOCKET && FD_ISSET(impl->event_sock, &rfds)) {
            struct sockaddr_in src;
            int src_len = sizeof(src);
            int n = recvfrom(impl->event_sock, (char *)buf, sizeof(buf), 0,
                             (struct sockaddr *)&src, &src_len);
            if (n > 0) {
                ptp_handle_event(clk, buf, (size_t)n);
            }
        }
        if (impl->general_sock != INVALID_SOCKET && FD_ISSET(impl->general_sock, &rfds)) {
            struct sockaddr_in src;
            int src_len = sizeof(src);
            int n = recvfrom(impl->general_sock, (char *)buf, sizeof(buf), 0,
                             (struct sockaddr *)&src, &src_len);
            if (n > 0) {
                ptp_handle_event(clk, buf, (size_t)n);
            }
        }
    }
    return 0;
}

/* TX thread proc: send Delay_Req periodically. */
static DWORD WINAPI ptp_tx_thread_proc(LPVOID param) {
    ptp_clock_t *clk = (ptp_clock_t *)param;
    struct ptp_clock_impl *impl = (struct ptp_clock_impl *)clk;
    while (impl->running) {
        ptp_send_delay_req(clk, 0);
        Sleep(1000); /* 1 second interval */
    }
    return 0;
}

/* Start PTP slave: join multicast on event port (319) and general port (320),
 * start TX (Delay_Req) and RX (select on both sockets) threads. */
int ptp_start_slave(ptp_clock_t *ptp, const char *interface_ip) {
    struct ptp_clock_impl *impl = (struct ptp_clock_impl *)ptp;
    if (!ptp || impl->is_master) return -1;
#if defined(_WIN32)
    impl->running = 1;

    /* ---- Event socket (port 319): Sync (RX), Delay_Req (TX) ---- */
    impl->event_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (impl->event_sock == INVALID_SOCKET) {
        log_printf(LOG_ERROR, "PTP event socket failed: %d", WSAGetLastError());
        return -1;
    }
    int opt = 1;
    setsockopt(impl->event_sock, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));
    struct sockaddr_in bind_addr;
    memset(&bind_addr, 0, sizeof(bind_addr));
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(PTP_EVENT_PORT);
    bind_addr.sin_addr.s_addr = INADDR_ANY;
    if (bind(impl->event_sock, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) == SOCKET_ERROR) {
        log_printf(LOG_ERROR, "PTP event bind failed: %d", WSAGetLastError());
        closesocket(impl->event_sock);
        impl->event_sock = INVALID_SOCKET;
        return -1;
    }
    /* Join PTP multicast group */
    struct ip_mreq mreq;
    mreq.imr_multiaddr.s_addr = inet_addr(PTP_MULTICAST_ADDR);
    mreq.imr_interface.s_addr = INADDR_ANY;
    setsockopt(impl->event_sock, IPPROTO_IP, IP_ADD_MEMBERSHIP,
               (const char *)&mreq, sizeof(mreq));

    /* ---- General socket (port 320): Follow-Up, Delay_Resp (RX/TX) ---- */
    impl->general_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (impl->general_sock == INVALID_SOCKET) {
        log_printf(LOG_ERROR, "PTP general socket failed: %d", WSAGetLastError());
        closesocket(impl->event_sock);
        impl->event_sock = INVALID_SOCKET;
        return -1;
    }
    setsockopt(impl->general_sock, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));
    memset(&bind_addr, 0, sizeof(bind_addr));
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(PTP_GENERAL_PORT);
    bind_addr.sin_addr.s_addr = INADDR_ANY;
    if (bind(impl->general_sock, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) == SOCKET_ERROR) {
        log_printf(LOG_ERROR, "PTP general bind failed: %d", WSAGetLastError());
        closesocket(impl->general_sock);
        impl->general_sock = INVALID_SOCKET;
        closesocket(impl->event_sock);
        impl->event_sock = INVALID_SOCKET;
        return -1;
    }
    mreq.imr_multiaddr.s_addr = inet_addr(PTP_MULTICAST_ADDR);
    mreq.imr_interface.s_addr = INADDR_ANY;
    setsockopt(impl->general_sock, IPPROTO_IP, IP_ADD_MEMBERSHIP,
               (const char *)&mreq, sizeof(mreq));

    /* RX thread: listen for Sync/Follow-Up/Delay_Resp on both sockets */
    impl->rx_thread = CreateThread(0, 0, ptp_rx_thread_proc, ptp, 0, 0);

    /* TX thread: send Delay_Req periodically */
    impl->tx_thread = CreateThread(0, 0, ptp_tx_thread_proc, ptp, 0, 0);

    log_printf(LOG_INFO, "PTP slave started on interface %s",
               interface_ip ? interface_ip : "0.0.0.0");
    return 0;
#else
    (void)interface_ip;
    return -1;
#endif
}

/* Stop PTP slave. */
void ptp_stop_slave(ptp_clock_t *ptp) {
    struct ptp_clock_impl *impl = (struct ptp_clock_impl *)ptp;
    if (!ptp) return;
#if defined(_WIN32)
    impl->running = 0;
    if (impl->rx_thread) { WaitForSingleObject(impl->rx_thread, 5000); CloseHandle(impl->rx_thread); impl->rx_thread = 0; }
    if (impl->tx_thread) { WaitForSingleObject(impl->tx_thread, 5000); CloseHandle(impl->tx_thread); impl->tx_thread = 0; }
    if (impl->event_sock != INVALID_SOCKET) { closesocket(impl->event_sock); impl->event_sock = INVALID_SOCKET; }
    if (impl->general_sock != INVALID_SOCKET) { closesocket(impl->general_sock); impl->general_sock = INVALID_SOCKET; }
#endif
}

/* Set master mode (for testing / standalone operation) */
void ptp_set_master(ptp_clock_t *ptp, int is_master) {
    if (!ptp) return;
    struct ptp_clock_impl *impl = (struct ptp_clock_impl *)ptp;
    ptp_lock(impl);
    impl->is_master = is_master ? 1 : 0;
    if (is_master) {
        impl->pub.synchronized = 1;
        impl->pub.offset_ns = 0;
        impl->pub.delay_ns = 0;
    }
    ptp_unlock(impl);
}
