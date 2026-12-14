# 根据字段类型生成转发方法

[Player.cova](src/cova/game/Player.cova) 在私有字段 `pose` 上标记 `#Forward`。[处理器](src/annotation/Forward.cova) 通过 `field.type.declaration` 找到另一个文件里的 [geometry::Transform](src/cova/geometry/Transform.cova)，读取其中带 `#Expose` 的方法，给 `game::Player` 生成公开接口。

```cpp
Point shifted(const Point& delta, int steps = 1) const {
    return this->pose.shifted(delta, steps);
}

void setPosition(Point&& value) {
    return this->pose.setPosition(static_cast<Point&&>(value));
}

bool matches(const int xy[2]) const & noexcept {
    return this->pose.matches(xy);
}
```

处理器读取 `method.returnType.spelling` 和每个参数的 `type.spelling`、`name`、`defaultValue`。`shifted` 的 `method.isConst` 为真，而返回的 `Point` 没有 `const`，因此 `method.returnType.isConst` 为假。`const Point&` 的 `type.declaration` 指向 `geometry::Point`，内置类型 `int` 的声明指针为空。

## 声明修饰符

| 原始写法 | 处理器读到的信息 |
|---|---|
| `const Point&` | `isConst` 和 `isLValueReference` 为真 |
| `Point&&` | `isRValueReference` 为真。具名参数在函数体中是左值，转发时用 `static_cast<Point&&>` 恢复右值 |
| `volatile Point*` | `isVolatile` 为真，`pointerDepth` 为 1 |
| `Point* const` | `isConst` 为假，`pointers[0].isConst` 为真 |
| `Point* const* volatile` | `pointerDepth` 为 2，`pointers[0].isConst` 和 `pointers[1].isVolatile` 为真 |
| `const int xy[2]` | `type.spelling` 为 `"const int[2]"`，`type.isArray` 为真，`type.arrayDimensions` 只含字符串 `"2"` |
| `matches(...) const & noexcept` | `method.isConst`、`method.isLValueQualified` 和 `method.isNoexcept` 为真，`method.noexceptExpression` 为空 |

`isConst` 和 `isVolatile` 描述底层对象，`pointers` 从内到外记录每层星号的限定符。这里读取使用处写出的修饰符，不展开别名内部隐藏的修饰符。

生成 `matches` 时，处理器把参数名 `xy` 放在元素类型和数组维度之间，再按顺序补上方法末尾的 `const`、`&` 和 `noexcept`。这里的 `&` 限定调用方法的对象，与返回类型和参数类型无关。数组维度保留源码写法，C++ 函数形参中的 `const int xy[2]` 仍会调整为指针，调用者需要保证至少有两个可读元素。

示例只转发按值持有的单个非静态、非 `volatile` 对象的公开实例方法。对于 `const` 字段，处理器会拒绝调用非 `const` 方法。遇到 `isPartial` 类型、`&&` 限定的方法或有条件的 `noexcept(expr)`，处理器会报告错误。例如 `noexcept(false)` 的 `isNoexcept` 也为真，直接生成无条件的 `noexcept` 会改变异常行为。

`Player.cova` 用 `using geometry::Point;` 让短名在生成位置也可见。参数需有名称，数组示例仅处理简单元素类型。移动专用的按值参数、转发时可能抛出异常的复制操作和依赖原作用域的默认值或数组长度需要额外处理。

## 运行

在源码包根目录执行以下命令。构建 `covac` 需要 C++20，处理器和业务程序都使用 C++11。

```sh
cmake -S examples/type_ref -B build-type-ref -DCMAKE_BUILD_TYPE=Release
cmake --build build-type-ref --config Release --parallel
./build-type-ref/type_ref_demo
```

[main.cpp](src/cpp/main.cpp) 在同一个只读对象上分别调用 `player.shifted(delta)` 和 `player.shifted(delta, 2)`，检查默认步数和显式步数。另一个对象通过 `setPosition` 接收临时的 `Point`，验证右值引用转发。编译时使用成员函数指针和 `static_assert` 检查 `matches` 的 `const &` 与 `noexcept`，运行时传入同一数组核对两个对象的位置。预期输出为 `3,4 | 6,8`。多配置生成器的可执行文件通常位于 `build-type-ref/Release/`。
