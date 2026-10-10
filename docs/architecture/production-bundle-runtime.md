---
status: current
owner: LUX-506
verified_against: CMakeLists.txt; cmake/LuaxFacadeTargetGraph.cmake; tools/m5_target_graph.py; tools/test_verify_m5_target_graph.py; include/luax/Runtime.hpp; include/luax/Isolate.hpp; include/luax/Error.hpp; src/luax/runtime.cpp; tests/support/production_bundle_fixture.hpp; tests/internal/luax_production_bundle_contract.cpp; tests/packaging/consumer/production_main.cpp; tools/verify_m5_production_bundle_runtime.py
last_checked: 2026-10-10
---

# Production signed-Bundle Runtime

## 结论

`LUX-506` 将 public façade 分成两个显式产品目标：`Luax::Runtime` 是 compiler-free production
Runtime，`Luax::DevelopmentRuntime` 是允许可信源码编译和 raw LUX3 加载的开发目标。二者编译同一份 façade
实现，但由互斥的 target definition 选择能力；consumer 不能在运行时把生产目标切换成开发模式。

```text
Luax::Runtime ───────────────► Luax::Host / Luax::Bundle / Luax::VM
Luax::DevelopmentRuntime ────► Luax::Host / Luax::Bundle / Luax::Compiler
                                                        └──► Luax::VM
```

生产目标的已配置 CMake 依赖闭包、installed metadata 和最终 linker map 都不含 Compiler、Ast 或
DevelopmentRuntime。开发 CLI、`luaxc`、源码语义合同和现有 embedding consumer 已显式迁移到
`Luax::DevelopmentRuntime`。

架构 Gate 与 M1 复用同一 target graph 解析器，检查当前配置的普通及 interface 依赖、实际编译源文件、
生产/开发 compile definition 和 production contract 的真实入口及链接边界。追加 `target_link_libraries`、
helper target 或 alias 都不能绕过传递依赖检查；Runtime 与 DevelopmentRuntime 合法共享的 façade 源文件
仍被允许。独立运行 Gate 时除 `--link-map` 外，还必须传入
`--target-graph <build>/luax-facade-targets-<config>.json`。

## 配置与门禁顺序

production `Runtime::create` 必须得到 `ProductionBundlePolicy`：固定一个非零 Ed25519 public key、nonzero
epoch、九组当前 version + nonzero compatibility hash，并要求 language identity 与当前 Luax language version
一致。缺失 policy、目标/配置 mode 不一致、未知 version、zero hash、unknown key 或 language version mismatch 都在
创建或加载阶段 fail closed。

`Isolate::loadBundle` 固定执行：

1. 在 `maxBytecodeBytes + bundleManifestEncodedBytes` 上限内收集输入；
2. `verifySignedBundle` 验证 canonical manifest、payload digest、key id 与 Ed25519 signature；
3. `checkBundleCompatibility` 精确比较九组 identity，并另外比较部署 epoch；
4. 以现有 reader limits 和 verifier limits 读取并验证 bounded LUX3，检查内嵌 language version；
5. 全部成功后才进行 transactional publication，把 module handle 加入 Isolate。

source 和 raw bytecode API 在 production target 中仍保留稳定 C++ surface，便于共享宿主代码，但会在读取
provider 之前返回 `bundle_rejected`；因此恶意 provider 不能利用被禁能力做 I/O 或分配。签名或兼容性失败、
结构错误也不消耗 module slot。开发目标继续提供原有 trusted-source compile、verified raw LUX3 和 bytecode
writer。

## 证据与边界

直接合同以手写 strict LUX3 Proto 构造 signed Bundle，不使用 Compiler，并覆盖 unsigned、payload/signature
tamper、wrong key、未知 compiler version、九组 hash mismatch、language/epoch mismatch、已签名但结构损坏的
LUX3、provider 读取次数和 module-slot 事务性；成功路径精确执行整数 `9007199254740993`。独立 installed
consumer 只链接 `Luax::Runtime/VM/Host/Bundle`，使用固定签名 fixture 重复同一成功路径。

本项只关闭 production source/raw-bytecode 拒绝和签名/兼容/结构 gate。后续 `LUX-507` 已完成
[loader hardening](bundle-loader-hardening.md)：认证前不创建 module ledger，公开 verifier 总工作量上限，并把
重新签名的 LUX3 mutation corpus 与 production-only libFuzzer 纳入 CI/nightly/release evidence。
