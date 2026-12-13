# Contributing to Cova

Thanks for your interest in Cova! It is an experimental C++ source-to-source compiler, and focused bug reports, tests, and documentation improvements are welcome.

## Before opening an issue

Search the [issue tracker](https://github.com/hongyaohongyao/Cova/issues). When reporting a compiler issue, include the smallest `.cova` file that reproduces the problem, the corresponding `.cpp/.hpp` if relevant, the compiler version, CMake generator, operating system, and complete diagnostics. Distinguish **Cova parser behavior** from errors produced by the downstream C++ compiler.

## Development setup

```sh
cmake -S . -B build -G Ninja -DCOVA_GAME=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Python 3.9+ registers extra integration tests. You can also test a small standalone embedding project:

```sh
cmake -S examples/subproject -B build-subproject -G Ninja
cmake --build build-subproject --parallel
```

## Pull request guidelines

- Keep changes focused and explain **why** they are needed.
- For parser and generator changes, add a regression case in `tests/` and, where useful, a runnable example under `examples/`.
- Preserve public include paths (e.g. `<game/Player.hpp>`) unless the change intentionally updates the compatibility contract.
- Preserve support for a C++11 **annotation SDK**; the `covac` compiler itself may use C++20.
- Do not link the annotation SDK or Processor code into the target application.
- Avoid committing local build output, `.o` files, Python caches, or temporary generated source under build directories.
- Run the available tests and mention untested target platforms rather than claiming compatibility without verification.
- When changing public APIs, update the English README and, when possible, the Chinese and Japanese translations.

Generated examples under `reference/` are checked-in fixtures for comparison; update them intentionally when the generator's output should change.

## Community conduct

Be respectful, technical, and constructive. Focus on reproducible evidence and actionable feedback, including when opinions on C++ or language design differ.

## License

By contributing, you agree that your contribution is licensed under the repository's [MIT License](LICENSE).
