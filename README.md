---
status: transitional
verified_against: docs/index.md; docs/architecture/luax-product-targets.md; docs/vm/instruction-set.md; docs/runtime/luax-cpp-facade.md; docs/runtime/public-runtime-api.md; docs/runtime/memory-contract.md; docs/runtime/sandbox-policy.md; docs/compatibility/lua-c-api-coverage.md; docs/release/platform-support.md; docs/release/platform-baseline.json; docs/release/open-source-readiness.md; CONTRIBUTING.md; SECURITY.md; THIRD_PARTY_NOTICES.md; CMakeLists.txt; cmake/LuaxConfig.cmake.in; cmake/LuaCppConfig.cmake.in; cmake/LuaCppPlatformBaseline.cmake; include/luax/; src/luax/; tests/contract/; tests/packaging/consumer/; tests/unit/framework/test_runner.cpp; tests/quality/test_signal_allowlist.json; .github/workflows/ci.yml; .github/workflows/nightly.yml; .github/workflows/release.yml; tools/verify_m1_facade_contract.py; tools/verify_luax_product_symbols.py; tools/run_quality_gate.ps1; tools/test_quality_gate.ps1; tools/check_test_signal_integrity.ps1; tools/check_test_binary_sha.ps1; tools/check_release_readiness.ps1; tools/package_release.ps1; tools/verify_platform_baseline.py; tools/test_verify_platform_baseline.py; tools/verify_release_package_consumer.py; tools/test_verify_release_package_consumer.py
last_checked: 2026-08-18
applies_to: 项目入口、稳定能力概览与文档导航
---

# Luax

Luax 是面向 YanGameServer 与 game-net-core 的 C++23 游戏服务器脚本运行时。项目正在从 YanLua 的完整 Git 历史演进；目标公共接口是类型安全的 `Luax::*` C++ API，并将在 M3 完全移除 Lua/Luau 风格的 C ABI。长期目标见 [goal.md](goal.md)，可执行里程碑见 [plan.md](plan.md)，当前冻结的架构合同见 [docs/adr/README.md](docs/adr/README.md)。

当前 `main` 已关闭 M0/M1，正在进入 M2 语义迁移期：下文较长的 YanLua 说明是导入基线，而不是 Luax 稳定接口。`LuaCpp::*`、`lua_State` 和共享 C API 仅用于差分与兼容基线；新产品目标不链接它们。上游固定版本与采纳状态见 [upstream/manifest.json](upstream/manifest.json)、[upstream/porting-ledger.md](upstream/porting-ledger.md) 和 [upstream/luau-feature-matrix.md](upstream/luau-feature-matrix.md)。

## Luax C++23 产品骨架（M1 已关闭）

新宿主代码从独立静态目标 `Luax::Runtime` 和 `<luax/Runtime.hpp>` 进入，不包含 C API 头，也不接触 VM 栈索引或 GC 指针。当前纵向链路覆盖：

```cpp
auto runtime = luax::Runtime::create();
auto isolate = (*runtime)->createIsolate();
auto module = isolate->compile(
    "function add(a, b) return a + b end return true", "=(host)");
auto initialized = isolate->call(*module);
auto add = isolate->findFunction(*module, "add");
std::array values{luax::OwnedValue::number(40), luax::OwnedValue::number(2)};
std::array arguments{values[0].view(), values[1].view()};
auto result = isolate->call(*add, arguments);
isolate->close();
(*runtime)->shutdown();
```

`Runtime` 固定创建线程为 owner。每次公开操作都会验证 owner、runtime identity、Isolate slot generation、module generation 和 function generation；跨线程、跨 Runtime/Isolate、卸载、关闭或 Runtime 销毁后的访问返回稳定 `ErrorCode`。每个 module 使用独立环境，导出函数通过不可伪造的 `FunctionHandle` 调用。安装项目使用 `find_package(Luax CONFIG REQUIRED)` 并链接 `Luax::Runtime`。

产品构建已拆为 `Luax::Common/Ast/Bytecode/VM/Compiler/Host/Runtime`。`LuaxConfig.cmake` 不加载 `LuaCppConfig.cmake`，产品目标也不链接 `lua_core`；旧单体仅供差分、官方兼容套件和迁移期工具使用。依赖方向与迁移边界见 [Luax 产品目标图](docs/architecture/luax-product-targets.md)，接口、所有权和当前限制见 [M1 C++ 门面合同](docs/runtime/luax-cpp-facade.md)。

