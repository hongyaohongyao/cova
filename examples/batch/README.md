# 用同一组注解生成两个 C++ 接口

[Batch.cpp](src/annotation/Batch.cpp) 里的两个处理器都继承 `cova::Processor<T>`，共享同一份只读项目快照。业务代码直接标记 `#Component`、`#Update` 和 `#Ignore`。每个标记都是一个 `cova::Annotation` 字典。下面省略第一个处理器的函数体。

```cpp
#include <annotation.hpp>
#include <string>

struct GenerateUpdate : cova::Processor<GenerateUpdate> {
    void process(cova::Context& ctx) override {
        // 收集并排序调用，生成 game/BatchUpdate
    }
};

struct GenerateCount : cova::Processor<GenerateCount> {
    void process(cova::Context& ctx) override {
        int count = 0;
        for (const auto& cls : ctx.classes("Component")) {
            if (cls.annotation("Component").get<std::string>(0) != "frame") continue;
            for (const auto& method : cls.methods) {
                if (!method.has("Update") || method.has("Ignore")) continue;
                if (method.access != "public")
                    ctx.error(cls.name + "::" + method.name + " must be public");
                ++count;
            }
        }
        ctx.addUnit("game/Count", "namespace game { int updateCount() { return "
                    + std::to_string(count) + "; } }");
    }
};
```

两个处理器都筛选标了 `#Component("frame")` 的类和结构体，选中带 `#Update` 的公开方法并排除 `#Ignore`。示例约定每个方法都接收一个 `std::string&`，用它记录执行顺序。

| 方法 | 注解 | 调用顺序 | 计数贡献 |
|---|---|---|---|
| `Player::sample` | `#Update(order = 10)` | 第 1 个 | 1 |
| `Enemy::think` | `#Update(order = 20)` | 第 2 个 | 1 |
| `Player::preview` | `#Update(order = 25) #Ignore` | 跳过 | 0 |
| `Player::integrate` | `#Update(order = 30)` | 第 3 个 | 1 |

`GenerateUpdate` 用 `update->get<int>("order", 0)` 读取命名参数并按升序排列调用。省略 `order` 时使用 0。数值并列时，依次按类型全名和方法名排序。参数顺序固定按类型全名排列，所以调整调用顺序不会改变函数签名。`GenerateCount` 独立计算总数，直接生成返回 `3` 的函数。

原生 C++ 入口 [main.cpp](src/cpp/main.cpp) 使用两个生成单元的公开头文件。

```cpp
#include <game/BatchUpdate.hpp>
#include <game/Count.hpp>

// 在 main 中
game::batchUpdate(trace, enemy, player);
const int count = game::updateCount();
```

## 运行

从仓库根目录执行以下命令。构建会运行本示例中的原生处理器。

```sh
cmake -S examples/batch -B build-batch -G Ninja
cmake --build build-batch --target batch
./build-batch/batch
```

预期输出为 `sample -> think -> integrate | player=3 enemy=1 | count=3`。入口会检查顺序、两个对象的状态和方法总数，任意一项不符就返回非零值。

可以临时去掉 `Player::preview` 上的 `#Ignore` 并重新构建。调用记录会多出 `preview`，总数也会变成 4。恢复标记后，原有检查应再次通过。
