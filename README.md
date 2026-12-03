# cadb

Lightweight C11 client library for talking directly to `adbd` over TCP.

`cadb` is designed for embedding into mobile apps, TV/set-top utilities, CLI tools, and cross-platform C/FFI projects without pulling in a full host-side `adb` server or heavy C++ dependencies.

## Features

- **Pure C11, zero external dependencies**: The core library (`libcadb`) depends only on the C11 standard library (plus POSIX sockets when `CADB_WITH_POSIX_NET=ON`).
- **Clean C ABI & FFI-friendly API**: Public headers live under `include/cadb/` with strict `cadb_` / `CADB_` symbol prefixing, opaque handles, fixed-width types, no `exit()`/`abort()`, and no hardcoded `stdout`/`stderr` logging.
- **Direct TCP ADB protocol**:
  - 24-byte little-endian ADB packet header encode/decode/validation.
  - `CNXN` handshake with `max_payload` and peer banner negotiation.
  - Callback-based `AUTH` (`TOKEN` / `SIGNATURE` / `RSAPUBLICKEY`) — private keys and RSA crypto stay outside the library.
  - Optional `STLS` upgrade hook via `cadb_net_ops_t.start_tls`.
  - Serialized ADB streams (`OPEN` / `OKAY` / `WRTE` / `CLSE`), arbitrary-sized `cadb_stream_read()`, and one-shot `cadb_exec()`. A session permits one active stream; callers must serialize access.
  - Shell v2 (`shell,v2:`) via `cadb_exec_shell_v2()`: separate stdout/stderr capture and the remote exit code. Task helpers (`install` / `query` / `key` / `text` / `exec`) use it and report a nonzero exit as `CADB_ERR_COMMAND_FAILED` (install maps it to `CADB_ERR_INSTALL`).
- **Timeout & thread-safe cancellation**: Built-in POSIX TCP backend (`poll` + non-blocking `connect`/I/O) with per-operation deadlines and thread-safe `cadb_cancel_t` tokens. Its host input must be a numeric IPv4/IPv6 address so DNS cannot outlive the deadline; custom transports can provide bounded hostname resolution.
- **Pluggable transport**: Inject custom `cadb_net_ops_t` for TLS wrappers, platform socket stacks (iOS Network.framework / Android Java sockets / Winsock), or deterministic unit-test mocks. Custom callbacks must honor per-call timeouts and cancellation, permit partial I/O with accurate byte counts, and serialize access to each handle; cadb rejects zero-progress and out-of-range counts.
- **SYNC & high-level helpers**:
  - `cadb_sync`: Chunked file push (`<= 65536` bytes per `DATA` packet) with progress callback, cancellation, and best-effort remote cleanup on failure.
  - `cadb_task`: Synchronous helpers for APK install (`SYNC` push + `pm install -r`), device info query (`getprop`), key events, text input, and shell command execution. APK progress callbacks include the task ID; install output reports stored bytes and whether output was truncated.
  - `cadb_discovery`: Lightweight IPv4 subnet TCP port probing (`CADB_DEFAULT_PORT` = `5555`).

## What `cadb` Does NOT Do

To keep the library small, auditable, and MIT-pure, `cadb` intentionally excludes:

- **No host-side `adb` server / daemon**: Does not implement the `localhost:5037` smart-socket server, USB device tracking, or `adb start-server` management.
- **No USB transport**: Only TCP (or caller-supplied `cadb_net_ops_t` stream transports) is supported; no `libusb` / WinUSB / IOKit USB code.
- **No built-in RSA crypto, key storage, or TLS/SPAKE2 pairing**: Private key storage and signing are delegated to `cadb_auth_provider_t` callbacks; pairing and identity storage belong to the caller (e.g., iOS Keychain/SecKey or Android Keystore). A custom transport can provide an already-TLS-connected handle for wireless debugging, or implement the optional STLS upgrade hook; that hook is responsible for TLS handshake and peer validation.
- **No mDNS / Bonjour / NSD**: Service discovery via `_adb-tls-connect._tcp` or `_adb-tls-pairing._tcp` should be handled by platform APIs (`NWBrowser`, `NsdManager`, Avahi, etc.).
- **No `SYNC` `pull` / `stat` / `list` yet**: Current `cadb_sync` focuses on pushing files (`SEND`/`DATA`/`DONE`) and removing temporary remote files.
- **No built-in Winsock2 backend yet**: Built-in networking targets POSIX (`macOS`, `Linux`, `Android`, `iOS`); Windows consumers can plug in a `cadb_net_ops_t` implementation.

