---
status: current
verified_against: examples/luax_embedding.cpp; examples/hello.lua; examples/control_flow.lua; examples/tables_and_methods.lua; examples/metamethods.lua; src/luax/cli_main.cpp; CMakeLists.txt
last_checked: 2026-08-19
applies_to: Luax C++23 embedding and CLI script examples
---

# Luax 示例

新增 [玩家奖励参考宿主](game_reference/README.md)，通过 `luax_reference_demo` 构建目标一次生成
compiler-free host、两份签名 Bundle 和 catalog 开发产物；支持有界并发输入、零/多轮 Await、
Repository/owner Timer、Effect、热更、有限请求去重与并发事件回放 v2。

运行时示例只使用安装后可消费的 Luax C++23 façade；参考资产 builder 作为仓库内离线工具使用已有
签名实现。仓库不提供 C API embedding、旧解释器或 REPL。

构建：

```powershell
cmake -S . -B build/examples -A x64
cmake --build build/examples --config Release --target luax_cli luax_cpp_embedding_example
```

运行 typed embedding：

```powershell
build\examples\Release\luax_cpp_embedding_example.exe
```

运行脚本示例：

```powershell
build\examples\Release\luax.exe examples\hello.lua
build\examples\Release\luax.exe examples\control_flow.lua
build\examples\Release\luax.exe examples\tables_and_methods.lua
build\examples\Release\luax.exe examples\metamethods.lua
```

`luax_embedding.cpp` 演示 Runtime/Isolate、module-local function、typed HostFunction、精确 integer
参数和 detached result；它不包含内部 VM 头或栈索引。
