# Build instructions — aes67-daemon

The daemon can be built either with **CMake** (preferred) or directly with **gcc** (MinGW-w64) when cmake is not available.

## Prerequisites

- Windows 10/11 64-bit
- MSVC 19.30+ (Visual Studio 2019/2022) **or** MinGW-w64
- Windows SDK (WASAPI, Winsock2, IPHLPAPI)
- CMake 3.20+ (for CMake build only)
- cJSON is vendored under `vendor/cjson/` — no external download needed

## Option 1: CMake build (recommended)

```cmd
cmake -S . -B build -A x64
cmake --build build --config Release
```

Output: `build\Release\aes67-daemon.exe`

Run tests:
```cmd
ctest --test-dir build --config Debug
```

## Option 2: Direct gcc build (MinGW-w64, no cmake)

From the project root:

```cmd
set CFLAGS=-Wall -Wextra -std=c11 -D_CRT_SECURE_NO_WARNINGS -Isrc -Ivendor/cjson

:: Build the daemon
gcc %CFLAGS% ^
  src/main.c src/config.c src/log.c src/ring_buffer.c src/audio.c ^
  src/rtp.c src/rtcp.c src/net.c src/ptp.c src/clock.c ^
  src/discovery.c src/control.c src/control_tcp.c ^
  vendor/cjson/cJSON.c ^
  -o build\aes67-daemon.exe ^
  -lws2_32 -liphlpapi -lole32 -luuid -lksuser -lpropsys

:: Build all 7 test executables
gcc %CFLAGS% tests/test_config.c src/config.c src/log.c vendor/cjson/cJSON.c -o build\test_config.exe -lws2_32 -liphlpapi
gcc %CFLAGS% tests/test_ring_buffer.c src/ring_buffer.c -o build\test_ring_buffer.exe
gcc %CFLAGS% tests/test_rtp.c src/rtp.c -o build\test_rtp.exe
gcc %CFLAGS% tests/test_rtcp.c src/rtcp.c -o build\test_rtcp.exe -lws2_32 -liphlpapi
gcc %CFLAGS% tests/test_clock.c src/clock.c src/ptp.c src/log.c -o build\test_clock.exe -lws2_32 -liphlpapi
gcc %CFLAGS% tests/test_control_tcp.c src/control.c src/log.c -o build\test_control_tcp.exe -lws2_32 -liphlpapi
gcc %CFLAGS% tests/test_discovery.c src/log.c -o build\test_discovery.exe -lws2_32 -liphlpapi
```

Run each test executable from `build\` — all 44 tests should pass.

## Linker libraries

| Library | Purpose |
|---------|---------|
| `ws2_32` | Winsock2 networking |
| `iphlpapi` | IP helper API (multicast, interfaces) |
| `ole32` | COM (WASAPI) |
| `uuid` | COM GUID creation |
| `ksuser` | Kernel streaming (WASAPI) |
| `propsys` | Property store (WASAPI endpoint names) |

## Notes

- The daemon handles missing/invalid WASAPI devices gracefully (logs and continues, audio threads idle). On some VMs WASAPI shared-mode init fails with `0x88890008` (`AUDCLNT_E_DEVICE_INVALIDATED`) — this is environmental, not a code defect.
- `SO_REUSEADDR` is set on multicast sockets (net.c), allowing two daemon instances to share RTP port 5004 on the same machine.
- Compiler warnings are expected for unused static helpers and MinGW-specific `#pragma comment` directives — they are harmless and gcc builds clean with no errors.