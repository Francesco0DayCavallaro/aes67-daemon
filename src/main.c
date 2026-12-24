#include "config.h"
#include "log.h"
#include "net.h"
#include "ring_buffer.h"
#include "audio.h"
#include "rtp.h"
#include "rtcp.h"
#include "ptp.h"
#include "clock.h"
#include "discovery.h"
#include "control.h"
#include "control_tcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#endif

/* ---- Global state ---- */
static volatile int g_running = 1;

static config_t g_cfg;
static audio_device_t *g_capture_dev = 0;
static audio_device_t *g_playback_dev = 0;
static ring_buffer_t *g_tx_ring = 0;   /* capture -> network */
static ring_buffer_t *g_rx_ring = 0;   /* network -> playback */
static net_socket_t *g_rtp_sock = 0;
static net_socket_t *g_rtcp_sock = 0;
static ptp_clock_t *g_ptp = 0;
static clock_presentation_t *g_clock = 0;
static discovery_t *g_discovery = 0;
static control_t *g_control = 0;

static uint32_t g_ssrc = 0;
static uint16_t g_seq = 0;
static uint32_t g_rtp_ts = 0;

/* ---- Thread: RTP transmit (capture ring -> network) ---- */
#if defined(_WIN32)
static DWORD WINAPI rtp_tx_thread(LPVOID param) {
#else
static void *rtp_tx_thread(void *param) {
#endif
    (void)param;
    int32_t samples[48 * 8]; /* max 8 channels * 48 samples */
    size_t frame_count = g_cfg.audio.samples_per_packet;

    while (g_running) {
        size_t read = rb_read(g_tx_ring, samples, frame_count * g_cfg.audio.channels);
        if (read == 0) {
#if defined(_WIN32)
            Sleep(1);
#else
            struct timespec ts = {0, 1000000L}; /* 1 ms */
            nanosleep(&ts, 0);
#endif
            continue;
        }

        size_t sample_count = read; /* interleaved i32 count = frame_count * channels */
        uint8_t payload[MAX_RTP_PACKET_SIZE];
        size_t payload_len = rtp_payload_from_samples(samples, sample_count,
                                                       payload, sizeof(payload));
        if (payload_len == 0) continue;

        rtp_header_t hdr = rtp_header_create(RTP_PAYLOAD_TYPE_L24_48K_STEREO, 0,
                                              g_seq, g_rtp_ts, g_ssrc);
        rtp_packet_t pkt;
        pkt.header = hdr;
        pkt.payload = payload;
        pkt.payload_len = payload_len;

        uint8_t packet[MAX_RTP_PACKET_SIZE];
        size_t packet_len = rtp_packet_encode(&pkt, packet, sizeof(packet));
        if (packet_len == 0) continue;

        struct sockaddr_in dest;
        size_t dest_len = sizeof(dest);
        if (net_addr_from_string(g_cfg.network.multicast_group,
                                  g_cfg.network.rtp_port, &dest, &dest_len) == 0) {
            net_send(g_rtp_sock, packet, packet_len, &dest, dest_len);
        }

        g_seq = (uint16_t)(g_seq + 1);
        g_rtp_ts = (uint32_t)(g_rtp_ts + g_cfg.audio.samples_per_packet);
    }
#if defined(_WIN32)
    return 0;
#else
    return 0;
#endif
}

/* ---- Thread: Capture bridge (audio capture device -> g_tx_ring) ---- */
#if defined(_WIN32)
static DWORD WINAPI capture_bridge_thread(LPVOID param) {
#else
static void *capture_bridge_thread(void *param) {
#endif
    (void)param;
    int32_t samples[48 * 8];
    size_t frame_count = g_cfg.audio.samples_per_packet;
    size_t sample_count = frame_count * g_cfg.audio.channels;

    while (g_running) {
        size_t read = audio_capture_read(g_capture_dev, samples, sample_count);
        if (read == 0) {
#if defined(_WIN32)
            Sleep(1);
#else
            struct timespec ts = {0, 100000L}; /* 0.1 ms */
            nanosleep(&ts, 0);
#endif
            continue;
        }
        rb_write(g_tx_ring, samples, read);
    }
#if defined(_WIN32)
    return 0;
#else
    return 0;
#endif
}

/* ---- Thread: RTP receive (network -> rx ring) ---- */
#if defined(_WIN32)
static DWORD WINAPI rtp_rx_thread(LPVOID param) {
#else
static void *rtp_rx_thread(void *param) {
#endif
    (void)param;
    uint8_t buf[MAX_RTP_PACKET_SIZE];

    while (g_running) {
        struct sockaddr_in src;
        size_t src_len = sizeof(src);
        int rc = net_recv(g_rtp_sock, buf, sizeof(buf), &src, &src_len, 100);
        if (rc <= 0) continue;

        rtp_packet_t pkt;
        if (rtp_packet_decode(buf, (size_t)rc, &pkt) != 0) continue;

        int32_t samples[48 * 8];
        size_t sample_count = rtp_samples_from_payload(pkt.payload, pkt.payload_len,
                                                        samples,
                                                        sizeof(samples) / sizeof(samples[0]));
        if (sample_count > 0) {
            rb_write(g_rx_ring, samples, sample_count);
        }
        rtp_packet_free(&pkt);
    }
#if defined(_WIN32)
    return 0;
#else
    return 0;
#endif
}

/* ---- Thread: Playback scheduler (rx ring -> clock -> playback) ---- */
#if defined(_WIN32)
static DWORD WINAPI playback_thread(LPVOID param) {
#else
static void *playback_thread(void *param) {
#endif
    (void)param;
    int32_t samples[48 * 8];
    size_t frame_count = g_cfg.audio.samples_per_packet;
    size_t sample_count = frame_count * g_cfg.audio.channels;

    while (g_running) {
        size_t available = rb_available_read(g_rx_ring);
        if (available < frame_count) {
#if defined(_WIN32)
            Sleep(1);
#else
            struct timespec ts = {0, 100000L}; /* 0.1 ms */
            nanosleep(&ts, 0);
#endif
            continue;
        }

        /* Peek the PTP timestamp we'd assign. For simplicity, use current PTP time
         * as the packet's nominal time (the sender's timestamp would be in the RTP
         * header in a full implementation). */
        int64_t now_ns = clock_now_ns(g_clock);
        int64_t scheduled = clock_scheduled_time(g_clock, now_ns);

        if (!clock_is_due(g_clock, scheduled)) {
            /* Wait until scheduled time */
            int64_t diff = scheduled - now_ns;
            if (diff > 0) {
#if defined(_WIN32)
                Sleep((DWORD)(diff / 1000000LL));
#else
                struct timespec ts = {0, (long)(diff % 1000000000LL)};
                nanosleep(&ts, 0);
#endif
            }
            continue;
        }

        size_t read = rb_read(g_rx_ring, samples, sample_count);
        if (read > 0) {
            audio_playback_pull(g_playback_dev, samples, read / g_cfg.audio.channels);
        }
    }
#if defined(_WIN32)
    return 0;
#else
    return 0;
#endif
}

/* ---- Ctrl-C handler ---- */
#if defined(_WIN32)
static BOOL WINAPI ctrl_handler(DWORD ctrl_type) {
    (void)ctrl_type;
    g_running = 0;
    return TRUE;
}
#endif

static void print_usage(const char *prog) {
    printf("Usage: %s --config <path>\n", prog);
    printf("  --config <path>   Path to JSON configuration file\n");
    printf("  --help            Show this help\n");
}

int main(int argc, char **argv) {
    const char *config_path = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "--config") == 0) {
            if (i + 1 < argc) {
                config_path = argv[i + 1];
                i++;
            } else {
                fprintf(stderr, "Error: --config requires a path argument\n");
                return 1;
            }
        } else {
            fprintf(stderr, "Error: unknown argument: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    /* ---- Logging ---- */
    log_init(0, LOG_INFO);
    log_printf(LOG_INFO, "========================================");
    log_printf(LOG_INFO, "  AES67 Dante-like Daemon (C)");
    log_printf(LOG_INFO, "  Version: 0.1.0-mvp");
    log_printf(LOG_INFO, "  Platform: Windows (WASAPI/Winsock)");
    log_printf(LOG_INFO, "========================================");

    /* ---- Config ---- */
    g_cfg = config_load(config_path ? config_path : "aes67-daemon.json");
    char err[256] = {0};
    if (config_validate(&g_cfg, err, sizeof(err)) != 0) {
        log_printf(LOG_ERROR, "Configuration validation failed: %s", err);
        log_shutdown();
        return 1;
    }

    int level = LOG_INFO;
    if (strcmp(g_cfg.logging.level, "error") == 0) level = LOG_ERROR;
    else if (strcmp(g_cfg.logging.level, "warn") == 0) level = LOG_WARN;
    else if (strcmp(g_cfg.logging.level, "debug") == 0) level = LOG_DEBUG;

    log_shutdown();
    log_init(g_cfg.logging.file_path[0] ? g_cfg.logging.file_path : 0, level);

    /* ---- Network init ---- */
    if (net_init() != 0) {
        log_printf(LOG_ERROR, "Failed to initialize network");
        log_shutdown();
        return 1;
    }

    /* ---- Ring buffers ---- */
    g_tx_ring = rb_create(g_cfg.audio.ring_buffer_frames, g_cfg.audio.channels);
    g_rx_ring = rb_create(g_cfg.audio.ring_buffer_frames, g_cfg.audio.channels);
    if (!g_tx_ring || !g_rx_ring) {
        log_printf(LOG_ERROR, "Failed to create ring buffers");
        log_shutdown();
        return 1;
    }

    /* ---- SSRC ---- */
#if defined(_WIN32)
    g_ssrc = GetTickCount64() | 0x80000000;
#else
    g_ssrc = 0x80000000;
#endif

    /* ---- PTP clock ---- */
    if (g_cfg.ptp.enabled) {
        g_ptp = ptp_init(g_cfg.ptp.interface_ip, g_cfg.ptp.domain);
        g_clock = clock_create(g_ptp, g_cfg.control.offset_ms);
        log_printf(LOG_INFO, "PTP clock: offset_ms=%d", g_cfg.control.offset_ms);
    } else {
        g_clock = clock_create(0, g_cfg.control.offset_ms);
        log_printf(LOG_WARN, "PTP disabled: using local clock only");
    }

    /* ---- Audio devices ---- */
    g_capture_dev = audio_open_capture(g_cfg.asio.wasapi_device_id,
                                        g_cfg.audio.sample_rate,
                                        g_cfg.audio.channels,
                                        g_cfg.audio.bit_depth,
                                        g_cfg.audio.ring_buffer_frames);
    g_playback_dev = audio_open_playback(g_cfg.asio.wasapi_device_id,
                                          g_cfg.audio.sample_rate,
                                          g_cfg.audio.channels,
                                          g_cfg.audio.bit_depth,
                                          g_cfg.audio.ring_buffer_frames);
    if (g_capture_dev) audio_start(g_capture_dev);
    if (g_playback_dev) audio_start(g_playback_dev);

    /* ---- RTP/RTCP sockets ---- */
    g_rtp_sock = net_udp_create(g_cfg.network.interface_ip, g_cfg.network.rtp_port,
                                 g_cfg.network.multicast_group, g_cfg.network.ttl,
                                 g_cfg.network.rx_buffer_size, g_cfg.network.tx_buffer_size);
    if (g_cfg.network.enable_rtcp) {
        g_rtcp_sock = net_udp_create(g_cfg.network.interface_ip, g_cfg.network.rtcp_port,
                                      g_cfg.network.multicast_group, g_cfg.network.ttl,
                                      64 * 1024, 64 * 1024);
    }

    /* ---- Control plane (Dante-like) ---- */
    g_control = control_init(g_cfg.control.device_name, g_cfg.control.domain_name);

    /* ---- TCP control channel (ROUTE_ADD / SUBSCRIBE / LIST over port 8700) ---- */
    control_tcp_start(g_control, 8700);

    /* ---- Discovery ---- */
    g_discovery = discovery_init(g_cfg.control.device_name, g_cfg.control.domain_name,
                                  g_cfg.network.rtp_port, 8700);

    /* ---- Start threads ---- */
#if defined(_WIN32)
    HANDLE threads[4];
    DWORD tid;

    SetConsoleCtrlHandler(ctrl_handler, TRUE);

    threads[0] = CreateThread(0, 0, capture_bridge_thread, 0, 0, &tid);
    threads[1] = CreateThread(0, 0, rtp_tx_thread, 0, 0, &tid);
    threads[2] = CreateThread(0, 0, rtp_rx_thread, 0, 0, &tid);
    threads[3] = CreateThread(0, 0, playback_thread, 0, 0, &tid);
#else
    /* pthreads variant would go here for non-Windows */
#endif

    log_printf(LOG_INFO, "Daemon started. Press Ctrl-C to stop.");

    /* ---- Main loop ---- */
    while (g_running) {
#if defined(_WIN32)
        Sleep(250);
#else
        struct timespec ts = {0, 250000000L};
        nanosleep(&ts, 0);
#endif

        /* Periodic control dump */
        static int ticks = 0;
        ticks++;
        if (ticks % 20 == 0) { /* every ~5 seconds */
            control_dump_routes(g_control);
        }
    }

    /* ---- Shutdown ---- */
    log_printf(LOG_INFO, "Shutting down...");
    g_running = 0;

#if defined(_WIN32)
    for (int i = 0; i < 4; i++) {
        if (threads[i]) WaitForSingleObject(threads[i], 5000);
        if (threads[i]) CloseHandle(threads[i]);
    }
#endif

    if (g_capture_dev) audio_stop(g_capture_dev);
    if (g_playback_dev) audio_stop(g_playback_dev);

    if (g_rtp_sock) net_close(g_rtp_sock);
    if (g_rtcp_sock) net_close(g_rtcp_sock);
    net_cleanup();

    if (g_tx_ring) rb_destroy(g_tx_ring);
    if (g_rx_ring) rb_destroy(g_rx_ring);
    if (g_capture_dev) audio_close(g_capture_dev);
    if (g_playback_dev) audio_close(g_playback_dev);
    if (g_ptp) ptp_shutdown(g_ptp);
    if (g_clock) clock_destroy(g_clock);
    if (g_discovery) discovery_shutdown(g_discovery);
    control_tcp_stop();
    if (g_control) control_shutdown(g_control);

    log_shutdown();
    log_printf(LOG_INFO, "Daemon stopped.");

    return 0;
}