开发期 `luax` 命令行工具也只使用上述公开接口，可执行源码、从 module 环境查找 `--entry`，并以 `--nil`、`--bool`、`--number`、`--integer`、`--string` 传入有界参数；旧 `lua_app` 暂时保留为差分工具。这个切片仍把 YanLua 静态内核作为私有实现和 oracle；源码编译与 C ABI 会分别在 M5 和 M3 收敛。当前值域已覆盖 M2 的精确 `integer` 及其标准库链路，但尚不包含 `LUX-204` 领域 ID/TaggedScalar，也不宣称能在生产进程内安全执行不可信源码。

## YanLua 导入基线：现代 C++ Lua 5.1.5 解释器

本项目是一个使用现代 C++ 实现的 Lua 5.1.5 解释器，覆盖从源码解析到字节码生成、虚拟机执行、垃圾回收和标准库加载的完整运行链路。它不仅关注 Lua 5.1.5 的兼容实现，也定位为展示 C++23 工程实践、可读架构拆分和解释器内部机制的教学示范项目。

项目面向希望研究 Lua 解释器内部机制、嵌入式语言运行时、现代 C++ 类型建模和虚拟机实现的开发者。工程持续以代码可读性、清晰边界和教学价值为核心质量目标；完整的技术实现百科统一收录在 [docs/index.md](docs/index.md)。

