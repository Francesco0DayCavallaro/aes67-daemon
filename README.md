# AES67 Dante-like Daemon (C)

Open-source daemon in C for Windows that transports audio over IP according to the **AES67** standard (RTP/RTCP multicast) with an integrated **Dante-like** control plane (device discovery, naming, routing, subscription) and **configurable negative latency**.

## Status

**MVP complete** — code written, compiled with MinGW-w64 gcc, full unit test suite **44/44 passing**, end-to-end verified with two daemon instances exchanging AES67 audio over multicast with mDNS-SD peer discovery.

## Features

- **AES67**: RTP payload L24/48kHz/2, multicast 239.69.x.x, RTP port 5004, RTCP port 5005
- **Dante-like control plane**: device name, domain, routing table (source → destination), subscription state
- **Discovery**: mDNS-SD on 224.0.0.251:5353 with announce and browse, descriptive SDP
- **Synchronization**: PTPv2 (IEEE 1588) ordinary clock slave mode, ports 319/320, multicast 224.0.0.107
- **Negative latency**: `t_playback = packet_PTP_timestamp + offset_ms`, offset configurable even negative
- **Audio**: WASAPI capture/playback in shared mode, 32-bit float format, conversion to/from interleaved i32
- **Network**: Winsock2 UDP multicast, interface binding, configurable TTL, socket buffers, `SO_REUSEADDR`
- **Remote control**: TCP channel on port 8700 with text commands (`ROUTE_ADD`, `ROUTE_REMOVE`, `SUBSCRIBE`, `UNSUBSCRIBE`, `LIST`, `QUIT`, `HELP`)
- **Configuration**: JSON file with all sections (network, audio, PTP, ASIO/WASAPI, logging, control)
- **Build**: CMake 3.20+ (`CMakeLists.txt`) or direct gcc invocation (no cmake required), C11, vendored cJSON (single file, MIT)
- **Tests**: unit test suite — config, ring buffer, RTP, RTCP, clock, control TCP, discovery — **44/44 passing**

## Architecture

```
aes67-daemon/
├── src/
│   ├── main.c          Daemon lifecycle, thread orchestration, shutdown
│   ├── config.c/h      JSON configuration load/save
│   ├── log.c/h         Structured logging to console + file
│   ├── ring_buffer.c/h Lock-free SPSC ring buffer (interleaved i32, C11 atomics)
│   ├── audio.c/h       WASAPI I/O (capture/playback) + bridge to ring buffers
│   ├── net.c/h         Winsock2 UDP multicast (RTP/RTCP/mDNS/PTP)
│   ├── rtp.c/h         AES67 RTP packets (payload L24/48kHz/2)
│   ├── rtcp.c/h        RTCP SR/RR/SDES, RFC 3550 interval, NTP conversion
│   ├── ptp.c/h         PTPv2 clock (ordinary clock, slave mode)
│   ├── clock.c/h       Presentation scheduler with negative latency
│   ├── discovery.c/h   mDNS-SD announce/browse + SDP generate/parse
│   ├── control.c/h     Dante-like control plane: naming, routing, subscription
│   └── control_tcp.c/h TCP control channel (port 8700)
├── vendor/cjson/       Vendored JSON parser (single file, MIT)
├── tests/              Unit tests (7 executables, 44 tests total)
├── CMakeLists.txt      CMake build
├── aes67-daemon.example.json  Example configuration file
├── README.md
├── LICENSE
├── CONTRIBUTING.md
├── CHANGELOG.md
└── docs/
    ├── design-aes67-dante-like.md
    ├── build.md
    └── api.md
```

## Build

### With CMake (preferred)

```cmd
cmake -S . -B build -A x64
cmake --build build --config Release
```

Output: `build\Release\aes67-daemon.exe`

### With gcc directly (no cmake needed)

From the project root, using MinGW-w64 gcc:

```cmd
set CFLAGS=-Wall -Wextra -std=c11 -D_CRT_SECURE_NO_WARNINGS -Isrc -Ivendor/cjson

gcc %CFLAGS% src/main.c src/config.c src/log.c src/ring_buffer.c src/audio.c src/rtp.c src/rtcp.c src/net.c src/ptp.c src/clock.c src/discovery.c src/control.c src/control_tcp.c vendor/cjson/cJSON.c -o build\aes67-daemon.exe -lws2_32 -liphlpapi -lole32 -luuid -lksuser -lpropsys
```