## Directory Layout

```text
cadb/
├── CMakeLists.txt
├── LICENSE                     # MIT License
├── README.md
├── cmake/
│   ├── cadb.pc.in
│   └── cadbConfig.cmake.in
├── include/cadb/               # Public C11 headers (C++ & FFI compatible)
│   ├── cadb.h                  # Umbrella header
│   ├── adb.h                   # Framing, CNXN/AUTH/STLS handshake, streams, exec
│   ├── discovery.h             # IPv4 range TCP probing
│   ├── export.h                # Shared/static symbol visibility macros
│   ├── net.h                   # Transport abstraction & POSIX backend hook
│   ├── sync.h                  # SYNC file transfer
│   ├── task.h                  # APK install, device query, key/text helpers
│   ├── types.h                 # Error codes, structs, cadb_cancel_t
│   └── version.h               # Version macros & accessors
├── src/                        # Internal implementation (never installed)
├── examples/
│   ├── minimal_connect.c       # Zero-dependency quickstart sample
│   └── adb_cli.c               # Optional OpenSSL sample for ~/.android/adbkey
└── tests/                      # CTest unit & protocol mock test suite
```

## Building & Testing

Requirements: C11 compiler (`clang`, `gcc`, or `msvc`) and CMake `>= 3.16`.
Optional: `OpenSSL::Crypto` (`libcrypto`) if you want to build the `cadb_cli` real-device sample.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

On macOS with Homebrew OpenSSL 3 (for `cadb_cli`):

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="$(brew --prefix openssl@3)"
cmake --build build
ctest --test-dir build --output-on-failure
```

### CMake Options

| Option | Default (Top-Level / Subproject) | Description |
| --- | --- | --- |
| `BUILD_SHARED_LIBS` | `OFF` | Build shared library (`libcadb.so` / `.dylib` / `.dll`) instead of static |
| `CADB_BUILD_TESTS` | `ON` / `OFF` | Build unit tests under `tests/` |
| `CADB_BUILD_EXAMPLES` | `ON` / `OFF` | Build sample binaries under `examples/` |
| `CADB_ENABLE_INSTALL` | `ON` / `OFF` | Enable `cmake --install` rules, `cadbConfig.cmake`, and `cadb.pc` |
| `CADB_WITH_POSIX_NET` | `ON` (non-Windows) / `OFF` (Windows) | Compile the built-in POSIX TCP transport |
| `CADB_STRICT_WARNINGS` | `ON` / `OFF` | Enable `-Wall -Wextra -Wpedantic -Wshadow -Wconversion` (or `/W4`) |
| `CADB_ENABLE_SANITIZERS` | `OFF` | Instrument cadb and its tests/examples with AddressSanitizer and UndefinedBehaviorSanitizer (GCC/Clang only) |

### Address and Undefined Behavior Sanitizer Checks

On GCC or Clang toolchains, enable both sanitizers for the library and test executables:

```sh
cmake -S . -B build-sanitize \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCADB_BUILD_TESTS=ON \
  -DCADB_BUILD_EXAMPLES=OFF \
  -DCADB_ENABLE_SANITIZERS=ON
cmake --build build-sanitize --parallel
ctest --test-dir build-sanitize --output-on-failure
```

Sanitizer instrumentation is opt-in and does not affect normal or downstream builds unless explicitly enabled.

## Integrating into Downstream Projects

### Option 1: `add_subdirectory` or `FetchContent`

When included as a subproject, tests, examples, and install rules default to `OFF`.

```cmake
include(FetchContent)
FetchContent_Declare(
    cadb
    GIT_REPOSITORY https://github.com/weenas/cadb.git
    # Replace with a reviewed immutable release tag or full commit SHA.
    GIT_TAG        <reviewed-tag-or-commit-sha>
)
FetchContent_MakeAvailable(cadb)

