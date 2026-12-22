# Run the examples · 运行示例

From the repository root, use a C++20 compiler, CMake, and Python 3.9+.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCOVA_GAME=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release -R documented_examples --output-on-failure
```

The bundled `#Update` example requires `--allow-annotations`. Use this flag only with trusted projects because processors can execute native code during the build.

To keep the language example's generated files for inspection, use a single-config build and run:

```sh
./build/covac transpile examples/language -o build/language --allow-annotations
c++ -std=c++20 -Ibuild/language/include build/language/src/*.cpp examples/language/src/cpp/main.cpp -o build/language/demo
./build/language/demo
```

On Windows with an MSVC multi-config build, use the x64 Developer Command Prompt:

```bat
build\Release\covac.exe transpile examples\language -o build\language --allow-annotations
cl /nologo /std:c++20 /EHsc /Ibuild\language\include build\language\src\*.cpp examples\language\src\cpp\main.cpp /Fe:build\language\demo.exe
build\language\demo.exe
```

[main.cpp](src/cpp/main.cpp) exits 0 on success. Codes 1–5 identify Counter, cyclic pointers, nested types/templates, namespace imports and friend access respectively.
[Browse the outputs](../../docs/generated.md) or [read the rules](../../docs/syntax.md).

The default test generates all examples, compiles and executes every standalone program and checks Godot generation. [Godot native verification](../godot_macro) requires the engine and matching SDK.
To refresh tracked examples after an intentional generator change, run `python tests/examples.py build/covac c++ --update`, inspect the diff and rerun without `--update`. Use `build\Release\covac.exe cl` for MSVC.
The script executes trusted repository processors.

从仓库根目录执行。普通示例会编译并运行，Godot 实际加载需要额外参数。更新快照后核对差异，常规测试不会改写文档。