### Run tests

```cmd
for %t in (test_clock test_ring_buffer test_rtp test_rtcp test_discovery test_config test_control_tcp) do @build\%t.exe
```

All 7 test executables pass (44 tests total).

## Configuration

Example file: `aes67-daemon.example.json`

```json
{
  "network": {
    "multicast_group": "239.69.1.1",
    "rtp_port": 5004,
    "rtcp_port": 5005,
    "interface_ip": "0.0.0.0",
    "ttl": 32,
    "rx_buffer_size": 4194304,
    "tx_buffer_size": 4194304,
    "enable_rtcp": true
  },
  "audio": {
    "sample_rate": 48000,
    "bit_depth": 24,
    "channels": 2,
    "samples_per_packet": 48,
    "ring_buffer_frames": 96000,
    "target_latency_ms": 5
  },
  "ptp": {
    "enabled": true,
    "domain": 0,
    "announce_interval": 1,
    "sync_interval": 0,
    "delay_req_interval": 0,
    "priority1": 128,
    "priority2": 128,
    "interface_ip": "0.0.0.0",
    "ptp_event_port": 319,
    "ptp_general_port": 320
  },
  "asio": {
    "use_asio": false,
    "driver_name": null,
    "wasapi_device_id": null,
    "buffer_size": 256
  },
  "logging": {
    "level": "info",
    "file_path": null,
    "max_file_size_mb": 10,
    "max_files": 5
  },
  "control": {
    "device_name": "aes67-device",
    "domain_name": "Default",
    "offset_ms": -5
  }
}
```

### Key parameters

| Parameter | Default | Description |
|-----------|---------|-------------|
| `control.offset_ms` | -5 | Latency offset (ms). Negative = anticipates playback relative to PTP clock |
| `audio.samples_per_packet` | 48 | Samples per RTP packet (48 = 1 ms @ 48kHz) |
| `audio.target_latency_ms` | 5 | Target latency in ms |
| `network.multicast_group` | 239.69.1.1 | AES67 multicast group |
| `network.rtp_port` | 5004 | UDP RTP port |
| `network.rtcp_port` | 5005 | UDP RTCP port |
| `ptp.enabled` | true | Enable PTPv2 synchronization |

## Usage

```cmd
aes67-daemon.exe --config aes67-daemon.example.json
```

Options:
- `--config <path>` — path to JSON configuration file
- `--help` — show help

The daemon runs until `Ctrl-C` is pressed.

## Negative latency

The parameter `control.offset_ms` controls playback advance/delay relative to each packet's PTP timestamp:

```
t_playback = packet_PTP_timestamp + offset_ms
```

- `offset_ms < 0`: early playback (negative latency). Risk of underrun if too aggressive.
- `offset_ms = 0`: playback at nominal PTP time.
- `offset_ms > 0`: delayed playback (safety buffer).

Typical values: -5 ms to +10 ms.

## Dante-like control plane

The daemon implements:
- **Naming**: device name and domain (e.g. "Default") announced via mDNS-SD
- **Routing**: source → destination routing table with channel count
- **Subscription**: subscription to remote sources (RTP multicast group join)
- **Discovery**: mDNS-SD on 224.0.0.251:5353 with descriptive SDP
- **TCP control**: text commands on port 8700 to manage routes and subscriptions remotely

Example TCP commands:

```
ROUTE_ADD src1 2 dst1 2
SUBSCRIBE src1 239.69.1.1 5004
LIST
QUIT
```

## Known limitations (MVP)

- WASAPI: basic shared mode implementation; specific device selection to be completed. WASAPI init may fail in VMs (`0x88890008`); daemon handles NULL audio gracefully.
- PTPv2: basic slave-mode implementation; Sync/Follow-Up/Delay_Req/Delay_Resp handshake implemented, to be refined for production.
- ASIO: requires Steinberg ASIO SDK (downloadable separately).
- No web GUI (CLI + config file only).

## License

MIT. See the `LICENSE` file for details.