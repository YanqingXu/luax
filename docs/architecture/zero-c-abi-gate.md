---
status: current
verified_against: CMakeLists.txt; include/luax/; src/; examples/; tests/contract/; tests/fuzz/; tests/packaging/consumer/; tests/packaging/pure_c_consumer/; tools/verify_bind_component_contract.py; tools/verify_m3_no_c_abi_contract.py; tools/verify_luax_product_symbols.py; tools/verify_luax_installed_sdk.py; tests/packaging/verify_package.cmake
last_checked: 2026-10-19
owner: LUX-307; extended by BIND-101
---

# LUX-307：仓库级零 C ABI Gate

## 结论

M3 的 Lua/Luau embedding C ABI 清零已经关闭。Luax 产品、public/install headers、运行库、CLI、
embedding example、active runtime contracts 和仓库工具不再提供可调用的 Lua C ABI，也没有符号
debt allowlist。宿主唯一边界是 C++23 `Luax::*` targets、`<luax/*.hpp>` 与受控的
`<luax/bind/*.hpp>` 可选模板子树。

本结论不禁止操作系统/标准库的 C 接口，也不禁止 libFuzzer 要求的
`LLVMFuzzerTestOneInput` C linkage；它们不是 Lua embedding ABI。

## Gate 覆盖

| 表面 | Fail-closed 证据 |
|---|---|
| 仓库代码 | 扫描 `include/src/examples/benchmarks/tests/lua_test` 的 C/C++ 文件，拒绝 raw state/debug/callback 类型、C API headers/calls 和 legacy feature switch |
| C 源码 | 仓库只允许 `tests/packaging/pure_c_consumer/main.c`；它是负向 fixture，不属于产品图；不允许任何 `.h` |
| Public headers | `include/luax` 只允许 top-level `.hpp` 与精确的 `bind/` `.hpp` 子树，拒绝 C linkage、`luax::core` 内部命名空间、旧 YanLua namespace、sol2 和私有 include |
| Product CMake | 根项目必须 `LANGUAGES CXX`，不能启用 C 或把 `.c` 加入 target |
| Runtime consumers | 所有 `tests/contract/*.cpp` 与 `examples/*.cpp` 只包含 `<luax/...>` 且必须注册进 CMake |
| Build-tree symbols | Windows `dumpbin /symbols`；Linux 优先 `llvm-nm -g -C`、缺失时使用 toolchain `nm`；七个静态组件、Bind 实例化 consumer、CLI 与 embedding 必须绝对零命中 |
| Installed SDK | exact top-level/Bind header、八 target、七 library 集、C++23 target metadata 和同一符号扫描；拒绝 `.h`/`.c`、旧 package/target/header |
| 消费 | Runtime 与 Bind C++23 consumer 必须构建运行；纯 C project 必须能发现同一 installed package，但在编译真实 `<luax/luax.hpp>` 时以 `LUAX_REQUIRES_CPP` 明确诊断失败 |

`<luax/luax.hpp>` 与基础 `<luax/Types.hpp>` 在任何 C++ 标准库 include 前检查
`__cplusplus`。纯 C 负向测试只接受这项稳定的 Luax 诊断；标准库头缺失或其它无关编译失败不能
使测试通过，因而不依赖不同编译器的 include 顺序与本地化错误文本。

符号检查不再读取 debt manifest。任何 `lua_*`、`luaL_*`、`luaopen_*` 或 `luau_*` 全局符号都是
直接失败，不能登记临时 owner 后继续发布。

## 删除的最后遗留

LUX-307 删除了已失效的 C API runtime/debugger benchmark、runtime soak、TestC/catalog/metamethod
callback tests、Lua.org C helper/native-module fixtures、手写 VS/旧 test runner 配套的质量脚本及 symbol
debt manifest。Lua.org `.lua` 材料以 language-only SHA-256 projection 保留；当前可执行语言证据继续由
public `Luax::Runtime` contract 提供。

## 边界

零 C ABI 不等于生产安全或 C++ binary ABI 稳定。M4 仍负责全路径与分层内存/GC/Host/coroutine
资源治理、统一 safepoint、safe environment 和 capability；M5 仍负责 compiler/runtime 物理分离和
签名 Bundle。新能力不得通过恢复 C stack callback、动态 C module 或 debt allowlist 绕过这些 owner。
