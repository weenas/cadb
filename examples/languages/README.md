# Language integration samples

These examples call the example-only C facade in `cadb_sample.h`. It queries
`ro.product.model` from an **unauthenticated** ADB TCP endpoint, such as a
local emulator or a test device configured without ADB authentication. They
demonstrate how each language crosses the C ABI; they are not complete app
projects or ready-made language bindings.

For a secured device, implement the application's `cadb_auth_provider_t`
callbacks and transport policy in its native layer. The CLI sample
[`examples/adb_cli.c`](../adb_cli.c) shows RSA AUTH with OpenSSL. Keep private
keys and TLS trust decisions in the host application.

## Build the sample facade

The top-level CMake build compiles `cadb_language_sample` when
`CADB_BUILD_EXAMPLES=ON`:

```sh
cmake -S . -B build-language-samples \
  -DCMAKE_BUILD_TYPE=Release \
  -DCADB_BUILD_EXAMPLES=ON \
  -DCADB_BUILD_TESTS=ON
cmake --build build-language-samples --parallel
ctest --test-dir build-language-samples --output-on-failure
```

The sample uses the built-in POSIX transport. POSIX networking is enabled by
default on macOS, Linux, Android, and iOS. For Python and Dart dynamic loading,
configure with `-DBUILD_SHARED_LIBS=ON`; package both the sample facade and its
`cadb` shared-library dependency where the platform requires it. Static linking
is usually simpler for iOS and Android JNI.

## Samples

| Language / bridge | Example | Integration note |
| --- | --- | --- |
| C++ | [query_model.cpp](cpp/query_model.cpp) | Links to the C facade; cadb's public headers use `extern "C"`. |
| Objective-C | [query_model.m](objc/query_model.m) | Calls the C ABI directly from an Apple native source file. |
| Swift | [QueryModel.swift](swift/QueryModel.swift) | Add `cadb_sample.h` to a bridging header and link the facade. |
| Android JNI / Java | [cadb_jni.c](android/cadb_jni.c), [NativeBridge.java](android/NativeBridge.java) | JNI converts Java strings and forwards to the C facade. |
| Flutter / Dart FFI | [query_model.dart](flutter/query_model.dart) | Uses `dart:ffi` and `package:ffi`; select the library name for the target. |
| React Native | [query_model.ts](react-native/query_model.ts) | JS calls a native module; implement that module on iOS and Android using the C facade. |
| Rust | [query_model.rs](rust/query_model.rs) | Declares the small C ABI function with `extern "C"`. |
| Python | [query_model.py](python/query_model.py) | Uses `ctypes` to load the shared facade. |

### Android JNI wiring

Add cadb as a CMake subdirectory in the Android app's native build and link the
JNI shared library against the static sample facade:

```cmake
add_subdirectory(path/to/cadb cadb)
add_library(cadb_jni SHARED android/cadb_jni.c)
target_link_libraries(cadb_jni PRIVATE cadb_language_sample)
```

The Java class loads `cadb_jni`; keep network calls off the Android UI thread.
For production, translate `CADB_ERR_*` results into Java exceptions or typed
results instead of returning `null`.

### Objective-C and Swift wiring

Link `cadb_language_sample` and `cadb` into the target. For Swift, add
`cadb_sample.h` to the target's bridging header, then call the C function from
[QueryModel.swift](swift/QueryModel.swift). For a production iOS app, replace
the sample's POSIX transport with a transport backed by Network.framework when
that better fits the app's networking model.

### Flutter and React Native

Flutter calls the exported function through Dart FFI. Add the `ffi` package to
the Flutter app (`flutter pub add ffi`) before using the example. React Native
calls a platform native module; the TypeScript example shows the JS-facing
call, while the iOS and Android module implementations should perform the C
call on a background queue/thread and convert errors into rejected promises.

### Rust and Python

For Rust, link the CMake-produced native libraries and add their directory to
the Rust link search path. For Python, build shared libraries and set
`CADB_SAMPLE_LIBRARY` to the facade library path; also configure the platform's
dynamic-loader path for `libcadb` if needed.

All sample hosts use a numeric IP address because the built-in POSIX backend
does not perform DNS resolution. Replace the sample endpoint with one reachable
from the app or development machine.
