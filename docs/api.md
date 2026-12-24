# API reference — aes67-daemon

C11 API for all modules. Ring buffer works in **frames** (each frame = `channels` interleaved `int32` samples). RTP payload conversion works in **samples**.

## Core types

### `config_t` — `src/config.h`

Top-level configuration struct with sections: `network`, `audio`, `ptp`, `asio`, `logging`, `control`.

Key fields:
- `network.multicast_group` (char[16], default `"239.69.1.1"`)
- `network.rtp_port` (uint16_t, default `5004`)
- `network.rtcp_port` (uint16_t, default `5005`)
- `network.ttl` (uint8_t, default `32`)
- `audio.sample_rate` (uint32_t, default `48000`)
- `audio.bit_depth` (uint16_t, default `24`)
- `audio.channels` (uint16_t, default `2`)
- `audio.samples_per_packet` (size_t, default `48`)
- `audio.ring_buffer_frames` (size_t, default `96000`)
- `control.offset_ms` (int, default `-5`)
- `control.device_name` (char[256])
- `control.domain_name` (char[256])

### `ring_buffer_t` — `src/ring_buffer.h`

Lock-free SPSC ring buffer for interleaved i32 frames, backed by C11 atomics.

| Function | Description |
|----------|-------------|
| `rb_create(capacity_frames, channels)` | Allocate and initialize ring buffer |
| `rb_destroy(rb)` | Free ring buffer |
| `rb_write(rb, frames, frame_count)` | Write frames (overwrites oldest on overrun). Returns frames written. |
| `rb_read(rb, frames, frame_count)` | Read frames (zero-pads on underrun). Returns frames read. Counts underrun only when `available == 0`. |
| `rb_available_read(rb)` | Frames available for reading |
| `rb_available_write(rb)` | Frames available for writing |
| `rb_try_write_exact(rb, frames, n)` | Write exactly n frames, fail if not enough space |
| `rb_try_read_exact(rb, frames, n)` | Read exactly n frames, fail if not enough data |
| `rb_clear(rb)` | Reset indices and count |
| `rb_overruns(rb)` / `rb_underruns(rb)` | Stat counters |
| `rb_fill_ratio(rb)` | Fill ratio (0.0–1.0) |
| `rb_latency_ms(rb, sample_rate)` | Read latency in ms |

### `audio_device_t` — `src/audio.h`

Opaque WASAPI audio device handle.

| Function | Description |
|----------|-------------|
| `audio_open_capture(device_id, rate, ch, depth, buf_frames)` | Open capture device |
| `audio_open_playback(device_id, rate, ch, depth, buf_frames)` | Open playback device |
| `audio_close(dev)` | Close device |
| `audio_start(dev)` | Start stream + callback thread |
| `audio_stop(dev)` | Stop stream |
| `audio_capture_read(dev, frames, frame_count)` | Read captured frames from device ring buffer (frames) |
| `audio_playback_pull(dev, frames, frame_count)` | Write frames into playback device ring buffer (frames) |
| `audio_enumerate_devices(is_capture, names, ids)` | Enumerate WASAPI endpoints |

### `net_socket_t` — `src/net.h`

Opaque Winsock UDP socket.

| Function | Description |
|----------|-------------|
| `net_init()` / `net_cleanup()` | WSAStartup / WSACleanup |
| `net_udp_create(interface_ip, port, group, ttl, rx_buf, tx_buf)` | Create UDP multicast socket, join group |
| `net_send(sock, data, len, dest, dest_len)` | Sendto |
| `net_recv(sock, buf, len, src, src_len, timeout_ms)` | Recvfrom with timeout |
| `net_close(sock)` | Close socket |
| `net_addr_from_string(ip_str, port, addr, addr_len)` | Parse ip:port into sockaddr_in |

## AES67 stack

### RTP — `src/rtp.h`

| Function | Description |
|----------|-------------|
| `rtp_header_create(pt, marker, seq, ts, ssrc)` | Create header struct |
| `rtp_header_encode(h, out)` | Encode 12-byte header (network byte order) |
| `rtp_header_decode(in, len, h)` | Decode 12 bytes into header |
| `rtp_packet_encode(pkt, out, out_len)` | Encode header + payload into packet buffer |
| `rtp_packet_decode(in, len, pkt)` | Decode packet, mallocs payload (free with `rtp_packet_free`) |
| `rtp_packet_free(pkt)` | Free decoded packet payload |
| `rtp_payload_from_samples(samples, frame_count, out, out_len)` | Interleaved i32 → 24-bit BE payload (3 bytes/sample). `frame_count` is **samples**. |
| `rtp_samples_from_payload(payload, payload_len, out, out_samples)` | 24-bit BE payload → interleaved i32. Returns **samples** count. |

### RTCP — `src/rtcp.h`

| Function | Description |
|----------|-------------|
| `rtcp_sr_create(ssrc, ntp_ts, rtp_ts, pkt_cnt, octet_cnt)` | Create Sender Report |
| `rtcp_sr_add_report(sr, block)` | Add reception report block |
| `rtcp_sr_encode(sr, out, out_len)` / `rtcp_sr_decode(in, len, sr)` | Encode/decode SR |
| `rtcp_rr_create(ssrc)` / `rtcp_rr_add_report(...)` | Create Receiver Report |
| `rtcp_rr_encode(rr, out, out_len)` / `rtcp_rr_decode(in, len, rr)` | Encode/decode RR |
| `rtcp_sdes_create(ssrc, cname, tool)` | Create SDES with CNAME/TOOL chunks |
| `rtcp_sdes_encode(sdes, out, out_len)` | Encode SDES |
| `rtcp_bye_create(ssrc, reason)` / `rtcp_bye_encode(...)` | Create/encode BYE |
| `rtcp_sr_free` / `rtcp_rr_free` / `rtcp_sdes_free` / `rtcp_bye_free` | Free allocated structs |
| `ntp_now()` | Current NTP timestamp (64-bit) |
| `ntp_to_seconds(ntp)` | Convert NTP to double seconds |
| `rtcp_interval(members, senders, we_sent, avg_size, bandwidth)` | RTCP transmission interval (RFC 3550) |

