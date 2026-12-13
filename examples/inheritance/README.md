# 跨命名空间读取基类字段

[Player.cova](src/cova/game/Player.cova) 中的 `game::Player` 通过 `using engine::Entity` 引入另一个文件里的 [engine::Entity](src/cova/engine/Entity.cova)，并写成 `class Player : public Entity`。在 [处理器](src/annotation/CountBaseProperties.cova) 中，`base.spelling` 和 `base.name` 都是 `"Entity"`，`base.qualified` 是 `"engine::Entity"`，`base.declaration` 指向对应的 `cova::Class`。如果改为 `public ::engine::Entity`，则只有 `base.spelling` 会变成 `"::engine::Entity"`。

```cpp
for (const auto& base : cls.bases) {
    if (!base.declaration) continue;
    for (const auto& field : base.declaration->fields) {
        if (field.has("Property")) ++count;
    }
}
```

本例仅统计可解析的直接基类中标记了 `@Property` 的字段。遇到外部 C++ 基类等未解析的类型时，`base.declaration` 为 `nullptr`，示例跳过该项。处理器生成的 `game::Player::basePropertyCount()` 返回 `2`，计入 `Entity::id` 和 `Entity::health`，排除未标记的 `cachedValue` 和派生类自己的 `level`。

## 运行

在源码包根目录运行以下命令。构建 `covac` 需要 C++20，示例处理器和业务程序使用 C++11。

```sh
cmake -S examples/inheritance -B build-inheritance -DCMAKE_BUILD_TYPE=Release
cmake --build build-inheritance --config Release --parallel
./build-inheritance/inheritance_demo
```

程序打印 `2` 并返回 0。多配置生成器的可执行文件通常在 `build-inheritance/Release/` 下。
