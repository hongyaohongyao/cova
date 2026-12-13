# Changelog

This project is experimental. The list below is a high-level snapshot of implemented capabilities, not a guarantee of full C++ language compatibility.

## 0.8.5 — 2026-12-13

- Integrate `covac` as a Git submodule / CMake subproject and automatically build the **host-side** compiler before transpilation.
- Support a separate native host-tool build tree when the consumer is cross-compiling.
- Keep `src/annotation`, `src/cova` and `src/cpp` as distinct source roots; publish generated headers without `cova/` or `cpp/` prefixes.
- Support dictionary annotations and multiple host-side `cova::Processor` implementations.
- Expose source-spelling views through a snapshot-owned source manager.
- Allow annotations on type aliases (`using` and `typedef`) as independent metadata records.
- Provide declaration references and selected modifiers in the lightweight `TypeRef` model.
- Support processor-generated declarations, source units, and raw C++ code insertion at declaration positions.
- Add runnable examples and integration coverage for native C++ interoperability, circular dependencies, processor output and source metadata.

## Roadmap (not released)

- Robust host/target toolchain coverage (Windows, Android, WebAssembly, macOS).
- Richer declarator diagnostics and clearer unsupported-case handling.
- More deterministic, incremental annotation processor builds and metadata transport.
- API stability for third-party processors and improved build errors.
- Editor and LSP tooling.
