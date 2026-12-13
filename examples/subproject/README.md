# Subproject build smoke test

This standalone consumer tests embedding the Cova repository as a CMake
subproject. It uses the repository at `../..` by default, but a real consumer
can place the same Cova checkout at `third_party/cova` (including as a Git
submodule) and call `add_subdirectory(third_party/cova EXCLUDE_FROM_ALL)`.

```sh
cmake -S examples/subproject -B build-subproject -G Ninja
cmake --build build-subproject --parallel
./build-subproject/subproject_app
```

Expected output:

```text
subproject Cova: 7
```

`covac` is automatically built first and used to transpile `.cova` sources.
The annotation processor remains host-only; only generated C++ and handwritten
`src/cpp` are compiled into `subproject_app`. The app uses C++11, whereas
`covac` uses C++20.

For cross compilation the Cova subproject creates a separate host-native CMake
build tree for `covac` and uses that host executable. Set `COVA_HOST_CXX` to a
known host compiler when auto-detection is ambiguous. Target platform builds
are unaffected by the SDK's compiler language standard.