target_link_libraries(your_target PRIVATE cadb::cadb)
```

### Option 2: System Install + `find_package`

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
sudo cmake --install build
```

Then in your `CMakeLists.txt`:

```cmake
find_package(cadb REQUIRED)
target_link_libraries(your_target PRIVATE cadb::cadb)
```

Before 1.0, source and binary compatibility are not guaranteed. Downstream apps
should pin an immutable release tag or full commit SHA and update deliberately;
do not track the moving `main` branch.

Remote paths passed to SYNC push/remove and APK install must be absolute, contain
only ASCII letters, digits, `/`, `_`, `-`, and `.`, and contain no empty, `.` or
`..` path segments.

## Quickstart Samples

### 1. Minimal Zero-Dependency Sample (`examples/minimal_connect.c`)

Connects to an unauthenticated `adbd` TCP endpoint (for example an emulator or `ro.adb.secure=0` target) and runs a shell command:

```sh
./build/examples/cadb_minimal_connect 127.0.0.1 5555 "uname -a"
```

### 2. Real-Device CLI Sample with RSA AUTH (`examples/adb_cli.c`)

Uses `OpenSSL::Crypto` to read `$CADB_KEY` or `~/.android/adbkey` (2048-bit RSA PEM) and talk to real Android / Android TV devices:

```sh
# Print SHA-256 fingerprint of your ADB public key
./build/examples/cadb_cli --key-check

# Query device properties
./build/examples/cadb_cli 192.168.1.80 5555 info

# Run a shell command (shell v2: stdout on stdout, stderr on stderr,
# remote exit code printed and returned as the process exit code)
./build/examples/cadb_cli 192.168.1.80 5555 shell "getprop ro.product.model"

# Push a file via SYNC
./build/examples/cadb_cli 192.168.1.80 5555 push ./app.apk /data/local/tmp/app.apk

# Push + install an APK (and clean up the remote temp file)
./build/examples/cadb_cli 192.168.1.80 5555 install ./app.apk
```

> **Note on ADB AUTH signing**: In the classic ADB protocol, the `AUTH_TOKEN` payload sent by `adbd` is already a 20-byte SHA-1 digest. Your `cadb_sign_fn` callback must sign it directly as PKCS#1 v1.5 `DigestInfo(SHA-1)` (for example via OpenSSL `EVP_PKEY_sign` with `EVP_sha1()`, **not** `EVP_DigestSign`, which would hash the challenge a second time).

### Minimal Code Snippet

```c
#include <cadb/cadb.h>
#include <stdio.h>

int main(void) {
    cadb_net_t *net = NULL;
    cadb_t *adb = NULL;
    cadb_socket_t sock = CADB_INVALID_SOCKET;

    cadb_net_config_t net_cfg = { .default_timeout_ms = 5000 };
    if (cadb_net_create(&net_cfg, &net) != CADB_OK) return 1;

    cadb_endpoint_t ep = { .host = "127.0.0.1", .port = CADB_DEFAULT_PORT };
    if (cadb_net_connect(net, &ep, 5000, NULL, &sock) != CADB_OK) goto cleanup;

    cadb_config_t cfg = {
        .net = net,
        .socket_handle = sock,
        .timeout_ms = 5000,
        /* .auth = { .context = ctx, .sign = my_sign, .get_public_key = my_pubkey }, */
    };
    if (cadb_create(&cfg, &adb) != CADB_OK || cadb_connect(adb, NULL) != CADB_OK) {
        goto cleanup;
    }

    uint8_t out[4096];
    size_t out_len = 0;
    if (cadb_exec(adb, "shell:getprop ro.product.model", out, sizeof(out) - 1, &out_len, NULL) == CADB_OK) {
        out[out_len] = '\0';
        printf("%s", (const char *)out);
    }

cleanup:
    cadb_destroy(adb);
    if (sock != CADB_INVALID_SOCKET) cadb_net_close(net, sock);
    cadb_net_destroy(net);
    return 0;
}
```

## License

`cadb` is released under the [MIT License](LICENSE).
