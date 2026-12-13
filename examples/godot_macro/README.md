# Godot · 从注解到脚本调用

[Player.cova](src/cova/Player.cova) uses two project-defined tags. [GodotClass.cova](src/annotation/GodotClass.cova) inserts GDCLASS at the beginning of the class and generates bindings for methods marked `@Bind`. This minimal processor assumes unambiguous zero-argument methods.
See the generated [type](reference/include/detail/godot/Player.hpp) and [implementation](reference/src/Player.cpp).

[entry.cpp](src/cpp/entry.cpp) registers Player during scene initialization. [check.gd](check.gd) instantiates the class via ClassDB, calls get_health and checks for 100.

## Windows x64 · Godot 4.7

Use Python 3.9+, a built covac, MSVC's x64 Developer Command Prompt and a matching godot-cpp checkout built with SCons for Windows x86_64 template_release, static CRT and typed method binding.
Run from the Cova repository root. Replace the two paths with your SDK root and Godot executable.

```bat
python tests/examples.py build\Release\covac.exe cl --godot "C:\sdk\godot-cpp" "C:\sdk\Godot_v4.7.2-stable_win64_console.exe"
```

The test builds the DLL with `/MT /DTYPED_METHOD_BIND /Zc:__cplusplus` and loads it in a temporary headless project. Expect `Player.get_health() == 100: true`. A successful run exits 0.
Without `--godot`, the test checks generated files only for this example. No Godot SDK is needed for generation.

若只想查看生成结果，可在仓库根目录运行以下命令。处理器会在本机执行，只对可信源码启用。

```bat
build\Release\covac.exe transpile examples\godot_macro -o build\godot --sdk sdk --allow-annotations --host-cxx cl
```

宏插入后，生成器会恢复字段原本的私有访问权限。原生入口负责注册类，脚本检查方法是否可见和返回值是否正确。测试在临时目录完成，不改动已有 Godot 项目。