[![CI](https://github.com/YanqingXu/lua/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/YanqingXu/lua/actions/workflows/ci.yml) [![C++](https://img.shields.io/badge/C%2B%2B-23-blue)](https://en.cppreference.com/w/cpp/23) [![Lua](https://img.shields.io/badge/Lua-5.1.5-blue)](https://www.lua.org/versions.html#5.1) [![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20macOS-blue)](#环境要求) [![License](https://img.shields.io/badge/license-MIT-green)](LICENSE)

## 项目简介

解释器以 Lua 5.1.5 的运行时语义和指令模型为主要兼容目标，使用 C++23，并同时维护 Visual Studio/MSBuild 与跨平台 CMake 构建路径；持续集成使用 MSVC、GCC、Clang 和 AppleClang 验证工程。项目同时承担现代 C++ 教学标杆的角色：通过清晰的模块边界、自解释的数据结构和可追踪的文档链路，帮助读者理解 Lua 从源码到执行再到内存管理的完整机制。核心实现包括：

- 词法分析器、递归下降语法分析器和 AST 表示。
- AST 到 Lua 5.1 风格 `Proto` / 字节码的编译管线。
- 覆盖 Lua 5.1 指令集的寄存器式虚拟机。
- 基于现代 C++ 类型系统的运行时对象模型。
- 标准库、REPL、脚本执行入口和字节码查看工具。
- 面向 Lua 5.1 官方语义和复杂第三方 Lua 库的兼容性验证。

## 项目成熟度与安全边界

`0.1.x` 是 Runtime Preview，不是长期支持版本，也不代表已经适合在单一进程内直接执行恶意代码。

- `0.1.x` 公开 C ABI 以 `LUA_CPP_ABI_VERSION` 和已安装的五个头文件为边界；开发中的调试器属于 `v0.2`，不在 `0.1.x` SDK/ABI 承诺内。
- callback allocator 已覆盖文档列出的关键分配路径，但还不是全运行时 hard heap limit；宿主仍须施加进程级内存与 CPU 限制，详见[内存合同](docs/runtime/memory-contract.md)。
- `SandboxPolicy` 约束脚本能力，不隔离恶意宿主、原生模块或实现缺陷；不可信工作负载应放入独立 worker 进程，详见[沙箱策略](docs/runtime/sandbox-policy.md)和[生产部署合同](docs/operations/production-deployment.md)。
- 官方二进制只覆盖下文列出的 Windows x64、Linux x64 和 macOS ARM64 固定基线；其他平台即使可从源码构建，也不自动获得发布支持承诺。

安全问题请按 [SECURITY.md](SECURITY.md) 私密报告；普通缺陷和改进建议请先阅读 [CONTRIBUTING.md](CONTRIBUTING.md)。

## 设计哲学

- **可读性优先**：实现更倾向于显式命名、清晰职责和可逐步阅读的代码路径，而不是把编译器、虚拟机和 GC 逻辑压缩到隐式技巧里。
- **边界清晰**：编译器前端、字节码生成、VM 执行、标准库和垃圾回收器分别拥有独立模块，读者可以按链路分段学习，也可以单独研究某个子系统。
- **类型表达语义**：编译管线使用 `ValueResult`、`CondResult`、`LValueRef`、`CallResultInfo` 等显式中间结果类型，让表达式值、条件跳转、左值引用和调用结果在类型层面可区分。
- **现代 C++ 建模**：`Value` 和编译中间结果使用 `std::variant` 表达受约束的动态状态，`std::expected` 用于 parser、codegen 和 VM 边界的错误返回，使控制流和失败路径更直接。
- **教学工具闭环**：源码实现、模块化技术文档、REPL 元命令和 `lua_bytecode` 工具共同构成“源码 + 文档 + 字节码工具”的学习路径。

## 核心特性

### 编译器前端

- Lexer 支持 Lua 5.1 语法词元、数字字面量、字符串字面量、注释和保留字扫描。
- Parser 将源码构造成 AST，并按语句、表达式、函数、表构造等边界拆分实现。
- CodeGenerator 将 AST lowering 到 `Proto`，包含常量表、局部变量、upvalue、跳转回填、寄存器分配和多返回值处理。
- 编译管线采用 `SymbolRef`、`ValueResult`、`CondResult`、`LValueRef`、`CallResultInfo` 等显式中间结果类型，降低表达式和语句 lowering 的耦合度。

### 虚拟机执行引擎

- 支持 Lua 5.1 风格的全量 38 条 VM 指令。
- 采用寄存器式执行模型，覆盖算术、比较、跳转、表访问、闭包、调用、返回、尾调用和泛型 `for` 等核心路径。
- `lua_app` 提供脚本执行和交互式 REPL。
- `lua_bytecode` 可查看编译后的 Proto、指令、常量表、子 Proto、side-by-side diff 和 Mermaid 控制流图。

### 现代 C++ 运行时模型

- `Value` 使用 `std::variant` 表示 Lua 的动态值类型，在 C++ 侧保持类型安全的访问边界。
- 核心运行时对象包括 `Table`、`Function`、`Proto`、`GCString`、`Userdata`、`Thread` 和 `Upvalue`。
- 项目统一使用 `src/common/types.hpp` 中的类型别名，如 `Vec<T>`、`HashMap<K, V>`、`Str`、`StrView`、`usize`、`i32`、`u32` 和 `f64`。
- `RuntimeServices` 和 `EngineContext` 为嵌入式运行时隔离、测试夹具和多上下文执行提供清晰边界；每个 context 固定构造线程为 owner，跨线程只能使用预先取得的原子取消 handle；context-owned sandbox 可按库与文件系统、进程、原生模块能力限制脚本，原生模块 handle/cache 也已进入同一生命周期。
- `src/api/lapi.cpp`、`src/api/lauxlib.cpp` 与 `src/lib/debuglib.cpp` 已形成完整的 Lua 5.1 公共函数面：protected status API 不泄漏 C++ 异常，官方 123/123 个公共函数均为机器合同 `PASS`，纯 C consumer 与独立 `.dll/.so` 模块通过公开头文件编译/链接/加载。项目公开面为 143 个真实函数（官方面之外包含兼容/安全扩展与 11 个生产运行时入口）；`lua_runtime.h` 允许已安装的纯 C 宿主在 State 创建时设置 sandbox、执行/资源/编译上限，在每个请求重置预算，以生命周期安全句柄跨线程取消，并在请求结束后读取消费量与停止分类。核心 Lua 5.1 API 仍由同一纯 C probe 对官方 Lua 5.1 做差分。allocator-backed hard limit 仍不宣称完成，边界见 [内存合同](docs/runtime/memory-contract.md)。

### 内存管理与 GC

- GC 对象采用三色标记模型，并围绕字符串、表、函数、闭包上值、线程和 userdata 建立统一对象生命周期。
- `GCStrategy` 提供 mark-sweep 与增量垃圾回收（Incremental GC）策略边界，`collectgarbage` 控制路径覆盖收集、停止、恢复、分步推进和参数控制。
- 弱表、userdata `__gc` 终结器、open upvalue、运行时根集和写屏障路径均有专门实现和测试覆盖。

### 标准库与兼容性验证

- 标准库按 catalog 方式注册，覆盖 base、math、string、table、io、os、coroutine、debug 和 package 等 Lua 5.1 常用库。
- 默认 unrestricted sandbox 保持 Lua 5.1 行为；game-server profile 仅开放安全库与 preload-only package，并在每次特权操作重新检查能力，防止已捕获函数绕过收紧后的策略。
- REPL 支持元命令、历史记录、增量解析、Tab 补全、字节码查看、AST 查看和 GC 信息查询。
- 兼容性验证包含 Lua 5.1 官方测试套件的 staged smoke、Release 原样 strict `all.lua`、TestC 脚本、项目内 Lua 回归脚本和 C++ 单元测试；当前 strict `all.lua`、`api.lua` 与经 SHA 锁定 Lua 5.1.5 `luac` oracle 校正的 `code.lua` 均为 required PASS，TestC 不保留已知 XFAIL。
- 项目包含第三方 Lua 库 `alien-signals-in-lua` 的运行验证，用于检验闭包、元表、协程、模块加载、debug 反射和嵌套表操作等组合场景；来源、版本和许可见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

### 开发中的调试器核心

- `src/debugger/` 提供编辑器无关的 safepoint、断点、单步、暂停句柄、栈/变量检查、受限表达式求值和远程协议核心；编辑器适配器与 VS Code 扩展位于独立的 [LuaDebugger](https://github.com/YanqingXu/LuaDebugger) 仓库。
- 调试器属于 `v0.2` 能力线。开发构建默认启用，可用 `-DLUA_CPP_BUILD_DEBUGGER=OFF` 完全排除实现、测试、fuzz 和 benchmark；正式 `0.1.x` Runtime Preview 包固定关闭该选项，不把调试器 API 纳入 0.1 SDK/ABI 承诺。
- 调试器开启时由独立单元测试、两个 libFuzzer 目标、benchmark 合同和 `debugger_core` 组件覆盖率阈值约束。

## 快速开始

### 环境要求

- Git。
- 支持 C++23 的编译器：Windows 使用 Visual Studio / MSVC，Linux 使用 GCC 或 Clang，macOS 使用 AppleClang；MinGW 不属于 0.1.x 支持范围并会在 CMake configure 阶段失败。
- CMake 3.20+ / CTest，用于跨平台构建、测试和 SDK 安装；Windows 同时保留 Visual Studio / MSBuild 构建路径。
- Python 3，用于完整测试、质量门和发布工具链。

0.1.x 官方二进制包只承诺三个固定基线：Windows Server 2022 x64 + 动态 UCRT/MSVC v143、
Ubuntu 24.04 x64 + glibc 2.39/GCC 14，以及 deployment target 为 macOS 14.0 的 macOS
ARM64 包。Linux ARM64 目前是 CI-only，较旧 OS、musl、macOS x64 和 32 位目标不属于发布
承诺。编译器范围、动态依赖和机器门禁见
[平台支持基线](docs/release/platform-support.md)。

### 使用 Visual Studio

```powershell
git clone <repository-url>
cd lua
start lua.slnx
```

在 Visual Studio 中可以直接构建解决方案，或选择单独构建核心库、解释器入口、测试入口和字节码工具。
测试项目会自动从当前 Git `HEAD` 解析并嵌入 40 位提交 SHA；无 Git 的源码归档构建需通过
`/p:LuaTestBuildGitSha=<40-hex-sha>` 显式传入该值。

### 使用批处理脚本构建

仓库保留了面向 Windows / MSBuild 的批处理构建入口。所有脚本默认执行 `Rebuild`，并固定使用 `Debug|x64`：

| 脚本 | 对应项目 | 产物 |
|------|----------|------|
| `bin/build_lua.bat` | `lua.vcxproj` | `lua.lib`（核心静态库） |
| `bin/build_app.bat` | `lua_app.vcxproj` | `lua_app.exe` |
| `bin/build_test.bat` | `lua_test.vcxproj` | `lua_test.exe` |
| `bin/build_bytecode.bat` | `lua_bytecode.vcxproj` | `lua_bytecode.exe` |

示例：

```bat
cd lua
bin\build_lua.bat
bin\build_app.bat
bin\build_test.bat
bin\build_bytecode.bat
```

### 运行解释器

```powershell
bin\lua_app.exe examples\hello.lua
bin\lua_app.exe examples\control_flow.lua
bin\lua_app.exe examples\tables_and_methods.lua
bin\lua_app.exe examples\metamethods.lua
```

不传脚本时，`lua_app` 会进入 REPL：

```powershell
bin\lua_app.exe
```

### 运行测试

```powershell
bin\lua_test.exe
bin\lua_test.exe --list
bin\lua_test.exe --filter "Symbol Binding"
bin\lua_test.exe --report=junit
```

显式 `--filter` / `--exclude-filter` 若最终选中 0 个已注册测试，会以退出码 2 失败，不能把空选择
报告为测试通过。

测试运行器会在输出中报告实时测试数量、断言结果以及 expected/unexpected skip。2026-08-13
的调试器开启 Release 基线为 **832 registered tests, 7140 assertion results, 0 failures,
0 expected skips, 0 unexpected skips**；调试器关闭的正式包边界为 791 registered tests、6804
assertion results，同样 0 failures/skips。其中 `Lua C API` suite 为 61 个测试、2910 个断言、
0 failures，原始 `api.lua with T module` 也完整运行到 `OK`。独立 clean checkout 按默认
benchmark OFF 配置验证 debugger ON/OFF 均为 46/46 CTest；启用 benchmark 的 Phase A 基线
分别为 48/48、47/47。

当前远端 `main` `f04c890d80a89739eb8dc28ddaeb1ae5e5993273` 已通过
[`Actions run 31661881457`](https://github.com/YanqingXu/lua/actions/runs/31661881457) 的 17/17 jobs，
覆盖构建、兼容性、sanitizer、fuzz、七组件 coverage、allocator、ARM64、macOS、benchmark
和 lint；同 SHA 的
[`manual Nightly 31663816824`](https://github.com/YanqingXu/lua/actions/runs/31663816824) 也已完成
45 分钟 runtime soak、1000 次 native-module lifecycle 与六目标各 600 秒 fuzz；同 SHA 的
[`scheduled Nightly 31736288595`](https://github.com/YanqingXu/lua/actions/runs/31736288595) 也已成功。
严格门禁兼容修复 checkpoint `288e15f...` 的
[`PR CI 31702136558`](https://github.com/YanqingXu/lua/actions/runs/31702136558) 为 17/17；PR #21 已 Ready，
但状态文档审查修复、独立批准、RC 治理和跨平台候选包仍未完成。因此现有结果只能作为历史基线或
PR checkpoint 证据，最终候选必须按 [发布检查清单](docs/release/release-checklist.md) 重新取得同 SHA 证据。

### CMake / CTest 与 SDK 安装

CMake 提供跨平台构建、CTest 合同和可消费的 0.1.0 Runtime Preview SDK；Visual Studio/MSBuild 工作流仍保留：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_cmake_smoke.ps1
```

如果 CMake 与 CTest 已在 PATH，也可以直接运行：

```powershell
cmake -S . -B build\cmake
cmake --build build\cmake --config Debug
ctest --test-dir build\cmake -C Debug --output-on-failure
```

Release 安装会发布 `lua.h`、`lauxlib.h`、`lualib.h`、`lua_runtime.h`、`lua_cpp_version.h`，以及静态目标 `LuaCpp::Lua` 和共享 ABI 目标 `LuaCpp::Shared`：

```powershell
cmake -S . -B build\sdk -A x64 -DCMAKE_INSTALL_PREFIX=out\lua-cpp
cmake --build build\sdk --config Release
cmake --install build\sdk --config Release
```

上述开发态默认包含调试器核心。要复现正式 `0.1.x` SDK 的范围，应在 configure 时同时传入
`-DLUA_CPP_BUILD_DEBUGGER=OFF`；发布 workflow 强制使用该设置。

外部 CMake 工程可直接消费：

```cmake
find_package(LuaCpp 0.1 CONFIG REQUIRED)
target_link_libraries(my_host PRIVATE LuaCpp::Lua) # 或 LuaCpp::Shared
```

CTest 的 `cmake_package_consumer` 会先安装当前构建，再用一个独立纯 C 源码 consumer 分别链接静态库和共享库并执行，防止安装/导出配置漂移。候选打包器还会从 ZIP 解压到临时目录，将 consumer 源码复制到仓库外的全新目录，禁用 CMake package registry/default-path 回退，并把 `LuaCpp_DIR` 精确绑定到解压根；Release workflow 上传后在同 RID runner 重新下载 artifact，再次深验并构建、运行两个 consumer。静态目标由 C++ 实现，外部 CMake 工程需启用 C++ linker language。

不可信游戏逻辑应从有限预置开始，并在每个请求前建立新的执行窗口：

```c
lua_RuntimeConfig config;
lua_runtime_config_init_gameserver(&config);
int runtime_status = LUA_RUNTIME_OK;
lua_State* L = luaL_newstate_configured(&config, &runtime_status);

lua_RuntimeExecutionLimits limits;
lua_runtime_execution_limits_init(&limits);
limits.instruction_budget = 1000000;
limits.timeout_ms = 50;
lua_runtime_begin_execution(L, &limits);
```

完整字段、可信宿主 loader 边界与取消合同见 [生产运行时公开 C API](docs/runtime/public-runtime-api.md)。

## 项目结构

### 目录结构

```text
├── src/                           # 核心源码
│   ├── app/                       # 命令行参数解析与应用入口辅助逻辑
│   ├── bytecode/                  # 字节码工具入口与打印器
│   ├── common/                    # 基础类型、配置、宏
│   ├── compiler/                  # Lexer / Parser / AST / CodeGen
│   ├── api/                       # Lua 5.1 C API compatibility shim
│   ├── core/                      # Value / Table / Function / String / Metatable 等核心对象
│   ├── gc/                        # 垃圾回收器与 GCStrategy 策略边界
│   ├── io/                        # 输入流、文件加载、动态缓冲区
│   ├── lib/                       # base / math / io / os / string / table / coroutine / debug / package 等标准库
│   ├── repl/                      # REPL completion / history / meta / signals / prompt / execution helpers
│   ├── runtime/                   # RuntimeServices 与 EngineContext
│   ├── vm/                        # GlobalState / LuaState / Stack / VM
│   ├── main.cpp                   # `lua_app` 入口
│   └── repl.cpp/.hpp              # REPL 公共入口与会话循环
├── tests/
│   ├── lua/                       # Lua 脚本级测试样例
│   │   └── official/              # Lua 5.1 官方测试套件 staged smoke 输入
│   └── unit/                      # C++ 单元测试
│       ├── app/                   # CLI / REPL 行为测试
│       ├── api/                   # Lua 5.1 C API 栈、索引与闭包测试
│       ├── bytecode/              # 字节码工具测试
│       ├── compiler/              # 编译器相关测试
│       ├── core/                  # 核心对象测试
│       ├── framework/             # 测试框架自身
│       ├── gc/                    # GC 测试
│       ├── io/                    # I/O 测试
│       ├── metamethod/            # 元方法测试
│       ├── official/              # 官方 Lua 5.1 suite 入口测试
│       ├── stdlib/                # 标准库测试
│       └── vm/                    # VM / LuaState / RuntimeServices 测试
├── docs/                          # 项目文档
├── examples/                      # 可直接运行的 Lua 示例
├── tools/                         # 构建、质量门和文档漂移检查脚本
├── bin/                           # 编译批处理脚本与本地构建产物
├── lua.slnx                       # Visual Studio 解决方案
├── lua.vcxproj                    # 核心静态库项目
├── lua_app.vcxproj                # 解释器 / REPL 项目
├── lua_test.vcxproj               # 单元测试项目
├── lua_bytecode.vcxproj           # 字节码打印与对比工具项目
├── CMakeLists.txt                 # CMake 构建、测试与 SDK 安装入口
└── README.md
```

### 关键路径

| 路径 | 用途 |
|------|------|
| `src/` | 解释器产品源码 |
| `src/main.cpp` | `lua_app.exe` 的主入口 |
| `src/bytecode/bytecode_main.cpp` | `lua_bytecode.exe` 的主入口 |
| `src/bytecode/bytecode_printer.cpp` | 字节码、常量表、diff 和 CFG 输出层 |
| `tests/unit/` | C++ 单元测试 |
| `tests/lua/` | Lua 脚本级样例、回归测试和官方测试输入 |
| `docs/` | 唯一技术文档根目录，按解释器模块组织 |
| `lua.slnx` | Visual Studio 解决方案入口 |

## 技术文档索引

`docs/` 是唯一的技术文档根目录，按解释器模块组织：

| 文档 | 内容 |
|------|------|
| [docs/index.md](docs/index.md) | 技术百科入口和模块阅读顺序 |
| [docs/architecture/execution-pipeline/overview.md](docs/architecture/execution-pipeline/overview.md) | Lua 源码从加载到返回结果的完整流水线 |
| [docs/compiler/bytecode-generation.md](docs/compiler/bytecode-generation.md) | AST 到 Proto 的字节码生成主线 |
| [docs/vm/instruction-set.md](docs/vm/instruction-set.md) | Lua 5.1 风格 VM 指令说明 |
| [docs/runtime/value/overview.md](docs/runtime/value/overview.md) | Value 与运行时对象模型 |
| [docs/runtime/functions/overview.md](docs/runtime/functions/overview.md) | 函数、闭包、upvalue 和调用帧 |
| [docs/runtime/memory-contract.md](docs/runtime/memory-contract.md) | GC managed budget、lua_Alloc 与 hard-limit 支持边界 |
| [docs/runtime/sandbox-policy.md](docs/runtime/sandbox-policy.md) | 标准库暴露、脚本能力、固定拒绝错误与可信宿主边界 |
| [docs/runtime/public-runtime-api.md](docs/runtime/public-runtime-api.md) | 已安装 C SDK 的创建期配置、每请求预算与跨线程取消 |
| [docs/operations/production-deployment.md](docs/operations/production-deployment.md) | 不可信脚本 worker 的 allocator/进程隔离、观测、容量与回滚合同 |
| [docs/quality/endurance.md](docs/quality/endurance.md) | runtime/native-module soak、取消延迟 SLO 与 scheduled 长 fuzz |
| [docs/release/release-checklist.md](docs/release/release-checklist.md) | RC 治理、跨平台制品、SPDX SBOM、SHA-256 与回滚 |
| [docs/gc/implementation.md](docs/gc/implementation.md) | GC 对象模型、根集和标记清除实现 |
| [docs/stdlib/overview.md](docs/stdlib/overview.md) | 标准库 catalog 和注册架构 |
| [docs/compatibility/lua51/overview.md](docs/compatibility/lua51/overview.md) | Lua 5.1 技术兼容边界与实现策略对比 |
| [docs/compatibility/lua-c-api-coverage.md](docs/compatibility/lua-c-api-coverage.md) | Lua 5.1 C API 实现、直接测试与官方覆盖矩阵 |
| [docs/testing/testing-strategy.md](docs/testing/testing-strategy.md) | 测试层次与验证方法 |
| [docs/knowledge/source-document-map.md](docs/knowledge/source-document-map.md) | 源码、技术文档和测试映射 |

技术 walkthrough 已归入所属模块，例如 [Hello World 执行追踪](docs/architecture/execution-pipeline/hello-world-walkthrough.md)、[闭包与 Upvalue](docs/runtime/functions/closure-upvalue-walkthrough.md) 和 [GC 周期](docs/gc/cycle-walkthrough.md)。

## 子项目说明

本仓库包含一个 Visual Studio 解决方案，用于组织核心库、运行入口、测试程序和字节码工具项目。

| 项目文件 | 输出类型 | 说明 |
|---------|---------|------|
| `lua.vcxproj` | 静态库（`lua.lib`） | 核心库，包含 Lexer、Parser、CodeGen、VM、GC、标准库和运行时对象模型 |
| `lua_app.vcxproj` | 可执行文件（`lua_app.exe`） | 解释器与 REPL 入口，支持脚本执行、交互模式、元命令、补全和 trace |
| `lua_test.vcxproj` | 可执行文件（`lua_test.exe`） | 单元测试运行器，覆盖 compiler、core、gc、stdlib、vm、app 等模块 |
| `lua_bytecode.vcxproj` | 可执行文件（`lua_bytecode.exe`） | 字节码工具入口，支持 Proto 输出、递归子 Proto、diff 和 Mermaid CFG |

使用建议：

- 开发解释器核心功能时，优先维护 `lua.vcxproj` 对应的库源码。
- 手动运行脚本或 REPL 时，使用 `lua_app.vcxproj` / `bin\lua_app.exe`。
- 验证模块行为和回归问题时，使用 `lua_test.vcxproj` / `bin\lua_test.exe`。
- 观察 Parser / CodeGen / Proto 输出时，使用 `lua_bytecode.vcxproj` / `bin\lua_bytecode.exe`。

## 技术约定

### 类型系统

项目统一使用 `src/common/types.hpp` 中定义的类型别名：

| C++ 标准类型 | 项目类型别名 | 用途 |
|--------------|--------------|------|
| `std::vector<T>` | `Vec<T>` | 动态数组 |
| `std::unordered_map<K, V>` | `HashMap<K, V>` | 哈希表 |
| `std::string` | `Str` | 字符串 |
| `std::string_view` | `StrView` | 字符串视图 |
| `size_t` | `usize` | 无符号大小类型 |
| `int32_t` | `i32` | 32 位有符号整数 |
| `uint32_t` | `u32` | 32 位无符号整数 |
| `int64_t` | `i64` | 64 位有符号整数 |
| `uint64_t` | `u64` | 64 位无符号整数 |
| `double` | `f64` | 64 位浮点数 |

新增代码应优先使用这些别名，以保持源码风格、可读性和跨模块一致性。类型别名不是单纯的缩写，而是让容器、字符串、整数宽度和 Lua 数值语义在函数签名中更容易识别。

### `Value` 表示

Lua 动态值在 C++ 中由 `std::variant` 建模：

```cpp
using ValueData = std::variant<
    std::monostate,
    bool,
    f64,
    void*,
    GCString*,
    Table*,
    Function*,
    Userdata*,
    Thread*
>;
```

### 现代 C++ 边界处理

项目有意识地使用现代 C++ 特性服务于代码清晰度：

- `std::variant` 用于 `Value` 和编译器中间结果，避免无约束字段组合，让状态空间在类型层面可见。
- `std::expected` 用于 Parser、CodeGenerator 和 VM 的边界返回，调用方可以直接区分成功值和结构化错误，而不是依赖散落的异常捕获。
- CRTP visitor 和 concepts 用于 AST 访问覆盖检查，使新增节点时的遗漏更早暴露在编译期。
- `RuntimeServices` / `EngineContext` 显式传递运行时依赖，降低全局单例对阅读、测试和嵌入式场景的干扰；固定 owner-thread 合同拒绝其他线程访问 State/VM，context-owned `ExecutionPolicy` 让主线程与 coroutine 共享指令预算、单调时限和单向原子取消，并以单轮 finalizer 预算限制一次 GC/关闭 drain 进入用户 `__gc` 的次数。

这些约定服务于代码可读性、现代 C++ 应用和教学价值：代码应尽量让读者看见边界、看见数据流，也看见失败路径。

### 质量门

常用验证入口：

质量门统一编排 `clang-format`、`clang-tidy`、文档漂移检查和测试执行，并由 GitHub Actions 在持续集成中复用；`tools/run_quality_gate.ps1` 是本地与 CI 的共同入口。
候选发布前应使用 `-Strict -FormatScope Changed -FormatBase <revision>`：环境中缺少 `git`、
格式/静态分析工具、MSBuild 或测试产物时会立即失败，显式 merge-base 加上 committed、staged、
working 与 untracked 的并集可避免已提交改动逃过本地格式检查。`All` 会审计全部自有 C/C++
并排除由完整性清单保护的上游 `tests/lua/official/**`；当前它也会如实暴露尚待分批清理的历史
格式债，不能用一次大范围机械重排混入 RC 冻结修复。`-SkipBuild`、`-SkipClangTidy` 和
`-FormatScope Off` 仍是调用者可见的显式裁剪，不会被误报为环境完整。质量门还会校验
`lua_test` 内嵌的构建 SHA 与当前 `HEAD` 一致，旧测试二进制不能作为当前提交的证据；
`tools/check_test_signal_integrity.ps1` 拒绝无条件成功断言和手写 skip-as-success；测试级
expected skip 必须通过 inline helper `SKIP_EXPECTED` 登记，豁免只允许
绑定路径、行号、SHA-256、理由和失效日期的编译期探针。测试框架区分 expected 与 unexpected
skip：前者必须通过显式 API 给出理由，后者计入阻断结果，发布证据要求两者的数量均被明确报告。
仓库已定义 Windows Debug/Release、Linux GCC/Clang Debug/Release、ASan/UBSan/TSan、严格兼容性、fuzz、coverage、ARM64/macOS 和 Release benchmark 检查。性能门在同一 runner 上按 `base/head`、`head/base`、`base/head` 交错执行，普通指标先计算每次独立运行的样本中位数，再计算每个相邻 base/head pair 的相对变化，并以配对变化的中位数判定；GC P99 池化各次运行的 pause 样本后使用最近秩。若 `CMakeLists.txt`、`cmake/` 与 `src/` 在 base/head 完全等价，比较仍保留全部样本和越线记录，但以 `equivalent-runtime-inputs` 给出确定性结论；若运行时输入确有变化且三对样本同时出现阈值内/阈值外结果，则自动增加两对确认采样，再以五对中位数作最终判定。现有 VM 指令吞吐、C++↔Lua、coroutine、closure/upvalue 与 GC P99 的版本化预算均未放宽，持续回归仍直接失败。默认分支和版本 tag 的公开仓库治理要求见[开源就绪清单](docs/release/open-source-readiness.md)，发布证据仍按 [RC 门禁](docs/release/release-checklist.md)绑定到同一候选 SHA。
[Actions run 30000455395](https://github.com/YanqingXu/lua/actions/runs/30000455395) 在提交 `94b694b` 上保留了运行时源码等价却发生 benchmark 非对称误报的失败/成功对照 artifact。随后提交 `6f571cc` 引入上述 schema v3 策略，并在 [Actions run 30004681771](https://github.com/YanqingXu/lua/actions/runs/30004681771) 首轮取得 17/17 jobs 全绿；benchmark artifact `8562573583` 明确记录 `equivalent-runtime-inputs`、空输入差异和三对样本。对应 [#15](https://github.com/YanqingXu/lua/issues/15) 已关闭。

```powershell
bin\lua_test.exe
powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_quality_gate.ps1 `
  -Strict -FormatScope Changed -FormatBase <revision>
```

新增 C++ 源文件时，优先使用 `tools\add_source.ps1` 同步 CMake、`.vcxproj` 和 `.vcxproj.filters` 清单：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\add_source.ps1 `
  -SourcePath src\gc\new_phase.cpp, src\gc\new_phase.hpp `
  -Target Core
```

实现细节和模块边界见 [docs/index.md](docs/index.md)。

## 参与贡献

欢迎提交可复现的缺陷报告、设计讨论和聚焦的 Pull Request。开始前请阅读 [CONTRIBUTING.md](CONTRIBUTING.md)，其中说明了构建、测试、兼容性、文档与第三方来源要求。安全漏洞不要提交公开 Issue，请使用 [SECURITY.md](SECURITY.md) 中的私密入口。

## 参考资源

- [Lua 官方网站](https://www.lua.org/)
- [Lua 5.1 Reference Manual](https://www.lua.org/manual/5.1/)

## 致谢

感谢 Lua 团队创造了简洁、高效、可嵌入的 Lua 语言，以及 Lua 社区长期积累的文档、测试和实现经验。

## 许可证

本项目自有代码采用 [MIT 许可证](LICENSE)。仓库中保留的 Lua 官方测试材料和 Alien Signals 测试材料适用各自的 MIT 版权声明，详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
