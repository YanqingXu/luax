# Luax

Luax 是面向大型在线游戏服务器的 C++23 脚本语言与运行时。项目源自 YanLua，并选择性吸收
Luau 的整数、沙箱、资源治理和工具链经验；它不依赖 YanLua 或 Luau 运行库，也不再提供 Lua
C ABI。

当前仓库已完成 M8/M9 integration RC 功能面，正在执行 M10 稳定化门禁。长期方向见 [goal.md](goal.md)，可执行任务、依赖和
完成状态见 [plan.md](plan.md)。

## 当前产品边界

- 公开接口只位于 `include/luax`，以 `Runtime`、`Isolate`、`ModuleHandle`、`FunctionHandle`、
  `ValueView`、`OwnedValue`、`HostFunction`、`ExecutionOptions` 和 `MemoryResource` 为核心。
- CMake 包只导出静态 `Luax::Common/Ast/Bytecode/VM/Compiler/Host/Runtime` 组件。
- 不安装 `lua.h`、`lauxlib.h`、`lualib.h`、`lua_runtime.h`，不导出 `LuaCpp::*`、`lua_core`
  或共享 C API。
- 不支持 `lua_State` 栈式嵌入、`luaopen_*` 动态 C 模块或 Lua C 扩展二进制兼容。
- Lua 5.1 脚本主体语义由纯 Luax C++ language-semantics corpus 保留；C API consumer 和 C
  differential probe 已退出产品与发布门禁。

LUX-305 已删除旧 C API 产品面；LUX-306 又删除内部 callback alternative、raw hook/panic/
allocator callback、`src/lib` 栈式注册层和退役工具图；LUX-307 最终以无 allowlist 的仓库、
public/install SDK、`dumpbin`/`llvm-nm` 符号以及纯 C 负向消费合同关闭 M3。源码函数只有
`Script/Host/Native` 三种 typed 表示。证据见 [zero C ABI gate](docs/architecture/zero-c-abi-gate.md)。

## 构建与测试

要求 CMake 3.20+ 和 C++23 编译器。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Windows 多配置生成器：

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

主要构建选项：

| 选项 | 默认值 | 含义 |
|---|---:|---|
| `LUA_CPP_BUILD_TOOLS` | `ON` | 构建 `luax`、artifact/Host API/lint 工具与 C++ embedding example |
| `LUA_CPP_BUILD_TESTS` | `ON` | 构建并注册 Luax contract tests |
| `LUA_CPP_BUILD_FUZZERS` | `OFF` | 使用 Clang 构建四个纯 C++ libFuzzer target |
| `LUA_CPP_SANITIZER` | 空 | `address`、`undefined` 或 `thread` |
| `LUA_CPP_ENABLE_COVERAGE` | `OFF` | 启用 Clang source-based coverage |

## C++ 嵌入

```cpp
#include <luax/Runtime.hpp>

int main() {
    auto runtime = luax::Runtime::create();
    if (!runtime) return 1;

    auto isolate = (*runtime)->createIsolate();
    if (!isolate) return 2;

    auto module = isolate->compile("return integer.add(20, 22)", "=example");
    if (!module) return 3;

    auto result = isolate->call(*module);
    if (!result || result->values.size() != 1) return 4;

    auto value = result->values[0].integerIf();
    if (value == nullptr || *value != 42) return 5;

    if (!isolate->close()) return 6;
    return (*runtime)->shutdown() ? 0 : 7;
}
```

完整示例见 [examples/luax_embedding.cpp](examples/luax_embedding.cpp)。

安装后消费：

```cmake
find_package(Luax 0.1 CONFIG REQUIRED)
target_link_libraries(my_server PRIVATE Luax::Runtime)
target_compile_features(my_server PRIVATE cxx_std_23)
```

## 当前验证

- Windows MSVC 与 Linux GCC/Clang 的全量 CMake/CTest；
- public/install header 隔离和组件链接图；
- build-tree 与 installed SDK 的 `dumpbin`/`nm` C ABI 符号扫描；
- typed Host、标准库、byte-I/O、execution control、memory resource 与语言语义合同；
- parser、bytecode verifier、typed bytecode load、typed stdlib 参数、GC lifecycle、Bundle loader 六个 fuzz boundary；
- `luax-api-gen` 的 Host declaration/completion/API 文档与 `luax-lint` strict/capability 门禁；
- 安装后在源码树外 `find_package(Luax)`、编译、链接和运行；
- release archive/SBOM/checksum/manifest 的 fail-closed 验证。

## 尚未完成

M0–M9 的资源硬边界、签名 Bundle、结构化 Continuation、installed package pin、YanLua 切换、
代际热更、Effect/Replay 和真实 TCP/多进程网络闭环已经完成。正式稳定版仍由 M10 阻断：typed
benchmark、跨平台 sanitizer/fuzz、24/72 小时长稳、候选观察期与最终 release evidence 未全部通过
之前，不发布或宣称 `v1.0.0`。

## 来源与许可

- YanLua：<https://github.com/YanqingXu/lua>
- Luau：<https://github.com/luau-lang/luau>
- YanGameServer：<https://github.com/YanqingXu/YanGameServer>
- game-net-core：<https://github.com/YanqingXu/game-net-core>

固定上游提交和逐项来源记录见 [upstream/manifest.json](upstream/manifest.json)、
[upstream/porting-ledger.md](upstream/porting-ledger.md) 与
[upstream/luau-feature-matrix.md](upstream/luau-feature-matrix.md)。项目使用 MIT License；第三方归属
见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
