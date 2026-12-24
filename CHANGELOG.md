# Changelog

## [Unreleased]

### Fixed
- **RTP transmit dropping half the audio samples** (`src/main.c`): `rb_read()` returns frame counts but `rtp_payload_from_samples()` expects sample counts. The transmit thread now multiplies by `g_cfg.audio.channels` so full stereo frames are encoded into each RTP packet.
- **Capture bridge buffer overflow** (`src/main.c`): `audio_capture_read()` / `rb_read()` count frames, but `capture_bridge_thread` passed `sample_count` (= frames × channels) as the frame count, writing `channels`× too many int32 samples into the stack buffer. Now passes `frame_count` (frames).
- **cJSON `ParseObject` key ownership** (`vendor/cjson/cJSON.c`): nested object keys were copied to the parent item instead of transferred to the child, scrambling nested JSON objects and breaking config save/load roundtrip. Fixed ownership transfer: `new_item->string = name_item->valuestring; name_item->valuestring = 0;`
- **Ring buffer overrun/underrun counters** (`src/ring_buffer.c`): `rb_write` now drops oldest frames on overrun (keeping buffer full) instead of discarding new data; `rb_read` counts underrun only when `available == 0` (not on partial short read).
- **main.c capture bridge crash when WASAPI unavailable**: `read == -1` cast to `size_t` produced a huge frame count; now `read <= 0` guarded as `int`.

### Added
- End-to-end test: two daemon instances on the same multicast group, both receiving ~1000 RTP packets with mDNS-SD peer discovery verified.
- Full gcc-based build (no cmake required) for all 7 test executables + daemon.

### Changed
- README updated to reflect MVP status (compiled, 44/44 tests passing, gcc build instructions).
- `.gitignore` expanded to cover test artifacts, IDE files, Rust leftovers.
- Added `docs/build.md` and `docs/api.md`.

## [0.1.0-mvp] — 2026-12-24

### Added
- Initial C port of AES67 daemon (from Rust prototype).
- AES67 RTP/RTCP stack: L24/48000/2 payload, multicast 239.69.x.x, ports 5004/5005.
- PTPv2 ordinary clock slave mode (Sync/Follow-Up/Delay_Req/Delay_Resp, ports 319/320).
- Negative-latency presentation scheduler (`offset_ms` on PTP timestamp).
- WASAPI capture/playback with lock-free ring buffer bridge.
- mDNS-SD discovery on 224.0.0.251:5353 with SDP announce/browse.
- Dante-like control plane: naming, routing table, subscription state.
- TCP control channel on port 8700 (ROUTE_ADD/REMOVE, SUBSCRIBE/UNSUBSCRIBE, LIST, QUIT, HELP).
- JSON configuration via vendored cJSON (MIT).
- Unit test suite: config, ring buffer, RTP, RTCP, clock, control TCP, discovery.
- CMake build (`CMakeLists.txt`).
- Example configuration (`aes67-daemon.example.json`).
- Design document (`docs/design-aes67-dante-like.md`).