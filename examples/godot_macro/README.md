# 用 Processor 在类体第一行生成 GDCLASS

这是一个基于 Cova 0.8.2 的独立示例。用 [Player.cova](src/cova/Player.cova) 标记一个 Godot 节点，再由 [GodotClassProcessor](src/annotation/GodotClass.cova) 生成首行宏。编译器和 SDK 都无需知道 Godot 的宏名。

## 试用

在压缩包解压后的工程根目录执行以下命令。构建 `covac` 需要 CMake 和 C++20 编译器，注解处理器默认使用 C++14。生成源码时无需安装 godot-cpp。多配置生成器的可执行文件可能位于 `build/Release/`。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target covac --config Release --parallel
./build/covac transpile examples/godot_macro -o out/godot --sdk sdk --allow-annotations
```

在 `out/godot/include/detail/godot/Player.hpp` 检查类定义。也可直接查看 [实际生成的完整类型头](reference/include/detail/godot/Player.hpp) 和 [实现](reference/src/Player.cpp)。示例快照已将 `#line` 中的源码路径改为相对路径。原生 C++ 调用方使用 `#include <Player.hpp>`。

## 首行宏与普通成员

处理器用 `ctx.classes("GodotClass")` 查询带 `@GodotClass` 标记的类，再用 `cls.bodyStart()` 指定类的左花括号之后、任何访问标签和字段之前的位置。处理器自己拼出宏调用。

```cpp
ctx.insertCpp(cls.bodyStart(), "GDCLASS(" + cls.name + ", " + cls.bases.front().spelling + ")");
```

同一位置可插入多个片段，按处理器执行顺序和各自的调用顺序输出。若宏必须排在第一行，请确保它是该位置的第一个片段。生成器会在片段后为第一个普通成员恢复原有访问权限。这里的 `health` 在源码中默认私有，生成结果会显式写出 `private:`。

```cpp
class Player : public Node {
    GDCLASS(Player, Node)
private:
    int health = 100;
    // 其余成员省略
};
```

`insertCpp` 不补分号，片段不经过 Cova 解析和依赖分析。原生头文件负责提供宏定义，目标 C++ 预处理器在编译时展开它。需要分离声明和实现的普通成员可用 `ctx.addMember()` 生成。

`cls.bases` 中的每个 `cova::Base` 用 `spelling` 保留继承时的原始类型写法，用 `name` 保存短名，访问权限和虚继承标记分别存放在 `access` 和 `isVirtual` 中。这里的 `Node` 来自原生 C++，`base.declaration` 为空，生成宏读取 `base.spelling`，从而保留源码中显式写出的命名空间。访问 Cova 基类声明的用法见[跨命名空间继承示例](../inheritance/README.md)。

这里的示例处理器只接受一个直接基类，避免多继承时猜测需要传给宏的类型。该限制由示例处理器设定。若某个宏参数包含模板的顶层逗号，建议先用 C++ 类型别名规避宏实参切分。宏需要的头文件应由业务文件显式包含。

## 使用范围

本目录展示宏生成和原生 C++ 源码输出。实际编译 `Player.cpp` 时需自行提供与项目版本匹配的 godot-cpp 头文件及库。完整扩展还应在初始化代码里注册类型，例如使用 `GDREGISTER_CLASS(Player)`。本示例保留空的 `_bind_methods()`，没有绑定脚本方法或制作可加载插件。

相关资料可参考 [Godot 官方 GDExtension C++ 示例](https://docs.godotengine.org/en/stable/tutorials/scripting/cpp/gdextension_cpp_example.html) 和 [godot-cpp 中的宏定义](https://github.com/godotengine/godot-cpp/blob/master/include/godot_cpp/classes/wrapped.hpp)。
