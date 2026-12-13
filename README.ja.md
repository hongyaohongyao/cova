<div align="center">

# Cova

**C++ を置き換えるのではなく、進化させる。**

*C++ のコード構成とコンパイル時コード生成を簡潔にする、軽量な C++ ソース変換フロントエンド。*

[English](README.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md)

![Status](https://img.shields.io/badge/status-experimental-orange) ![Compiler](https://img.shields.io/badge/compiler-C%2B%2B20-blue) ![SDK](https://img.shields.io/badge/annotation%20SDK-C%2B%2B11-blue) ![Build](https://img.shields.io/badge/build-CMake%203.20%2B-informational) ![License](https://img.shields.io/badge/license-MIT-green)

</div>

> [!IMPORTANT]
> **実験的なプロトタイプ — v0.8.5。** Cova は完全な C++ パーサーではなく、Clang・GCC・MSVC の代替でもありません。API と仕様は開発中です。主な検証環境は Linux/GCC で、Windows や実機向けクロスコンパイルは今後の検証が必要です。

## Cova とは？

Cova は C++ の構文、オブジェクトモデル、ライブラリ、ネイティブコンパイラーをそのまま活用します。そのうえで、複数の `.cova` ファイルから宣言を集め、公開ヘッダーと前方宣言を生成し、ビルド時にカスタム Processor を実行します。生成された C++ は手書きの C++ と一緒にビルドされ、アプリに Cova の実行時ライブラリをリンクする必要はありません。

- **なじみのある C++ 構文。** クラス、構造体、関数、アクセス指定子、継承、既存ライブラリは通常の C++ に近い形で記述します。主な構文拡張は `@` アノテーションです。
- **ヘッダーの自動生成。** `.hpp`、`.fwd.hpp`、`.cpp` を出力し、一般的な合法的循環依存を解決します。
- **辞書形式のアノテーション。** `@Update(order = 10)` のために専用のアノテーションクラスを定義する必要はありません。
- **ユーザー定義 Processor。** `src/annotation/` の `cova::Processor` が宣言を調べ、メンバーや新しいソース、特定位置への C++ コードを生成できます。
- **ネイティブ C++ との相互運用。** 手書き C++ から `<game/Player.hpp>` などの生成ヘッダーを include できます。
- **Git Submodule に対応。** `add_subdirectory()` で組み込み、先にホスト側の `covac` をビルドしてからアプリをコンパイルします。

## コード例

`src/cova/game/Player.cova`：

```cpp
namespace game {

@AutoUpdate
class Player {
    int health = 100;

public:
    @Update(order = 10)
    void tick() { --health; }

    int getHealth() const { return health; }
};

}
```

`src/annotation/Updates.cova`（C++11 SDK を使用するビルド時の Processor）：

```cpp
#include <annotation.hpp>

struct Updates : cova::Processor {
    void process(cova::Context& ctx) override {
        for (const auto& method : ctx.methods("Update")) {
            const auto& tag = method.annotation("Update");
            int order = tag.get<int>("order", 0);
            // ctx.addMember()、ctx.addUnit()、ctx.insertCpp() で
            // メタデータに応じたコードを生成できます。
            (void)order;
        }
    }
};
```

これは API の説明例です。実行可能なプロジェクトは [辞書アノテーション](examples/dictionary)、[型をまたぐ一括生成](examples/batch)、[Godot マクロ](examples/godot_macro) にあります。

## クイックスタート

**必要な環境：** CMake 3.20 以上、`covac` 用の C++20 コンパイラー、対象アプリ用 C++ コンパイラー。Ninja を推奨します。Python 3.9 以上があると追加の統合テストを実行できます。

```sh
# Cova リポジトリのルートで実行
cmake -S . -B build -G Ninja -DCOVA_GAME=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

アノテーションを使わない最小例：

```sh
cmake -S examples/minimal -B build-minimal -G Ninja
cmake --build build-minimal --parallel
```

Subproject としての利用例：

```sh
cmake -S examples/subproject -B build-subproject -G Ninja
cmake --build build-subproject --parallel
./build-subproject/subproject_app
# 出力: subproject Cova: 7
```

Ninja がない場合は別の CMake ジェネレーターを選択できます。複数構成のビルドでは `--config Release` を指定してください。

## 自分のプロジェクトに組み込む

```text
MyGame/
├── CMakeLists.txt
├── third_party/
│   └── cova/                 # 独立した Git Submodule
└── src/
    ├── annotation/          # ホスト側 Processor
    ├── cova/                # Cova の業務コード
    └── cpp/                 # 手書き C++ コード
```

```sh
git submodule add https://github.com/hongyaohongyao/Cova.git third_party/cova
git submodule update --init --recursive
```

`CMakeLists.txt`：

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyGame LANGUAGES CXX)

add_subdirectory(third_party/cova EXCLUDE_FROM_ALL)
add_executable(game)
set_target_properties(game PROPERTIES
    CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
cova_target_sources(game ALLOW_ANNOTATIONS HOST_STD 11)
```

`covac` 自体は C++20 ですが、アプリは C++11 のままで構いません。Processor はホスト上だけで動作し、**アプリにリンクされません**。クロスコンパイルではホスト専用ビルドを利用します。必要に応じて `COVA_HOST_CXX` でホストコンパイラーを指定してください。詳しくは [Subproject の例](examples/subproject/README.md) を参照してください。

## ビルドの流れ

```text
src/annotation/*.cova      src/cova/**/*.cova       src/cpp/**/*
         │                       │                        │
         │                       ▼                        │
         │                   宣言の収集                   │
         ▼                       │                        │
   Processor のビルド/実行 ◄─────┘                        │
         │                                                │
         └─ 追加メンバーとソース                            │
                           │                              │
                           ▼                              │
                 .hpp/.fwd.hpp/.cpp を生成                │
                           │                              │
                           └───────────────┬──────────────┘
                                           ▼
                                     C++ コンパイラー
                                           ▼
                                       アプリケーション
```

公開 include パスには **`cova/` または `cpp/` の接頭辞を付けません**。

```cpp
#include <game/Player.hpp>      // src/cova/game/Player.cova の生成物
#include <game/Player.fwd.hpp>  // 前方宣言のみ
#include <Physics.hpp>          // src/cpp/Physics.hpp
```

不必要なファイル単位の循環 include を避けるため、型定義が内部 `detail/` ヘッダーに分割される場合があります。利用側では公開ヘッダーを参照してください。

## アノテーションと API

| API | 用途 |
| --- | --- |
| `ctx.classes("Tag")`、`ctx.fields("Tag")` | マークされた型・フィールドの検索 |
| `ctx.methods("Tag")`、`ctx.functions("Tag")` | マークされたメソッド・関数の検索 |
| `decl.has("Tag")`、`decl.annotation("Tag")` | アノテーション辞書の取得 |
| `tag.get<int>("order", 0)` | 名前付き引数・位置引数の取得 |
| `cls.spelling()` | SourceSpan を通じて元のコードを参照 |
| `ctx.addMember(...)`、`ctx.addUnit(...)` | メンバーやソース単位の生成 |
| `ctx.insertCpp(position, code)` | 指定位置に C++ のコード断片を挿入 |

Processor とアノテーションは **ビルド時のみ実行**されます。完成したアプリに Cova SDK は不要です。設計の詳細は [アーキテクチャ](docs/ARCHITECTURE.md) を参照してください。

## 現在の制約

Cova は C++ の完全な意味解析ではなく、宣言の構成に重点を置いています。高度なテンプレート定義・特殊化は通常の C++ に任せます。複雑な宣言子は `using` エイリアスや手書きヘッダーに分離することを推奨します。**暗黙の partial class 結合はありません。** `insertCpp` の生成コードも通常の C++ の型・依存関係の規則に従います。

循環参照、コード生成、注解辞書、C++11 SDK と CMake のテストを用意していますが、Android・WebAssembly・Windows の実機ビルドや本物の Godot C++ とのリンクは未検証です。不具合の最小再現例を歓迎します。

## ドキュメントと貢献

[サンプル](examples) · [アーキテクチャ](docs/ARCHITECTURE.md) · [変更履歴](CHANGELOG.md) · [コントリビューション](CONTRIBUTING.md) · [Issues](https://github.com/hongyaohongyao/Cova/issues)

設計とドキュメントの整理には [cppfront](https://github.com/hsutter/cppfront) と [godot-cpp](https://github.com/godotengine/godot-cpp) などを参考にしました。Cova はいずれのプロジェクトとも独立しています。

**ライセンス：** [MIT License](LICENSE)。コントリビューションを歓迎します。