## PTPv2 — `src/ptp.h`

| Function | Description |
|----------|-------------|
| `ptp_init(interface_ip, domain)` | Initialize ordinary clock (slave mode) |
| `ptp_shutdown(ptp)` | Shutdown clock |
| `ptp_now_ns(ptp)` | Current disciplined time (ns, local timebase) |
| `ptp_handle_event(ptp, data, len)` | Process incoming Sync/Follow-Up/Delay_Resp |
| `ptp_send_sync(ptp, socket)` | Send Sync (master mode, port 319) |
| `ptp_send_follow_up(ptp, socket, seq, origin_ns)` | Send Follow-Up (master mode, port 320) |
| `ptp_send_delay_req(ptp, socket)` | Send Delay_Req (slave mode, port 319) |
| `ptp_start_slave(ptp, interface_ip)` | Start slave: join multicast 224.0.0.107, RX/TX threads |
| `ptp_stop_slave(ptp)` | Stop slave |
| `ptp_is_synchronized(ptp)` | Is clock locked to master |
| `ptp_get_offset_ns(ptp)` / `ptp_get_delay_ns(ptp)` | Current offset/delay from master |
| `ptp_set_master(ptp, is_master)` | Set master mode |

## Presentation clock — `src/clock.h`

| Function | Description |
|----------|-------------|
| `clock_create(ptp, offset_ms)` | Create presentation clock bound to PTP |
| `clock_destroy(clk)` | Destroy clock |
| `clock_scheduled_time(clk, packet_ptp_ts_ns)` | `packet_ts + offset_ms` (offset may be negative) |
| `clock_now_ns(clk)` | Current PTP time (refreshes lock state) |
| `clock_is_due(clk, scheduled_ns)` | `now >= scheduled` ? 1 : 0 |
| `clock_set_offset_ms(clk, ms)` / `clock_get_offset_ms(clk)` | Get/set negative-latency offset |
| `clock_is_locked(clk)` | PTP lock state |
| `clock_mark_underrun(clk)` | Increment underrun counter |
| `clock_observe_jitter(clk, deviation_ns)` | Track jitter (>1 ms threshold) |

## Discovery (mDNS-SD) — `src/discovery.h`

| Function | Description |
|----------|-------------|
| `discovery_init(instance_name, domain, rtp_port, control_port)` | Initialize discovery |
| `discovery_shutdown(d)` | Shutdown |
| `discovery_announce(d)` | Announce service via mDNS multicast |
| `discovery_browse(d, cb, user_data)` | Start browse thread; `cb(name, domain, sdp, user_data)` called on peer |
| `discovery_generate_sdp(rtp_port, multicast_group)` | Generate SDP string (caller frees) |
| `discovery_parse_sdp(sdp, group_out, group_len, port_out)` | Parse SDP for group and port |

## Control plane — `src/control.h`

Dante-like control plane: naming, routing table, subscription state.

| Function | Description |
|----------|-------------|
| `control_init(device_name, domain_name)` | Initialize control plane |
| `control_shutdown(c)` | Shutdown |
| `control_route_add(c, src, src_ch, dst, dst_ch)` | Add route (rejects duplicates) |
| `control_route_remove(c, src, dst)` | Remove route |
| `control_subscribe(c, src, group, port)` | Subscribe to remote source |
| `control_unsubscribe(c, src)` | Unsubscribe |
| `control_route_exists(c, src, dst)` | Check route exists |
| `control_route_count(c)` / `control_route_at(c, i)` | Route iteration |
| `control_subscription_count(c)` / `control_subscription_at(c, i)` | Subscription iteration |
| `control_dump_routes(c)` | Log routing table and subscriptions |

## TCP control channel — `src/control_tcp.h`

| Function | Description |
|----------|-------------|
| `control_tcp_start(c, port)` | Start TCP listener on port (default 8700) |
| `control_tcp_stop()` | Stop listener |

Supported commands (text, CRLF-terminated):
- `ROUTE_ADD <src> <src_ch> <dst> <dst_ch>`
- `ROUTE_REMOVE <src> <dst>`
- `SUBSCRIBE <src> <multicast_group> <rtp_port>`
- `UNSUBSCRIBE <src>`
- `LIST`
- `HELP`
- `QUIT` / `EXIT`

Responses are `OK ...` or `ERR ...` lines.

## Logging — `src/log.h`

| Function | Description |
|----------|-------------|
| `log_init(file_path, level)` | Initialize console + optional file sink |
| `log_printf(level, fmt, ...)` | printf-style log (levels: ERROR, WARN, INFO, DEBUG) |
| `log_shutdown()` | Close file sink |

Thread-safe via critical section on Windows.

## Build

See `docs/build.md`. CMake (`CMakeLists.txt`) or direct gcc with MinGW-w64. Link against `ws2_32 iphlpapi ole32 uuid ksuser propsys`.