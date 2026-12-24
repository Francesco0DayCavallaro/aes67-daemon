# Contributing

Welcome. This project is an AES67 daemon in C with a Dante-like control plane for Windows.

## How to contribute

1. Fork the repository
2. Create a branch for your change (`git checkout -b feature/description`)
3. Make changes following the existing C11 coding style
4. Add or update unit tests in `tests/`
5. Open a pull request describing what changed and why

## Coding conventions

- Language: C11
- Build: CMake 3.20+
- Target platform: Windows 10/11 64-bit (MSVC or MinGW-w64)
- Dependencies: cJSON only (vendored), Winsock2, Windows SDK (WASAPI)
- Comments in English, variables and functions in English
- Do not use C++ constructs in `.c` files
- Use `_Atomic` for structures shared between threads (e.g. ring buffer)

## Reporting issues

Open an issue describing:
- Operating system version and toolchain used
- Steps to reproduce the problem
- Expected vs observed behavior
- Log output if available

## Tests

Before opening a pull request, run the test suite:

```cmd
ctest --test-dir build --config Debug
```

All tests must pass.
