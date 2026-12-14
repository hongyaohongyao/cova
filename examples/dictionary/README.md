# 字典注解示例

[Player](src/cova/Player.cova) 直接使用 `#AutoUpdate` 和 `#Update`。每条注解记录为一个 `cova::Annotation` 字典，无需为各个名称声明 C++ 类型。处理器 [Updates](src/annotation/Updates.cpp) 继承 `cova::Processor<T>`，按 `order` 从小到大生成 `runUpdates()`，相同数值保持声明顺序。这里的 `order` 只影响生成的业务代码，与处理器调度无关。

```cpp
using Step = std::pair<int, std::string>;
std::vector<Step> steps;
for (const auto& method : cls.methods) {
    if (const cova::Annotation* tag = method.find("Update"))
        steps.emplace_back(tag->get<int>("order", 0), method.name);
}
std::stable_sort(steps.begin(), steps.end(),
    [](const Step& a, const Step& b) { return a.first < b.first; });
```

在源码包根目录运行以下命令。

```sh
cmake -S examples/dictionary -B build-dict -DCMAKE_BUILD_TYPE=Release
cmake --build build-dict --config Release --parallel
./build-dict/dictionary_demo
```

程序打印 `6`。生成的方法先执行 `prepare()` 加 3，再执行 `move()` 乘 2。多配置生成器的可执行文件通常在 `build-dict/Release/` 下。

## 构建配置

从源码构建 `covac` 需要 C++20。示例把注解处理器和业务程序的最低标准都设为 C++11。`HOST_STD` 控制宿主处理器的编译标准，`CXX_STANDARD` 控制业务程序和生成的 C++ 代码的编译标准。

```cmake
set_target_properties(my_app PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
cova_target_sources(my_app ALLOW_ANNOTATIONS HOST_STD 11)
```

如果已有 `build/covac`，也可以直接运行以下命令，编译宿主处理器并生成供业务程序编译的头文件和源文件。

```sh
./build/covac transpile examples/dictionary -o out/dictionary --sdk sdk --allow-annotations --host-std 11
```

在 GCC 和 Clang 下，`--host-std 11` 对应 `-std=c++11`。MSVC 没有独立的 C++11 模式，宿主处理器使用 `/std:c++14`。

注解参数由宿主 C++ 编译器求值。`ALLOW_ANNOTATIONS` 和 `--allow-annotations` 授权运行宿主代码，请仅对可信项目启用。

## 查询参数

| 业务写法 | 处理器读取方式 |
|---|---|
| `#AutoUpdate` | `cls.has("AutoUpdate")` |
| `#Update(order = 10)` | `method.annotation("Update").get<int>("order")` |
| `#Update` | `method.annotation("Update").get<int>("order", 0)` 在参数缺失时返回 0 |
| `#Update(10)` | `method.annotation("Update").get<int>(0)` |
| `#Bind("tick") #Bind("step")` | 遍历 `method.annotations("Bind")`，逐个调用 `tag.get<std::string>(0)` |
| `#game::Tag` | `method.find("game::Tag")`，未找到返回空指针 |

`classes`、`fields`、`methods`、`functions` 均可传入注解名。节点的 `annotations()` 返回所有字典注解，每次出现都单独保留并按照源码排序。`find` 和 `annotation` 取首个匹配项。名称精确匹配，忽略最前面的 `::`，不做命名空间查找或 using 推导。注解名拼错可能无人处理，必要时在处理器中遍历并校验。

命名参数与位置参数分开保存。按位置传入的 10 不会自动关联到键 `order`，本示例使用命名参数。同一次注解中重复的键会报错。取值时必须使用对应的 C++ 类型，字符串字面量保存为 `std::string`。取值类型不匹配会报错，提供默认值也不会掩盖类型错误。读取未知键且未提供默认值时同样报错。任意参数值都应可复制，避免依赖副作用。
